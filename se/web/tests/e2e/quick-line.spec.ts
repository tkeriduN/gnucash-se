// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Voucher = {
	date: string;
	text: string;
	lines: { account_number: string; amount: string; foreign_amount?: string }[];
};

test.beforeAll(async ({ host }) => {
	for (const [number, name, type, more] of [
		['19', 'Kassa och bank', 'asset', { placeholder: true }],
		['1930', 'Företagskonto', 'bank', {}],
		['1940', 'Eurokonto', 'bank', { currency: 'EUR' }],
		['2641', 'Ingående moms', 'asset', {}],
		['5010', 'Lokalhyra', 'expense', {}]
	] as const)
		await host.api('POST', `/companies/${host.company}/accounts`, { number, name, type, ...more });
});

async function vouchersOf(host: BookHost): Promise<Voucher[]> {
	return (
		await host.api<{ items: Voucher[] }>('GET', `/companies/${host.company}/vouchers?limit=1000`)
	).items;
}

async function openNew(page: Page, host: BookHost) {
	await page.goto(host.companyPath('/vouchers/new'));
	await page.evaluate(() => sessionStorage.clear());
	await page.reload();
	await expect(page.getByLabel('Datum *')).toBeFocused();
}

const month = () => {
	const now = new Date();
	return `${now.getFullYear()}-${String(now.getMonth() + 1).padStart(2, '0')}`;
};

