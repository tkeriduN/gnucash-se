// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Voucher = { id: string; text: string; posted: boolean; voucher?: string };
type Year = { key: string; start: string; end: string; closed: boolean; closed_by?: string };

/* Last year's books: a sale and a rent, not posted, and no year laid up. */
const year = new Date().getFullYear() - 1;

test.beforeAll(async ({ host }) => {
	const id: Record<string, string> = {};
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['2099', 'Årets resultat', 'equity'],
		['3001', 'Försäljning', 'income'],
		['5010', 'Lokalhyra', 'expense'],
		['8999', 'Årets resultat', 'expense']
	] as const)
		id[number] = (
			await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
				number,
				name,
				type
			})
		).id;
	const enter = (date: string, text: string, debit: string, credit: string, amount: string) =>
		host.api('POST', `/companies/${host.company}/vouchers`, {
			date,
			text,
			lines: [
				{ account: id[debit], amount },
				{ account: id[credit], amount: `-${amount}` }
			]
		});
	await enter(`${year}-03-10`, 'Försäljning', '1930', '3001', '1000.00');
	await enter(`${year}-04-10`, 'Hyra', '5010', '1930', '400.00');
});

const yearsOf = async (host: BookHost) =>
	(await host.api<{ items: Year[] }>('GET', `/companies/${host.company}/fiscal-years`)).items;
const vouchersOf = async (host: BookHost) =>
	(await host.api<{ items: Voucher[] }>('GET', `/companies/${host.company}/vouchers?limit=1000`))
		.items;

/* The tests of this file follow each other: the year one lays up the next closes. */
test.describe.configure({ mode: 'serial' });

