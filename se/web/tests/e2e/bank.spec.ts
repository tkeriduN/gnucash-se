// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Voucher = { id: string; text: string; date: string; bank_lines?: unknown[] };
type Line = { id: string; text?: string; state: string; left?: string };
type BankAccount = { id: string; name: string; bank?: string; todo: number; lines: number };

/* Last year's books of a small company: the rent for May is entered, and
 * so is a sale that the bank has ten days later. */
const year = new Date().getFullYear() - 1;
const id: Record<string, string> = {};

const enter = (host: BookHost, date: string, text: string, lines: [string, string][]) =>
	host.api<Voucher>('POST', `/companies/${host.company}/vouchers`, {
		date,
		text,
		lines: lines.map(([number, amount]) => ({ account: id[number], amount }))
	});
const vouchersOf = async (host: BookHost) =>
	(await host.api<{ items: Voucher[] }>('GET', `/companies/${host.company}/vouchers?limit=1000`))
		.items;
const linesOf = async (host: BookHost) =>
	(await host.api<{ items: Line[] }>('GET', `/companies/${host.company}/bank-lines?limit=1000`))
		.items;
const bankAccountsOf = async (host: BookHost) =>
	(await host.api<{ items: BankAccount[] }>('GET', `/companies/${host.company}/bank-accounts`))
		.items;

/* What the internet bank gives for May, with headings that are known. */
const may = `Datum;Text;Belopp;Saldo
${year}-05-04;Hyra maj;-8 000,00;42 000,00
${year}-05-06;Bankavgift;-150,00;41 850,00
${year}-05-12;Swish 46700000000;2 500,00;44 350,00
${year}-05-20;Insättning Kund AB;12 500,00;56 850,00
${year}-05-21;Rättelse dubbeldragning;-99,00;56 751,00
`;
/* Rows that were copied out of the internet bank for June: no headings. */
const june = `Överföring sparkonto\t${year}-06-01\t${year}-06-01\t-5 000,00\t51 751,00
Kortköp Kontorsmaterial\t${year}-06-03\t${year}-06-03\t-349,00\t51 402,00
`;

const file = (name: string, text: string) => ({
	name,
	mimeType: 'text/csv',
	buffer: Buffer.from(text, 'utf8')
});
const lineButton = (page: Page, text: string) =>
	page.getByTestId('bank-lines').getByRole('button', { name: new RegExp(text) });
const field = (page: Page, column: string, row: number) =>
	page.getByRole(column === 'Konto' ? 'combobox' : 'textbox', { name: `${column} Rad ${row}` });

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['1940', 'Sparkonto', 'bank'],
		['3001', 'Försäljning', 'income'],
		['5010', 'Lokalhyra', 'expense'],
		['6570', 'Bankkostnader', 'expense']
	] as const)
		id[number] = (
			await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
				number,
				name,
				type
			})
		).id;
	await enter(host, `${year}-04-30`, 'Ingående', [
		['1930', '50000.00'],
		['3001', '-50000.00']
	]);
	await enter(host, `${year}-05-02`, 'Hyra maj', [
		['5010', '8000.00'],
		['1930', '-8000.00']
	]);
	await enter(host, `${year}-05-10`, 'Försäljning Kund AB', [
		['1930', '12500.00'],
		['3001', '-12500.00']
	]);
});

