// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, test } from '@playwright/test';
import { existsSync, writeFileSync } from 'node:fs';
import { Gateway } from '../e2e/gateway';

/**
 * How long a user waits for the web client: the page itself, from signing
 * in to the first view of a company, and two views after that. Each round
 * is a browser that has never been here (nothing cached), against a
 * gateway whose book host has the company in memory, as it has in use.
 */
const book = process.env.GCSE_K1_BOOK ?? '';
const rounds = Number(process.env.GCSE_K1_ROUNDS ?? 9);

function median(values: number[]): number {
	const ordered = [...values].sort((a, b) => a - b);
	return ordered[Math.floor(ordered.length / 2)];
}

test('how long the web client takes to start on a large company', async ({ browser }) => {
	test.skip(!existsSync(book), 'GCSE_K1_BOOK does not name a book to measure on');
	const gateway = new Gateway();
	try {
		gateway.init();
		const link = gateway.addUser('anna', 'Anna Andersson', true);
		const company = gateway.run<{ id: string; name: string }>(
			'company',
			'adopt',
			'--file',
			book,
			'--administrator',
			'anna'
		);
		await gateway.start('anna');
		await gateway.choosePassword('anna', link, 'anna-mäter-webbklientens-start');
		const vouchers = await gateway.api<{ items: unknown[] }>(
			'GET',
			`/companies/${company.id}/vouchers?limit=1`
		);
		expect(vouchers.items).toHaveLength(1);

		const times: Record<string, number[]> = {
			page: [],
			signIn: [],
			vouchers: [],
			trialBalance: []
		};
		for (let round = 0; round < rounds; round += 1) {
			const context = await browser.newContext({ baseURL: gateway.url });
			const page = await context.newPage();

			let began = Date.now();
			await page.goto('/');
			await expect(page.getByRole('button', { name: 'Logga in' })).toBeVisible();
			times.page.push(Date.now() - began);

			await page.getByLabel('Användarnamn').fill('anna');
			await page.getByLabel('Lösenord', { exact: true }).fill(gateway.passwords.get('anna')!);
			began = Date.now();
			await page.getByRole('button', { name: 'Logga in' }).click();
			// The first view: the company, with what is said of it read.
			await expect(page.getByRole('heading', { level: 1, name: company.name })).toBeVisible();
			await expect(page.getByText('Bokfört till och med')).toBeVisible();
			await page.waitForLoadState('networkidle');
			times.signIn.push(Date.now() - began);

			const menu = page.getByRole('navigation', { name: 'Huvudmeny' });
			began = Date.now();
			await menu.getByRole('link', { name: 'Verifikationer' }).click();
			await expect(page.getByRole('row').nth(5)).toBeVisible();
			await page.waitForLoadState('networkidle');
			times.vouchers.push(Date.now() - began);

			began = Date.now();
			await menu.getByRole('link', { name: 'Saldobalans' }).click();
			await expect(page.getByRole('row').nth(5)).toBeVisible();
			await page.waitForLoadState('networkidle');
			times.trialBalance.push(Date.now() - began);
			await context.close();
		}

		const said = Object.fromEntries(
			Object.entries(times).map(([name, values]) => [
				name,
				{ median: median(values), max: Math.max(...values), all: values }
			])
		);
		console.log(`K1, the web client on ${book} (${rounds} rounds, milliseconds):`);
		for (const [name, one] of Object.entries(said))
			console.log(`  ${name.padEnd(14)} median ${one.median}, at most ${one.max}`);
		if (process.env.GCSE_K1_OUT)
			writeFileSync(process.env.GCSE_K1_OUT, JSON.stringify(said, null, 1));
		// The limit that was settled: never more than three seconds.
		expect(said.signIn.max).toBeLessThan(3000);
	} finally {
		await gateway.stop();
	}
});
