// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, test, type Page } from '@playwright/test';
import { Gateway, type Company } from '../e2e/gateway';

/**
 * The pictures of the README: a gateway with a small consultancy's books
 * for the first months of a year, shown in the English interface. The
 * company and what is in it are made here, through the API, so that the
 * pictures can be taken again whenever the interface changes.
 */
const out = '../../docs/images';
const password = 'a-password-for-the-pictures';

type Account = { id: string; number?: string };

/** A voucher as the API takes it: lines of [account number, amount]. */
function voucher(ids: Map<string, string>, date: string, text: string, lines: [string, string][]) {
	return {
		date,
		text,
		lines: lines.map(([number, amount]) => {
			const account = ids.get(number);
			if (!account) throw new Error(`the chart has no account ${number}`);
			return { account, amount };
		})
	};
}

async function books(gateway: Gateway, company: Company) {
	const base = `/companies/${company.id}`;
	const accounts = await gateway.api<{ items: Account[] }>('GET', `${base}/accounts`);
	const ids = new Map(accounts.items.map((account) => [account.number ?? '', account.id]));
	const enter = (date: string, text: string, lines: [string, string][]) =>
		gateway.api('POST', `${base}/vouchers`, voucher(ids, date, text, lines));
	const rent = (date: string, month: string) =>
		enter(date, `Office rent ${month}`, [
			['5010', '8000.00'],
			['2641', '2000.00'],
			['1930', '-10000.00']
		]);
	const invoice = (date: string, number: number, customer: string, net: number) =>
		enter(date, `Invoice ${number} ${customer}`, [
			['1510', (net * 1.25).toFixed(2)],
			['3001', (-net).toFixed(2)],
			['2611', (-net * 0.25).toFixed(2)]
		]);
	const paid = (date: string, number: number, net: number) =>
		enter(date, `Payment of invoice ${number}`, [
			['1930', (net * 1.25).toFixed(2)],
			['1510', (-net * 1.25).toFixed(2)]
		]);

	await rent('2026-01-02', 'January');
	await invoice('2026-01-12', 1001, 'Bergström & Co', 42000);
	await enter('2026-01-19', 'Office supplies', [
		['6110', '640.00'],
		['2641', '160.00'],
		['1930', '-800.00']
	]);
	await paid('2026-01-28', 1001, 42000);
	await rent('2026-02-02', 'February');
	await invoice('2026-02-10', 1002, 'Lindqvist Bygg', 36500);
	await enter('2026-02-16', 'Telephone and broadband', [
		['6212', '560.00'],
		['2641', '140.00'],
		['1930', '-700.00']
	]);
	await paid('2026-02-27', 1002, 36500);
	await rent('2026-03-02', 'March');
	await invoice('2026-03-11', 1003, 'Bergström & Co', 51000);
	await enter('2026-03-31', 'Bank charges', [
		['6570', '95.00'],
		['1930', '-95.00']
	]);
	// The first quarter is posted; April is still preliminary.
	const plan = await gateway.api<{ etag: string }>('GET', `${base}/lock/plan?date=2026-03-31`);
	await gateway.api('POST', `${base}/lock`, { date: '2026-03-31', plan_etag: plan.etag });
	await rent('2026-04-01', 'April');
	await paid('2026-04-08', 1003, 51000);
	await invoice('2026-04-14', 1004, 'Havsvik Marin', 28000);
	return ids;
}

async function picture(page: Page, name: string) {
	// What moves is pictured when it has come to rest.
	await page.evaluate(async () => {
		const ending = document
			.getAnimations()
			.filter((animation) => Number.isFinite(animation.effect?.getComputedTiming().endTime));
		await Promise.all(ending.map((animation) => animation.finished.catch(() => undefined)));
	});
	await page.screenshot({ path: `${out}/${name}.png` });
}

test('the pictures of the README', async ({ browser }) => {
	const gateway = new Gateway();
	try {
		gateway.init();
		const annas = gateway.addUser('anna', 'Anna Lindberg', true);
		const erics = gateway.addUser('eric', 'Eric Holm');
		gateway.addUser('maria', 'Maria Sjöberg');
		const add = (name: string, number: string) =>
			gateway.run<Company>(
				'company',
				'add',
				'--name',
				name,
				'--organisation-number',
				number,
				'--chart',
				'bas-2026-ab-k2',
				'--language',
				'en',
				'--administrator',
				'anna'
			);
		const company = add('Nordlys Konsult AB', '559000-1234');
		const other = add('Fjällvind Handel AB', '559000-5678');
		gateway.setMember(company, 'eric', 'accountant');
		gateway.setMember(company, 'maria', 'reader');
		gateway.setMember(other, 'eric', 'clerk');
		await gateway.start('anna');
		await gateway.choosePassword('anna', annas, password);
		await gateway.choosePassword('eric', erics, password);
		const ids = await books(gateway, company);

		const context = await browser.newContext({ baseURL: gateway.url });
		await context.addInitScript(() => localStorage.setItem('gcse-language', 'en'));
		const page = await context.newPage();
		const at = `/c/${company.id}`;
		const table = () => expect(page.getByRole('table').first()).toBeVisible();

		await page.goto('/');
		await expect(page.getByRole('button', { name: 'Sign in' })).toBeVisible();
		await picture(page, 'sign-in');
		await page.getByLabel('User name').fill('anna');
		await page.getByLabel('Password', { exact: true }).fill(password);
		await page.getByRole('button', { name: 'Sign in' }).click();
		await expect(page.getByRole('heading', { level: 1, name: 'Choose a company' })).toBeVisible();
		await picture(page, 'companies');

		// Registration: a voucher typed on the quick line, shown before it is taken.
		await page.goto(`${at}/vouchers/new`);
		await page.locator('#quick-line').fill('15 Office supplies 6110:640 2641:160 1930:=');
		await expect(page.locator('#quick-line-preview')).toBeVisible();
		await picture(page, 'new-voucher');

		await page.goto(`${at}/vouchers`);
		await table();
		await page.locator('#list-search').fill('invoice');
		await page.locator('#list-search').press('Enter');
		await expect(page.getByRole('row').filter({ hasText: 'Invoice 1004' })).toBeVisible();
		await expect(page.getByRole('row').filter({ hasText: 'Office rent' })).toHaveCount(0);
		await picture(page, 'vouchers');

		await page.goto(
			`${at}/reports/ledger?from=2026-01-01&to=2026-04-30&drafts=1&account=${ids.get('1930')}`
		);
		await table();
		await picture(page, 'ledger');

		await page.goto(`${at}/reports/balance?from=2026-01-01&to=2026-03-31`);
		await table();
		await picture(page, 'balance-report');

		await page.goto(`${at}/posting`);
		await page.locator('#posting-date').fill('2026-04-30');
		await page.locator('#posting-date').press('Enter');
		await expect(page.locator('#posting-plan').getByRole('table')).toBeVisible();
		await picture(page, 'posting');

		await page.goto(`${at}/history`);
		await table();
		await picture(page, 'history');

		await page.goto('/admin/users');
		await table();
		await picture(page, 'users');

		await page.goto(`/admin/companies/${company.id}`);
		await table();
		await expect(page.getByRole('table').nth(1)).toBeVisible();
		await picture(page, 'members');
		await context.close();
	} finally {
		await gateway.stop();
	}
});
