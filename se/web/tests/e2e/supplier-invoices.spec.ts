// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';
import { drawInvoice } from './documents';

type Row = { id: string; serial: number; number: string; open: string; voided: boolean };

/* Last year, so that what is entered is behind us whatever day the tests are run. */
const year = new Date().getFullYear() - 1;
const day = (month: number, date: number) =>
	`${year}-${String(month).padStart(2, '0')}-${String(date).padStart(2, '0')}`;

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['2440', 'Leverantörsskulder', 'payable'],
		['2614', 'Utgående moms omvänd skattskyldighet, 25 %', 'liability'],
		['2641', 'Debiterad ingående moms', 'asset'],
		['2645', 'Beräknad ingående moms på förvärv från utlandet', 'asset'],
		['3740', 'Öres- och kronutjämning', 'income'],
		['5010', 'Lokalhyra', 'expense'],
		['6110', 'Kontorsmateriel', 'expense']
	] as const)
		await host.api('POST', `/companies/${host.company}/accounts`, { number, name, type });
});

/* The tests of this file follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

const billsOf = async (host: BookHost) =>
	(
		await host.api<{ items: Row[] }>(
			'GET',
			`/companies/${host.company}/supplier-invoices?limit=100`
		)
	).items;
const dialog = (page: Page) => page.getByRole('dialog');
const supplierField = (page: Page) => page.getByRole('combobox', { name: 'Leverantör *' });
const accountOn = (page: Page, row: number) =>
	page.getByRole('combobox', { name: `Konto Rad ${row}` });

async function looksRight(page: Page, name: string) {
	await expectAccessible(page);
	await picture(page, `${name}-sv-light`);
	await page.emulateMedia({ colorScheme: 'dark' });
	await expectAccessible(page);
	await picture(page, `${name}-sv-dark`);
	await page.emulateMedia({ colorScheme: 'light' });
}

test('an invoice is entered from its paper in the inbox', async ({ signedIn: page, host }) => {
	await page.getByRole('link', { name: 'Underlag', exact: true }).click();
	await page
		.locator('input[type=file]:not([capture])')
		.setInputFiles({ name: 'hyra.pdf', mimeType: 'application/pdf', buffer: await drawInvoice() });
	await expect(page.getByRole('heading', { name: 'hyra.pdf' })).toBeVisible();
	await page.getByRole('tab', { name: 'Leverantörsfaktura' }).click();

	// The supplier is not in the register: it is entered from here.
	await page.getByRole('button', { name: 'Ny leverantör' }).click();
	await dialog(page).getByLabel('Namn *').fill('Hyresvärden AB');
	await dialog(page).getByLabel('Bankgiro').fill('991-2346');
	await dialog(page).getByRole('button', { name: 'Spara' }).click();
	await expect(dialog(page)).toBeHidden();
	await expect(supplierField(page)).toHaveValue(/Hyresvärden AB/);

	await page.getByLabel('Fakturanummer *').fill('A-17');
	await page.getByLabel('Fakturadatum *').fill(day(1, 5));
	await page.getByLabel('Fakturans belopp, SEK *').fill('1 250');
	await page.getByLabel('OCR eller referens').fill('12345');
	await accountOn(page, 1).fill('5010');
	await page.keyboard.press('Enter');
	const posted = page.getByRole('table', { name: /^Så bokförs det/ });
	await expect(posted.getByRole('row').filter({ hasText: '5010' })).toContainText('1 000,00');
	await expect(posted.getByRole('row').filter({ hasText: '2641' })).toContainText('250,00');
	await expect(page.getByText('Kontrollsiffran i OCR-numret stämmer inte.')).toBeVisible();
	await page.getByLabel('OCR eller referens').fill('12344');
	await expect(page.getByText('Kontrollsiffran i OCR-numret stämmer inte.')).toHaveCount(0);
	await looksRight(page, 'supplier-invoice-inbox');

	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Leverantörsfaktura 1 är registrerad')).toBeVisible();
	await expect(page.getByText('Inkorgen är tom.')).toBeVisible();
	const [entered] = await billsOf(host);
	expect(entered).toMatchObject({ serial: 1, number: 'A-17', open: '1250.00' });
});

test('one is changed while its voucher is preliminary, with its paper beside', async ({
	signedIn: page
}) => {
	await page.getByRole('link', { name: 'Leverantörsfakturor', exact: true }).click();
	await expect(page.getByRole('row').filter({ hasText: 'A-17' })).toContainText('Förfallen');
	await page.getByRole('link', { name: 'A-17 Hyresvärden AB' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Faktura A-17');
	await expect(page.getByRole('button', { name: 'hyra.pdf' })).toBeVisible();
	await looksRight(page, 'supplier-invoice');

	await page.getByRole('button', { name: 'Ändra', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Ändra faktura A-17');
	await expect(accountOn(page, 1)).toHaveValue('5010');
	await page.getByLabel('Fakturans belopp, SEK *').fill('2500');
	await page.getByRole('button', { name: 'Spara ändringen' }).click();
	await expect(page.getByText('Fakturan är ändrad')).toBeVisible();
	await expect(page.getByTestId('invoice-open')).toContainText('2 500,00');
	await expect(page.getByText('Löpnummer här: 1')).toBeVisible();
	await expect(page.getByRole('button', { name: 'hyra.pdf' })).toBeVisible();

	// Its voucher leads back, and is not changed by itself.
	await page.getByText('Verifikation', { exact: true }).locator('..').getByRole('link').click();
	await expect(page.getByText(/^Verifikationen hör till en leverantörsfaktura/)).toBeVisible();
	await page.getByRole('link', { name: 'A-17' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Faktura A-17');
});

test('the next one starts as the last, and what is wrong is said', async ({ signedIn: page }) => {
	await page.getByRole('link', { name: 'Leverantörsfakturor', exact: true }).click();
	await page.getByRole('link', { name: 'Ny leverantörsfaktura' }).click();
	await supplierField(page).fill('Hyres');
	await expect(page.getByRole('option', { name: /Hyresvärden AB/ })).toBeVisible();
	await page.keyboard.press('Enter');
	await expect(accountOn(page, 1)).toHaveValue('5010');
	await page.getByLabel('Fakturanummer *').fill('A-17');
	await expect(page.getByText(/^En annan faktura från leverantören har samma/)).toBeVisible();
	await page.getByLabel('Fakturans belopp, SEK *').fill('mycket');
	await page.getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(page.getByLabel('Fakturans belopp, SEK *')).toBeFocused();
	await expectAccessible(page);

	await page.getByLabel('Fakturanummer *').fill('A-18');
	await page.getByLabel('Fakturans belopp, SEK *').fill('1250');
	await page.getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(page.getByLabel('Fakturadatum *')).toBeFocused();
	// Leaving asks first.
	await page.getByRole('link', { name: 'Leverantörer', exact: true }).click();
	await expect(dialog(page).getByText('Lämna utan att spara?')).toBeVisible();
	await dialog(page).getByRole('button', { name: 'Avbryt' }).click();

	await page.getByLabel('Fakturadatum *').fill(day(1, 20));
	await page.getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Faktura A-18');
});

test('what is to be paid is entered as paid in one go', async ({ signedIn: page, host }) => {
	await page.getByRole('link', { name: 'Att betala', exact: true }).click();
	await expect(page.getByTestId('to-pay-total')).toHaveText('3 750,00');
	await expect(page.getByRole('row').filter({ hasText: 'A-17' })).toContainText(
		'Bankgiro 991-2346'
	);
	await expect(page.getByRole('button', { name: 'Registrera som betalda' })).toBeDisabled();
	await page.getByRole('checkbox', { name: 'Välj alla' }).check();
	await expect(page.getByText('2 valda, 3 750,00')).toBeVisible();
	await looksRight(page, 'to-pay');
	await page.getByRole('checkbox', { name: /^Välj A-18/ }).uncheck();
	await page.getByLabel('Betalda den').fill(day(1, 31));
	await page.getByRole('button', { name: 'Registrera som betalda' }).click();
	await expect(page.getByText('Betalningen är registrerad')).toBeVisible();
	await expect(page.getByTestId('to-pay-total')).toHaveText('1 250,00');
	expect((await billsOf(host)).map((one) => [one.number, one.open])).toEqual([
		['A-18', '1250.00'],
		['A-17', '0.00']
	]);

	// A part of the other, in the dialog.
	await page.getByRole('button', { name: /^Annat … A-18/ }).click();
	await expect(dialog(page).getByLabel('Kunden betalar inte')).toHaveCount(0);
	await dialog(page).getByLabel('Belopp i SEK').fill('250');
	await dialog(page)
		.getByRole('textbox', { name: /^Betalas av den A-18/ })
		.fill('250');
	await expectAccessible(page);
	await dialog(page).getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(dialog(page)).toBeHidden();
	await expect(page.getByTestId('to-pay-total')).toHaveText('1 000,00');

	await page.getByRole('link', { name: 'Betalningar', exact: true }).click();
	const table = page.getByRole('table', { name: 'Betalningar' });
	await expect(table.getByRole('row').filter({ hasText: '2 500,00' })).toContainText('Utbetalning');
	await page.getByLabel('Visa', { exact: true }).selectOption('customer');
	await expect(
		page.getByRole('paragraph').filter({ hasText: 'Inget stämmer med urvalet.' })
	).toBeVisible();
	await page.getByLabel('Visa', { exact: true }).selectOption('supplier');
	await table.getByRole('link', { name: 'A-17' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Faktura A-17');
	await expect(page.getByText('Reglerad')).toBeVisible();

	await page.getByRole('link', { name: 'Leverantörsreskontra', exact: true }).click();
	await expect(page.getByTestId('open-total')).toHaveText('1 000,00');
	await expect(page.getByTestId('open-difference')).toHaveText('0,00');
	await looksRight(page, 'payables');
});

test('a supplier that is to be paid in a new way is pointed out', async ({
	signedIn: page,
	host
}) => {
	// The giro number of the supplier is changed after its invoice was entered:
	// what the invoice said and what would be paid to are no longer the same.
	const suppliers = `${host.url}/api/v1/companies/${host.company}/suppliers`;
	const headers = { Authorization: `Bearer ${host.token}` };
	const listed = (await (await fetch(suppliers, { headers })).json()) as {
		items: { id: string }[];
	};
	const [{ id }] = listed.items;
	const found = await fetch(`${suppliers}/${id}`, { headers });
	const supplier = (await found.json()) as Record<string, unknown>;
	for (const told of ['id', 'etag', 'in_use', 'remarks']) delete supplier[told];
	const changed = await fetch(`${suppliers}/${id}`, {
		method: 'PUT',
		headers: {
			...headers,
			'Content-Type': 'application/json',
			'If-Match': found.headers.get('ETag')!
		},
		body: JSON.stringify({ ...supplier, pay_to: { bankgiro: '5555-5551' } })
	});
	expect(changed.status, await changed.text()).toBe(200);

	await page.getByRole('link', { name: 'Att betala', exact: true }).click();
	const row = page.getByRole('row').filter({ hasText: 'A-18' });
	await expect(row).toContainText('Bankgiro 5555-5551');
	await expect(row).toContainText('Ändrat sedan fakturan registrerades. Jämför med fakturan.');
	await looksRight(page, 'to-pay-changed');

	await page.getByRole('link', { name: 'Leverantörsfakturor', exact: true }).click();
	await page.getByRole('link', { name: 'A-18 Hyresvärden AB' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Faktura A-18');
	await expect(page.getByText('Ändrat sedan fakturan registrerades.')).toBeVisible();
	await expectAccessible(page);
});

test('a credit note is set off, and an invoice is taken away', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/supplier-invoices/new'));
	await supplierField(page).fill('Hyres');
	await expect(page.getByRole('option', { name: /Hyresvärden AB/ })).toBeVisible();
	await page.keyboard.press('Enter');
	await page.getByLabel('Det är en kreditfaktura').check();
	const credited = page.getByLabel('Krediterar');
	await expect(credited.locator('option')).toHaveCount(3);
	await credited.selectOption({ index: 1 });
	await page.getByLabel('Fakturanummer *').fill('K-1');
	await page.getByLabel('Fakturadatum *').fill(day(2, 1));
	await page.getByLabel('Fakturans belopp, SEK *').fill('500');
	await page.getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Kreditfaktura K-1');
	const a18 = (await billsOf(host)).find((one) => one.number === 'A-18')!;
	expect(a18.open).toBe('500.00');

	await page.getByRole('link', { name: 'Leverantörsfakturor', exact: true }).click();
	await page.getByRole('button', { name: 'Lägg in en äldre faktura' }).click();
	await dialog(page).getByRole('combobox', { name: 'Leverantör *' }).fill('Hyres');
	await expect(page.getByRole('option', { name: /Hyresvärden AB/ })).toBeVisible();
	await page.keyboard.press('Enter');
	await dialog(page)
		.getByLabel(/^Fakturanummer/)
		.fill('88');
	await dialog(page)
		.getByLabel(/^Fakturadatum/)
		.fill(`${year - 1}-12-01`);
	await page.keyboard.press('Tab');
	await dialog(page)
		.getByLabel(/^Belopp/)
		.fill('800');
	await expectAccessible(page);
	await dialog(page).getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Faktura 88 är inlagd')).toBeVisible();
	await looksRight(page, 'supplier-invoices');

	await page.getByRole('link', { name: '88 Hyresvärden AB' }).click();
	await page.getByRole('button', { name: 'Ta bort' }).click();
	await expectAccessible(page);
	await dialog(page).getByRole('button', { name: 'Ta bort' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Leverantörsfakturor');
	await expect(page.getByRole('link', { name: '88 Hyresvärden AB' })).toHaveCount(0);
});

test('the invoices from suppliers in English, and on a telephone', async ({
	signedIn: page,
	host
}) => {
	await page.setViewportSize({ width: 390, height: 844 });
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	const [first] = await billsOf(host);
	for (const [path, heading] of [
		['/supplier-invoices', 'Invoices from suppliers'],
		[`/supplier-invoices/${first.id}`, `Credit note ${first.number}`],
		['/supplier-invoices/new', 'New invoice from a supplier'],
		['/to-pay', 'To pay'],
		['/suppliers', 'Suppliers'],
		['/reports/payables', 'Accounts payable']
	]) {
		await page.goto(host.companyPath(path));
		await expect(page.getByRole('heading', { level: 1 })).toHaveText(heading);
		const wide = await page.evaluate(
			() => document.documentElement.scrollWidth - document.documentElement.clientWidth
		);
		expect(wide, path).toBeLessThanOrEqual(0);
		await expectAccessible(page);
	}
	await page.goto(host.companyPath('/supplier-invoices/new'));
	await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
	await picture(page, 'supplier-invoice-form-en-phone');
});
