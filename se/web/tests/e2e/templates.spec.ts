// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Voucher = {
	date: string;
	text: string;
	series: string;
	lines: { account_number: string; amount: string; text?: string }[];
};
type Template = {
	id: string;
	etag: string;
	name: string;
	text: string;
	lines: {
		account: string;
		account_number: string;
		share: string;
		side?: string;
		value?: string;
	}[];
};

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['2641', 'Ingående moms', 'asset'],
		['4010', 'Inköp av varor', 'expense'],
		['5010', 'Lokalhyra', 'expense']
	] as const)
		await host.api('POST', `/companies/${host.company}/accounts`, { number, name, type });
});

const templatesOf = async (host: BookHost) =>
	(await host.api<{ items: Template[] }>('GET', `/companies/${host.company}/voucher-templates`))
		.items;

const vouchersOf = async (host: BookHost) =>
	(await host.api<{ items: Voucher[] }>('GET', `/companies/${host.company}/vouchers?limit=1000`))
		.items;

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

/* The tests of this file follow each other: what one lays up the next uses. */
test.describe.configure({ mode: 'serial' });

test('a template is written with the keyboard and checked before it is saved', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/templates'));
	await expect(page.getByRole('heading', { level: 1, name: 'Konteringsmallar' })).toBeVisible();
	await expect(page.getByText('Det finns inga konteringsmallar än.')).toBeVisible();
	await expectAccessible(page);

	await page.getByRole('button', { name: 'Ny mall' }).press('Enter');
	const dialog = page.getByRole('dialog', { name: 'Ny konteringsmall' });
	await expect(dialog).toBeVisible();
	await expect(dialog.getByLabel('Namn *')).toBeFocused();

	// Saved as it stands, everything that is wrong is said at once, and
	// the first field that is wrong has the focus.
	await page.keyboard.press('Control+Enter');
	const problems = dialog.getByRole('alert');
	await expect(problems).toContainText('Mallen behöver ett namn.');
	await expect(problems).toContainText('En mall behöver minst två rader.');
	await expect(dialog.getByLabel('Namn *')).toBeFocused();
	await expect(dialog.getByLabel('Namn *')).toHaveAttribute('aria-invalid', 'true');
	await expectAccessible(page);

	// Name, text, and three lines: the bank pays it all, a fifth of it is
	// VAT, and the goods are the rest.
	await page.keyboard.type('Inköp 25 % moms');
	await expect(dialog.getByLabel('Namn *')).not.toHaveAttribute('aria-invalid', 'true');
	await page.keyboard.press('Tab');
	await page.keyboard.type('Inköp');
	await page.keyboard.press('Tab'); // The series: the one in force.
	await page.keyboard.press('Tab');
	await expect(dialog.getByRole('combobox', { name: 'Konto Rad 1' })).toBeFocused();
	await page.keyboard.type('1930');
	await page.keyboard.press('Tab');
	await expect(dialog.getByRole('combobox', { name: 'Fördelning Rad 1' })).toHaveValue('percent');
	await page.keyboard.press('Tab');
	await dialog.getByRole('combobox', { name: 'Sida Rad 1' }).selectOption('credit');
	await page.keyboard.press('Tab');
	await page.keyboard.type('100');
	await page.keyboard.press('Tab'); // The text of the line.
	await page.keyboard.press('Tab'); // The button that removes the line.
	await page.keyboard.press('Tab');
	// The second line takes the rest: no side and no value to give.
	await expect(dialog.getByRole('combobox', { name: 'Konto Rad 2' })).toBeFocused();
	await page.keyboard.type('4010');
	await page.keyboard.press('Tab');
	await expect(dialog.getByRole('combobox', { name: 'Fördelning Rad 2' })).toHaveValue('rest');
	await expect(dialog.getByRole('combobox', { name: 'Sida Rad 2' })).toBeDisabled();
	await expect(dialog.getByRole('textbox', { name: 'Värde Rad 2' })).toBeDisabled();
	await dialog.getByRole('textbox', { name: 'Radtext Rad 2' }).fill('Varor');

	await dialog.getByRole('button', { name: 'Ny rad' }).press('Enter');
	await expect(dialog.getByRole('combobox', { name: 'Konto Rad 3' })).toBeFocused();
	// By a part of the name: Enter takes the account and saves nothing.
	await page.keyboard.type('moms');
	await page.keyboard.press('Enter');
	await expect(dialog.getByRole('combobox', { name: 'Konto Rad 3' })).toHaveValue('2641');
	await expect(dialog).toBeVisible();
	// A percentage that is no number is said on its row.
	await dialog.getByRole('textbox', { name: 'Värde Rad 3' }).fill('tjugo');
	await page.keyboard.press('Control+Enter');
	await expect(problems).toContainText('Rad 3: Värdet ska vara ett tal större än noll');
	await expect(dialog.getByRole('textbox', { name: 'Värde Rad 3' })).toBeFocused();
	await dialog.getByRole('textbox', { name: 'Värde Rad 3' }).fill('20');
	await expect(problems).toHaveCount(0);
	await picture(page, 'template-dialog-sv-light');

	await page.keyboard.press('Control+Enter');
	await expect(page.getByText('Mallen Inköp 25 % moms lades till.')).toBeVisible();
	await expect(dialog).toHaveCount(0);

	// Listed, with how each line gets its amount.
	const row = page.getByRole('row').filter({ hasText: 'Inköp 25 % moms' });
	await expect(row.getByRole('listitem').nth(0)).toContainText('Företagskonto');
	await expect(row.getByRole('listitem').nth(0)).toContainText('\u2212100\u00a0%');
	await expect(row.getByRole('listitem').nth(1)).toContainText('=');
	await expect(row.getByRole('listitem').nth(2)).toContainText('20\u00a0%');
	await expectAccessible(page);
	await picture(page, 'templates-sv-light');

	expect(await templatesOf(host)).toMatchObject([
		{
			name: 'Inköp 25 % moms',
			text: 'Inköp',
			lines: [
				{ account_number: '1930', share: 'percent', side: 'credit', value: '100' },
				{ account_number: '4010', share: 'rest' },
				{ account_number: '2641', share: 'percent', side: 'debit', value: '20' }
			]
		}
	]);

	// The name is taken, whatever the case: the server says so, on the field.
	await page.getByRole('button', { name: 'Ny mall' }).click();
	await dialog.getByLabel('Namn *').fill('INKÖP 25 % MOMS');
	await dialog.getByRole('combobox', { name: 'Konto Rad 1' }).fill('5010');
	await dialog.getByRole('textbox', { name: 'Värde Rad 1' }).fill('100');
	await dialog.getByRole('combobox', { name: 'Konto Rad 2' }).fill('1930');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(problems).toContainText('Det finns redan en mall med det namnet.');
	await expect(dialog.getByLabel('Namn *')).toBeFocused();
	// Choosing the rest on another line takes it from the line that had it.
	await dialog.getByRole('combobox', { name: 'Fördelning Rad 1' }).selectOption('rest');
	await expect(dialog.getByRole('combobox', { name: 'Fördelning Rad 2' })).toHaveValue('percent');
	await page.keyboard.press('Escape');
	await expect(dialog).toHaveCount(0);
	expect(await templatesOf(host)).toHaveLength(1);
});

