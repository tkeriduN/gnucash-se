// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Account = { id: string; etag: string };

function today(): string {
	const now = new Date();
	const pad = (value: number) => String(value).padStart(2, '0');
	return `${now.getFullYear()}-${pad(now.getMonth() + 1)}-${pad(now.getDate())}`;
}

async function addAccount(host: BookHost, account: Record<string, unknown>): Promise<Account> {
	return host.api<Account>('POST', `/companies/${host.company}/accounts`, account);
}

/* The chart that every test in this file starts from; the tests add
 * accounts of their own, with numbers of their own. */
test.beforeAll(async ({ host }) => {
	const bank = await addAccount(host, { number: '1930', name: 'Företagskonto', type: 'bank' });
	const rent = await addAccount(host, { number: '5010', name: 'Lokalhyra', type: 'expense' });
	await addAccount(host, {
		number: '19',
		name: 'Kassa och bank',
		type: 'asset',
		placeholder: true
	});
	await addAccount(host, { number: '3001', name: 'Försäljning', type: 'income' });
	await host.api('POST', `/companies/${host.company}/vouchers`, {
		date: today(),
		text: 'Hyra',
		lines: [
			{ account: rent.id, amount: '12000.50' },
			{ account: bank.id, amount: '-12000.50' }
		]
	});
});

test('the chart is shown with what stands on each account', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/accounts'));
	await expect(page.getByRole('heading', { level: 1, name: 'Kontoplan' })).toBeVisible();
	const row = (name: string) => page.getByRole('row').filter({ hasText: name });
	await expect(row('Lokalhyra')).toContainText('12\u00a0000,50');
	await expect(row('Företagskonto')).toContainText('\u221212\u00a0000,50');
	await expect(row('Försäljning')).toContainText('0,00');
	await expect(row('Lokalhyra')).toContainText('Kostnad');
	// A heading account takes no entries, so it has no balance.
	await expect(row('Kassa och bank')).toContainText('Rubrik');
	await expect(row('Kassa och bank')).not.toContainText('0,00');
	// In the order of the numbers.
	const numbers = await page.locator('tbody tr td:first-child').allTextContents();
	expect(numbers).toEqual([...numbers].sort((a, b) => a.localeCompare(b, 'sv', { numeric: true })));
	await expectAccessible(page);
	await picture(page, 'accounts-sv-light');

	// Search: a number from its start, a name anywhere in it.
	const search = page.getByRole('searchbox', { name: 'Sök konto' });
	await search.fill('19');
	await expect(row('Företagskonto')).toBeVisible();
	await expect(row('Kassa och bank')).toBeVisible();
	await expect(row('Lokalhyra')).toBeHidden();
	await search.fill('hyra');
	await expect(row('Lokalhyra')).toBeVisible();
	await expect(row('Företagskonto')).toBeHidden();
	await search.fill('finns inte');
	await expect(page.getByText('Inget konto matchar sökningen.')).toBeVisible();
});

test('an account is added from the keyboard alone', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/accounts'));
	const add = page.getByRole('button', { name: 'Nytt konto' });
	await add.focus();
	await page.keyboard.press('Enter');
	const dialog = page.getByRole('dialog', { name: 'Nytt konto' });
	await expect(dialog).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'account-form-sv-light');

	// Saved without a name: the field says what is wrong and gets the focus.
	await page.getByLabel('Nummer').fill('1910');
	await page.keyboard.press('Enter');
	const name = page.getByLabel('Namn *');
	await expect(name).toHaveAttribute('aria-invalid', 'true');
	await expect(name).toBeFocused();
	await expect(dialog.getByText('Kontot behöver ett namn.')).toBeVisible();

	await page.keyboard.type('Kassa');
	await page.keyboard.press('Tab');
	// The type: "Tillgång" is first; one step down is "Bank", two "Kassa".
	await expect(page.getByLabel('Typ *')).toBeFocused();
	await page.keyboard.press('ArrowDown');
	await page.keyboard.press('ArrowDown');
	await page.keyboard.press('Tab');
	await page.keyboard.press('Tab');
	await expect(page.getByLabel('Ligger under')).toBeFocused();
	await page.getByLabel('Beskrivning').focus();
	await page.keyboard.type('Handkassan');
	await page.keyboard.press('Enter');

	await expect(dialog).toBeHidden();
	await expect(page.getByText('Konto 1910 lades till.')).toBeVisible();
	const row = page.getByRole('row').filter({ hasText: 'Kassa' }).filter({ hasText: '1910' });
	await expect(row).toContainText('Kassa');
	await expect(row).toContainText('SEK');
	// The focus is back where the user was.
	await expect(add).toBeFocused();

	// A number that is taken: the server's refusal lands on the field.
	await page.keyboard.press('Enter');
	await page.getByLabel('Nummer').fill('1910');
	await page.getByLabel('Namn *').fill('En kassa till');
	await page.keyboard.press('Enter');
	const number = page.getByLabel('Nummer');
	await expect(number).toHaveAttribute('aria-invalid', 'true');
	await expect(number).toBeFocused();
	await expect(dialog.getByText('Kontonumret används redan.')).toBeVisible();
	await page.keyboard.press('Escape');
	await expect(dialog).toBeHidden();
});

