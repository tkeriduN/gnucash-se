// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, expectAccessible, picture, test } from './bookhost';

/* The books of last year: three vouchers that are posted, entered in
 * another order than their dates, and one that is not posted. */
const year = new Date().getFullYear() - 1;
const period = `from=${year}-01-01&to=${year}-12-31`;

test.beforeAll(async ({ host }) => {
	const id: Record<string, string> = {};
	for (const [number, name, type, more] of [
		['1930', 'Företagskonto', 'bank', {}],
		['1940', 'Eurokonto', 'bank', { currency: 'EUR' }],
		['3001', 'Försäljning', 'income', {}],
		['5010', 'Lokalhyra', 'expense', {}]
	] as const)
		id[number] = (
			await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
				number,
				name,
				type,
				...more
			})
		).id;
	const enter = (date: string, text: string, lines: unknown[]) =>
		host.api('POST', `/companies/${host.company}/vouchers`, { date, text, lines });
	await enter(`${year}-01-20`, 'Försäljning', [
		{ account: id['1930'], amount: '1000.00' },
		{ account: id['3001'], amount: '-1000.00' }
	]);
	await enter(`${year}-01-10`, 'Hyra januari', [
		{ account: id['5010'], amount: '400.00' },
		{ account: id['1930'], amount: '-400.00' }
	]);
	await enter(`${year}-01-25`, 'Växling', [
		{ account: id['1940'], amount: '1150.00', foreign_amount: '100.00' },
		{ account: id['1930'], amount: '-1150.00' }
	]);
	const plan = await host.api<{ etag: string }>(
		'GET',
		`/companies/${host.company}/lock/plan?date=${year}-01-31`
	);
	await host.api('POST', `/companies/${host.company}/lock`, {
		date: `${year}-01-31`,
		plan_etag: plan.etag
	});
	await enter(`${year}-02-03`, 'Hyra februari', [
		{ account: id['5010'], amount: '400.00' },
		{ account: id['1930'], amount: '-400.00' }
	]);
});

test('the ledger of an account is read like a page of the account book', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath(`/reports/ledger?${period}`));
	await expect(page.getByRole('heading', { level: 1, name: 'Huvudbok' })).toBeVisible();
	await expect(page.getByText('Välj ett konto för att se dess rörelser')).toBeVisible();

	// The account is chosen by its number; the choice is kept in the address.
	const account = page.getByRole('combobox', { name: 'Konto' });
	await account.fill('1930');
	await account.press('Tab');
	await expect(page).toHaveURL(/account=[0-9a-f]{32}/);
	const table = page.getByRole('table', { name: 'Huvudbok för konto 1930 Företagskonto' });
	await expect(table).toBeVisible();
	// The address is enough to come back to the same page, the field filled in.
	await page.reload();
	await expect(table).toBeVisible();
	await expect(account).toHaveValue('1930');
	const rows = table.getByRole('row');
	// What is posted: by date, each with the balance after it.
	await expect(rows.nth(1)).toContainText('Ingående saldo');
	await expect(rows.nth(2)).toContainText(`${year}-01-10`);
	await expect(rows.nth(2)).toContainText('A 2');
	await expect(rows.nth(2)).toContainText('Hyra januari');
	await expect(rows.nth(2)).toContainText('5010');
	await expect(rows.nth(2)).toContainText('−400,00');
	await expect(rows.nth(3)).toContainText('A 1');
	await expect(rows.nth(3)).toContainText('600,00');
	await expect(rows.nth(4)).toContainText('1940');
	await expect(rows.nth(4)).toContainText('−550,00');
	await expect(table.getByRole('row', { name: /Periodens omslutning/ })).toContainText('1 000,00');
	await expect(table.getByRole('row', { name: /Periodens omslutning/ })).toContainText('1 550,00');
	await expect(table.getByRole('row', { name: /Utgående saldo/ })).toContainText('−550,00');
	await expect(page.getByText('3 rader visas')).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'ledger-sv-light');

	// With what is not posted: one more line, said to be preliminary.
	await page.getByRole('checkbox', { name: 'Ta med preliminära' }).check();
	await expect(page).toHaveURL(/drafts=1/);
	await expect(page.getByText('4 rader visas')).toBeVisible();
	await expect(rows.nth(5)).toContainText('Preliminär');
	await expect(rows.nth(5)).toContainText('Hyra februari');
	await expect(table.getByRole('row', { name: /Utgående saldo/ })).toContainText('−950,00');

	// An entry leads to its voucher, and back again the ledger is as it was.
	await table.getByRole('link', { name: `Öppna verifikationen A 1 den ${year}-01-20` }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikation A 1' })).toBeVisible();
	await page.goBack();
	await expect(page.getByText('4 rader visas')).toBeVisible();
	await expect(page.getByRole('checkbox', { name: 'Ta med preliminära' })).toBeChecked();

	// The next account, from the keyboard: one in euro shows the amount there.
	await page.keyboard.press('Alt+PageDown');
	const euro = page.getByRole('table', { name: 'Huvudbok för konto 1940 Eurokonto' });
	await expect(euro).toBeVisible();
	await expect(euro.getByRole('columnheader', { name: 'I EUR' })).toBeVisible();
	await expect(euro.getByRole('row').nth(2)).toContainText('100,00');
	await expect(euro.getByRole('row').nth(2)).toContainText('1 150,00');
	await expect(account).toHaveValue('1940');
	await page.getByRole('button', { name: 'Föregående konto' }).click();
	await expect(table).toBeVisible();
});