test('a template is used with an amount, from the list and on the quick line', async ({
	signedIn: page,
	host
}) => {
	await openNew(page, host);
	const use = page.getByRole('form', { name: 'Använd en konteringsmall' });
	const amount = use.getByLabel('Belopp att fördela');

	// Asked for without a template, or with an amount that is none: said on the field.
	await amount.fill('100');
	await amount.press('Enter');
	await expect(use.getByText('Välj en mall först.')).toBeVisible();
	await expect(use.getByLabel('Mall')).toBeFocused();
	await use.getByLabel('Mall').selectOption({ label: 'Inköp 25 % moms' });
	await amount.fill('hundra');
	await amount.press('Enter');
	await expect(use.getByText('Beloppet ska vara ett tal större än noll.')).toBeVisible();
	await expect(amount).toBeFocused();
	await expectAccessible(page);

	// 1 250,10 paid: a fifth is 250,02, and the rest takes what is left.
	await amount.fill('1250,10');
	await picture(page, 'template-use-sv-light');
	await amount.press('Enter');
	await expect(page.getByText('Mallen Inköp 25 % moms ligger i tabellen.')).toBeVisible();
	await expect(page.getByLabel('Text', { exact: true })).toHaveValue('Inköp');
	await expect(page.getByRole('combobox', { name: 'Konto Rad 1' })).toHaveValue('1930');
	await expect(page.getByRole('textbox', { name: 'Kredit Rad 1' })).toHaveValue('1250,10');
	await expect(page.getByRole('textbox', { name: 'Debet Rad 2' })).toHaveValue('1000,08');
	await expect(page.getByRole('textbox', { name: 'Radtext Rad 2' })).toHaveValue('Varor');
	await expect(page.getByRole('textbox', { name: 'Debet Rad 3' })).toHaveValue('250,02');
	await expect(page.getByTestId('difference')).toHaveText('Debet och kredit är lika.');
	// The focus is on the button that saves: one Enter more.
	await expect(page.getByRole('button', { name: 'Spara verifikationen' })).toBeFocused();
	await page.keyboard.press('Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();

	// On the quick line: a slash, enough of the name, and the amount.
	const quick = page.getByLabel('Snabbrad');
	await quick.fill('20 Inköp kontorsmaterial /ink 500');
	const preview = page.locator('#quick-line-preview');
	await expect(preview).toContainText(`${month()}-20`);
	await expect(preview).toContainText('Inköp kontorsmaterial');
	await expect(preview.getByRole('row').filter({ hasText: 'Ingående moms' })).toContainText(
		'100,00'
	);
	await expect(preview.getByRole('row').filter({ hasText: 'Inköp av varor' })).toContainText(
		'400,00'
	);
	await expectAccessible(page);
	await quick.press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.').last()).toBeVisible();
	await expect(quick).toBeFocused();

	// A name that is no template's is said, and nothing is taken.
	await quick.fill('/hyra 100');
	await expect(preview).toContainText('/hyra 100: det finns ingen sådan konteringsmall.');
	await quick.press('Enter');
	await expect(quick).toHaveAttribute('aria-invalid', 'true');
	await quick.fill('');

	const saved = await vouchersOf(host);
	const lines = (text: string) =>
		saved
			.find((voucher) => voucher.text === text)
			?.lines.map((line) => [line.account_number, line.amount, line.text]);
	expect(lines('Inköp')).toEqual([
		['1930', '-1250.10', undefined],
		['4010', '1000.08', 'Varor'],
		['2641', '250.02', undefined]
	]);
	expect(saved.find((voucher) => voucher.text === 'Inköp kontorsmaterial')?.date).toBe(
		`${month()}-20`
	);
	expect(lines('Inköp kontorsmaterial')).toEqual([
		['1930', '-500.00', undefined],
		['4010', '400.00', 'Varor'],
		['2641', '100.00', undefined]
	]);
});

test('the voucher that is being written is saved as a template, changed and removed', async ({
	signedIn: page,
	host
}) => {
	await openNew(page, host);
	const quick = page.getByLabel('Snabbrad');
	await quick.fill('Hyra 5010:8000 2641:2000 1930:=');
	await quick.press('Enter');
	await page.getByRole('button', { name: 'Spara som mall' }).click();
	const dialog = page.getByRole('dialog', { name: 'Ny konteringsmall' });
	// Its accounts with the amounts as they stand; the last line takes the rest.
	await expect(dialog.getByLabel('Verifikationstext')).toHaveValue('Hyra');
	await expect(dialog.getByRole('combobox', { name: 'Konto Rad 1' })).toHaveValue('5010');
	await expect(dialog.getByRole('combobox', { name: 'Fördelning Rad 1' })).toHaveValue('amount');
	await expect(dialog.getByRole('textbox', { name: 'Värde Rad 1' })).toHaveValue('8000,00');
	await expect(dialog.getByRole('combobox', { name: 'Fördelning Rad 3' })).toHaveValue('rest');
	await dialog.getByLabel('Namn *').fill('Hyra');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Mallen Hyra lades till.')).toBeVisible();
	// It is there to choose at once, and what was written is still in the table.
	await expect(
		page.getByRole('form', { name: 'Använd en konteringsmall' }).getByLabel('Mall')
	).toContainText('Hyra');
	await expect(page.getByRole('textbox', { name: 'Debet Rad 1' })).toHaveValue('8000,00');

	// Changed in the list of templates.
	await page.goto(host.companyPath('/templates'));
	await page.getByRole('button', { name: 'Ändra mallen Hyra' }).click();
	const edit = page.getByRole('dialog', { name: 'Ändra mallen Hyra' });
	await expect(edit.getByLabel('Namn *')).toHaveValue('Hyra');
	await edit.getByLabel('Namn *').fill('Hyra och moms');
	await edit.getByRole('combobox', { name: 'Fördelning Rad 2' }).selectOption('percent');
	await edit.getByRole('textbox', { name: 'Värde Rad 2' }).fill('12,5');
	await edit.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Mallen Hyra och moms sparades.')).toBeVisible();
	const row = page.getByRole('row').filter({ hasText: 'Hyra och moms' });
	await expect(row.getByRole('listitem').nth(0)).toContainText('8 000,00');
	await expect(row.getByRole('listitem').nth(1)).toContainText('12,5\u00a0%');
	expect((await templatesOf(host)).map((template) => template.name)).toEqual([
		'Hyra och moms',
		'Inköp 25 % moms'
	]);

	// Changed by someone else in the meantime: said, and what is there is shown.
	const other = (await templatesOf(host)).find((template) => template.name === 'Hyra och moms');
	if (!other) throw new Error('the template is not there');
	await page.getByRole('button', { name: 'Ändra mallen Hyra och moms' }).click();
	const elsewhere = await fetch(
		`${host.url}/api/v1/companies/${host.company}/voucher-templates/${other.id}`,
		{
			method: 'PUT',
			headers: {
				Authorization: `Bearer ${host.token}`,
				'Content-Type': 'application/json',
				'If-Match': `"${other.etag}"`
			},
			body: JSON.stringify({
				name: 'Lokalhyra',
				lines: [
					{ account: other.lines[0].account, share: 'percent', side: 'debit', value: '100' },
					{ account: other.lines[2].account, share: 'rest' }
				]
			})
		}
	);
	expect(elsewhere.status).toBe(200);
	const stale = page.getByRole('dialog', { name: 'Ändra mallen Hyra och moms' });
	await stale.getByLabel('Verifikationstext').fill('Ändrad här');
	await stale.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Någon annan har ändrat detta')).toBeVisible();
	await expect(stale).toHaveCount(0);
	await expect(page.getByRole('row').filter({ hasText: 'Lokalhyra' })).toBeVisible();
	await expect(page.getByRole('row').filter({ hasText: 'Hyra och moms' })).toHaveCount(0);

	// Removed, after being asked.
	await page.getByRole('button', { name: 'Ta bort mallen Lokalhyra' }).click();
	const confirm = page.getByRole('dialog', { name: 'Ta bort mallen Lokalhyra?' });
	await expectAccessible(page);
	await confirm.getByRole('button', { name: 'Ta bort' }).click();
	await expect(page.getByText('Mallen Lokalhyra togs bort.')).toBeVisible();
	expect((await templatesOf(host)).map((template) => template.name)).toEqual(['Inköp 25 % moms']);
});

test('one who enters vouchers uses the templates and leaves them as they are', async ({ page }) => {
	const clerk = new BookHost();
	await clerk.start('Registrerarbolaget AB', { role: 'clerk' });
	try {
		await page.goto(await clerk.loginUrl());
		await expect(
			page.getByRole('heading', { level: 1, name: 'Registrerarbolaget AB' })
		).toBeVisible();
		await page.getByRole('link', { name: 'Konteringsmallar' }).click();
		await expect(page.getByRole('heading', { level: 1, name: 'Konteringsmallar' })).toBeVisible();
		await expect(page.getByText('Det finns inga konteringsmallar än.')).toBeVisible();
		await expect(page.getByRole('button', { name: 'Ny mall' })).toHaveCount(0);
		await page.goto(`${clerk.url}${clerk.companyPath('/vouchers/new')}`);
		await expect(page.getByRole('button', { name: 'Spara verifikationen' })).toBeVisible();
		await expect(page.getByRole('button', { name: 'Spara som mall' })).toHaveCount(0);
	} finally {
		await clerk.stop();
	}
});
