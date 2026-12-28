// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { randomUUID } from 'node:crypto';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Account = {
	id: string;
	number: string;
	name: string;
	hidden: boolean;
	left_chart?: string;
	replaced_by?: string;
};
type Company = {
	chart_template?: string;
	chart_editions?: { from: string; chart_template: string }[];
};

/* A company with the basic accounts of BAS 2019, as one that moved here
 * with an older chart has: something stands on an account that the newer
 * chart does not have (1580), a cost is on another such account (6410), and
 * the company has one account of its own that nothing is entered on. */
const year = new Date().getFullYear();
const id: Record<string, string> = {};

const books = (host: BookHost) => `/companies/${host.company}`;
const accountsOf = async (host: BookHost) =>
	(await host.api<{ items: Account[] }>('GET', `${books(host)}/accounts`)).items;

test.beforeAll(async ({ host }) => {
	// Reading a chart in takes a key, which host.api does not send.
	const read = await fetch(`${host.url}/api/v1${books(host)}/chart`, {
		method: 'POST',
		headers: {
			Authorization: `Bearer ${host.token}`,
			'Content-Type': 'application/json',
			'Idempotency-Key': randomUUID()
		},
		body: JSON.stringify({ template: 'bas-2019-k2' })
	});
	expect(read.status, await read.text()).toBe(201);
	await host.api('POST', `${books(host)}/accounts`, {
		number: '1935',
		name: 'Sparkonto hos en annan bank',
		type: 'bank'
	});
	for (const account of await accountsOf(host)) id[account.number] = account.id;
	for (const [text, debit, credit, amount] of [
		['Aktiekapital', '1930', '2081', '25000.00'],
		['Kortköp som banken inte har betalat ut', '1580', '1930', '500.00'],
		['Styrelsearvode', '6410', '1930', '300.00']
	])
		await host.api('POST', `${books(host)}/vouchers`, {
			date: `${year}-01-02`,
			text,
			lines: [
				{ account: id[debit], amount },
				{ account: id[credit], amount: `-${amount}` }
			]
		});
});

