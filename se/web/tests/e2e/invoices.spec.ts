// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Invoice = {
	id: string;
	state: string;
	number?: string;
	open?: string;
	voucher?: string;
	worked_out: { amounts: { total: string } };
};

const id: Record<string, string> = {};
const year = new Date().getFullYear();
const day = (month: number, date: number) =>
	`${year}-${String(month).padStart(2, '0')}-${String(date).padStart(2, '0')}`;

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1510', 'Kundfordringar', 'asset'],
		['1930', 'Företagskonto', 'bank'],
		['2611', 'Utgående moms på försäljning inom Sverige, 25 %', 'liability'],
		['2621', 'Utgående moms på försäljning inom Sverige, 12 %', 'liability'],
		['2631', 'Utgående moms på försäljning inom Sverige, 6 %', 'liability'],
		['3001', 'Försäljning inom Sverige, 25 % moms', 'income'],
		['3002', 'Försäljning inom Sverige, 12 % moms', 'income'],
		['3003', 'Försäljning inom Sverige, 6 % moms', 'income'],
		['3308', 'Försäljning tjänster till annat EU-land', 'income'],
		['3740', 'Öres- och kronutjämning', 'income'],
		['6351', 'Konstaterade förluster på kundfordringar', 'expense'],
		['6570', 'Bankkostnader', 'expense']
	] as const)
		id[number] = (
			await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
				number,
				name,
				type
			})
		).id;
});

/* The tests of this file follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

const invoicesOf = async (host: BookHost) =>
	(await host.api<{ items: Invoice[] }>('GET', `/companies/${host.company}/invoices?limit=100`))
		.items;
const dialog = (page: Page) => page.getByRole('dialog');
const cell = (page: Page, column: string, row: number) =>
	page.getByRole(column === 'Artikel' || column === 'Moms' ? 'combobox' : 'textbox', {
		name: `${column} Rad ${row}`
	});

/** Light and dark, and as wide as a telephone, without anything beside. */
async function looksRight(page: Page, name: string) {
	await expectAccessible(page);
	await picture(page, `${name}-sv-light`);
	await page.emulateMedia({ colorScheme: 'dark' });
	await expectAccessible(page);
	await picture(page, `${name}-sv-dark`);
	await page.emulateMedia({ colorScheme: 'light' });
}

