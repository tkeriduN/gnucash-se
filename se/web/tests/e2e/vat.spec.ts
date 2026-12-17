// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Account = { id: string; number: string; vat_box?: string; reporting_code?: string };
type Voucher = { id: string; text: string; posted: boolean; vat_period?: string };
type Period = {
	key: string;
	state: string;
	to_pay: string;
	returns: { number: number; sha256: string; voucher?: string }[];
};

/* Last year's books: a sale and a purchase in the first quarter, a sale in
 * the second, and accounts that have no box of the VAT return yet. */
const year = new Date().getFullYear() - 1;
const first = `${year}03`;
const firstName = `januari–mars ${year}`;
const id: Record<string, string> = {};

const enter = (host: BookHost, date: string, text: string, lines: [string, string][]) =>
	host.api<Voucher>('POST', `/companies/${host.company}/vouchers`, {
		date,
		text,
		lines: lines.map(([number, amount]) => ({ account: id[number], amount }))
	});
const accountsOf = async (host: BookHost) =>
	(await host.api<{ items: Account[] }>('GET', `/companies/${host.company}/accounts`)).items;
const periodOf = async (host: BookHost, key: string) =>
	(await host.api<{ items: Period[] }>('GET', `/companies/${host.company}/vat/periods`)).items.find(
		(period) => period.key === key
	)!;
const vouchersOf = async (host: BookHost) =>
	(await host.api<{ items: Voucher[] }>('GET', `/companies/${host.company}/vouchers?limit=1000`))
		.items;

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['2611', 'Utgående moms på försäljning inom Sverige, 25 %', 'liability'],
		['2641', 'Debiterad ingående moms', 'asset'],
		['2650', 'Redovisningskonto för moms', 'liability'],
		['3001', 'Försäljning inom Sverige, 25 % moms', 'income'],
		['3740', 'Öres- och kronutjämning', 'income'],
		['5010', 'Lokalhyra', 'expense']
	] as const)
		id[number] = (
			await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
				number,
				name,
				type
			})
		).id;
	await enter(host, `${year}-01-20`, 'Försäljning januari', [
		['1930', '1250.63'],
		['3001', '-1000.50'],
		['2611', '-250.13']
	]);
	await enter(host, `${year}-02-10`, 'Hyra med moms', [
		['5010', '400.00'],
		['2641', '100.00'],
		['1930', '-500.00']
	]);
	await enter(host, `${year}-04-15`, 'Försäljning april', [
		['1930', '2500.00'],
		['3001', '-2000.00'],
		['2611', '-500.00']
	]);
});

