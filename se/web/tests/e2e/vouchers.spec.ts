// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Voucher = {
	id: string;
	date: string;
	text: string;
	posted: boolean;
	voucher?: string;
	lines: { account_number: string; amount: string; foreign_amount?: string; text?: string }[];
};

const accounts: Record<string, string> = {};

function today(): string {
	const now = new Date();
	const pad = (value: number) => String(value).padStart(2, '0');
	return `${now.getFullYear()}-${pad(now.getMonth() + 1)}-${pad(now.getDate())}`;
}

async function vouchersOf(host: BookHost, query = ''): Promise<Voucher[]> {
	const page = await host.api<{ items: Voucher[] }>(
		'GET',
		`/companies/${host.company}/vouchers?limit=1000${query}`
	);
	return page.items;
}

async function enter(
	host: BookHost,
	date: string,
	text: string,
	amount: string,
	debit = '5010',
	credit = '1930'
) {
	return host.api<Voucher>('POST', `/companies/${host.company}/vouchers`, {
		date,
		text,
		lines: [
			{ account: accounts[debit], amount },
			{ account: accounts[credit], amount: `-${amount}` }
		]
	});
}

test.beforeAll(async ({ host }) => {
	for (const [number, name, type, currency] of [
		['1930', 'Företagskonto', 'bank', ''],
		['1940', 'Eurokonto', 'bank', 'EUR'],
		['2641', 'Ingående moms', 'asset', ''],
		['3001', 'Försäljning', 'income', ''],
		['5010', 'Lokalhyra', 'expense', '']
	]) {
		const made = await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
			number,
			name,
			type,
			...(currency ? { currency } : {})
		});
		accounts[number] = made.id;
	}
	// A posted month, long ago, for the tests of what is locked.
	await enter(host, '2025-01-15', 'Hyra januari 2025', '9000.00');
	const plan = await host.api<{ etag: string }>(
		'GET',
		`/companies/${host.company}/lock/plan?date=2025-01-31`
	);
	await host.api('POST', `/companies/${host.company}/lock`, {
		date: '2025-01-31',
		plan_etag: plan.etag
	});
});

const field = (page: Page, column: string, row: number) =>
	page.getByRole(column === 'Konto' ? 'combobox' : 'textbox', { name: `${column} Rad ${row}` });

async function openNew(page: Page, host: BookHost) {
	await page.goto(host.companyPath('/vouchers/new'));
	await expect(page.getByRole('heading', { level: 1, name: 'Ny verifikation' })).toBeVisible();
	// Start from nothing, whatever an earlier test left in the browser.
	await page.evaluate(() => sessionStorage.clear());
	await page.reload();
	await expect(page.getByLabel('Datum *')).toBeFocused();
}

