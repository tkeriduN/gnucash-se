// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { expect, expectAccessible, picture, test, type BookHost } from './bookhost';

/** The cash method, from the choice of it to the invoices that were not paid
 *  at the end of a year. The tests follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

/* The year has to have ended. */
const year = new Date().getFullYear() - 1;
const books = (host: BookHost) => `/companies/${host.company}`;
const id: Record<string, string> = {};

async function looksRight(page: Page, name: string) {
	await expectAccessible(page);
	await picture(page, `${name}-sv-light`);
	await page.emulateMedia({ colorScheme: 'dark' });
	await expectAccessible(page);
	await picture(page, `${name}-sv-dark`);
	await page.emulateMedia({ colorScheme: 'light' });
}

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1510', 'Kundfordringar', 'asset'],
		['1930', 'Företagskonto', 'bank'],
		['2440', 'Leverantörsskulder', 'liability'],
		['2611', 'Utgående moms, 25 %', 'liability'],
		['2641', 'Ingående moms', 'asset'],
		['3001', 'Försäljning, 25 % moms', 'income'],
		['5010', 'Lokalhyra', 'expense']
	])
		id[number] = (
			await host.api<{ id: string }>('POST', `${books(host)}/accounts`, { number, name, type })
		).id;
	const address = `${host.url}/api/v1${books(host)}/invoice-settings`;
	const headers = { Authorization: `Bearer ${host.token}` };
	const settings = await fetch(address, { headers });
	const saved = await fetch(address, {
		method: 'PUT',
		headers: {
			...headers,
			'Content-Type': 'application/json',
			'If-Match': settings.headers.get('ETag')!
		},
		body: JSON.stringify({
			address: { street: 'Storgatan 1', postal_code: '111 22', city: 'Stockholm' },
			seat: 'Stockholm',
			vat_number: 'SE556000000101',
			pay_to: { bankgiro: '991-2346' }
		})
	});
	expect(saved.status, await saved.text()).toBe(200);
	id.customer = (
		await host.api<{ id: string }>('POST', `${books(host)}/customers`, {
			name: 'Bolaget AB',
			address: { street: 'Lillgatan 3', postal_code: '222 33', city: 'Lund' }
		})
	).id;
	id.supplier = (
		await host.api<{ id: string }>('POST', `${books(host)}/suppliers`, { name: 'Hyresvärden AB' })
	).id;
});

test('the method is chosen, from the first day of a fiscal year', async ({
	signedIn: page,
	host
}) => {
	await page.goto(`/c/${host.company}/settings/invoices`);
	const method = page.getByRole('region', { name: 'Bokföringsmetod' });
	await expect(method.getByText('Faktureringsmetoden gäller.')).toBeVisible();
	await method.getByRole('button', { name: 'Byt metod' }).click();
	const from = method.getByLabel('Från räkenskapsåret som börjar');
	await expect(from).toHaveValue(`${year + 1}-01-01`);
	await expect(method.getByLabel('Metod', { exact: true })).toHaveValue('cash');
	await from.fill(`${year}-03-01`);
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(from).toHaveAttribute('aria-invalid', 'true');
	await expect(
		method.getByText('Metoden byts den dag ett räkenskapsår börjar.', { exact: true })
	).toBeVisible();
	await from.fill(`${year}-01-01`);
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(page.getByText('Fakturainställningarna är sparade')).toBeVisible();
	await expect(method.getByText(`Före ${year}-01-01 gäller faktureringsmetoden.`)).toBeVisible();
	await method.scrollIntoViewIfNeeded();
	await looksRight(page, 'cash-method-settings');
});

test('an invoice is issued without being entered in the books', async ({
	signedIn: page,
	host
}) => {
	const draft = await host.api<{ id: string }>('POST', `${books(host)}/invoices`, {
		customer: id.customer,
		date: `${year}-12-10`,
		lines: [{ text: 'Rådgivning', quantity: '1', price: '1000', vat: '25' }]
	});
	id.invoice = draft.id;
	await page.goto(`/c/${host.company}/invoices/${draft.id}`);
	await page.getByRole('button', { name: 'Ställ ut' }).click();
	const asked = page.getByRole('dialog');
	await expect(asked.getByText(/Den bokförs när den betalas\./)).toBeVisible();
	await asked.getByRole('button', { name: 'Ställ ut' }).click();
	await expect(page.getByText('Bokförs när den betalas')).toBeVisible();
	expect(
		(await host.api<{ items: unknown[] }>('GET', `${books(host)}/vouchers`)).items
	).toHaveLength(0);

	const bill = await host.api<{ id: string }>('POST', `${books(host)}/supplier-invoices`, {
		supplier: id.supplier,
		number: 'A-17',
		date: `${year}-12-15`,
		total: '500',
		lines: [{ account: id['5010'], text: 'Hyra', vat: '25' }]
	});
	await page.goto(`/c/${host.company}/supplier-invoices/${bill.id}`);
	await expect(page.getByText('Bokförs när den betalas')).toBeVisible();

	await page.goto(`/c/${host.company}/reports/receivables`);
	await expect(page.getByTestId('open-not-in-books')).toHaveText(/1\s250,00/);
	await expect(page.getByTestId('open-difference')).toHaveText('0,00');
	await expectAccessible(page);
});

