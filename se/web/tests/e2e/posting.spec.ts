// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Voucher = {
	id: string;
	text: string;
	posted: boolean;
	voucher?: string;
	corrects?: string;
	corrected_by?: string;
	replaces?: string;
};

/* The books of last year, not posted: two vouchers in January and one in
 * February, entered in the order of their dates. */
const year = new Date().getFullYear() - 1;
const id: Record<string, string> = {};

const enter = (host: BookHost, date: string, text: string, amount: string) =>
	host.api('POST', `/companies/${host.company}/vouchers`, {
		date,
		text,
		lines: [
			{ account: id['5010'], amount },
			{ account: id['1930'], amount: `-${amount}` }
		]
	});

const vouchersOf = async (host: BookHost) =>
	(await host.api<{ items: Voucher[] }>('GET', `/companies/${host.company}/vouchers?limit=1000`))
		.items;

test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['5010', 'Lokalhyra', 'expense']
	] as const)
		id[number] = (
			await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
				number,
				name,
				type
			})
		).id;
	await enter(host, `${year}-01-10`, 'Hyra januari', '400.00');
	await enter(host, `${year}-01-20`, 'Garage januari', '100.00');
	await enter(host, `${year}-02-10`, 'Hyra februari', '400.00');
});

/* The tests of this file follow each other: what one posts the next corrects. */
test.describe.configure({ mode: 'serial' });

test('the overview says how far the books are posted and what is waiting', async ({
	signedIn: page
}) => {
	await expect(page.getByText('Inget är bokfört än')).toBeVisible();
	await expect(
		page.getByText(/3 preliminära verifikationer har passerat sin tidsgräns/)
	).toBeVisible();
	await expect(page.getByText(`Den äldsta är daterad ${year}-01-10.`)).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'overview-overdue');

	await page
		.getByRole('navigation', { name: 'Genvägar' })
		.getByRole('link', { name: 'Bokför' })
		.click();
	await expect(page.getByRole('heading', { level: 1, name: 'Bokför' })).toBeVisible();
});

test('a period is posted from the keyboard, after what it does is shown', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/posting'));
	const date = page.getByLabel('Bokför till och med *');
	await expect(date).toBeVisible();
	// Something that is not a date is said to be none, in the field.
	await date.fill('i går');
	await date.press('Enter');
	await expect(page.getByText('Skriv ett datum.')).toBeVisible();
	await expect(date).toBeFocused();
	await expect(date).toHaveAttribute('aria-invalid', 'true');

	await date.fill(`${year}-01-31`);
	await date.press('Enter');
	await expect(
		page.getByText(`2 verifikationer bokförs till och med ${year}-01-31 och får de här numren:`)
	).toBeVisible();
	const plan = page.getByRole('table', { name: `Vad som bokförs till och med ${year}-01-31` });
	await expect(plan.getByRole('row').nth(1)).toContainText('A 1 – A 2');
	await expect(plan.getByRole('row').nth(1)).toContainText(String(year));
	await expectAccessible(page);
	await picture(page, 'posting-plan');

	// Nothing is posted until it is confirmed, and the safe answer comes first.
	const post = page.getByRole('button', { name: `Bokför till och med ${year}-01-31` });
	await post.focus();
	await page.keyboard.press('Enter');
	const dialog = page.getByRole('dialog', { name: `Bokföra till och med ${year}-01-31?` });
	await expect(dialog).toContainText('Det går inte att ångra.');
	await expect(dialog.getByRole('button', { name: 'Avbryt' })).toBeFocused();
	await expectAccessible(page);
	await picture(page, 'posting-confirm');
	expect((await vouchersOf(host)).filter((voucher) => voucher.posted)).toHaveLength(0);

	await page.keyboard.press('Tab');
	await expect(dialog.getByRole('button', { name: 'Bokför', exact: true })).toBeFocused();
	await page.keyboard.press('Enter');
	await expect(
		page.getByText(`2 verifikationer bokfördes. Bokfört till och med ${year}-01-31.`)
	).toBeVisible();
	await expect(dialog).toBeHidden();
	// The page shows how it stands now, and so does the server.
	await expect(page.getByRole('definition').filter({ hasText: `${year}-01-31` })).toBeVisible();
	const posted = (await vouchersOf(host)).filter((voucher) => voucher.posted);
	expect(posted.map((voucher) => voucher.voucher).sort()).toEqual(['A 1', 'A 2']);
});

test('a plan that has grown old is read again before anything is posted', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/posting'));
	const date = page.getByLabel('Bokför till och med *');
	await date.fill(`${year}-02-28`);
	await date.press('Enter');
	await expect(page.getByText(/^1 verifikation bokförs till och med/)).toBeVisible();

	// Someone enters a voucher in the period while the plan is on the screen.
	await enter(host, `${year}-02-20`, 'Garage februari', '100.00');
	await page.getByRole('button', { name: `Bokför till och med ${year}-02-28` }).click();
	await page.getByRole('dialog').getByRole('button', { name: 'Bokför', exact: true }).click();
	await expect(
		page.getByText('Något har registrerats eller ändrats sedan planen visades.')
	).toBeVisible();
	await expect(page.getByText(/^2 verifikationer bokförs till och med/)).toBeVisible();
	expect((await vouchersOf(host)).filter((voucher) => voucher.posted)).toHaveLength(2);

	await page.getByRole('button', { name: `Bokför till och med ${year}-02-28` }).click();
	await page.getByRole('dialog').getByRole('button', { name: 'Bokför', exact: true }).click();
	await expect(page.getByText(/^2 verifikationer bokfördes\./)).toBeVisible();
	expect((await vouchersOf(host)).filter((voucher) => voucher.posted)).toHaveLength(4);

	// A date that is posted already is refused, with the reason.
	await date.fill(`${year}-01-31`);
	await date.press('Enter');
	await expect(
		page.getByRole('alert').filter({ hasText: 'Det går inte att bokföra' })
	).toBeVisible();
});