/* The tests of this file follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

let day = '';

test('what the change would do is shown first, group by group', async ({ signedIn: page }) => {
	await page.getByRole('link', { name: 'Kontoplan', exact: true }).click();
	await page.getByRole('link', { name: 'Uppdatera kontoplanen' }).click();
	await expect(
		page.getByRole('heading', { level: 1, name: 'Uppdatera kontoplanen' })
	).toBeVisible();

	// A newer chart is chosen beforehand, and the year that comes.
	await expect(page.locator('#edition-bas-2026-ab-k2')).toBeChecked();
	const next = page.getByRole('radio', { name: /nästa räkenskapsår/ });
	await expect(next).toBeChecked();
	day = await next.inputValue();
	expect(day).toMatch(/^\d{4}-01-01$/);
	await expectAccessible(page);

	await page.getByRole('button', { name: 'Visa vad som ändras' }).click();
	const heading = page.getByTestId('plan-heading');
	await expect(heading).toContainText(`från ${day}`);
	await expect(heading).toBeFocused();

	await expect(page.getByRole('heading', { level: 3, name: 'Nya konton' })).toBeVisible();
	await expect(page.getByText(/^\d+ konton läggs till\.$/)).toBeVisible();

	// A name that is another one is taken unless somebody says no; the
	// number in front of a name is asked about once for all of them.
	const names = page.getByRole('table', { name: 'Konton som har ett annat namn i kontoplanen' });
	const account = names.getByRole('row').filter({ hasText: 'Företagskonto/checkkonto' });
	await expect(account).toContainText('1930');
	await expect(account.getByRole('checkbox')).toBeChecked();
	await expect(
		page.getByLabel(/Ta bort numret som står först i namnet på \d+ konton/)
	).toBeChecked();

	// An account with vouchers has another type in the chart, and keeps its own.
	const types = page.getByRole('table', { name: 'Konton som har en annan kontotyp i kontoplanen' });
	await expect(types.getByRole('row').filter({ hasText: '2081' })).toContainText('Behålls');

	// What is gone and has vouchers: what stands on it, and what is suggested.
	const gone = page.getByRole('table', {
		name: 'Konton med verifikationer som inte finns i den nya kontoplanen'
	});
	await expect(gone.getByRole('row')).toHaveCount(3);
	const cards = gone.getByRole('row').filter({ hasText: '1580' });
	await expect(cards).toContainText('Fordringar för kontokort och kuponger');
	await expect(cards).toContainText('500,00');
	await expect(cards).toContainText('Förslag: 1686 Fordringar för kontokort och kuponger');
	await expect(cards.getByRole('combobox')).toHaveValue('');
	const fees = gone.getByRole('row').filter({ hasText: '6410' });
	await expect(fees).toContainText('Förslag: 7240 Styrelsearvoden');
	await expect(fees).toContainText('Kontot har flyttat till ett annat nummer.');

	await expect(page.getByText(/^\d+ konton utan verifikationer döljs\.$/)).toBeVisible();
	await expect(
		page.getByText('1 konto finns i ingen av kontoplanerna. Det lämnas som det är.')
	).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'chart-edition');

	// The accounts that are added are there to look at.
	await page.locator('details[data-group="added"] summary').click();
	await expect(
		page
			.getByRole('table', { name: 'Konton som läggs till' })
			.getByRole('row')
			.filter({ hasText: '1686' })
	).toContainText('Fordringar för kontokort och kuponger');
});

test('a replacement that cannot be one is said, and stops the change', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/accounts/edition'));
	await page.getByRole('button', { name: 'Visa vad som ändras' }).click();
	const gone = page.getByRole('table', {
		name: 'Konton med verifikationer som inte finns i den nya kontoplanen'
	});
	const cards = gone.getByRole('row').filter({ hasText: '1580' });
	const update = page.getByRole('button', { name: 'Uppdatera kontoplanen' });
	await expect(update).toBeEnabled();

	await cards.getByRole('combobox').fill('9999');
	await expect(cards).toContainText('Det finns inget sådant konto efter bytet');
	await expect(update).toBeDisabled();
	await expect(page.getByText('Rätta ersättarna som är markerade ovan först.')).toBeVisible();
	await expectAccessible(page);

	await cards.getByRole('combobox').fill('1580');
	await expect(cards).toContainText('Kontot kan inte ersätta sig självt.');

	// An account of the company's that stays is one that can be chosen.
	await cards.getByRole('combobox').fill('1930');
	await expect(cards).toContainText('1930 Företagskonto/checkkonto/affärskonto');
	await expect(update).toBeEnabled();

	// Nothing has been changed by looking.
	const accounts = await accountsOf(host);
	expect(accounts.some((account) => account.number === '1686')).toBe(false);
	expect(accounts.find((account) => account.number === '1580')?.left_chart).toBeUndefined();
});

test('the change is made as it was looked at', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/accounts/edition'));
	await page.getByRole('button', { name: 'Visa vad som ändras' }).click();
	const names = page.getByRole('table', { name: 'Konton som har ett annat namn i kontoplanen' });
	const gone = page.getByRole('table', {
		name: 'Konton med verifikationer som inte finns i den nya kontoplanen'
	});

	// The bank account keeps the name that the company knows it by.
	await names
		.getByRole('row')
		.filter({ hasText: 'Företagskonto/checkkonto' })
		.getByRole('checkbox')
		.uncheck();
	// The suggestions are taken, each by somebody.
	await page.getByRole('button', { name: /^Använd förslaget för 1580/ }).click();
	await expect(gone.getByRole('row').filter({ hasText: '1580' }).getByRole('combobox')).toHaveValue(
		'1686'
	);
	await page.getByRole('button', { name: /^Använd förslaget för 6410/ }).click();
	await page.getByLabel('Dölj det egna konto som saknar verifikationer').check();

	await page.getByRole('button', { name: 'Uppdatera kontoplanen' }).click();
	const dialog = page.getByRole('dialog', { name: 'Uppdatera kontoplanen?' });
	await expect(dialog).toContainText(`från ${day}`);
	await expect(dialog).toContainText('Ett byte kan inte ångras');
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Uppdatera kontoplanen' }).click();

	const told = page.getByRole('heading', { level: 2, name: 'Kontoplanen är uppdaterad' });
	await expect(told).toBeVisible({ timeout: 30_000 });
	await expect(told).toBeFocused();
	await expect(page.getByText(/^Nya konton: \d+$/)).toBeVisible();
	await expect(page.getByText(/^Märkta som utgångna: \d+$/)).toBeVisible();
	await expect(page.getByRole('link', { name: 'Visa verifikationen' })).toBeVisible();
	await expectAccessible(page);

	// What was chosen, and nothing else.
	const company = await host.api<Company>('GET', books(host));
	expect(company.chart_template).toBe('bas-2019-k2');
	expect(company.chart_editions).toEqual([{ from: day, chart_template: 'bas-2026-ab-k2' }]);
	const accounts = Object.fromEntries(
		(await accountsOf(host)).map((account) => [account.number, account])
	);
	expect(accounts['1930'].name).toBe('1930 Företagskonto/checkkonto/affärskonto');
	expect(accounts['1220'].name).toBe('Inventarier, verktyg och installationer');
	expect(accounts['5010'].name).toBe('Lokalhyra');
	// A number that the new chart leaves free keeps the company's name for it.
	expect(accounts['1240'].name).toBe('Bilar och andra transportmedel');
	expect(accounts['1580'].left_chart).toBe(day);
	expect(accounts['1580'].replaced_by).toBe(accounts['1686'].id);
	expect(accounts['6410'].replaced_by).toBe(accounts['7240'].id);
	expect(accounts['1935'].hidden).toBe(true);

	// The voucher that moved what stood on the account.
	await page.getByRole('link', { name: 'Visa verifikationen' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
	await expect(page.getByLabel('Datum *')).toHaveValue(day);
	await expect(page.getByRole('textbox', { name: 'Kredit Rad 1' })).toHaveValue('500,00');
});

test('an account says that it left the chart, and what took its place', async ({
	signedIn: page
}) => {
	await page.getByRole('link', { name: 'Kontoplan', exact: true }).click();
	await page.getByLabel('Sök konto').fill('1580');
	const row = page.getByRole('row').filter({ hasText: '1580' });
	await expect(row).toContainText(`Inte i kontoplanen från ${day}`);
	await expect(row).toContainText('Ersatt av 1686 Fordringar för kontokort och kuponger');
	await expectAccessible(page);
	await picture(page, 'chart-edition-account');

	// An account that got another name says which it had, and until when.
	await page.getByLabel('Sök konto').fill('1220');
	await expect(page.getByRole('row').filter({ hasText: '1220' })).toContainText(
		`Hette 1220 Inventarier och verktyg före ${day}`
	);
});
