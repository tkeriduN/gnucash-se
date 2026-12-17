// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { expect, expectAccessible, picture, test, type BookHost } from './bookhost';
import { documentsOf, drawInvoice, drawReceipt, drop } from './documents';

test.use({ channel: 'chromium' });

type Voucher = { id: string; text: string; documents?: { name: string }[] };

const accounts: Record<string, string> = {};
const files: Record<string, Buffer> = {};

const vouchersOf = async (host: BookHost, text: string) =>
	(
		await host.api<{ items: Voucher[] }>(
			'GET',
			`/companies/${host.company}/vouchers?text=${encodeURIComponent(text)}`
		)
	).items;

const inbox = (page: Page) => documentsOf(page, /^(Inkorgen|Alla underlag)/);
const inInbox = (page: Page, name: string) =>
	inbox(page).getByRole('button', { name: new RegExp(`^${name.replace('.', '\\.')}`) });

test.beforeAll(async ({ host }) => {
	files['Bensin.png'] = await drawReceipt('Macken', '800,00');
	files['Papper.png'] = await drawReceipt('Kontorsbutiken', '400,00');
	files['Papper baksida.png'] = await drawReceipt('Kontorsbutiken, baksidan', '');
	files['Hyra.pdf'] = await drawInvoice();
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['5010', 'Lokalhyra', 'expense'],
		['5611', 'Drivmedel', 'expense'],
		['6110', 'Kontorsmateriel', 'expense']
	]) {
		const made = await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
			number,
			name,
			type
		});
		accounts[number] = made.id;
	}
	await host.api('POST', `/companies/${host.company}/vouchers`, {
		date: '2026-03-01',
		text: 'Hyra mars',
		lines: [
			{ account: accounts['5010'], amount: '12000.00' },
			{ account: accounts['1930'], amount: '-12000.00' }
		]
	});
});

test('a pile of receipts goes from the inbox to the books', async ({ signedIn: page, host }) => {
	await page.setViewportSize({ width: 1600, height: 1000 });
	await page
		.getByRole('navigation', { name: 'Huvudmeny' })
		.getByRole('link', { name: 'Underlag' })
		.click();
	await expect(page.getByRole('heading', { level: 1, name: 'Underlag' })).toBeVisible();
	await expect(inbox(page)).toContainText('Inkorgen är tom.');
	await expectAccessible(page);

	await drop(page, files);
	await expect(page.getByRole('heading', { name: 'Inkorgen (4)' })).toBeVisible();
	// The first is shown; the rest wait for their turn.
	await expect(inbox(page).getByRole('img', { name: 'Bensin.png' })).toBeVisible();
	await expect(page.getByRole('heading', { level: 2, name: 'Bensin.png' })).toBeVisible();

	// The first voucher on one line, as the pile is worked through.
	await page.getByLabel('Snabbrad').fill('2026-03-10 Bensin 5611:800 1930:=');
	await picture(page, 'inbox');
	await expectAccessible(page);
	await page.getByLabel('Snabbrad').press('Control+Enter');
	await expect(page.getByRole('heading', { level: 2, name: 'Papper.png' })).toBeVisible();
	await expect(inInbox(page, 'Bensin.png')).toHaveCount(0);
	await expect(page.getByLabel('Snabbrad')).toBeFocused();
	await expect
		.poll(async () => (await vouchersOf(host, 'Bensin'))[0].documents?.map((one) => one.name))
		.toEqual(['Bensin.png']);

	// Two files that are one receipt, and the next voucher in the form.
	await inbox(page)
		.getByRole('checkbox', { name: 'Ta med Papper baksida.png på samma verifikation' })
		.click();
	await expect(page.getByText('Ett underlag till följer med.')).toBeVisible();
	await page.locator('#voucher-date').fill('2026-03-12');
	await page.getByRole('textbox', { name: 'Text', exact: true }).fill('Papper');
	await page.getByRole('combobox', { name: 'Konto Rad 1' }).fill('6110');
	await page.getByRole('textbox', { name: 'Debet Rad 1' }).fill('400');
	await page.getByRole('combobox', { name: 'Konto Rad 2' }).fill('1930');
	await page.getByRole('textbox', { name: 'Kredit Rad 2' }).fill('400');
	await page.getByRole('button', { name: 'Spara verifikationen' }).click();
	await expect(page.getByRole('heading', { level: 2, name: 'Hyra.pdf' })).toBeVisible();
	await expect(page.getByRole('heading', { name: 'Inkorgen (1)' })).toBeVisible();
	await expect(page.locator('#voucher-date')).toBeFocused();
	expect((await vouchersOf(host, 'Papper'))[0].documents?.map((one) => one.name)).toEqual([
		'Papper.png',
		'Papper baksida.png'
	]);

	// The invoice belongs to a voucher that is there already: it is among
	// those without a document.
	await page.getByRole('tab', { name: 'Befintlig verifikation' }).click();
	const found = page.getByRole('list', { name: 'Verifikationer' });
	await expect(found.getByRole('listitem')).toHaveCount(1);
	await expectAccessible(page);
	// The browser's own viewer takes a moment to draw the page.
	await page.waitForTimeout(1000);
	await picture(page, 'inbox-existing-voucher');
	await found.getByRole('button', { name: /^Koppla till .*Hyra mars/ }).click();
	await expect(inbox(page)).toContainText('Inkorgen är tom.');
	expect((await vouchersOf(host, 'Hyra'))[0].documents?.map((one) => one.name)).toEqual([
		'Hyra.pdf'
	]);
});

