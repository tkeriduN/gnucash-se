// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

/* More has been done to the books than one page of the history shows:
 * every account that is laid up is an entry. */
const accounts = 55;

test.beforeAll(async ({ host }) => {
	for (let index = 0; index < accounts; ++index)
		await host.api('POST', `/companies/${host.company}/accounts`, {
			number: String(5000 + index),
			name: `Kostnad ${index + 1}`,
			type: 'expense'
		});
});

test('the history is read with the latest first, and more is asked for', async ({
	signedIn: page,
	host
}) => {
	await page.getByRole('link', { name: 'Behandlingshistorik' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Behandlingshistorik' })).toBeVisible();
	const table = page.getByRole('table', { name: 'Behandlingshistorik, senaste först' });
	const rows = table.getByRole('row');
	await expect(rows).toHaveCount(51);
	await expect(page.getByText('De 50 senaste händelserna visas.')).toBeVisible();

	// The latest is the account that was laid up last, by the one who did it.
	const all = (
		await host.api<{ items: { number: number; text: string }[] }>(
			'GET',
			`/companies/${host.company}/history?limit=1000`
		)
	).items;
	const latest = all[all.length - 1];
	await expect(rows.nth(1).getByRole('cell').first()).toHaveText(String(latest.number));
	await expect(rows.nth(1)).toContainText('Kontoplan');
	await expect(rows.nth(1)).toContainText('local');
	await expect(rows.nth(1)).toContainText(latest.text);
	await expect(rows.nth(2).getByRole('cell').first()).toHaveText(String(latest.number - 1));
	await expectAccessible(page);
	await picture(page, 'history');

	// The rest comes when it is asked for; the reader goes on where the new rows begin.
	await page.getByRole('button', { name: 'Visa fler' }).focus();
	await page.keyboard.press('Enter');
	await expect(rows).toHaveCount(all.length + 1);
	await expect(page.getByText(`${all.length} händelser.`)).toBeVisible();
	await expect(page.locator(`#event-${latest.number - 50}`)).toBeFocused();
	await expect(page.getByRole('button', { name: 'Visa fler' })).toHaveCount(0);
	await expect(rows.last().getByRole('cell').first()).toHaveText('1');
});

test('the books are checked, and what the check finds is said', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/history'));
	const before = await page
		.getByRole('table')
		.getByRole('row')
		.nth(1)
		.getByRole('cell')
		.first()
		.textContent();
	await page.getByRole('button', { name: 'Kontrollera bokföringen' }).focus();
	await page.keyboard.press('Enter');
	await expect(page.getByText('Kontrollen hittade inga fel')).toBeVisible();
	await expect(page.locator('#check-result')).toBeFocused();
	await expectAccessible(page);
	await picture(page, 'history-check');
	// The history is read again, and is as long or longer than it was.
	const after = await page
		.getByRole('table')
		.getByRole('row')
		.nth(1)
		.getByRole('cell')
		.first()
		.textContent();
	expect(Number(after)).toBeGreaterThanOrEqual(Number(before));
});

test('one who may only read sees the history and no check to run', async ({ page }) => {
	const reader = new BookHost();
	await reader.start('Läsbolaget AB', { role: 'reader' });
	try {
		await page.goto(await reader.loginUrl());
		await page.getByRole('link', { name: 'Behandlingshistorik' }).click();
		await expect(
			page.getByRole('table', { name: 'Behandlingshistorik, senaste först' })
		).toBeVisible();
		await expect(page.getByRole('button', { name: 'Kontrollera bokföringen' })).toHaveCount(0);
	} finally {
		await reader.stop();
	}
});
