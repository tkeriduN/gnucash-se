// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, expectAccessible, picture, test } from './bookhost';

const accounts: Record<string, string> = {};

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['3001', 'Försäljning', 'income'],
		['5010', 'Lokalhyra', 'expense']
	]) {
		const made = await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
			number,
			name,
			type
		});
		accounts[number] = made.id;
	}
	await host.api('POST', `/companies/${host.company}/series`, { code: 'B', description: 'Bank' });
	const enter = (
		date: string,
		text: string,
		amount: string,
		debit: string,
		credit: string,
		series = 'A'
	) =>
		host.api('POST', `/companies/${host.company}/vouchers`, {
			date,
			text,
			series,
			lines: [
				{ account: accounts[debit], amount },
				{ account: accounts[credit], amount: `-${amount}` }
			]
		});
	// January is posted; sixty more follow in February and March.
	await enter('2025-01-10', 'Hyra januari', '12000.00', '5010', '1930');
	await enter('2025-01-20', 'Försäljning januari', '25000.00', '1930', '3001', 'B');
	const plan = await host.api<{ etag: string }>(
		'GET',
		`/companies/${host.company}/lock/plan?date=2025-01-31`
	);
	await host.api('POST', `/companies/${host.company}/lock`, {
		date: '2025-01-31',
		plan_etag: plan.etag
	});
	for (let day = 1; day <= 28; ++day)
		await enter(
			`2025-02-${String(day).padStart(2, '0')}`,
			`Februari ${day}`,
			`${day}.00`,
			'5010',
			'1930'
		);
	for (let day = 1; day <= 31; ++day)
		await enter(
			`2025-03-${String(day).padStart(2, '0')}`,
			`Mars ${day}`,
			`${day}.50`,
			'1930',
			'3001'
		);
	await enter('2025-03-31', 'Sist i mars', '1.00', '5010', '1930');
});

test('the vouchers are listed with the latest first, a page at a time', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/vouchers'));
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	const rows = page.locator('tbody tr');
	await expect(rows).toHaveCount(50);
	await expect(page.getByText('50 verifikationer visas')).toBeVisible();
	// Of one day, the one entered last comes first.
	await expect(rows.nth(0)).toContainText('Sist i mars');
	await expect(rows.nth(1)).toContainText('Mars 31');
	await expect(rows.nth(1)).toContainText('31,50');
	await expect(rows.nth(1)).toContainText('Preliminär');
	await expectAccessible(page);
	await picture(page, 'vouchers-sv-light');

	await page.getByRole('button', { name: 'Visa fler' }).click();
	await expect(rows).toHaveCount(62);
	await expect(page.getByRole('button', { name: 'Visa fler' })).toHaveCount(0);
	// The oldest last, posted and numbered.
	await expect(rows.nth(61)).toContainText('Hyra januari');
	await expect(rows.nth(61)).toContainText('A 1');
	await expect(rows.nth(60)).toContainText('B 1');
	const dates = await page.locator('tbody tr td:first-child').allTextContents();
	expect(dates).toEqual([...dates].sort().reverse());
});

test('the list is narrowed by date, series, status and account', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/vouchers'));
	const rows = page.locator('tbody tr');
	await expect(rows).toHaveCount(50);

	await page.getByLabel('Status').selectOption({ label: 'Bokförda' });
	await expect(rows).toHaveCount(2);
	await page.getByLabel('Serie').selectOption('B');
	await expect(rows).toHaveCount(1);
	await expect(rows.first()).toContainText('Försäljning januari');
	await page.getByLabel('Serie').selectOption({ label: 'Alla serier' });
	await page.getByLabel('Status').selectOption({ label: 'Preliminära' });
	await expect(rows).toHaveCount(50);

	// Dates, with the short forms.
	await page.getByLabel('Från och med').fill('2025-02-10');
	await page.getByLabel('Till och med').fill('2025-02-12');
	await page.keyboard.press('Tab');
	await expect(rows).toHaveCount(3);
	await expect(rows.first()).toContainText('Februari 12');

	// An account, chosen as in a voucher.
	await page.getByLabel('Från och med').fill('');
	await page.getByLabel('Till och med').fill('');
	await page.getByRole('combobox', { name: 'Konto' }).fill('3001');
	await page.keyboard.press('Tab');
	await expect(page.getByText('31 verifikationer visas')).toBeVisible();
	await expect(rows.first()).toContainText('Mars 31');

	// The selections work together: the one posted voucher on that account.
	await page.getByLabel('Status').selectOption({ label: 'Bokförda' });
	await expect(rows).toHaveCount(1);
	await expect(rows.first()).toContainText('B 1');
	await page.getByLabel('Från och med').fill('2030-01-01');
	await page.keyboard.press('Tab');
	await expect(rows).toHaveCount(0);
	await expect(page.getByText('Inga verifikationer matchar urvalet.')).toBeVisible();
});

test('a voucher is found by a word, its number or an amount', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/vouchers'));
	const rows = page.locator('tbody tr');
	await expect(rows).toHaveCount(50);
	const search = page.getByRole('searchbox', { name: 'Sök' });

	// A word, whatever the case: asked for with Enter, said back as it was read.
	await search.fill('FEBRUARI 1');
	await search.press('Enter');
	await expect(page.getByText('Söker texten ”FEBRUARI 1”.')).toBeVisible();
	await expect(page.getByText('11 verifikationer visas')).toBeVisible();
	await expect(rows.first()).toContainText('Februari 19');
	// A number is an amount.
	await search.fill('28,50');
	await search.press('Enter');
	await expect(page.getByText('Söker beloppet 28,50.')).toBeVisible();
	await expect(rows).toHaveCount(1);
	await expect(rows.first()).toContainText('Mars 28');
	// A voucher number, with its series or with "#" for any series.
	await search.fill('b1');
	await search.press('Enter');
	await expect(page.getByText('Söker verifikation nummer B 1.')).toBeVisible();
	await expect(rows).toHaveCount(1);
	await expect(rows.first()).toContainText('Försäljning januari');
	await search.fill('#1');
	await search.press('Enter');
	await expect(rows).toHaveCount(2);
	// Together with the rest of the selection, and cleared again.
	await page.getByLabel('Serie').selectOption('A');
	await expect(rows).toHaveCount(1);
	await expect(rows.first()).toContainText('A 1');
	await expectAccessible(page);
	await page.getByLabel('Serie').selectOption({ label: 'Alla serier' });
	await search.fill('');
	await search.press('Enter');
	await expect(rows).toHaveCount(50);
	await expect(page.getByText('Text, ett belopp, eller ett verifikationsnummer')).toBeVisible();
});