test('all documents can be looked up, with the vouchers that have them', async ({
	signedIn: page,
	host
}) => {
	await page.setViewportSize({ width: 1600, height: 1000 });
	await page.goto(host.companyPath('/documents'));
	await page.getByLabel('Visa', { exact: true }).selectOption('all');
	await expect(page.getByRole('heading', { name: 'Alla underlag (4)' })).toBeVisible();
	await page.getByLabel('Sök namn eller anteckning').fill('hyra');
	await page.getByLabel('Sök namn eller anteckning').press('Enter');
	await expect(page.getByRole('heading', { name: 'Alla underlag (1)' })).toBeVisible();
	await inInbox(page, 'Hyra.pdf').click();
	await expect(page.getByRole('link', { name: /2026-03-01 Hyra mars/ })).toBeVisible();

	await page.getByRole('button', { name: 'Ändra namn och anteckning' }).click();
	const dialog = page.getByRole('dialog', { name: 'Namn och anteckning' });
	await dialog.getByLabel('Namn *').fill('');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(dialog.getByLabel('Namn *')).toBeFocused();
	await expect(dialog).toContainText('Underlaget behöver ett namn.');
	await expectAccessible(page);
	await dialog.getByLabel('Namn *').fill('Hyresavi mars.pdf');
	await dialog.getByLabel('Anteckning').fill('Kom per post');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByRole('heading', { level: 2, name: 'Hyresavi mars.pdf' })).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'documents-all');
});

test('the overview says how many wait in the inbox', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/documents'));
	await drop(page, { 'Glömt.png': files['Bensin.png'] });
	await expect(inbox(page)).toContainText('Samma fil finns redan:');
	await page.goto(host.companyPath());
	await page.getByRole('link', { name: 'Underlag i inkorgen: 1' }).click();
	await inbox(page).getByRole('button', { name: 'Radera Glömt.png' }).click();
	await expect(inbox(page)).toContainText('Inkorgen är tom.');
	await page.goto(host.companyPath());
	await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
	await expect(page.getByRole('link', { name: /Underlag i inkorgen/ })).toHaveCount(0);
});

test('the inbox on a narrow screen', async ({ signedIn: page, host }) => {
	await page.setViewportSize({ width: 390, height: 844 });
	await page.goto(host.companyPath('/documents'));
	await drop(page, { 'Mobilkvitto.png': files['Papper.png'] });
	await expect(inbox(page).getByRole('img', { name: 'Mobilkvitto.png' })).toBeVisible();
	const width = await page.evaluate(() => document.documentElement.scrollWidth);
	expect(width).toBeLessThanOrEqual(390);
	await expectAccessible(page);
	await picture(page, 'inbox-narrow');
});