test('the whole ledger is read account after account, and made a PDF of', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath(`/reports/ledger?${period}`));
	await page.getByLabel('Visa', { exact: true }).selectOption({ label: 'Alla konton' });
	await expect(page).toHaveURL(/all=1/);
	await expect(page.getByText('4 konton och 6 rader visas')).toBeVisible();
	const headings = page.getByRole('heading', { level: 2 });
	await expect(headings).toHaveText([
		'1930 Företagskonto',
		'1940 Eurokonto (EUR)',
		'3001 Försäljning',
		'5010 Lokalhyra'
	]);
	await expect(
		page
			.getByRole('table', { name: 'Huvudbok för konto 3001 Försäljning' })
			.getByRole('row', { name: /Utgående saldo/ })
	).toContainText('−1 000,00');
	await expectAccessible(page);
	await picture(page, 'ledger-all-sv-light');

	// As a PDF: the server sets the whole ledger, in the language of the
	// page, and the browser opens it in a tab of its own.
	const made = page.waitForResponse((response) => response.url().includes('format=pdf'));
	const tab = page.waitForEvent('popup');
	await page.getByRole('button', { name: 'PDF', exact: true }).click();
	const pdf = await made;
	expect(pdf.status()).toBe(200);
	expect(pdf.headers()['content-type']).toBe('application/pdf');
	const asked = new URL(pdf.url());
	expect(asked.pathname).toMatch(/\/reports\/general-ledger$/);
	expect(Object.fromEntries(asked.searchParams)).toEqual({
		from: `${year}-01-01`,
		to: `${year}-12-31`,
		posted: 'true',
		format: 'pdf',
		language: 'sv'
	});
	// The file opens in a tab of its own (which a browser without a viewer
	// of PDFs downloads), and no link is needed for it.
	await (await tab).close();
	await expect(page.getByRole('link', { name: 'Öppna PDF:en' })).toHaveCount(0);
	// A book host on its own sends no mail.
	await expect(page.getByRole('button', { name: 'Skicka …' })).toHaveCount(0);

	// Another period: chosen in the list, or typed with the short forms.
	await page.getByLabel('Från och med').fill(`${year}-02-01`);
	await page.getByLabel('Från och med').press('Tab');
	await expect(page).toHaveURL(new RegExp(`from=${year}-02-01`));
	await expect(page.getByLabel('Period')).toHaveValue('custom');
	// Nothing is posted in February; the accounts stand with what they had.
	await expect(page.getByText('4 konton och 0 rader visas')).toBeVisible();
	await page.getByLabel('Till och med').fill('nonsens');
	await page.getByLabel('Till och med').press('Tab');
	await expect(page.getByRole('alert')).toContainText('Perioden ska vara två datum');
});