test('a posted voucher is corrected with a reason, and the copy is there to put right', async ({
	signedIn: page,
	host
}) => {
	const original = (await vouchersOf(host)).find((voucher) => voucher.text === 'Hyra januari')!;
	await page.goto(host.companyPath(`/vouchers/${original.id}`));
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikation A 1' })).toBeVisible();
	await expect(page.getByText('Registrerad', { exact: true })).toBeVisible();

	await page.getByRole('button', { name: 'Rätta' }).focus();
	await page.keyboard.press('Enter');
	const dialog = page.getByRole('dialog', { name: 'Rätta verifikation A 1' });
	await expect(dialog).toBeVisible();
	await expectAccessible(page);

	// The reason is asked for: without it nothing is made.
	const reason = dialog.getByLabel('Anledning *');
	await dialog.getByRole('button', { name: 'Skapa rättelsen' }).click();
	await expect(dialog.getByText('Skriv varför rättelsen görs.')).toBeVisible();
	await expect(reason).toBeFocused();
	// A date in what is posted is refused in its field.
	await dialog.getByLabel('Rättelsens datum *').fill(`${year}-01-15`);
	await reason.fill('Fel belopp på hyran');
	await dialog.getByRole('button', { name: 'Skapa rättelsen' }).click();
	await expect(dialog.getByLabel('Rättelsens datum *')).toHaveAttribute('aria-invalid', 'true');
	await expect(dialog.getByLabel('Rättelsens datum *')).toBeFocused();

	await dialog.getByLabel('Rättelsens datum *').fill(`${year}-03-01`);
	await dialog.getByLabel('Skapa också en kopia av verifikationen att rätta till').focus();
	await page.keyboard.press('Space');
	await picture(page, 'correction-dialog');
	await page.keyboard.press('Tab');
	await page.keyboard.press('Tab');
	await expect(dialog.getByRole('button', { name: 'Skapa rättelsen' })).toBeFocused();
	await page.keyboard.press('Enter');

	// The copy is shown, ready to change, and says what it replaces.
	await expect(
		page.getByText('Rättelseverifikationen är skapad. Här är kopian att rätta till.')
	).toBeVisible();
	await expect(page).not.toHaveURL(new RegExp(original.id));
	await expect(page.getByRole('heading', { level: 1, name: 'Ändra verifikation' })).toBeVisible();
	const replaces = page.getByRole('link', { name: `A 1, ${year}-01-10` });
	await expect(replaces).toBeVisible();
	await expect(page.getByText('Ersätter', { exact: true })).toBeVisible();
	// The notice fades in and out; what is under it is checked when it is gone.
	await expect(page.getByText(/^Rättelseverifikationen är skapad/)).toBeHidden({ timeout: 10_000 });
	await expectAccessible(page);

	// The original points at its correction, and cannot be corrected twice.
	await replaces.click();
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikation A 1' })).toBeVisible();
	await expect(page.getByText('Rättad av', { exact: true })).toBeVisible();
	await expect(page.getByRole('button', { name: 'Rätta' })).toHaveCount(0);
	await expectAccessible(page);
	await picture(page, 'voucher-corrected');

	// The correcting entry says what it corrects, and why.
	await page.getByRole('link', { name: `preliminär, ${year}-03-01` }).click();
	await expect(page.getByText('Rättar', { exact: true })).toBeVisible();
	await expect(page.getByText('Fel belopp på hyran')).toBeVisible();
	await expect(page.getByRole('link', { name: `A 1, ${year}-01-10` })).toBeVisible();

	const after = await vouchersOf(host);
	const correction = after.find((voucher) => voucher.corrects === original.id);
	expect(correction?.posted).toBe(false);
	expect(after.find((voucher) => voucher.replaces === original.id)).toBeTruthy();
});

test('one who may only read is shown how it stands and nothing to post with', async ({ page }) => {
	const reader = new BookHost();
	await reader.start('Läsbolaget AB', { role: 'reader' });
	try {
		await page.goto(await reader.loginUrl());
		await expect(page.getByRole('heading', { level: 1, name: 'Läsbolaget AB' })).toBeVisible();
		await expect(page.getByRole('link', { name: 'Bokför' })).toHaveCount(0);
		await page.goto(`${reader.url}${reader.companyPath('/posting')}`);
		await expect(page.getByRole('heading', { level: 1, name: 'Bokför' })).toBeVisible();
		await expect(page.getByText('Inget väntar på att bokföras efter sin tidsgräns.')).toBeVisible();
		await expect(page.getByLabel('Bokför till och med *')).toHaveCount(0);
	} finally {
		await reader.stop();
	}
});
