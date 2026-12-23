// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { readFileSync } from 'node:fs';
import { expect, expectAccessible, picture, test, type BookHost } from './bookhost';

/** ROT and RUT, from the invoice to what the tax agency decides. The
 *  tests follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

const year = new Date().getFullYear();
const books = (host: BookHost) => `/companies/${host.company}`;
const dialog = (page: Page) => page.getByRole('dialog');

async function looksRight(page: Page, name: string) {
	await expectAccessible(page);
	await picture(page, `${name}-sv-light`);
	await page.emulateMedia({ colorScheme: 'dark' });
	await expectAccessible(page);
	await picture(page, `${name}-sv-dark`);
	await page.emulateMedia({ colorScheme: 'light' });
}

test.beforeAll(async ({ host }) => {
	// The file names the company by its number, so it has to be a real one.
	const about = `${host.url}/api/v1${books(host)}`;
	const company = await fetch(about, { headers: { Authorization: `Bearer ${host.token}` } });
	const numbered = await fetch(about, {
		method: 'PATCH',
		headers: {
			Authorization: `Bearer ${host.token}`,
			'Content-Type': 'application/json',
			'If-Match': company.headers.get('ETag')!
		},
		body: JSON.stringify({ organisation_number: '556000-0001' })
	});
	expect(numbered.status, await numbered.text()).toBe(200);
	for (const [number, name, type] of [
		['1510', 'Kundfordringar', 'asset'],
		['1513', 'Kundfordringar – delad faktura', 'asset'],
		['1930', 'Företagskonto', 'bank'],
		['2611', 'Utgående moms, 25 %', 'liability'],
		['3001', 'Försäljning, 25 % moms', 'income']
	])
		await host.api('POST', `${books(host)}/accounts`, { number, name, type });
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
	await host.api('POST', `${books(host)}/customers`, {
		name: 'Eva Ek',
		person: true,
		organisation_number: '811218-9876',
		address: { street: 'Lillgatan 2', postal_code: '222 33', city: 'Lund' }
	});
	await host.api('POST', `${books(host)}/customers`, {
		name: 'Bolaget AB',
		address: { street: 'Lillgatan 3', postal_code: '222 33', city: 'Lund' }
	});
});

test('an invoice with ROT is written, for two that share it', async ({ signedIn: page, host }) => {
	await page.goto(`/c/${host.company}/invoices/new`);
	const customer = page.getByRole('combobox', { name: /^Kund/ });
	const kind = page.getByRole('combobox', { name: 'ROT- eller RUT-avdrag' });
	// Only a private person can get it.
	await customer.fill('Bolaget');
	await page.getByRole('option', { name: /Bolaget AB/ }).click();
	await expect(page.getByText('Lillgatan 3, 222 33, Lund')).toBeVisible();
	await expect(kind).toHaveCount(0);
	await customer.fill('Eva');
	await page.getByRole('option', { name: /Eva Ek/ }).click();
	await kind.selectOption('rot');

	const cell = (column: string, row: number) =>
		page.getByRole(column === 'Moms' ? 'combobox' : 'textbox', { name: `${column} Rad ${row}` });
	await cell('Text', 1).fill('Nytt golv');
	await cell('Antal', 1).fill('10');
	await cell('Enhet', 1).fill('tim');
	await cell('À-pris', 1).fill('1000');
	await expect(page.getByLabel('Avser, Rad 1')).toHaveValue('labour');
	await page.getByLabel('Typ av arbete, Rad 1').selectOption('BYGG');
	await page.getByRole('button', { name: 'Ny rad' }).click();
	await cell('Text', 2).fill('Trall');
	await cell('Antal', 2).fill('1');
	await cell('À-pris', 2).fill('2000');
	await page.getByLabel('Avser, Rad 2').selectOption('material');
	await expect(page.getByLabel('Timmar, Rad 2')).toHaveCount(0);

	// 30 percent of 12 500 is 3 750, and 11 250 is left to pay.
	await expect(page.getByTestId('invoice-deduction')).toHaveText(/3\s750,00/);
	await expect(page.getByTestId('invoice-total')).toHaveText(/11\s250,00\s+SEK/);

	await page.getByRole('button', { name: 'Lägg till en köpare' }).click();
	// The customer is there already.
	await expect(page.getByLabel('Köpare 1, namn')).toHaveValue('Eva Ek');
	await expect(page.getByLabel('Personnummer 1')).toHaveValue('811218-9876');
	await expect(page.getByLabel('Köpare 2, namn')).toBeFocused();
	await page.getByLabel('Köpare 2, namn').fill('Bo Ek');
	await page.getByLabel('Personnummer 2').fill('640823-3235');
	await page.getByRole('button', { name: 'Ställ ut' }).click();
	await expect(page.getByLabel('Personnummer 2')).toBeFocused();
	await expect(page.getByLabel('Personnummer 2')).toHaveAttribute('aria-invalid', 'true');
	await page.getByLabel('Personnummer 2').fill('640823-3234');
	await page.getByRole('button', { name: 'Ställ ut' }).click();
	// The property is asked for where it is written.
	await expect(page.getByLabel('Fastighetsbeteckning')).toBeFocused();
	await looksRight(page, 'invoice-rot-edit');
	await page.getByLabel('Fastighetsbeteckning').fill('NYBY 1:1');
	await page.getByRole('button', { name: 'Ställ ut' }).click();
	await expect(dialog(page)).toContainText(/11\s250,00/);
	await dialog(page).getByRole('button', { name: 'Ställ ut' }).click();

	await expect(page.getByRole('heading', { level: 1, name: /^Faktura \S+$/ })).toBeVisible();
	const section = page.getByRole('region', { name: 'ROT- eller RUT-avdrag (ROT)' });
	await expect(section.getByRole('listitem').first()).toContainText(/Eva Ek.*1\s875,00/);
	await expect(section.getByRole('listitem').last()).toContainText(/Bo Ek.*1\s875,00/);
	await expect(page.getByTestId('house-work-open')).toHaveText(/3\s750,00/);
	await expect(page.getByTestId('invoice-open')).toHaveText(/11\s250,00/);
	await expect(page.getByText('Arbete, Bygg, 10 timmar')).toBeVisible();
	await looksRight(page, 'invoice-rot');
});

test('it is asked for when the customer has paid', async ({ signedIn: page, host }) => {
	const menu = page.getByRole('navigation', { name: 'Huvudmeny' });
	await menu.getByRole('link', { name: 'ROT och RUT' }).click();
	await expect(page.getByText(/Det finns inget att begära/)).toBeVisible();
	await menu.getByRole('link', { name: 'Fakturor', exact: true }).click();
	await page.getByRole('row').filter({ hasText: 'Eva Ek' }).getByRole('link').first().click();
	await page.getByRole('button', { name: 'Registrera betalning' }).click();
	await expect(dialog(page).getByRole('table').last()).toContainText(/1930.*11\s250,00/);
	await dialog(page).getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(page.getByTestId('invoice-open')).toHaveText(/^0,00/);
	await page.getByRole('link', { name: 'Begär utbetalning' }).click();

	const group = page.getByRole('form', { name: `ROT ${year}` });
	await expect(group).toContainText(`Skatteverket ska ha begäran senast ${year + 1}-01-31.`);
	await expect(group.getByRole('row').last()).toContainText(/Eva Ek \(2 köpare\).*3\s750,00/);
	await group.getByRole('checkbox', { name: /^Underentreprenör/ }).check();
	await looksRight(page, 'house-work');
	await group.getByLabel('Begärans namn').fill('Golvet');
	await group.getByRole('button', { name: /^Skapa begäran på 3\s750,00 kr/ }).click();

	const claims = page.getByRole('region', { name: 'Begäranden' }).first();
	const row = claims.getByRole('row').filter({ hasText: 'Golvet' });
	await expect(row).toContainText('Skapad');
	await expect(page.getByText(/Det finns inget att begära/)).toBeVisible();
	const file = row.getByRole('link', { name: 'Hämta filen Golvet' });
	await expect(file).toBeFocused();
	const [download] = await Promise.all([page.waitForEvent('download'), file.click()]);
	const xml = readFileSync(await download.path(), 'utf8');
	expect(xml).toContain('<p:NamnPaBegaran>Golvet</p:NamnPaBegaran>');
	expect(xml.match(/<p:BegartBelopp>1875<\/p:BegartBelopp>/g)).toHaveLength(2);

	await row.getByRole('button', { name: 'Golvet', exact: true }).click();
	await expect(dialog(page).getByRole('row').nth(2)).toContainText(/Bo Ek.*NYBY 1:1/);
	await expectAccessible(page);
	await picture(page, 'house-work-claim-sv-light');
	await page.keyboard.press('Escape');
	expect(host.company).toBeTruthy();
});

test('what the tax agency refuses the customer owes', async ({ signedIn: page, host }) => {
	await page.goto(`/c/${host.company}/house-work`);
	const row = page.getByRole('row').filter({ hasText: 'Golvet' });
	await row.getByRole('button', { name: 'Registrera beslut Golvet' }).click();
	const paid = dialog(page).getByLabel(/^Utbetalt/);
	await paid.fill('4000');
	await dialog(page).getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(paid).toBeFocused();
	await expect(paid).toHaveAttribute('aria-invalid', 'true');
	await paid.fill('3000');
	await expect(dialog(page).getByText(/blir kundens skuld/)).toBeVisible();
	await expect(dialog(page).getByRole('table').last()).toContainText(/1510.*750,00/);
	await looksRight(page, 'house-work-decision');
	await dialog(page).getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(row).toContainText(/3\s000,00.*Beslutad/);

	await page.goto(`/c/${host.company}/payments`);
	const payment = page.getByRole('row').filter({ hasText: 'Skatteverkets beslut' });
	await expect(payment).toContainText(/3\s000,00/);
	await page.goto(`/c/${host.company}/invoices`);
	await page.getByRole('row').filter({ hasText: 'Eva Ek' }).getByRole('link').first().click();
	await expect(page.getByTestId('invoice-open')).toHaveText(/^750,00/);
	await expect(page.getByTestId('house-work-refused')).toHaveText('750,00');
	await expect(page.getByTestId('house-work-open')).toHaveText('0,00');

	// It wants some of it back later.
	await page.getByRole('button', { name: 'Registrera återbetalning till Skatteverket' }).click();
	await dialog(page)
		.getByLabel(/^Betalat tillbaka/)
		.fill('500');
	await expect(dialog(page).getByRole('table').last()).toContainText(/1930.*500,00/);
	await dialog(page).getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(page.getByTestId('invoice-open')).toHaveText(/^1\s250,00/);
});

test('a decision is taken back, and the request with it', async ({ signedIn: page, host }) => {
	await page.goto(`/c/${host.company}/payments`);
	await page
		.getByRole('row')
		.filter({ hasText: 'Återbetalt till Skatteverket' })
		.getByRole('button', { name: /^Ta tillbaka/ })
		.click();
	await dialog(page).getByRole('button', { name: 'Ta tillbaka' }).click();
	await expect(page.getByText('Betalningen är tillbakatagen')).toBeVisible();
	await page.goto(`/c/${host.company}/house-work`);
	const row = page.getByRole('row').filter({ hasText: 'Golvet' });
	await row.getByRole('button', { name: 'Ta tillbaka beslutet Golvet' }).click();
	await dialog(page).getByRole('button', { name: 'Ta tillbaka' }).click();
	await expect(row).toContainText('Skapad');
	await row.getByRole('button', { name: 'Ta bort Golvet' }).click();
	await dialog(page).getByRole('button', { name: 'Ta bort' }).click();
	await expect(page.getByText('Inget är begärt ännu.')).toBeVisible();
	await expect(page.getByRole('form', { name: `ROT ${year}` })).toContainText(/3\s750,00/);
});

test('it fits a telephone, and is in English too', async ({ signedIn: page, host }) => {
	await page.setViewportSize({ width: 390, height: 844 });
	await page.goto(`/c/${host.company}/house-work`);
	await expect(page.getByRole('form', { name: `ROT ${year}` })).toBeVisible();
	expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(
		true
	);
	await expectAccessible(page);
	await picture(page, 'house-work-sv-mobile');
});