test('what is not paid at the end of the year is entered then', async ({
	signedIn: page,
	host
}) => {
	// The one who is about to post the year is told in time.
	await page.goto(`/c/${host.company}/posting`);
	await page.getByLabel('Bokför till och med *').fill(`${year}-12-31`);
	await page.getByRole('button', { name: 'Visa vad som bokförs' }).click();
	const warning = page.getByRole('alert').filter({ hasText: 'är inte bokfört' });
	await expect(warning).toContainText(`Det som var obetalt ${year}-12-31 är inte bokfört`);
	await expectAccessible(page);
	await warning.getByRole('link', { name: 'Bokför årets obetalda fakturor' }).click();

	const section = page.getByRole('region', { name: 'Årets obetalda fakturor' });
	await expect(section.getByLabel('Sista dag')).toHaveValue(`${year}-12-31`);
	const customers = section.getByRole('table', { name: 'Kundfakturor' });
	await expect(customers.getByRole('row').filter({ hasText: 'Bolaget AB' })).toContainText(
		/1\s250,00/
	);
	await expect(section.getByRole('table', { name: 'Leverantörsfakturor' })).toContainText('500,00');
	await looksRight(page, 'cash-method-year-end');
	await section.getByRole('button', { name: 'Bokför de obetalda' }).focus();
	await page.keyboard.press('Enter');
	await expect(section.getByRole('heading', { name: 'Årets obetalda fakturor' })).toBeFocused();
	await expect(section.getByText(`Allt som var obetalt ${year}-12-31 är bokfört.`)).toBeVisible();
	await expect(section.getByRole('listitem')).toHaveCount(2);
	await expectAccessible(page);

	// It is taken back, and made again.
	await section.getByRole('button', { name: /^Ta tillbaka Leverantörsfakturor/ }).click();
	await page.getByRole('dialog').getByRole('button', { name: 'Ta tillbaka' }).click();
	await expect(section.getByRole('listitem')).toHaveCount(1);
	await section.getByRole('button', { name: 'Bokför de obetalda' }).click();
	await expect(section.getByRole('listitem')).toHaveCount(2);

	await section.getByRole('listitem').filter({ hasText: 'Kundfakturor' }).getByRole('link').click();
	await expect(page.getByText(/^Verifikationen har de fakturor som var obetalda/)).toBeVisible();
	await page.getByRole('main').getByRole('link', { name: 'Räkenskapsår' }).click();
	await expect(section).toBeVisible();
});

test('it is then paid like any other', async ({ signedIn: page, host }) => {
	await page.goto(`/c/${host.company}/invoices/${id.invoice}`);
	await expect(page.getByText('Bokförs när den betalas')).toHaveCount(0);
	const paid = await host.api<{ voucher: string }>('POST', `${books(host)}/payments`, {
		date: `${year + 1}-01-10`,
		account: id['1930'],
		parts: [{ invoice: id.invoice }]
	});
	const voucher = await host.api<{ lines: { account_number: string; amount: string }[] }>(
		'GET',
		`${books(host)}/vouchers/${paid.voucher}`
	);
	expect(voucher.lines.map((line) => `${line.account_number} ${line.amount}`)).toEqual([
		'1930 1250.00',
		'1510 -1250.00'
	]);
	// What has been paid since stands in the way of taking it back.
	await page.goto(`/c/${host.company}/fiscal-years`);
	const section = page.getByRole('region', { name: 'Årets obetalda fakturor' });
	await section.getByLabel('Sista dag').selectOption(`${year + 1}-12-31`);
	await expect(section.getByText(`Året slutar ${year + 1}-12-31.`)).toBeVisible();
	await expect(section.getByRole('listitem')).toHaveCount(0);
});