test('the trial balance leads to the ledger of each account', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath(`/reports/trial-balance?${period}`));
	await expect(page.getByRole('heading', { level: 1, name: 'Saldobalans' })).toBeVisible();
	const table = page.getByRole('table', { name: /Saldobalans för perioden/ });
	await expect(table.getByRole('row')).toHaveCount(6);
	await expect(table.getByRole('row').filter({ hasText: 'Företagskonto' })).toContainText(
		'−550,00'
	);
	await expect(page.getByTestId('sum-debit')).toHaveText('2 550,00');
	await expect(page.getByTestId('sum-credit')).toHaveText('2 550,00');
	await expect(page.getByTestId('sum-closing')).toHaveText('0,00');
	await expectAccessible(page);
	await picture(page, 'trial-balance-sv-light');

	await page.getByRole('checkbox', { name: 'Ta med preliminära' }).check();
	await expect(page.getByTestId('sum-debit')).toHaveText('2 950,00');
	// The same period, and what is counted, follow along to the ledger.
	await page.getByRole('link', { name: 'Huvudbok för 5010 Lokalhyra' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Huvudbok' })).toBeVisible();
	await expect(
		page.getByRole('table', { name: 'Huvudbok för konto 5010 Lokalhyra' })
	).toBeVisible();
	await expect(page.getByText('2 rader visas')).toBeVisible();
	await expect(page.getByLabel('Från och med')).toHaveValue(`${year}-01-01`);
});

test('the journal is the books in the order they were entered', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath(`/reports/journal?${period}`));
	await expect(page.getByRole('heading', { level: 1, name: 'Grundbok' })).toBeVisible();
	await expect(page.getByText('3 verifikationer visas')).toBeVisible();
	const table = page.getByRole('table', { name: 'Verifikationer i registreringsordning' });
	// The sale was entered first, though the rent is dated before it.
	const vouchers = table.locator('tbody');
	await expect(vouchers.nth(0)).toContainText('A 1');
	await expect(vouchers.nth(0)).toContainText(`${year}-01-20`);
	await expect(vouchers.nth(0)).toContainText('Försäljning');
	await expect(vouchers.nth(1)).toContainText('A 2');
	await expect(vouchers.nth(1)).toContainText(`${year}-01-10`);
	await expect(vouchers.nth(1).getByRole('row').nth(1)).toContainText('5010');
	await expect(vouchers.nth(1).getByRole('row').nth(1)).toContainText('400,00');
	await expectAccessible(page);
	await picture(page, 'journal-sv-light');

	await page.getByRole('checkbox', { name: 'Ta med preliminära' }).check();
	await expect(page.getByText('4 verifikationer visas')).toBeVisible();
	await expect(vouchers.nth(3)).toContainText('Preliminär');

	// The reports are in the menu, under a heading of their own.
	const menu = page.getByRole('navigation', { name: 'Huvudmeny' });
	await expect(menu.getByRole('list', { name: 'Rapporter' }).getByRole('link')).toHaveText([
		'Huvudbok',
		'Saldobalans',
		'Balansrapport',
		'Resultatrapport',
		'Moms',
		'Deklaration',
		'Grundbok'
	]);
});