test('what the invoices say of the company is entered in the settings', async ({
	signedIn: page,
	host
}) => {
	await page.getByRole('link', { name: 'Inställningar', exact: true }).click();
	await page.getByRole('link', { name: /^Adress, bankgiro/ }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Fakturainställningar');

	await page.getByLabel('Gatuadress eller box').fill('Storgatan 1');
	await page.getByLabel('Postnummer').fill('111 22');
	await page.getByLabel('Ort', { exact: true }).fill('Stockholm');
	await page.getByLabel('Säte').fill('Stockholm');
	await page.getByLabel('VAT-nummer').fill('SE556000000101');
	await page.getByLabel('E-post').fill('faktura@testbolaget.example');
	await page.getByLabel('Skriv ”Godkänd för F-skatt” på fakturorna').check();
	await page.getByLabel('Bankgiro').fill('991-2347');
	await page.getByRole('button', { name: 'Spara' }).click();
	// The check digit is wrong: the field is marked, and has the focus.
	await expect(page.getByLabel('Bankgiro')).toBeFocused();
	await expect(page.getByLabel('Bankgiro')).toHaveAttribute('aria-invalid', 'true');
	await page.getByLabel('Bankgiro').fill('9912346');

	// How the numbers will look is shown while the format is written.
	const numbers = page.getByRole('group', { name: 'Fakturor', exact: true });
	await numbers.getByLabel('Format').fill('{typ}{år}-{nr:4}');
	await expect(numbers.getByText(`Blir F${year}-0001, F${year}-0002 …`)).toBeVisible();
	await numbers.getByLabel('Format').fill('F-{löpnr}');
	await expect(numbers.getByLabel('Format')).toHaveAttribute('aria-invalid', 'true');
	await numbers.getByLabel('Format').fill('F-{nr:3}');
	await expect(numbers.getByText('Blir F-001, F-002 …')).toBeVisible();

	await page.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Fakturainställningarna är sparade')).toBeVisible();
	await expect(page.getByLabel('Bankgiro')).toHaveValue('991-2346');

	await page.getByLabel('Logotyp').setInputFiles('static/favicon.svg');
	await expect(page.getByRole('alert')).toBeVisible();
	const png = Buffer.from(
		'iVBORw0KGgoAAAANSUhEUgAAAHgAAAAoCAIAAAC6iKlyAAAAUklEQVR42u3QQQ0AAAgEoGtiNANZ2hbOBxsJSPVwIApEi0a0aNEWRItGtGjRFkSLRrRo0YgWjWjRohEtGtGiRSNaNKJFi0a0aESLFo1o0Yj+ZwGqymnepK8lKAAAAABJRU5ErkJggg==',
		'base64'
	);
	await page
		.getByLabel('Logotyp')
		.setInputFiles({ name: 'logotyp.png', mimeType: 'image/png', buffer: png });
	await expect(page.getByRole('img', { name: 'Logotypen på fakturorna' })).toBeVisible();
	await looksRight(page, 'invoice-settings');

	const saved = await host.api<{ seat: string; logo?: string }>(
		'GET',
		`/companies/${host.company}/invoice-settings`
	);
	expect(saved.seat).toBe('Stockholm');
	expect(saved.logo).toBeTruthy();
});

test('an article is entered, and found again', async ({ signedIn: page }) => {
	await page.getByRole('link', { name: 'Artiklar', exact: true }).click();
	await expect(page.getByText('Här finns inga artiklar ännu.')).toBeVisible();
	await page.getByRole('button', { name: 'Ny artikel' }).click();
	await dialog(page).getByLabel('Benämning *').fill('Konsulttid');
	await dialog(page).getByLabel('Pris utan moms').fill('950');
	await dialog(page).getByLabel('Enhet').fill('tim');
	await dialog(page).getByLabel('Moms', { exact: true }).selectOption('25');
	await expectAccessible(page);
	await dialog(page).getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Konsulttid är upplagd')).toBeVisible();
	const row = page.getByRole('row').filter({ hasText: 'Konsulttid' });
	await expect(row).toContainText('950,00');
	await looksRight(page, 'articles');
});

test('an invoice is written, with a new customer, and issued', async ({ signedIn: page, host }) => {
	await page.getByRole('link', { name: 'Fakturor', exact: true }).click();
	await expect(page.getByText('Här finns inga fakturor ännu.')).toBeVisible();
	await page.getByRole('link', { name: 'Ny faktura' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Ny faktura' })).toBeVisible();

	// The customer is not in the register: it is entered from here.
	await page.getByRole('button', { name: 'Ny kund' }).click();
	await dialog(page).getByLabel('Namn *').fill('Köparen AB');
	await dialog(page).getByLabel('Organisationsnummer').fill('5560000001');
	await dialog(page).getByLabel('Gatuadress eller box').fill('Lillgatan 2');
	await dialog(page).getByLabel('Postnummer').fill('222 33');
	await dialog(page).getByLabel('Ort', { exact: true }).fill('Lund');
	await dialog(page).getByLabel('E-post').fill('ekonomi@koparen.example');
	await expectAccessible(page);
	await picture(page, 'customer-dialog-sv-light');
	await dialog(page).getByRole('button', { name: 'Spara' }).click();
	await expect(dialog(page)).toBeHidden();
	await expect(page.getByRole('combobox', { name: 'Kund *' })).toHaveValue(/Köparen AB/);

	// The lines, with the keyboard.
	await cell(page, 'Artikel', 1).focus();
	await page.keyboard.type('kons');
	await expect(page.getByRole('option', { name: /Konsulttid/ })).toBeVisible();
	await page.keyboard.press('Enter');
	await expect(cell(page, 'Text', 1)).toHaveValue('Konsulttid');
	await expect(cell(page, 'À-pris', 1)).toHaveValue('950');
	await cell(page, 'Antal', 1).fill('8');
	await page.keyboard.press('Enter');
	await cell(page, 'Text', 2).fill('Resa');
	await cell(page, 'Antal', 2).fill('1');
	await cell(page, 'À-pris', 2).fill('400,50');
	await expect(cell(page, 'Moms', 2)).toHaveValue('25');
	await expect(page.getByTestId('line-sum').first()).toHaveText('7 600,00');
	const total = page.getByRole('main').getByText('Att betala').locator('..');
	await expect(total).toContainText('10 000,63');
	await looksRight(page, 'invoice-form');

	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Utkastet är sparat')).toBeVisible();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Utkast till faktura');
	// The heading is there a moment before the address is the draft's.
	await expect(page).not.toHaveURL(/\/invoices\/new$/);
	await page.reload();
	await expect(cell(page, 'Text', 2)).toHaveValue('Resa');

	await page.getByRole('button', { name: 'Ställ ut' }).click();
	await expect(dialog(page).getByText('10 000,63')).toBeVisible();
	await dialog(page).getByRole('button', { name: 'Ställ ut' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Faktura F-001');
	await expect(page.getByTestId('invoice-open')).toContainText('10 000,63');
	await looksRight(page, 'invoice');

	const [invoice] = await invoicesOf(host);
	expect(invoice).toMatchObject({ number: 'F-001', state: 'issued', open: '10000.63' });

	// Its voucher leads back, and is not changed by itself.
	await page.getByText('Verifikation', { exact: true }).locator('..').getByRole('link').click();
	await expect(page.getByText('Verifikationen hör till en faktura')).toBeVisible();
	await expect(page.getByRole('button', { name: 'Ta bort' })).toHaveCount(0);
	await page.getByRole('link', { name: 'F-001' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Faktura F-001');
});

test('what is wrong with an invoice is said where it is', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/invoices/new'));
	await cell(page, 'Text', 1).fill('Något');
	await cell(page, 'Antal', 1).fill('två');
	await page.getByRole('button', { name: 'Spara utkast' }).click();
	await expect(cell(page, 'Antal', 1)).toBeFocused();
	await expect(cell(page, 'Antal', 1)).toHaveAttribute('aria-invalid', 'true');
	await expectAccessible(page);

	// Leaving asks first, since there is something that is not saved.
	await page.getByRole('link', { name: 'Kunder', exact: true }).click();
	await expect(dialog(page).getByText('Lämna utan att spara?')).toBeVisible();
	await dialog(page).getByRole('button', { name: 'Avbryt' }).click();
	await expect(cell(page, 'Text', 1)).toHaveValue('Något');
	await page.getByRole('link', { name: 'Kunder', exact: true }).click();
	await dialog(page).getByRole('button', { name: 'Lämna' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Kunder' })).toBeVisible();
	await expect(page.getByRole('row').filter({ hasText: 'Köparen AB' })).toContainText('Lund');
	await looksRight(page, 'customers');
});

test('an invoice is paid in part, credited in part and set off', async ({
	signedIn: page,
	host
}) => {
	const [invoice] = await invoicesOf(host);
	await page.goto(host.companyPath(`/invoices/${invoice.id}`));
	await page.getByRole('button', { name: 'Registrera betalning' }).click();
	await dialog(page).getByLabel('Belopp i SEK').fill('4 000');
	await expect(dialog(page).getByRole('table', { name: 'Så bokförs det' })).toContainText(
		'4 000,00'
	);
	await expectAccessible(page);
	await picture(page, 'payment-dialog-sv-light');
	await dialog(page).getByRole('button', { name: 'Registrera' }).click();
	await expect(dialog(page)).toBeHidden();
	await expect(page.getByTestId('invoice-open')).toContainText('6 000,63');
	await expect(page.getByText('Delvis betald')).toBeVisible();

	// The travel was not to be paid for.
	await page.getByRole('button', { name: 'Kreditera', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Kreditera faktura F-001');
	await page.getByRole('button', { name: 'Ta bort rad 1' }).click();
	const total = page.getByText('Att kreditera').locator('..');
	await expect(total).toContainText('500,63');
	await expectAccessible(page);
	await picture(page, 'credit-note-form-sv-light');
	await page.getByRole('button', { name: 'Ställ ut' }).click();
	await dialog(page).getByRole('button', { name: 'Ställ ut' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText(/^Kreditfaktura /);

	// Issued, it is set off against what it credits.
	await page.getByRole('link', { name: 'Visa fakturan' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Faktura F-001');
	await expect(page.getByTestId('invoice-open')).toContainText('5 500,00');
	await expect(page.getByText('Kvittning', { exact: true })).toBeVisible();
});

test('a payment is taken back, and the open invoices are the same as in the books', async ({
	signedIn: page
}) => {
	await page.getByRole('link', { name: 'Betalningar', exact: true }).click();
	const table = page.getByRole('table', { name: 'Betalningar' });
	await expect(table.getByRole('row').filter({ hasText: '4 000,00' })).toContainText('Betalning');
	await looksRight(page, 'payments');

	await page.getByRole('link', { name: 'Kundreskontra', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Kundreskontra');
	await expect(page.getByRole('main')).toContainText('5 500,00');
	await expect(page.getByText(/^Det skiljer/)).toHaveCount(0);
	await looksRight(page, 'receivables');

	await page.getByRole('link', { name: 'Betalningar', exact: true }).click();
	await table
		.getByRole('row')
		.filter({ hasText: '4 000,00' })
		.getByRole('button', { name: /^Ta tillbaka/ })
		.click();
	await expect(dialog(page)).toBeVisible();
	await expectAccessible(page);
	await dialog(page).getByRole('button', { name: 'Ta tillbaka' }).click();
	await expect(page.getByText('Betalningen är tillbakatagen')).toBeVisible();
	await page.getByRole('link', { name: 'Kundreskontra', exact: true }).click();
	await expect(page.getByRole('main')).toContainText('9 500,00');
	await expect(page.getByText(/^Det skiljer/)).toHaveCount(0);
});

test('an older invoice is entered, and a sale to the EU is told of', async ({
	signedIn: page,
	host
}) => {
	const path = `/companies/${host.company}`;
	const customer = await host.api<{ id: string }>('POST', `${path}/customers`, {
		name: 'Käufer GmbH',
		vat: 'eu',
		vat_number: 'DE123456788',
		address: { street: 'Hauptstrasse 3', postal_code: '10115', city: 'Berlin', country: 'DE' },
		language: 'en'
	});
	const draft = await host.api<Invoice>('POST', `${path}/invoices`, {
		customer: customer.id,
		date: day(1, 15),
		lines: [{ text: 'Consulting', quantity: '1', price: '20000.00', vat: 'eu-services' }]
	});
	const etag = (draft as Invoice & { etag: string }).etag;
	const issued = await fetch(`${host.url}/api/v1${path}/invoices/${draft.id}/issue`, {
		method: 'POST',
		headers: { Authorization: `Bearer ${host.token}`, 'If-Match': `"${etag}"` }
	});
	expect(issued.status, await issued.text()).toBe(200);

	await page.goto(host.companyPath(`/reports/eu-sales?from=${day(1, 1)}&to=${day(3, 31)}`));
	await expect(page.getByRole('row').filter({ hasText: 'DE123456788' })).toContainText('20 000');
	await looksRight(page, 'eu-sales');

	await page.getByRole('link', { name: 'Fakturor', exact: true }).click();
	await page.getByRole('button', { name: 'Lägg in en äldre faktura' }).click();
	await dialog(page).getByRole('combobox', { name: 'Kund *' }).fill('Köparen');
	await expect(page.getByRole('option', { name: /Köparen AB/ })).toBeVisible();
	await page.keyboard.press('Enter');
	await dialog(page)
		.getByLabel(/^Fakturanummer/)
		.fill('4711');
	await dialog(page)
		.getByLabel(/^Fakturadatum/)
		.fill(`${year - 1}-12-01`);
	await page.keyboard.press('Tab');
	await dialog(page)
		.getByLabel(/^Belopp/)
		.fill('1 250');
	await expectAccessible(page);
	await dialog(page).getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Faktura 4711 är inlagd')).toBeVisible();

	// The list: searched, and with only what is late.
	await expect(page.getByRole('row').filter({ hasText: '4711' })).toContainText('Förfallen');
	await looksRight(page, 'invoices');
	await page.getByLabel('Sök', { exact: true }).fill('4711');
	await page.keyboard.press('Enter');
	await expect(page.getByText('1 visas')).toBeVisible();
	await expect(page).toHaveURL(/text=4711/);

	// It is not in the opening balances, so the account differs from it.
	await page.getByRole('link', { name: 'Kundreskontra', exact: true }).click();
	await expect(page.getByText('Det skiljer 1 250,00 mot bokföringen')).toBeVisible();
	await expectAccessible(page);
});

test('the invoices in English, and on a telephone', async ({ signedIn: page, host }) => {
	await page.setViewportSize({ width: 390, height: 844 });
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	const [invoice] = (await invoicesOf(host)).filter((one) => one.number === 'F-001');
	for (const [path, heading] of [
		['/invoices', 'Invoices'],
		[`/invoices/${invoice.id}`, 'Invoice F-001'],
		['/invoices/new', 'New invoice'],
		['/customers', 'Customers'],
		['/articles', 'Articles'],
		['/payments', 'Payments'],
		['/reports/receivables', 'Accounts receivable'],
		['/settings/invoices', 'Invoice settings']
	]) {
		await page.goto(host.companyPath(path));
		await expect(page.getByRole('heading', { level: 1 })).toHaveText(heading);
		const wide = await page.evaluate(
			() => document.documentElement.scrollWidth - document.documentElement.clientWidth
		);
		expect(wide, path).toBeLessThanOrEqual(0);
		await expectAccessible(page);
	}
	await page.goto(host.companyPath(`/invoices/${invoice.id}`));
	await expect(page.getByTestId('invoice-open')).toBeVisible();
	await picture(page, 'invoice-en-phone');
});