test('vouchers are entered one after another with the keyboard alone', async ({
	signedIn: page,
	host
}) => {
	await openNew(page, host);
	const date = `${today().slice(0, 8)}15`;

	// The first: every field in turn, with Enter.
	await page.keyboard.type('15');
	await page.keyboard.press('Enter');
	await expect(page.getByLabel('Datum *')).toHaveValue(date);
	await expect(page.getByLabel('Serie')).toBeFocused();
	await page.keyboard.press('Enter');
	await page.keyboard.type('Hyra januari');
	await page.keyboard.press('Enter');
	await expect(field(page, 'Konto', 1)).toBeFocused();
	await page.keyboard.type('5010');
	await expect(page.getByRole('option', { name: /5010 Lokalhyra/ })).toBeVisible();
	await page.keyboard.press('Enter');
	await expect(page.getByRole('cell', { name: 'Lokalhyra' })).toBeVisible();
	await expect(field(page, 'Debet', 1)).toBeFocused();
	await page.keyboard.type('12 000,50');
	await page.keyboard.press('Enter');
	await page.keyboard.press('Enter');
	await expect(field(page, 'Radtext', 1)).toBeFocused();
	await page.keyboard.press('Enter');
	await expect(field(page, 'Konto', 2)).toBeFocused();
	// A part of the number is enough when one account matches first.
	await page.keyboard.type('193');
	await page.keyboard.press('Enter');
	await expect(field(page, 'Debet', 2)).toBeFocused();
	await expect(page.getByTestId('difference')).toHaveText('Differens 12 000,50: debet är större.');
	await page.keyboard.press('Enter');
	await expect(field(page, 'Kredit', 2)).toBeFocused();
	// What is left to balance.
	await page.keyboard.press('=');
	await expect(field(page, 'Kredit', 2)).toHaveValue('12000,50');
	await expect(page.getByTestId('difference')).toHaveText('Debet och kredit är lika.');
	await page.keyboard.press('Enter');
	await page.keyboard.press('Enter');
	// The empty account cell of the last line: Enter saves.
	await expect(field(page, 'Konto', 3)).toBeFocused();
	await page.keyboard.press('Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();

	// The next one is begun: the same date, empty lines, the focus on the date.
	await expect(page.getByLabel('Datum *')).toBeFocused();
	await expect(page.getByLabel('Datum *')).toHaveValue(date);
	await expect(field(page, 'Konto', 1)).toHaveValue('');
	await expect(page.getByLabel('Text', { exact: true })).toHaveValue('');

	// The second: an account by a part of its name, the arrows between the
	// lines, a line added and one removed, and Ctrl+Enter to save.
	await page.keyboard.press('+');
	await page.keyboard.press('Tab');
	const next = await page.getByLabel('Datum *').inputValue();
	expect(next > date).toBe(true);
	await page.keyboard.press('Tab');
	await page.keyboard.type('Försäljning');
	await page.keyboard.press('Tab');
	await page.keyboard.type('företag');
	await expect(page.getByRole('option', { name: /1930 Företagskonto/ })).toBeVisible();
	await page.keyboard.press('Tab');
	await expect(field(page, 'Konto', 1)).toHaveValue('1930');
	await page.keyboard.type('2500');
	await page.keyboard.press('ArrowDown');
	await expect(field(page, 'Debet', 2)).toBeFocused();
	await page.keyboard.press('ArrowUp');
	await expect(field(page, 'Debet', 1)).toBeFocused();
	await page.keyboard.press('Alt+Insert');
	await expect(field(page, 'Konto', 2)).toBeFocused();
	// One more line than before: the new one, between the first and the empty last.
	await expect(field(page, 'Konto', 3)).toBeVisible();
	await page.keyboard.type('2641');
	await page.keyboard.press('Control+Delete');
	await expect(field(page, 'Konto', 3)).toHaveCount(0);
	await expect(field(page, 'Konto', 2)).toBeFocused();
	await page.keyboard.type('3001');
	await page.keyboard.press('Enter');
	await page.keyboard.press('Enter');
	await page.keyboard.type('2500');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.').last()).toBeVisible();
	await expect(page.getByLabel('Datum *')).toHaveValue(next);

	// What the books now hold.
	const saved = (await vouchersOf(host, `&from=${date}`)).filter((voucher) => !voucher.posted);
	const rent = saved.find((voucher) => voucher.text === 'Hyra januari');
	expect(rent?.date).toBe(date);
	expect(rent?.lines.map((line) => [line.account_number, line.amount])).toEqual([
		['5010', '12000.50'],
		['1930', '-12000.50']
	]);
	const sale = saved.find((voucher) => voucher.text === 'Försäljning');
	expect(sale?.date).toBe(next);
	expect(sale?.lines.map((line) => [line.account_number, line.amount])).toEqual([
		['1930', '2500.00'],
		['3001', '-2500.00']
	]);
});

test('what is wrong with a voucher is said all at once, and where', async ({
	signedIn: page,
	host
}) => {
	await openNew(page, host);
	await expectAccessible(page);

	// Nothing written: there is no voucher to save.
	await page.keyboard.press('Control+Enter');
	const problems = page.getByRole('alert');
	await expect(problems).toContainText('En verifikation behöver minst två rader.');
	await expect(field(page, 'Konto', 1)).toBeFocused();

	// A date that is none, a line without an account, one with both sides,
	// and an account that does not exist.
	await page.getByLabel('Datum *').fill('2026-02-30');
	await field(page, 'Debet', 1).fill('100');
	await field(page, 'Konto', 2).fill('1930');
	await field(page, 'Debet', 2).fill('5');
	await field(page, 'Kredit', 2).fill('5');
	await field(page, 'Konto', 3).fill('9999');
	await field(page, 'Kredit', 3).fill('abc');
	await page.keyboard.press('Control+Enter');
	await expect(problems).toContainText('Datumet är inte ett datum.');
	await expect(problems).toContainText('Rad 1: Raden saknar konto.');
	await expect(problems).toContainText('Rad 2: Raden har belopp i både debet och kredit.');
	await expect(problems).toContainText('Rad 3: Raden saknar konto.');
	await expect(problems).toContainText('Rad 3: Beloppet ska vara ett tal större än noll.');
	// The first field that is wrong has the focus, and each one says so.
	await expect(page.getByLabel('Datum *')).toBeFocused();
	await expect(page.getByLabel('Datum *')).toHaveAttribute('aria-invalid', 'true');
	await expect(field(page, 'Konto', 1)).toHaveAttribute('aria-invalid', 'true');
	await expect(field(page, 'Kredit', 2)).toHaveAttribute('aria-invalid', 'true');
	await expectAccessible(page);
	await picture(page, 'voucher-problems-sv-light');

	// Put right field by field; what was wrong with a field goes when it is written in.
	await page.getByLabel('Datum *').fill(today());
	await expect(page.getByLabel('Datum *')).not.toHaveAttribute('aria-invalid', 'true');
	await field(page, 'Konto', 1).fill('5010');
	await field(page, 'Debet', 2).fill('');
	await field(page, 'Kredit', 2).fill('90');
	await field(page, 'Konto', 3).fill('');
	await field(page, 'Kredit', 3).fill('');
	await field(page, 'Radtext', 3).focus();
	// Not equal: the difference is shown, and the voucher is not saved.
	await expect(page.getByTestId('difference')).toHaveText('Differens 10,00: debet är större.');
	await expect(page.getByRole('status').filter({ hasText: 'Differens' })).toHaveText(
		'Differens 10,00: debet är större.'
	);
	await page.keyboard.press('Control+Enter');
	await expect(problems).toContainText('Debet och kredit är inte lika.');
	await field(page, 'Kredit', 2).fill('100');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();
});

test('a date in a posted period is warned about at once', async ({ signedIn: page, host }) => {
	await openNew(page, host);
	await page.getByLabel('Datum *').fill('2025-01-20');
	await page.keyboard.press('Tab');
	await expect(
		page.getByText('Datumet ligger i en period som redan är bokförd (till och med 2025-01-31).')
	).toBeVisible();
	await field(page, 'Konto', 1).fill('5010');
	await field(page, 'Debet', 1).fill('1');
	await field(page, 'Konto', 2).fill('1930');
	await field(page, 'Kredit', 2).fill('1');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByRole('alert')).toContainText(
		'Datumet ligger i en period som redan är bokförd.'
	);
	await expect(page.getByLabel('Datum *')).toBeFocused();
	// The day after the lock is free.
	await page.getByLabel('Datum *').fill('2025-02-01');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();

	// A posted voucher is shown as it stands.
	const posted = (await vouchersOf(host, '&posted=true'))[0];
	await page.goto(host.companyPath(`/vouchers/${posted.id}`));
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikation A 1' })).toBeVisible();
	await expect(
		page.getByText('En bokförd verifikation kan inte ändras, bara rättas.')
	).toBeVisible();
	await expect(page.getByRole('textbox')).toHaveCount(0);
	await expect(page.getByRole('row').filter({ hasText: 'Lokalhyra' })).toContainText('9 000,00');
	await expectAccessible(page);
});