test('the balance report balances, with the result that is not carried to equity', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath(`/reports/balance?${period}`));
	await expect(page.getByRole('heading', { level: 1, name: 'Balansrapport' })).toBeVisible();
	const table = page.getByRole('table', { name: /Balansrapport för perioden/ });
	await expect(table.getByRole('columnheader')).toHaveText([
		'Rubrik och konto',
		new RegExp(`Ingående balans\\s*${year - 1}-12-31`),
		new RegExp(`Period\\s*${year}-01-01 – ${year}-12-31`),
		new RegExp(`Utgående balans\\s*${year}-12-31`)
	]);
	const row = (name: string) => table.getByRole('row').filter({ hasText: name });
	// What is posted: the bank and the euro account, and what they earned.
	await expect(row('Tillgångar')).toContainText('600,00');
	await expect(row('Företagskonto')).toContainText('−550,00');
	await expect(row('Eurokonto')).toContainText('1 150,00');
	await expect(row('Eget kapital och skulder')).toContainText('600,00');
	await expect(row('Beräknat resultat')).toContainText('600,00');
	await expect(page.getByText('Rapporten går inte jämnt upp')).toHaveCount(0);
	await expectAccessible(page);
	await picture(page, 'balance-report-sv-light');

	// With what is not posted, and with the year before beside it.
	await page.getByRole('checkbox', { name: 'Ta med preliminära' }).check();
	await expect(row('Tillgångar')).toContainText('200,00');
	await page.getByRole('checkbox', { name: 'Jämför med föregående år' }).check();
	await expect(page).toHaveURL(/compare=1/);
	await expect(table.getByRole('columnheader')).toHaveCount(5);
	await expect(table.getByRole('columnheader').nth(4)).toContainText('Utgående balans året före');
	// The headings alone.
	await page.getByRole('checkbox', { name: 'Visa konton' }).uncheck();
	await expect(row('Företagskonto')).toHaveCount(0);
	await expect(row('Tillgångar')).toBeVisible();
	await page.getByRole('checkbox', { name: 'Visa konton' }).check();
	// An account leads to its page of the ledger, for the same period.
	await table.getByRole('link', { name: 'Huvudbok för 1930 Företagskonto' }).click();
	await expect(
		page.getByRole('table', { name: 'Huvudbok för konto 1930 Företagskonto' })
	).toBeVisible();
	await expect(page.getByRole('checkbox', { name: 'Ta med preliminära' })).toBeChecked();
});

test('the result report sums the period and the year, in the layout of the company', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath(`/reports/result?${period}`));
	await expect(page.getByRole('heading', { level: 1, name: 'Resultatrapport' })).toBeVisible();
	const table = page.getByRole('table', { name: /Resultatrapport för perioden/ });
	const row = (name: string) => table.getByRole('row').filter({ hasText: name });
	await expect(table.getByRole('columnheader')).toHaveText([
		'Rubrik och konto',
		/Period/,
		/Ackumulerat/
	]);
	// Income as it is read, costs with a minus, and what is left.
	await expect(row('Intäkter')).toContainText('1 000,00');
	await expect(row('Kostnader')).toContainText('−400,00');
	await expect(row('Beräknat resultat')).toContainText('600,00');
	await expect(table.locator('tr[data-kind="total"]')).toHaveCount(1);
	await expectAccessible(page);
	await picture(page, 'result-report-sv-light');

	// A company that keeps a chart after BAS chooses the layout for it:
	// the same accounts, under the headings that BAS has.
	const company = await host.api<{ etag: string }>('GET', `/companies/${host.company}`);
	const chosen = await fetch(`${host.url}/api/v1/companies/${host.company}`, {
		method: 'PATCH',
		headers: {
			Authorization: `Bearer ${host.token}`,
			'Content-Type': 'application/json',
			'If-Match': `"${company.etag}"`
		},
		body: JSON.stringify({ report_layout: 'bas-2026' })
	});
	expect(chosen.status).toBe(200);
	await page.reload();
	await expect(row('Rörelsens intäkter')).toContainText('1 000,00');
	await expect(row('Nettoomsättning')).toContainText('1 000,00');
	await expect(row('Övriga externa kostnader')).toContainText('−400,00');
	await expect(row('Rörelseresultat')).toContainText('600,00');
	await expect(table.locator('tr[data-kind="total"]')).toHaveCount(3);
	await page.goto(host.companyPath(`/reports/balance?${period}`));
	const balance = page.getByRole('table', { name: /Balansrapport för perioden/ });
	await expect(balance.getByRole('row').filter({ hasText: 'Kassa och bank' })).toContainText(
		'600,00'
	);
	await expect(balance.getByRole('row').filter({ hasText: 'Omsättningstillgångar' })).toBeVisible();
	await picture(page, 'balance-report-bas-sv-light');
});