test('a voucher is typed on one line, looked at, and saved', async ({ signedIn: page, host }) => {
	await openNew(page, host);
	// The quick line is the field before the date.
	await page.keyboard.press('Shift+Tab');
	const quick = page.getByLabel('Snabbrad');
	await expect(quick).toBeFocused();

	await page.keyboard.type('15 Hyra januari 5010:9600 2641:2400 1930:=');
	// Read while it is typed, and shown as the voucher it would be.
	const preview = page.locator('#quick-line-preview');
	await expect(preview).toContainText(`${month()}-15`);
	await expect(preview).toContainText('Hyra januari');
	await expect(preview.getByRole('row').filter({ hasText: 'Lokalhyra' })).toContainText('9 600,00');
	await expect(preview.getByRole('row').filter({ hasText: 'Företagskonto' })).toContainText(
		'12 000,00'
	);
	await expectAccessible(page);
	await picture(page, 'quick-line-sv-light');

	// Enter puts it in the table; the focus is on the button that saves.
	await page.keyboard.press('Enter');
	await expect(quick).toHaveValue('');
	await expect(page.getByLabel('Datum *')).toHaveValue(`${month()}-15`);
	await expect(page.getByLabel('Text', { exact: true })).toHaveValue('Hyra januari');
	await expect(page.getByRole('combobox', { name: 'Konto Rad 3' })).toHaveValue('1930');
	await expect(page.getByRole('textbox', { name: 'Kredit Rad 3' })).toHaveValue('12000,00');
	await expect(page.getByTestId('difference')).toHaveText('Debet och kredit är lika.');
	await expect(page.getByRole('button', { name: 'Spara verifikationen' })).toBeFocused();
	// One more Enter saves, and the next one is begun in the quick line.
	await page.keyboard.press('Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();
	await expect(quick).toBeFocused();

	// Ctrl+Enter saves at once: one voucher after another without leaving the line.
	await page.keyboard.type('16 Växling 1940:1150@100 1930:-1150');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.').last()).toBeVisible();
	await expect(quick).toBeFocused();
	await expect(quick).toHaveValue('');
	await page.keyboard.type('Bankavgift 5010:45,50 1930:45,50k');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.').last()).toBeVisible();

	// The notice of the voucher before may still be showing: what is waited
	// for is the voucher itself.
	await expect
		.poll(async () => (await vouchersOf(host)).map((voucher) => voucher.text))
		.toContain('Bankavgift');
	const saved = await vouchersOf(host);
	const lines = (text: string) =>
		saved
			.find((voucher) => voucher.text === text)
			?.lines.map((line) => [line.account_number, line.amount, line.foreign_amount]);
	expect(saved.find((voucher) => voucher.text === 'Hyra januari')?.date).toBe(`${month()}-15`);
	expect(lines('Hyra januari')).toEqual([
		['5010', '9600.00', undefined],
		['2641', '2400.00', undefined],
		['1930', '-12000.00', undefined]
	]);
	expect(lines('Växling')).toEqual([
		['1940', '1150.00', '100.00'],
		['1930', '-1150.00', undefined]
	]);
	// Without a date on the line: the date that the table had.
	expect(saved.find((voucher) => voucher.text === 'Bankavgift')?.date).toBe(`${month()}-16`);
	expect(lines('Bankavgift')).toEqual([
		['5010', '45.50', undefined],
		['1930', '-45.50', undefined]
	]);
});

test('the next line is typed while the one before is still being saved', async ({
	signedIn: page,
	host
}) => {
	await openNew(page, host);
	await page.keyboard.press('Shift+Tab');
	const quick = page.getByLabel('Snabbrad');
	await expect(quick).toBeFocused();
	const before = (await vouchersOf(host)).length;

	// A server that takes its time over every new voucher.
	await page.route('**/vouchers', async (route) => {
		if (route.request().method() === 'POST')
			await new Promise((resolve) => setTimeout(resolve, 600));
		await route.continue();
	});

	// Three vouchers, typed and sent without waiting for any answer.
	await page.keyboard.type('17 Porto 5010:120 1930:=');
	await page.keyboard.press('Control+Enter');
	await page.keyboard.type('18 Kaffe 5010:85 1930:=');
	await page.keyboard.press('Control+Enter');
	// The line waits in its field while the first is on its way,
	await expect(quick).toHaveValue('18 Kaffe 5010:85 1930:=');
	// and an Enter too many while it waits does not send it twice.
	await page.keyboard.press('Control+Enter');
	await expect(quick).toHaveValue('', { timeout: 10_000 });
	await page.keyboard.type('19 Papper 5010:240 1930:=');
	await page.keyboard.press('Control+Enter');

	await expect
		.poll(async () => (await vouchersOf(host)).length, { timeout: 15_000 })
		.toBe(before + 3);
	const saved = await vouchersOf(host);
	const one = (text: string) => saved.filter((voucher) => voucher.text === text);
	for (const [text, day, amount] of [
		['Porto', '17', '120.00'],
		['Kaffe', '18', '85.00'],
		['Papper', '19', '240.00']
	]) {
		expect(one(text), text).toHaveLength(1);
		expect(one(text)[0].date).toBe(`${month()}-${day}`);
		expect(one(text)[0].lines.map((line) => line.amount)).toEqual([amount, `-${amount}`]);
	}
	await expect(quick).toBeFocused();
	await expect(quick).toHaveValue('');
});

test('a line that cannot be read says which part, and changes nothing', async ({
	signedIn: page,
	host
}) => {
	const before = (await vouchersOf(host)).length;
	await openNew(page, host);
	await page.getByLabel('Text', { exact: true }).fill('Det som stod här');
	const quick = page.getByLabel('Snabbrad');
	await quick.fill('Hyra 4711:100 19:5 5010:tolv 1930:=');
	const preview = page.locator('#quick-line-preview');
	await expect(preview).toContainText('4711:100: kontot finns inte.');
	await expect(preview).toContainText('19:5: det går inte att bokföra på ett rubrikkonto.');
	await expect(preview).toContainText('5010:tolv: beloppet går inte att tolka.');
	await expect(quick).not.toHaveAttribute('aria-invalid', 'true');

	// Asked to be taken, it is refused out loud, and the table is as it was.
	await quick.press('Enter');
	await expect(quick).toHaveAttribute('aria-invalid', 'true');
	await expect(preview.getByRole('alert')).toContainText('4711:100: kontot finns inte.');
	await expect(quick).toBeFocused();
	await expect(page.getByLabel('Text', { exact: true })).toHaveValue('Det som stod här');
	await quick.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.')).toHaveCount(0);
	await expectAccessible(page);

	// A text without lines is no voucher; an "=" with nothing to balance neither.
	await quick.fill('Bara en text');
	await expect(preview).toContainText('Raden har inga konteringsrader.');
	await quick.fill('5010:= 1930:=');
	await expect(preview).toContainText('Bara en rad kan ha = som belopp.');
	// Put right, it goes in.
	await quick.fill('Hyra 5010:100 1930:=');
	await expect(preview.getByRole('listitem')).toHaveCount(0);
	await quick.press('Enter');
	await expect(page.getByLabel('Text', { exact: true })).toHaveValue('Hyra');
	// Nothing was saved by any of it.
	expect((await vouchersOf(host)).length).toBe(before);
});
