// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Account = { id: string; number: string; reporting_code?: string };
type Filing = { number: number; files: { name: string; sha256: string }[] };
type Statement = { state: string; stopped: boolean; filings: Filing[] };

/* Last year's books, posted through the last day of the year: the share
 * capital, a sale, the rent and goods that were bought. The accounts have
 * no reporting codes yet, and the organisation number is not a real one. */
const year = new Date().getFullYear() - 1;
const days = `${year}-01-01 – ${year}-12-31`;
const id: Record<string, string> = {};

const books = (host: BookHost) => `/companies/${host.company}`;
const statementOf = (host: BookHost) =>
	host.api<Statement>('GET', `${books(host)}/sru/years/${year}`);

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['2081', 'Aktiekapital', 'equity'],
		['3001', 'Försäljning inom Sverige, 25 % moms', 'income'],
		['4010', 'Inköp material och varor', 'expense'],
		['5010', 'Lokalhyra', 'expense']
	] as const)
		id[number] = (
			await host.api<{ id: string }>('POST', `${books(host)}/accounts`, { number, name, type })
		).id;
	for (const [date, text, debit, credit, amount] of [
		[`${year}-01-02`, 'Aktiekapital', '1930', '2081', '25000.00'],
		[`${year}-03-10`, 'Försäljning', '1930', '3001', '1000.00'],
		[`${year}-04-10`, 'Hyra', '5010', '1930', '400.60'],
		[`${year}-05-10`, 'Varor', '4010', '1930', '200.00']
	])
		await host.api('POST', `${books(host)}/vouchers`, {
			date,
			text,
			lines: [
				{ account: id[debit], amount },
				{ account: id[credit], amount: `-${amount}` }
			]
		});
	await host.api('POST', `${books(host)}/fiscal-years`, {
		start: `${year}-01-01`,
		end: `${year}-12-31`
	});
	const plan = await host.api<{ etag: string }>(
		'GET',
		`${books(host)}/lock/plan?date=${year}-12-31`
	);
	await host.api('POST', `${books(host)}/lock`, { date: `${year}-12-31`, plan_etag: plan.etag });

	// Who the files are from: the address is with what the invoices say.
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
			address: { street: 'Storgatan 1', postal_code: '111 22', city: 'Stockholm' }
		})
	});
	expect(saved.status, await saved.text()).toBe(200);
});

