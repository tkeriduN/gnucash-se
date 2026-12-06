// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, expectAccessible, picture, test } from './bookhost';

test('an empty chart of accounts is filled from a template, with the keyboard', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/accounts'));
	const chooser = page.getByRole('form', { name: 'Välj kontoplan' });
	await expect(chooser).toBeVisible();
	// The charts that come with the program; the first is chosen.
	const charts = chooser.getByRole('radio');
	await expect(charts).toHaveCount(3);
	await expect(chooser.getByRole('radio', { name: 'BAS 2026 för aktiebolag (K2)' })).toBeChecked();
	await expect(chooser).toContainText('De konton som BAS anger för enskild firma.');
	await expectAccessible(page);
	await picture(page, 'chart-chooser-sv-light');

	// Down one to the chart for sole traders, and Enter reads it.
	await chooser.getByRole('radio', { name: 'BAS 2026 för aktiebolag (K2)' }).focus();
	await page.keyboard.press('ArrowDown');
	await expect(chooser.getByRole('radio', { name: 'BAS 2026 för enskild firma' })).toBeChecked();
	await page.keyboard.press('Enter');
	await expect(page.getByText('1164 konton lästes in.')).toBeVisible({ timeout: 20_000 });
	await expect(chooser).toHaveCount(0);

	// The chart is there: the groups of BAS as headings, the accounts under them.
	await expect(page.getByText('1164 av 1164 konton')).toBeVisible();
	const search = page.getByLabel('Sök konto');
	await search.fill('1930');
	await expect(page.getByRole('row').filter({ hasText: 'Företagskonto' })).toHaveCount(1);
	await search.fill('Kassa och bank');
	await expect(page.getByRole('row').filter({ hasText: 'Kassa och bank' })).toContainText('Rubrik');
	await expectAccessible(page);

	const accounts = await host.api<{ items: { number: string; currency: string }[] }>(
		'GET',
		`/companies/${host.company}/accounts`
	);
	expect(accounts.items).toHaveLength(1164);
	// And it is a chart to enter vouchers on.
	await page.goto(host.companyPath('/vouchers/new'));
	const quick = page.getByLabel('Snabbrad');
	await quick.fill('15 Hyra 5010:12000 1930:=');
	await expect(page.locator('#quick-line-preview')).toContainText('Lokalhyra');
	await quick.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();
});