test('a fiscal year is laid up from the keyboard, and its last day is moved', async ({
	signedIn: page,
	host
}) => {
	await page.getByRole('link', { name: 'Räkenskapsår' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Räkenskapsår' })).toBeVisible();
	await expect(page.getByText(/Inget räkenskapsår är upplagt än\./)).toBeVisible();
	await expectAccessible(page);

	await page.getByRole('button', { name: 'Lägg upp räkenskapsår' }).focus();
	await page.keyboard.press('Enter');
	const dialog = page.getByRole('dialog', { name: 'Lägg upp räkenskapsår' });
	// What is suggested is the year of today; last year is the one wanted.
	await expect(dialog.getByLabel('Första dag *')).toHaveValue(`${year + 1}-01-01`);
	await expect(dialog.getByLabel('Sista dag *')).toHaveValue(`${year + 1}-12-31`);
	await dialog.getByLabel('Första dag *').fill(`${year}-01-01`);
	// A year longer than the law allows is refused, with the reason.
	await dialog.getByLabel('Sista dag *').fill(`${year + 2}-12-31`);
	await dialog.getByLabel('Sista dag *').press('Enter');
	await expect(dialog.getByText(/Räkenskapsåret godtogs inte\./)).toBeVisible();
	await dialog.getByLabel('Sista dag *').fill(`${year}-12-31`);
	await dialog.getByLabel('Sista dag *').press('Enter');
	await expect(
		page.getByText(`Räkenskapsåret ${year} är upplagt: ${year}-01-01 till ${year}-12-31.`)
	).toBeVisible();

	const table = page.getByRole('table', { name: 'Räkenskapsår, äldsta först' });
	const row = table.getByRole('row').filter({ hasText: `${year}-01-01` });
	await expect(row).toContainText('Upplagt');
	expect(await yearsOf(host)).toMatchObject([{ key: String(year), end: `${year}-12-31` }]);

	// The last day of the latest year can be moved; the first cannot.
	await row.getByRole('button', { name: `Ändra sista dag för räkenskapsåret ${year}` }).click();
	const change = page.getByRole('dialog', { name: `Ändra sista dag för räkenskapsåret ${year}` });
	await expect(change.getByLabel('Första dag *')).toHaveAttribute('readonly', '');
	await change.getByLabel('Sista dag *').fill(`${year}-11-30`);
	await change.getByLabel('Sista dag *').press('Enter');
	await expect(row).toContainText(`${year}-11-30`);
	await row.getByRole('button', { name: `Ändra sista dag för räkenskapsåret ${year}` }).click();
	await change.getByLabel('Sista dag *').fill(`${year}-12-31`);
	await change.getByLabel('Sista dag *').press('Enter');
	await expect(row).toContainText(`${year}-12-31`);
});

test("the year's result is entered and the year is closed", async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/fiscal-years'));
	const row = page.getByRole('row').filter({ hasText: `${year}-01-01` });

	await row.getByRole('button', { name: `Verifikation för årets resultat ${year}` }).click();
	const dialog = page.getByRole('dialog', { name: `Verifikation för årets resultat ${year}` });
	// Without accounts nothing is entered, and the first that lacks gets the focus.
	await dialog.getByRole('button', { name: 'Registrera verifikationen' }).click();
	await expect(dialog.getByText('Välj ett konto.')).toHaveCount(2);
	const result = dialog.getByRole('combobox', { name: 'Resultatkonto (intäkt eller kostnad)' });
	await expect(result).toBeFocused();
	await expectAccessible(page);
	// Only accounts of the right kind are offered.
	await result.fill('2099');
	await expect(dialog.getByText('Inget konto matchar.')).toBeVisible();
	await result.fill('8999');
	await result.press('Tab');
	const equity = dialog.getByRole('combobox', { name: 'Konto för eget kapital' });
	await equity.fill('2099');
	await equity.press('Tab');
	await expect(dialog.getByLabel('Text *')).toHaveValue(`Årets resultat ${year}`);
	await picture(page, 'fiscal-year-result');
	await dialog.getByLabel('Text *').press('Enter');

	await expect(
		page.getByText(`Verifikationen för årets resultat ${year} är registrerad`)
	).toBeVisible();
	await expect(page.locator('#result-entered')).toBeFocused();
	const entered = (await vouchersOf(host)).find(
		(voucher) => voucher.text === `Årets resultat ${year}`
	);
	expect(entered?.posted).toBe(false);
	await expectAccessible(page);
	await picture(page, 'fiscal-years');

	// Closing posts everything in the year; it is asked about first.
	await row.getByRole('button', { name: `Avsluta året ${year}` }).focus();
	await page.keyboard.press('Enter');
	const confirm = page.getByRole('dialog', { name: `Avsluta räkenskapsåret ${year}?` });
	await expect(confirm).toContainText('Det går inte att ångra');
	await expect(confirm.getByRole('button', { name: 'Avbryt' })).toBeFocused();
	await expectAccessible(page);
	await page.keyboard.press('Tab');
	await page.keyboard.press('Enter');
	await expect(
		page.getByText(`Räkenskapsåret ${year} är avslutat. 3 verifikationer bokfördes.`)
	).toBeVisible();
	await expect(row).toContainText('Avslutat');
	await expect(row).toContainText('av local');
	await expect(row.getByRole('button')).toHaveCount(0);
	expect((await yearsOf(host))[0]).toMatchObject({ closed: true, closed_by: 'local' });
	expect((await vouchersOf(host)).every((voucher) => voucher.posted)).toBe(true);

	// The next year is suggested from where the last one ends.
	await page.getByRole('button', { name: 'Lägg upp räkenskapsår' }).click();
	const next = page.getByRole('dialog', { name: 'Lägg upp räkenskapsår' });
	await expect(next.getByLabel('Första dag *')).toHaveValue(`${year + 1}-01-01`);
	await expect(next.getByLabel('Sista dag *')).toHaveValue(`${year + 1}-12-31`);
});

test('one who may only read sees the years and nothing to change them with', async ({ page }) => {
	const reader = new BookHost();
	await reader.start('Läsbolaget AB', { role: 'reader' });
	try {
		await page.goto(await reader.loginUrl());
		await page.getByRole('link', { name: 'Räkenskapsår' }).click();
		await expect(page.getByText(/Inget räkenskapsår är upplagt än\./)).toBeVisible();
		await expect(page.getByRole('button', { name: 'Lägg upp räkenskapsår' })).toHaveCount(0);
	} finally {
		await reader.stop();
	}
});