test('an account is changed, hidden and shown again', async ({ signedIn: page, host }) => {
	await addAccount(host, { number: '1940', name: 'Sparkonto', type: 'bank' });
	await page.goto(host.companyPath('/accounts'));
	await page.getByRole('button', { name: 'Ändra 1940 Sparkonto' }).click();
	const dialog = page.getByRole('dialog', { name: 'Ändra konto 1940 Sparkonto' });
	await expect(dialog).toBeVisible();
	// The currency cannot be changed once the account exists.
	await expect(page.getByLabel('Valuta')).toBeDisabled();
	await page.getByLabel('Namn *').fill('Sparkonto, bundet');
	await page.getByLabel('Ligger under').selectOption({ label: '19 Kassa och bank' });
	await page.getByLabel('Dolt').check();
	await page.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Konto 1940 sparades.')).toBeVisible();

	// Hidden accounts are out of the way until they are asked for.
	await expect(page.getByRole('row').filter({ hasText: '1940' })).toBeHidden();
	await page.getByLabel('Visa dolda konton').check();
	const row = page.getByRole('row').filter({ hasText: '1940' });
	await expect(row).toContainText('Sparkonto, bundet');
	await expect(row).toContainText('Dolt');
	await expectAccessible(page);

	// It cannot be placed under itself.
	await page.getByRole('button', { name: 'Ändra 1940 Sparkonto, bundet' }).click();
	const parents = await page.getByLabel('Ligger under').locator('option').allTextContents();
	expect(parents).toContain('19 Kassa och bank');
	expect(parents.some((parent) => parent.startsWith('1940'))).toBe(false);
	await page.keyboard.press('Escape');
});

test('an account is removed, unless it is in use', async ({ signedIn: page, host }) => {
	await addAccount(host, { number: '1999', name: 'Tillfälligt', type: 'asset' });
	await page.goto(host.companyPath('/accounts'));

	await page.getByRole('button', { name: 'Ta bort 1999 Tillfälligt' }).click();
	const dialog = page.getByRole('dialog', { name: 'Ta bort konto 1999 Tillfälligt?' });
	await expect(dialog).toBeVisible();
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Ta bort' }).click();
	await expect(page.getByText('Konto 1999 Tillfälligt togs bort.')).toBeVisible();
	await expect(page.getByRole('row').filter({ hasText: '1999' })).toBeHidden();

	// One with vouchers on it stays, and the user is told why.
	await page.getByRole('button', { name: 'Ta bort 5010 Lokalhyra' }).click();
	const refused = page.getByRole('dialog', { name: 'Ta bort konto 5010 Lokalhyra?' });
	await refused.getByRole('button', { name: 'Ta bort' }).click();
	await expect(refused.getByRole('alert')).toHaveText('Kontot används och kan inte tas bort.');
	await refused.getByRole('button', { name: 'Avbryt' }).click();
	await expect(page.getByRole('row').filter({ hasText: 'Lokalhyra' })).toBeVisible();
});

test('a change that someone else made first is not written over', async ({
	signedIn: page,
	host
}) => {
	const account = await addAccount(host, {
		number: '2440',
		name: 'Leverantörsskulder',
		type: 'payable'
	});
	await page.goto(host.companyPath('/accounts'));
	await page.getByRole('button', { name: 'Ändra 2440 Leverantörsskulder' }).click();
	await page.getByLabel('Namn *').fill('Mitt namn');

	// Meanwhile, from somewhere else.
	const response = await fetch(
		`${host.url}/api/v1/companies/${host.company}/accounts/${account.id}`,
		{
			method: 'PATCH',
			headers: {
				Authorization: `Bearer ${host.token}`,
				'Content-Type': 'application/json',
				'If-Match': `"${account.etag}"`
			},
			body: JSON.stringify({ name: 'Någon annans namn' })
		}
	);
	expect(response.status).toBe(200);

	await page.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText(/Någon annan har ändrat detta/)).toBeVisible();
	await expect(page.getByRole('dialog')).toBeHidden();
	// What is there now is shown, and nothing was written over.
	await expect(page.getByRole('row').filter({ hasText: '2440' })).toContainText(
		'Någon annans namn'
	);
});

test('one who may only read sees the chart and nothing to change it with', async ({ page }) => {
	const reader = new BookHost();
	await reader.start('Läsbolaget AB', { role: 'reader' });
	try {
		await page.goto(await reader.loginUrl());
		await expect(page.getByRole('heading', { level: 1, name: 'Läsbolaget AB' })).toBeVisible();
		await page.goto(`${reader.url}${reader.companyPath('/accounts')}`);
		await expect(page.getByRole('heading', { level: 1, name: 'Kontoplan' })).toBeVisible();
		await expect(page.getByText('Kontoplanen är tom.')).toBeVisible();
		await expect(page.getByRole('button', { name: 'Nytt konto' })).toHaveCount(0);
		// What the role cannot do is not offered in the menus either.
		await expect(page.getByRole('link', { name: 'Ny verifikation' })).toHaveCount(0);
	} finally {
		await reader.stop();
	}
});