test('an account in another currency asks for the amount there', async ({
	signedIn: page,
	host
}) => {
	await openNew(page, host);
	await page.getByLabel('Text', { exact: true }).fill('Växling');
	await expect(page.getByRole('columnheader', { name: 'I kontots valuta' })).toHaveCount(0);
	await field(page, 'Konto', 1).fill('1940');
	await field(page, 'Debet', 1).fill('1150');
	await expect(page.getByRole('columnheader', { name: 'I kontots valuta' })).toBeVisible();
	await expect(page.getByRole('cell', { name: 'Eurokonto (EUR)' })).toBeVisible();
	await field(page, 'Konto', 2).fill('1930');
	await field(page, 'Kredit', 2).fill('1150');
	// Only the line on the account in another currency takes it.
	await expect(field(page, 'I kontots valuta', 2)).toBeDisabled();
	await page.keyboard.press('Control+Enter');
	await expect(page.getByRole('alert')).toContainText('Rad 1: Beloppet i kontots valuta saknas.');
	await expect(field(page, 'I kontots valuta', 1)).toBeFocused();
	await page.keyboard.type('100');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();

	const saved = (await vouchersOf(host)).find((voucher) => voucher.text === 'Växling');
	expect(
		saved?.lines.map((line) => [line.account_number, line.amount, line.foreign_amount])
	).toEqual([
		['1940', '1150.00', '100.00'],
		['1930', '-1150.00', undefined]
	]);

	// Opened again, the amount there is still with it, and stays through a change.
	await page.goto(host.companyPath(`/vouchers/${saved!.id}`));
	await expect(field(page, 'I kontots valuta', 1)).toHaveValue('100,00');
	await page.getByLabel('Text', { exact: true }).fill('Växling till euro');
	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Ändringen sparades.')).toBeVisible();
	const changed = (await vouchersOf(host)).find((voucher) => voucher.id === saved!.id);
	expect(changed?.text).toBe('Växling till euro');
	expect(changed?.lines[0].foreign_amount).toBe('100.00');
});