/* The tests of this file follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

test('the reporting codes that are suggested are looked at and accepted', async ({
	signedIn: page,
	host
}) => {
	await page.getByRole('link', { name: 'Deklaration', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Deklaration' })).toBeVisible();
	const years = page.getByRole('table', { name: 'Räkenskapsår, senaste först' });
	await expect(years.getByRole('row').filter({ hasText: days })).toContainText(`INK2R-${year}P4`);
	await expect(years.getByRole('row').filter({ hasText: days })).toContainText('Inga filer gjorda');
	await expect(
		page.getByText('5 konton har en annan redovisningskod än den som föreslås, eller ingen.')
	).toBeVisible();
	await expectAccessible(page);

	await page.getByRole('link', { name: 'Granska förslagen' }).click();
	await expect(
		page.getByRole('heading', { level: 1, name: 'Redovisningskoder för kontona' })
	).toBeVisible();
	const table = page.getByRole('table', { name: /Konton där förslaget skiljer sig/ });
	await expect(table.getByRole('row')).toHaveCount(6);
	await expect(table.getByRole('row').filter({ hasText: '1930' })).toContainText('7281');
	await expect(table.getByRole('row').filter({ hasText: '5010' })).toContainText('7513');

	// What the number does not settle says why, and is not chosen beforehand.
	const goods = table.getByRole('row').filter({ hasText: '4010' });
	await expect(goods).toContainText('7512');
	await expect(goods).toContainText('Att granska');
	await expect(goods).toContainText('handelsvaror');
	await expect(goods.getByRole('checkbox')).not.toBeChecked();
	await expect(
		table.getByRole('row').filter({ hasText: '1930' }).getByRole('checkbox')
	).toBeChecked();
	await expect(page.getByRole('button', { name: 'Godkänn 4 förslag' })).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'sru-codes');

	await goods.getByRole('checkbox').check();
	await page.getByRole('button', { name: 'Godkänn 5 förslag' }).click();
	await expect(page.getByText('5 konton fick sina redovisningskoder.')).toBeVisible();
	await expect(
		page.getByText('Kontona har redan de redovisningskoder som föreslås.')
	).toBeVisible();
	const accounts = (await host.api<{ items: Account[] }>('GET', `${books(host)}/accounts`)).items;
	expect(
		Object.fromEntries(accounts.map((account) => [account.number, account.reporting_code]))
	).toEqual({ '1930': '7281', '2081': '7301', '3001': '7410', '4010': '7512', '5010': '7513' });
});

test('what is in the way of the files is said, and put right in the settings', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/sru'));
	await page.getByRole('link', { name: days }).click();
	await expect(
		page.getByRole('heading', { level: 1, name: `Räkenskapsschema ${days}` })
	).toBeVisible();
	const stops = page.getByRole('note').filter({ hasText: 'Hindrar filerna' });
	await expect(stops).toContainText('Organisationsnumret saknas eller är fel.');
	await expect(page.getByRole('button', { name: 'Gör filerna …' })).toHaveCount(0);
	expect((await statementOf(host)).stopped).toBe(true);
	await expectAccessible(page);

	await page.goto(host.companyPath('/settings'));
	const form = page.getByLabel('Företagsform');
	await expect(form).toHaveValue('limited-company');
	await expect(form.getByRole('option')).toHaveText([
		'Annan eller inte vald',
		'Aktiebolag',
		'Enskild firma'
	]);
	await page.getByLabel('Organisationsnummer').fill('556000-0175');
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(page.getByText('Inställningarna är sparade.')).toBeVisible();
	expect((await statementOf(host)).stopped).toBe(false);
});

test('the rows are shown with their accounts, and the files are made of them', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath(`/sru/${year}`));
	const rows = page.getByRole('table', { name: `Blankettens fält för ${days}` });
	const cash = rows.locator('tr[data-field="7281"]');
	await expect(cash).toContainText('25 399,40');
	await expect(cash.getByRole('cell').last()).toHaveText('25 399');
	await expect(rows.locator('tr[data-field="7410"]')).toContainText('1 000');
	await expect(rows.locator('tr[data-field="7513"]').getByRole('cell').last()).toHaveText('400');
	await expect(rows.locator('tr[data-account="1930"]')).toContainText('Företagskonto');
	// A field that nothing is in is shown when it is asked for.
	await expect(rows.locator('tr[data-field="7201"]')).toHaveCount(0);
	await page.getByRole('checkbox', { name: 'Visa tomma fält' }).check();
	await expect(rows.locator('tr[data-field="7201"]')).toBeVisible();
	await page.getByRole('checkbox', { name: 'Visa tomma fält' }).uncheck();
	await page.getByRole('checkbox', { name: 'Visa konton' }).uncheck();
	await expect(rows.locator('tr[data-account="1930"]')).toHaveCount(0);
	await page.getByRole('checkbox', { name: 'Visa konton' }).check();
	// The result of the year was not moved to equity: it is said, and stops nothing.
	await expect(page.getByRole('region', { name: 'Att se över' })).toContainText(
		'Årets resultat är inte omfört till eget kapital.'
	);
	await expectAccessible(page);
	await picture(page, 'sru-statement');

	await page.getByRole('button', { name: 'Gör filerna …' }).click();
	const dialog = page.getByRole('dialog', { name: `Göra filerna för ${days}?` });
	await expect(dialog).toContainText(`INK2R-${year}P4`);
	await expect(dialog).toContainText('Ingenting skickas till Skatteverket.');
	await expectAccessible(page);
	await picture(page, 'sru-confirm');
	expect((await statementOf(host)).filings).toHaveLength(0);

	await dialog.getByRole('button', { name: 'Gör filerna', exact: true }).press('Enter');
	const done = page.getByRole('status').filter({ hasText: 'Filerna är gjorda (nr 1)' });
	await expect(done).toBeFocused();
	await expect(done).toContainText('Deklarationen är inte lämnad än.');
	await expect(done).toContainText('INK2S');
	await expectAccessible(page);
	await picture(page, 'sru-made');

	const made = (await statementOf(host)).filings[0];
	for (const [name, has] of [
		[
			'BLANKETTER.SRU',
			[`#BLANKETT INK2R-${year}P4`, '#UPPGIFT 7281 25399', '#IDENTITET 165560000175']
		],
		['INFO.SRU', ['#ORGNR 165560000175', '#POSTORT Stockholm']]
	] as const) {
		const downloading = page.waitForEvent('download');
		await done.getByRole('link', { name }).click();
		const download = await downloading;
		expect(download.suggestedFilename()).toBe(name);
		const file = readFileSync(await download.path());
		expect(createHash('sha256').update(file).digest('hex')).toBe(
			made.files.find((one) => one.name === name)!.sha256
		);
		for (const text of has) expect(file.toString('latin1')).toContain(text);
	}

	await expect(
		page.getByText('Filerna är gjorda och bokföringen har inte ändrats sedan dess.')
	).toBeVisible();
	const filings = page.getByRole('table', { name: 'Filer som har gjorts för räkenskapsåret' });
	await expect(filings.getByRole('row')).toHaveCount(2);
	await expect(
		filings.getByRole('link', { name: 'Hämta BLANKETTER.SRU från filerna nr 1' })
	).toBeVisible();
	expect((await statementOf(host)).state).toBe('filed');

	await page.getByRole('link', { name: 'Till deklarationen' }).click();
	await expect(
		page
			.getByRole('table', { name: 'Räkenskapsår, senaste först' })
			.getByRole('row')
			.filter({ hasText: days })
	).toContainText('Filer gjorda');
});