/* The tests of this file follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

test('how VAT is reported is chosen in the settings', async ({ signedIn: page, host }) => {
	await page.getByRole('link', { name: 'Moms', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Moms' })).toBeVisible();
	await expect(page.getByText('Momsperioden är inte vald')).toBeVisible();
	await expectAccessible(page);

	await page.getByRole('link', { name: 'Till inställningarna' }).click();
	await page.getByLabel('Momsen redovisas').selectOption('quarter');
	const start = page.getByLabel('Från och med');
	// Only the first day of a month will do; the server's word is in the field.
	await start.fill(`${year}-01-02`);
	await start.press('Enter');
	await expect(
		page.getByText('Momsen redovisas från den första dagen i en månad, tidigast 1970.')
	).toBeVisible();
	await expect(start).toBeFocused();
	await expect(start).toHaveAttribute('aria-invalid', 'true');
	// Something that is no account is not taken for nothing.
	await start.fill(`${year}-01-01`);
	const settlement = page.getByLabel('Avräkningskonto för moms');
	await settlement.fill('2699');
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(page.getByText('Kontot går inte att bokföra på.')).toBeVisible();
	await expect(settlement).toBeFocused();
	await settlement.fill('2650');
	await settlement.press('Tab');
	await expectAccessible(page);
	await picture(page, 'vat-settings');
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(page.getByText('Inställningarna är sparade.')).toBeVisible();
	const company = await host.api<Record<string, string>>('GET', `/companies/${host.company}`);
	expect([company.vat_period, company.vat_start, company.vat_settlement_account]).toEqual([
		'quarter',
		`${year}-01-01`,
		id['2650']
	]);
});

test('the suggested boxes are looked at and accepted', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/vat'));
	await expect(page.getByRole('table', { name: 'Momsperioder, senaste först' })).toBeVisible();
	await page.getByRole('link', { name: 'Granska förslagen' }).click();
	await expect(
		page.getByRole('heading', { level: 1, name: 'Momsrutor för kontona' })
	).toBeVisible();
	const table = page.getByRole('table', { name: /Konton där förslaget skiljer sig/ });
	await expect(table.getByRole('row')).toHaveCount(4);
	await expect(table.getByRole('row').filter({ hasText: '2641' })).toContainText(
		'48 Ingående moms att dra av'
	);
	await expect(page.getByRole('heading', { name: 'Konton utan förslag' })).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'vat-suggestions');

	// One is left out, and stays to be looked at.
	const input = page.getByRole('checkbox', { name: /^Välj 2641/ });
	await input.focus();
	await page.keyboard.press('Space');
	await page.getByRole('button', { name: 'Godkänn 2 förslag' }).press('Enter');
	await expect(page.getByText('2 konton fick sina momsrutor.')).toBeVisible();
	await expect(table.getByRole('row')).toHaveCount(2);
	const boxes = Object.fromEntries(
		(await accountsOf(host)).map((account) => [account.number, account.vat_box])
	);
	expect([boxes['3001'], boxes['2611'], boxes['2641']]).toEqual(['05', '10', undefined]);
});

test('an account is given its box and its code in the chart', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/accounts'));
	await page.getByRole('button', { name: 'Ändra 2641 Debiterad ingående moms' }).click();
	const dialog = page.getByRole('dialog');
	await dialog.getByLabel('Momsruta').selectOption('48');
	await dialog.getByLabel('Redovisningskod (SRU)').fill('7369!');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(dialog.getByLabel('Redovisningskod (SRU)')).toBeFocused();
	await dialog.getByLabel('Redovisningskod (SRU)').fill('7369');
	await expectAccessible(page);
	await picture(page, 'account-vat-box');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(dialog).toBeHidden();
	const row = page.getByRole('row').filter({ hasText: '2641' });
	await expect(row).toContainText('48');
	await expect(row).toContainText('7369');
	const account = (await accountsOf(host)).find((one) => one.number === '2641');
	expect([account?.vat_box, account?.reporting_code]).toEqual(['48', '7369']);
});

test('the report has the boxes with their accounts, posted or not', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/vat'));
	const periods = page.getByRole('table', { name: 'Momsperioder, senaste först' });
	const row = periods.getByRole('row').filter({ hasText: firstName });
	await expect(row).toContainText('Inte redovisad');
	await expect(row).toContainText(`${year}-05-12`);
	await expect(row).toContainText('150');
	await expectAccessible(page);
	await picture(page, 'vat-periods');
	await row.getByRole('link', { name: firstName }).click();

	await expect(page.getByRole('heading', { level: 1, name: `Moms ${firstName}` })).toBeVisible();
	const report = page.getByRole('table', { name: `Momsrapport för ${firstName}` });
	// Nothing is posted yet, so there is only the last box.
	await expect(report.locator('[data-box]')).toHaveCount(1);
	await page.getByLabel('Ta med preliminära').check();
	await expect(report.locator('[data-box="05"]')).toContainText('1 000,50');
	await expect(report.locator('[data-box="05"]').getByRole('cell').last()).toHaveText('1 000');
	await expect(report.locator('[data-box="10"]').getByRole('cell').last()).toHaveText('250');
	await expect(report.locator('[data-box="48"]').getByRole('cell').last()).toHaveText('100');
	await expect(report.locator('[data-box="49"]').getByRole('cell').last()).toHaveText('150');
	await expectAccessible(page);
	await picture(page, 'vat-report');

	// What is shown is in the address, and holds when the page is read again.
	await page.getByLabel('Visa tomma rutor').check();
	await expect(report.locator('[data-box]')).toHaveCount(29);
	await page.getByLabel('Visa konton').uncheck();
	await expect(report.locator('[data-account]')).toHaveCount(0);
	await page.reload();
	await expect(report.locator('[data-box]')).toHaveCount(29);
	await page.getByLabel('Visa konton').check();
	await report.getByRole('link', { name: /^Huvudbok för 2611/ }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Huvudbok' })).toBeVisible();
	await expect(page.getByText('250,13').first()).toBeVisible();
});

test('a period is reported after what it does is shown, and its file is fetched', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath(`/vat/${first}`));
	await page.getByRole('button', { name: 'Redovisa …' }).press('Enter');
	const dialog = page.getByRole('dialog', { name: `Redovisa momsen för ${firstName}?` });
	await expect(dialog.getByRole('button', { name: 'Avbryt' })).toBeFocused();
	await expect(dialog).toContainText('Att betala: 150 kr');
	await expect(dialog).toContainText(
		`2 preliminära verifikationer bokförs, och bokföringen låses till och med ${year}-03-31.`
	);
	const transfer = dialog.getByRole('table', {
		name: `Omföringen av momsen, daterad ${year}-03-31`
	});
	await expect(transfer.getByRole('row').filter({ hasText: '2611' })).toContainText('250,13');
	await expect(transfer.getByRole('row').filter({ hasText: '2650' })).toContainText('150,00');
	await expect(transfer.getByRole('row').filter({ hasText: '3740' })).toContainText('0,13');
	await expect(dialog).toContainText('Ingenting skickas till Skatteverket.');
	await expectAccessible(page);
	await picture(page, 'vat-confirm');
	expect((await periodOf(host, first)).returns).toHaveLength(0);

	await dialog.getByRole('button', { name: 'Redovisa', exact: true }).press('Enter');
	const done = page.getByRole('status').filter({ hasText: 'är redovisad i bokföringen' });
	await expect(done).toBeFocused();
	await expect(done).toContainText('Deklarationen är inte lämnad än.');
	await expectAccessible(page);
	await picture(page, 'vat-reported');

	const made = (await periodOf(host, first)).returns[0];
	const downloading = page.waitForEvent('download');
	await done.getByRole('link', { name: 'Hämta filen' }).click();
	const download = await downloading;
	expect(download.suggestedFilename()).toBe(`moms-${first}.xml`);
	const file = readFileSync(await download.path());
	expect(createHash('sha256').update(file).digest('hex')).toBe(made.sha256);
	expect(file.toString('latin1')).toContain('<MomsBetala>150</MomsBetala>');

	// The voucher that moved the VAT is not counted, and says what it is.
	await expect(
		page.getByText('Perioden är redovisad och bokföringen har inte ändrats')
	).toBeVisible();
	const transfers = page.getByRole('region', { name: 'Omföringar som inte räknas med' });
	await expect(transfers.getByRole('link')).toHaveCount(1);
	await page.getByRole('link', { name: 'Omföring för deklaration 1' }).click();
	await expect(page.getByText('För om momsen för')).toBeVisible();
	await page.getByRole('link', { name: firstName }).click();
	await expect(page.getByRole('heading', { level: 1, name: `Moms ${firstName}` })).toBeVisible();
});

test('what is found afterwards is put in the period that it belongs to', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/vouchers/new'));
	await page
		.getByLabel('Snabbrad')
		.fill(`${year}-04-20 Glömd försäljning 1930:500 3001:-400 2611:=`);
	await page.getByLabel('Snabbrad').press('Enter');
	await page.getByLabel('Hör till momsperiod').selectOption({ label: firstName });
	await expectAccessible(page);
	await picture(page, 'voucher-vat-period');
	await page.getByRole('button', { name: 'Spara verifikationen' }).click();
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();
	// The next voucher goes by its date again.
	await expect(page.getByLabel('Hör till momsperiod')).toHaveValue('');
	const late = (await vouchersOf(host)).find((one) => one.text === 'Glömd försäljning')!;
	const full = await host.api<Voucher>('GET', `/companies/${host.company}/vouchers/${late.id}`);
	expect(full.vat_period).toBe(first);
	expect(await periodOf(host, first)).toMatchObject({ state: 'changed', to_pay: '250' });

	// When it is changed, the period is still the one that was chosen.
	await page.goto(host.companyPath(`/vouchers/${late.id}`));
	await expect(page.getByLabel('Hör till momsperiod')).toHaveValue(first);

	await page.goto(host.companyPath(`/vat/${first}`));
	await expect(page.getByText('Ändrad efter redovisningen')).toBeVisible();
	await expect(
		page.getByText('En verifikation som hör till perioden men har ett annat datum')
	).toBeVisible();
	await expect(page.getByRole('button', { name: 'Redovisa …' })).toHaveCount(0);
	const plan = await host.api<{ etag: string }>(
		'GET',
		`/companies/${host.company}/lock/plan?date=${year}-04-20`
	);
	await host.api('POST', `/companies/${host.company}/lock`, {
		date: `${year}-04-20`,
		plan_etag: plan.etag
	});
	await page.reload();
	await expect(page.getByRole('heading', { name: 'Redovisa perioden igen' })).toBeVisible();
	const moved = page.getByRole('region', { name: 'Verifikationer med annat datum' });
	await expect(moved).toContainText('Glömd försäljning');
	await expectAccessible(page);
	await picture(page, 'vat-changed');
	await page.getByRole('button', { name: 'Redovisa …' }).click();
	await page.getByRole('dialog').getByRole('button', { name: 'Redovisa', exact: true }).click();
	const returns = page.getByRole('table', { name: 'Momsdeklarationer för perioden' });
	await expect(returns.getByRole('row')).toHaveCount(3);
	await expect(returns.getByRole('row').nth(1)).toContainText('ersatt');
	await expect(returns.getByRole('row').nth(2)).toContainText('250');
});

test('a correction is suggested for the period of what it corrects', async ({
	signedIn: page,
	host
}) => {
	const sale = (await vouchersOf(host)).find((one) => one.text === 'Försäljning januari')!;
	await page.goto(host.companyPath(`/vouchers/${sale.id}`));
	await page.getByRole('button', { name: 'Rätta', exact: true }).click();
	const dialog = page.getByRole('dialog');
	await expect(dialog.getByLabel('Hör till momsperiod')).toHaveValue(first);
	await expectAccessible(page);
	await picture(page, 'correction-vat-period');
	await dialog.getByRole('button', { name: 'Avbryt' }).click();
	// The rent has VAT too; the transfer itself is of no period.
	await page.goto(host.companyPath('/'));
	await expect(
		page.getByRole('link', { name: new RegExp(`^april–juni ${year}, ska vara inne`) })
	).toBeVisible();
});

test('the pages hold together on a narrow screen and in the dark', async ({
	signedIn: page,
	host
}) => {
	await page.setViewportSize({ width: 390, height: 800 });
	await page.emulateMedia({ colorScheme: 'dark' });
	for (const path of ['/vat', `/vat/${first}`, '/accounts/vat-boxes', '/settings']) {
		await page.goto(host.companyPath(path));
		await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
		await expect(page.getByText('Läser in …')).toHaveCount(0);
		const wide = await page.evaluate(
			() => document.documentElement.scrollWidth - document.documentElement.clientWidth
		);
		expect(wide, path).toBeLessThanOrEqual(0);
		await expectAccessible(page);
	}
	await page.goto(host.companyPath(`/vat/${first}`));
	await expect(page.getByRole('table', { name: 'Momsdeklarationer för perioden' })).toBeVisible();
	await picture(page, 'vat-report-narrow-dark');
});

test('the page is in English for the one who has chosen it', async ({ signedIn: page, host }) => {
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	await page.goto(host.companyPath(`/vat/${first}`));
	await expect(
		page.getByRole('heading', { level: 1, name: new RegExp(`^VAT January.*March ${year}`) })
	).toBeVisible();
	await expect(page.getByRole('heading', { name: 'Report the period' })).toBeVisible();
	await expect(page.getByRole('table', { name: 'VAT returns for the period' })).toBeVisible();
});