test('a voucher that is not posted is changed and removed', async ({ signedIn: page, host }) => {
	const made = await enter(host, today(), 'Att ändra', '300.00');
	await page.goto(host.companyPath('/vouchers'));
	await page.getByRole('link', { name: `Öppna ${today()} Att ändra` }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Ändra verifikation' })).toBeVisible();
	await expect(field(page, 'Konto', 1)).toHaveValue('5010');
	await expect(field(page, 'Debet', 1)).toHaveValue('300,00');
	await expectAccessible(page);

	await field(page, 'Debet', 1).fill('350');
	await field(page, 'Kredit', 2).fill('350');
	await field(page, 'Radtext', 1).fill('Rättat belopp');
	await page.getByRole('button', { name: 'Spara verifikationen' }).click();
	await expect(page.getByText('Ändringen sparades.')).toBeVisible();
	await expect(page).toHaveURL(host.companyPath('/vouchers'));
	const changed = (await vouchersOf(host)).find((voucher) => voucher.id === made.id);
	expect(changed?.lines.map((line) => [line.amount, line.text])).toEqual([
		['350.00', 'Rättat belopp'],
		['-350.00', undefined]
	]);

	// Changed by someone else while it is open here: not written over.
	await page.getByRole('link', { name: `Öppna ${today()} Att ändra` }).click();
	await expect(field(page, 'Debet', 1)).toHaveValue('350,00');
	const current = await host.api<{ etag: string }>(
		'GET',
		`/companies/${host.company}/vouchers/${made.id}`
	);
	const response = await fetch(`${host.url}/api/v1/companies/${host.company}/vouchers/${made.id}`, {
		method: 'PUT',
		headers: {
			Authorization: `Bearer ${host.token}`,
			'Content-Type': 'application/json',
			'If-Match': `"${current.etag}"`
		},
		body: JSON.stringify({
			date: today(),
			text: 'Någon annans',
			lines: [
				{ account: accounts['5010'], amount: '1.00' },
				{ account: accounts['1930'], amount: '-1.00' }
			]
		})
	});
	expect(response.status).toBe(200);
	await page.getByLabel('Text', { exact: true }).fill('Min ändring');
	await page.keyboard.press('Control+Enter');
	// Who it was is said when the server has told: here it is the same user,
	// through the API.
	await expect(page.getByRole('alert')).toContainText('har ändrat verifikationen');
	await expect(page.getByRole('alert')).toContainText('Min ändring');
	expect((await vouchersOf(host)).find((voucher) => voucher.id === made.id)?.text).toBe(
		'Någon annans'
	);

	// Removed, after being asked.
	await page.reload();
	await page.getByRole('button', { name: 'Ta bort verifikationen' }).click();
	const dialog = page.getByRole('dialog', { name: 'Ta bort verifikationen?' });
	await expect(dialog).toBeVisible();
	await dialog.getByRole('button', { name: 'Ta bort' }).click();
	await expect(page.getByText('Verifikationen togs bort.')).toBeVisible();
	await expect(page).toHaveURL(host.companyPath('/vouchers'));
	expect((await vouchersOf(host)).some((voucher) => voucher.id === made.id)).toBe(false);
});

test('what is being written survives the page being loaded again', async ({
	signedIn: page,
	host
}) => {
	await openNew(page, host);
	await page.getByLabel('Text', { exact: true }).fill('Halvfärdig');
	await field(page, 'Konto', 1).fill('5010');
	await field(page, 'Debet', 1).fill('777');
	await field(page, 'Radtext', 1).focus();
	await page.reload();
	await expect(page.getByText('Det du hade påbörjat finns kvar.')).toBeVisible();
	await expect(page.getByLabel('Text', { exact: true })).toHaveValue('Halvfärdig');
	await expect(field(page, 'Konto', 1)).toHaveValue('5010');
	await expect(field(page, 'Debet', 1)).toHaveValue('777');
	await expect(page.getByRole('cell', { name: 'Lokalhyra' })).toBeVisible();

	await page.getByRole('button', { name: 'Töm' }).click();
	await expect(page.getByLabel('Text', { exact: true })).toHaveValue('');
	await expect(field(page, 'Debet', 1)).toHaveValue('');
	await page.reload();
	await expect(page.getByText('Det du hade påbörjat finns kvar.')).toHaveCount(0);
});

test('the list of accounts in the account field', async ({ signedIn: page, host }) => {
	await openNew(page, host);
	const account = field(page, 'Konto', 1);
	await account.focus();
	// Opened on its own, it shows the accounts that take entries, in order.
	await page.keyboard.press('Alt+ArrowDown');
	const options = page.getByRole('listbox', { name: 'Konto Rad 1' }).getByRole('option');
	await expect(options).toHaveText([
		/1930\s*Företagskonto/,
		/1940\s*Eurokonto\s*EUR/,
		/2641\s*Ingående moms/,
		/3001\s*Försäljning/,
		/5010\s*Lokalhyra/
	]);
	await expect(account).toHaveAttribute('aria-expanded', 'true');
	await expectAccessible(page);
	await picture(page, 'voucher-new-sv-light');
	// The arrows point into the list; the focus stays in the field.
	await page.keyboard.press('ArrowDown');
	await page.keyboard.press('ArrowDown');
	await expect(page.getByRole('option', { name: /2641/ })).toHaveAttribute('aria-selected', 'true');
	await expect(account).toBeFocused();
	await page.keyboard.press('Escape');
	await expect(account).toHaveAttribute('aria-expanded', 'false');
	await expect(account).toHaveValue('');

	// Numbers before names; nothing that matches says so.
	await page.keyboard.type('19');
	await expect(options).toHaveText([/1930/, /1940/]);
	await account.fill('konto');
	await expect(options).toHaveText([/1930\s*Företagskonto/, /1940\s*Eurokonto/]);
	await account.fill('zzz');
	await expect(options).toHaveText(['Inget konto matchar.']);
	// Left like that, it is no account.
	await page.keyboard.press('Tab');
	await expect(page.getByRole('cell', { name: 'Lokalhyra' })).toHaveCount(0);
	// With the pointer too.
	await account.fill('50');
	await page.getByRole('option', { name: /5010/ }).click();
	await expect(account).toHaveValue('5010');
	await expect(account).toBeFocused();
	await expect(page.getByRole('cell', { name: 'Lokalhyra' })).toBeVisible();
});