/* The tests of this file follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

test('a bank account is added from the menu', async ({ signedIn: page, host }) => {
	await page
		.getByRole('navigation', { name: 'Huvudmeny' })
		.getByRole('link', { name: 'Bank', exact: true })
		.click();
	await expect(page.getByRole('heading', { level: 1, name: 'Bank' })).toBeVisible();
	await expect(page.getByText('Inget bankkonto är upplagt än.')).toBeVisible();
	await expectAccessible(page);

	await page.getByRole('button', { name: 'Nytt bankkonto' }).click();
	const dialog = page.getByRole('dialog', { name: 'Nytt bankkonto' });
	// Without a name it is not sent, and the field says why.
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(dialog.getByText('Bankkontot behöver ett namn.')).toBeVisible();
	await expect(dialog.getByLabel('Namn *')).toBeFocused();
	await page.keyboard.type('Företagskonto');
	await page.keyboard.press('Tab');
	await expect(dialog.getByRole('combobox', { name: 'Konto i bokföringen' })).toBeFocused();
	await page.keyboard.type('1930');
	await expect(page.getByRole('option', { name: /1930 Företagskonto/ })).toBeVisible();
	await page.keyboard.press('Enter');
	// The account is taken, and the dialog is still there to go on in.
	await expect(page.getByRole('option', { name: /1930 Företagskonto/ })).toBeHidden();
	await expect(dialog).toBeVisible();
	await dialog.getByLabel('Bank', { exact: true }).fill('Sparbanken');
	await dialog.getByLabel('Kontonummer eller IBAN').fill('8327-9 123 456 789-0');
	await expectAccessible(page);
	await page.keyboard.press('Enter');
	await expect(page.getByText('Bankkontot är sparat.')).toBeVisible();

	await expect(page.getByTestId('bank-summary')).toContainText(
		'Bokförs på 1930 Företagskonto. Inget kontoutdrag är inläst för kontot.'
	);
	const [made] = await bankAccountsOf(host);
	expect(made).toMatchObject({ name: 'Företagskonto', bank: 'Sparbanken' });
});

test('a statement is looked at and then read in', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/bank'));
	await page.getByRole('link', { name: 'Läs in kontoutdrag' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Läs in kontoutdrag' })).toBeVisible();
	await expect(page.getByText('Inget kontoutdrag är inläst för kontot.')).toBeVisible();

	await page.locator('input[type="file"]').setInputFiles(file('maj.csv', may));
	await expect(page.getByRole('heading', { level: 2, name: 'maj.csv' })).toBeFocused();
	const check = page.getByTestId('bank-check');
	await expect(check).toContainText('5 i filen, 5 nya, 0 finns redan');
	await expect(check).toContainText(`${year}-05-04 till ${year}-05-21`);
	await expect(check).toContainText('56 751,00');
	const fresh = page.getByRole('region', { name: 'De nya raderna' });
	await expect(fresh.getByRole('row')).toHaveCount(6);
	await expect(fresh).toContainText('Swish 46700000000');
	await expectAccessible(page);
	await picture(page, 'bank-import-check');
	// Nothing is there until it is said.
	expect(await linesOf(host)).toHaveLength(0);

	await page.getByRole('button', { name: 'Läs in 5 rader' }).click();
	const done = page.getByRole('alert').filter({ hasText: 'kontoutdrag 1' });
	await expect(done).toContainText('5 rader är inlästa (kontoutdrag 1).');
	expect(await linesOf(host)).toHaveLength(5);
	const statements = page.getByTestId('bank-statements');
	await expect(statements.getByRole('row')).toHaveCount(2);
	await expect(statements).toContainText('maj.csv');

	// The same file once more: all of it is there already.
	await page.locator('input[type="file"]').setInputFiles(file('maj.csv', may));
	await expect(check).toContainText('5 i filen, 0 nya, 5 finns redan');
	await expect(page.locator('[data-finding="bank.nothing-new"]')).toBeVisible();
	await expect(page.getByRole('button', { name: /^Läs in \d+ rad/ })).toHaveCount(0);

	await page.getByRole('link', { name: '← Bank' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Bank' })).toBeVisible();
});

test('pasted rows without headings have their columns shown, and are confirmed', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/bank/import'));
	await page.getByLabel('Klistra in rader').fill(june);
	await page.getByRole('button', { name: 'Granska raderna' }).click();
	await expect(page.locator('[data-finding="bank.layout-guessed"]')).toBeVisible();
	await expect(page.locator('[data-findings="confirm"]')).toContainText(
		'Det här behöver du bekräfta'
	);
	const columns = page.getByRole('region', { name: 'Vilken kolumn är vilken?' });
	await expect(columns.getByLabel('Kolumn 1')).toHaveValue('text');
	await expect(columns.getByLabel('Kolumn 2')).toHaveValue('date');
	await expect(columns.getByLabel('Kolumn 4')).toHaveValue('amount');
	await expect(columns.getByLabel('Kolumn 5')).toHaveValue('balance');

	// Without a column for the day it cannot be read again.
	await columns.getByLabel('Kolumn 2').selectOption('');
	await columns.getByLabel('Kolumn 3').selectOption('');
	await expect(page.getByText('Peka ut kolumnen med dagen.')).toBeVisible();
	await expect(page.getByRole('button', { name: 'Läs om med de här kolumnerna' })).toBeDisabled();
	// The value date is taken for the day, as somebody points out.
	await columns.getByLabel('Kolumn 3').selectOption('date');
	await page.getByRole('button', { name: 'Läs om med de här kolumnerna' }).click();
	await expect(page.locator('[data-finding="bank.layout-guessed"]')).toHaveCount(0);
	await expect(page.getByTestId('bank-check')).toContainText('2 i filen, 2 nya, 0 finns redan');
	await expectAccessible(page);

	const read = page.getByRole('button', { name: 'Läs in 2 rader' });
	const confirm = page.getByRole('checkbox', { name: /Jag har sett det som ska bekräftas/ });
	if ((await confirm.count()) > 0) {
		await expect(read).toBeDisabled();
		await confirm.check();
	}
	await read.click();
	await expect(page.getByText('2 rader är inlästa (kontoutdrag 2).')).toBeVisible();
	expect(await linesOf(host)).toHaveLength(7);
	const [account] = await bankAccountsOf(host);
	expect(account.todo).toBe(7);
});

test('lines are taken from the top with the keyboard: accepted, entered, found and struck', async ({
	signedIn: page,
	host
}) => {
	await page.setViewportSize({ width: 1600, height: 1000 });
	await page.goto(host.companyPath('/bank'));
	await expect(page.getByTestId('bank-summary')).toContainText('7 rader att göra');
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (7)' })).toBeVisible();
	// The rent is suggested as the voucher that is there, and that is certain.
	await expect(lineButton(page, 'Hyra maj')).toHaveAttribute('aria-current', 'true');
	const suggestions = page.getByTestId('bank-suggestions');
	await expect(suggestions).toContainText('Verifikation som finns');
	await expect(suggestions).toContainText('Säkert');
	await expect(suggestions).toContainText(`${year}-05-02 Hyra maj`);
	await expectAccessible(page);
	await picture(page, 'bank-lines');

	// All that is certain at once: the rent alone.
	const all = page.getByRole('button', { name: 'Godkänn 1 säkert förslag' });
	await all.focus();
	await page.keyboard.press('Enter');
	await expect(page.getByText('1 rad är klar.')).toBeVisible();
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (6)' })).toBeVisible();
	const rent = (await vouchersOf(host)).find((one) => one.text === 'Hyra maj');
	expect(rent?.bank_lines).toHaveLength(1);

	// The bank's fee has no suggestion: it is written beside the line, with
	// the bank account filled in, and saved in one step with the match.
	await expect(lineButton(page, 'Bankavgift')).toHaveAttribute('aria-current', 'true');
	await expect(page.getByRole('heading', { level: 2, name: 'Bankavgift' })).toBeFocused();
	await expect(page.getByText('Inget förslag för den här raden.')).toBeVisible();
	await expect(page.getByLabel('Datum *')).toHaveValue(`${year}-05-06`);
	await expect(page.getByLabel('Text', { exact: true })).toHaveValue('Bankavgift');
	await expect(field(page, 'Konto', 1)).toHaveValue('1930');
	await expect(field(page, 'Kredit', 1)).toHaveValue('150,00');
	await field(page, 'Konto', 2).focus();
	await page.keyboard.type('6570');
	await expect(page.getByRole('option', { name: /6570 Bankkostnader/ })).toBeVisible();
	await page.keyboard.press('Enter');
	await expect(field(page, 'Debet', 2)).toBeFocused();
	await page.keyboard.press('=');
	await expect(page.getByTestId('difference')).toHaveText('Debet och kredit är lika.');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (5)' })).toBeVisible();
	const fee = (await vouchersOf(host)).find((one) => one.text === 'Bankavgift');
	expect(fee?.date).toBe(`${year}-05-06`);
	expect(fee?.bank_lines).toHaveLength(1);

	// The next line is shown, and the form is for it.
	await expect(lineButton(page, 'Swish')).toHaveAttribute('aria-current', 'true');
	await expect(page.getByRole('heading', { level: 2, name: 'Swish 46700000000' })).toBeFocused();
	await expect(field(page, 'Debet', 1)).toHaveValue('2500,00');

	// The sale is in the books ten days before: too far for a suggestion,
	// and found among the vouchers with the amount of the line.
	await lineButton(page, 'Insättning Kund AB').focus();
	await page.keyboard.press('Enter');
	await expect(page.getByRole('heading', { level: 2, name: 'Insättning Kund AB' })).toBeVisible();
	await page.getByRole('tab', { name: 'Verifikation som finns' }).focus();
	await page.keyboard.press('Enter');
	await expect(page.getByText('Verifikationer med radens belopp:')).toBeVisible();
	const found = page.getByRole('button', { name: /Pricka av mot .*Försäljning Kund AB/ });
	await found.focus();
	await page.keyboard.press('Enter');
	await expect(page.getByText('Raden är klar.')).toBeVisible();
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (4)' })).toBeVisible();

	// What the bank took back is not to be entered: struck out, with a reason.
	await lineButton(page, 'Rättelse dubbeldragning').focus();
	await page.keyboard.press('Enter');
	await page.getByRole('tab', { name: 'Ska inte bokföras' }).focus();
	await page.keyboard.press('Enter');
	await page.getByRole('button', { name: 'Stryk raden' }).focus();
	await page.keyboard.press('Enter');
	await expect(page.getByText('Skriv varför raden stryks.')).toBeVisible();
	await expect(page.getByLabel('Orsak *')).toBeFocused();
	await page.keyboard.type('Banken tog tillbaka en dubbeldragning');
	await page.getByRole('button', { name: 'Stryk raden' }).focus();
	await page.keyboard.press('Enter');
	await expect(page.getByText('Raden är struken.')).toBeVisible();
	await expect(page.getByTestId('bank-summary')).toContainText('3 rader att göra');

	const states = (await linesOf(host)).map((one) => one.state).sort();
	expect(states).toEqual(['done', 'done', 'done', 'struck', 'todo', 'todo', 'todo']);
});

test('what was said of a line is taken back, and the line is to do again', async ({
	signedIn: page,
	host
}) => {
	await page.setViewportSize({ width: 1600, height: 1000 });
	await page.goto(host.companyPath('/bank'));
	await page.locator('#bank-view').selectOption('struck');
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (1)' })).toBeVisible();
	await lineButton(page, 'Rättelse dubbeldragning').click();
	const matches = page.getByTestId('bank-matches');
	await expect(matches).toContainText('Struken: Banken tog tillbaka en dubbeldragning');
	await expectAccessible(page);

	await page.locator('#bank-view').selectOption('done');
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (3)' })).toBeVisible();
	await lineButton(page, 'Bankavgift').click();
	await expect(matches).toContainText('Bokförd från raden');
	await expect(matches.getByRole('link')).toContainText(`${year}-05-06`);
	await matches.getByRole('button', { name: /^Ta tillbaka: Bokförd från raden/ }).click();
	await expect(page.getByText('Taget tillbaka. Raden är att göra igen.')).toBeVisible();
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (2)' })).toBeVisible();

	// The voucher stays in the books, and is now suggested as one that is there.
	const fee = (await vouchersOf(host)).find((one) => one.text === 'Bankavgift');
	expect(fee?.bank_lines ?? []).toHaveLength(0);
	await page.locator('#bank-view').selectOption('todo');
	await lineButton(page, 'Bankavgift').click();
	await expect(page.getByTestId('bank-suggestions')).toContainText(`${year}-05-06 Bankavgift`);
	await page
		.getByTestId('bank-suggestions')
		.getByRole('button', { name: /^Godkänn: Verifikation som finns/ })
		.click();
	await expect(page.getByText('Raden är klar.')).toBeVisible();
	await expect(page.getByTestId('bank-summary')).toContainText('3 rader att göra');
});

test('a search narrows the lines', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/bank'));
	await page.locator('#bank-view').selectOption('all');
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (7)' })).toBeVisible();
	await page.getByLabel('Sök i text, motpart och referens').fill('kortköp');
	await page.keyboard.press('Enter');
	await expect(page.getByRole('heading', { level: 2, name: 'Rader (1)' })).toBeVisible();
	await expect(lineButton(page, 'Kortköp Kontorsmaterial')).toBeVisible();
	await page.getByLabel('Sök i text, motpart och referens').fill('finns inte');
	await page.keyboard.press('Enter');
	await expect(page.getByText('Inga rader matchar.')).toBeVisible();
});

test('the reconciliation says what the difference is made up of', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/bank'));
	await page.getByRole('link', { name: 'Avstämning' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Bankavstämning' })).toBeVisible();
	const told = page.getByTestId('bank-reconciliation');
	// The last day that was read in: the books have 54 350 and the bank 51 402.
	await expect(told).toContainText(`Saldo enligt bokföringen ${year}-06-03`);
	await expect(told).toContainText('54 350,00');
	await expect(told).toContainText(`Saldo enligt banken ${year}-06-03`);
	await expect(told).toContainText('51 402,00');
	await expect(told).toContainText('2 948,00');
	// The rent was entered two days before the first line that was read in,
	// and is a line of the statement: it is on both sides, and not a
	// difference from before the bank was read in.
	const main = page.getByRole('main');
	await expect(main).toContainText('Hos banken men inte i bokföringen (4 rader)');
	await expect(main).not.toContainText('Skillnad före första inlästa raden');
	const bankOnly = page.getByTestId('bank-only');
	await expect(bankOnly.getByRole('row')).toHaveCount(6);
	await expect(bankOnly).not.toContainText('Hyra maj');
	await expect(bankOnly).toContainText('Swish 46700000000');
	await expect(bankOnly).toContainText('Att göra');
	await expect(bankOnly).toContainText('Struken');
	await expect(bankOnly).toContainText('Kortköp Kontorsmaterial');
	await expect(bankOnly).toContainText('−2 948,00');
	await expect(page.getByRole('button', { name: 'PDF' })).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'bank-reconciliation');

	// An earlier day: before June's rows.
	await page.getByLabel('Dag', { exact: true }).fill(`${year}-05-31`);
	await page.keyboard.press('Tab');
	await expect(told).toContainText(`Saldo enligt banken ${year}-05-21`);
	await expect(told).toContainText('56 751,00');
});

test('the pages hold together on a narrow screen and in the dark', async ({
	signedIn: page,
	host
}) => {
	await page.setViewportSize({ width: 390, height: 800 });
	await page.emulateMedia({ colorScheme: 'dark' });
	for (const path of ['/bank', '/bank/import', '/bank/reconciliation']) {
		await page.goto(host.companyPath(path));
		await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
		await expect(page.getByText('Läser in …')).toHaveCount(0);
		await expectAccessible(page);
	}
	await page.goto(host.companyPath('/bank'));
	await expect(
		page.getByTestId('bank-suggestions').or(page.getByText('Inget förslag'))
	).toBeVisible();
	await picture(page, 'bank-lines-narrow-dark');
});

test('the pages are in English for the one who has chosen it', async ({ signedIn: page, host }) => {
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	await page.goto(host.companyPath('/bank'));
	await expect(page.getByTestId('bank-summary')).toContainText('3 lines to do');
	await expect(page.getByRole('heading', { level: 2, name: 'Lines (3)' })).toBeVisible();
	await expect(page.getByRole('tab', { name: 'Not to be entered' })).toBeVisible();
	await page.getByRole('link', { name: 'Read in a statement' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Read in a statement' })).toBeVisible();
	await page.locator('input[type="file"]').setInputFiles(file('may.csv', may));
	await expect(page.locator('[data-finding="bank.nothing-new"]')).toHaveText(
		'All the lines of the file are read in already.'
	);
	await page.goto(host.companyPath('/bank/reconciliation'));
	await expect(page.getByRole('heading', { level: 1, name: 'Bank reconciliation' })).toBeVisible();
	await expect(page.getByTestId('bank-only')).toContainText('Struck out');
});

test('one who only reads sees the pages and nothing to change with them', async ({ page }) => {
	const reader = new BookHost();
	await reader.start('Läsbolaget AB', { role: 'reader' });
	try {
		await page.goto(await reader.loginUrl());
		await expect(page.getByRole('heading', { level: 1, name: 'Läsbolaget AB' })).toBeVisible();
		await page.goto(`${reader.url}${reader.companyPath('/bank')}`);
		await expect(page.getByText('Inget bankkonto är upplagt än.')).toBeVisible();
		await expect(page.getByRole('button', { name: 'Nytt bankkonto' })).toHaveCount(0);
	} finally {
		await reader.stop();
	}
});
