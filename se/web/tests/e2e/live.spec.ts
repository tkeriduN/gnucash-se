// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Browser, Page } from '@playwright/test';
import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test, type Gateway, type Stage } from './gateway';

/**
 * Two people in the same company at once: what the one does shows with the
 * other, each sees that the other is there, and what both change in the
 * same voucher is held against each other before anything is lost.
 * Design: docs/design/21-real-time.md.
 */

type Voucher = { id: string; etag: string; text: string; posted: boolean; voucher?: string };

const accounts: Record<string, string> = {};

async function layOut({ gateway, beta }: Stage) {
	if (accounts['1930']) return;
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['5010', 'Lokalhyra', 'expense']
	]) {
		const made = await gateway.api<{ id: string }>('POST', `/companies/${beta.id}/accounts`, {
			number,
			name,
			type
		});
		accounts[number] = made.id;
	}
}

const body = (text: string, amount = '9000.00', date = '2026-03-01') => ({
	date,
	text,
	lines: [
		{ account: accounts['5010'], amount },
		{ account: accounts['1930'], amount: `-${amount}` }
	]
});

const enter = ({ gateway, beta }: Stage, text: string, amount = '9000.00', date = '2026-03-01') =>
	gateway.api<Voucher>('POST', `/companies/${beta.id}/vouchers`, body(text, amount, date));

const stored = ({ gateway, beta }: Stage, id: string) =>
	gateway.api<Voucher>('GET', `/companies/${beta.id}/vouchers/${id}`);

/** Another person at another computer: a browser of their own, signed in. */
async function another(browser: Browser, gateway: Gateway, username: string): Promise<Page> {
	const context = await browser.newContext({ baseURL: gateway.url, locale: 'sv-SE' });
	const page = await context.newPage();
	await signIn(page, gateway, username);
	return page;
}

const live = (page: Page) => page.locator('[data-live]');
const text = (page: Page) => page.getByLabel('Text', { exact: true });
const save = (page: Page) => page.getByRole('button', { name: 'Spara verifikationen' });

test('what one does shows with the other, and who is here', async ({ page, stage, browser }) => {
	await layOut(stage);
	const { gateway, beta } = stage;
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${beta.id}/vouchers`);
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	// Alone, and told what others do as they do it.
	await expect(live(page)).toHaveAttribute('data-live', 'live');
	await live(page).click();
	await expect(page.getByRole('menu')).toContainText('Det andra gör visas direkt');
	await expect(page.getByRole('menu')).toContainText('Ingen annan är inne i företaget just nu.');
	await expectAccessible(page);
	await page.keyboard.press('Escape');

	const dans = await another(browser, gateway, 'dan');
	await dans.goto(`/c/${beta.id}/vouchers`);
	await expect(live(dans)).toHaveAttribute('data-live', 'live');
	// Each sees the other; nobody sees themselves.
	await expect(live(page)).toContainText('1 annan är inne');
	await expect(live(dans)).toContainText('1 annan är inne');
	await live(page).click();
	await expect(page.getByRole('menu')).toContainText('Dan Falk');
	await expect(page.getByRole('menu')).not.toContainText('Anna Berg');
	await page.keyboard.press('Escape');

	// A voucher that is entered elsewhere is in both lists without asking.
	const made = await enter(stage, 'Hyra mars');
	for (const one of [page, dans])
		await expect(one.getByRole('row', { name: /Hyra mars/ })).toBeVisible();

	// Dan opens it to change it: Anna is told where he is.
	await dans.goto(`/c/${beta.id}/vouchers/${made.id}`);
	await expect(text(dans)).toHaveValue('Hyra mars');
	await live(page).click();
	const dan = page.getByRole('menu').locator('[data-person="dan"]');
	await expect(dan).toContainText('Ändrar en verifikation');
	await picture(page, 'live-who-is-here-sv-light');
	// The way there is a link.
	await dan.click();
	await expect(page).toHaveURL(new RegExp(`/vouchers/${made.id}$`));
	await expect(text(page)).toHaveValue('Hyra mars');
	// Both have it open to change now, and both are told.
	await expect(page.locator('[data-presence="editing"]')).toContainText(
		'Dan Falk ändrar det här just nu.'
	);
	await expect(dans.locator('[data-presence="editing"]')).toContainText(
		'Anna Berg ändrar det här just nu.'
	);
	await expectAccessible(page);

	// Dan leaves: he is no longer at the voucher, and then not in the company.
	await dans.goto(`/c/${beta.id}/vouchers`);
	await expect(page.locator('[data-presence]')).toHaveCount(0);
	await dans.context().close();
	await expect(live(page)).not.toContainText('annan är inne');
});

test('a voucher that somebody else changes while it is open', async ({ page, stage, browser }) => {
	await layOut(stage);
	const { gateway, beta } = stage;
	const made = await enter(stage, 'Hyra april', '9000.00', '2026-04-01');
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${beta.id}/vouchers/${made.id}`);
	await expect(text(page)).toHaveValue('Hyra april');
	await expect(live(page)).toHaveAttribute('data-live', 'live');

	const dans = await another(browser, gateway, 'dan');
	await dans.goto(`/c/${beta.id}/vouchers/${made.id}`);
	await expect(text(dans)).toHaveValue('Hyra april');

	// Nothing is changed here: what Dan saved is shown, and Anna is told.
	await text(dans).fill('Hyra april, kontoret');
	await save(dans).click();
	await expect(dans.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	await expect(text(page)).toHaveValue('Hyra april, kontoret');
	await expect(
		page.getByText('Dan Falk ändrade verifikationen. Den nya versionen visas.')
	).toBeVisible();
	await expect(page.locator('[data-collision]')).toHaveCount(0);

	// Both change it: Anna the date, and Dan the text again.
	await page.getByLabel('Datum *').fill('2026-04-02');
	await dans.goto(`/c/${beta.id}/vouchers/${made.id}`);
	await text(dans).fill('Hyra april, lagret');
	await save(dans).click();
	await expect(dans.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	const clash = page.locator('[data-collision]');
	await expect(clash).toContainText('Dan Falk har ändrat verifikationen');
	// What differs is shown: his text, which she did not touch, and her date.
	await expect(clash.locator('[data-part="text"]')).toContainText('Hyra april, lagret');
	await expect(clash.locator('[data-part="text"]')).toContainText('Inte ändrat här');
	await expect(clash.locator('[data-part="date"]')).toContainText('2026-04-01');
	await expect(clash.locator('[data-part="date"]')).toContainText('2026-04-02');
	// What she has written is still in the form.
	await expect(page.getByLabel('Datum *')).toHaveValue('2026-04-02');
	await expect(text(page)).toHaveValue('Hyra april, kontoret');
	await expectAccessible(page);
	await picture(page, 'live-collision-sv-light');

	// Her changes on top of his: his text and her date, and nothing saved yet.
	await clash.getByRole('button', { name: 'Lägg mina ändringar ovanpå' }).click();
	await expect(clash).toHaveCount(0);
	await expect(text(page)).toHaveValue('Hyra april, lagret');
	await expect(page.getByLabel('Datum *')).toHaveValue('2026-04-02');
	expect((await stored(stage, made.id)).text).toBe('Hyra april, lagret');
	await save(page).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	expect(await stored(stage, made.id)).toMatchObject({
		text: 'Hyra april, lagret',
		date: '2026-04-02'
	});

	// Both change the same thing: she can take what is saved in place of hers.
	await page.goto(`/c/${beta.id}/vouchers/${made.id}`);
	await expect(text(page)).toHaveValue('Hyra april, lagret');
	await text(page).fill('Hennes text');
	await dans.goto(`/c/${beta.id}/vouchers/${made.id}`);
	await text(dans).fill('Hans text');
	await save(dans).click();
	await expect(clash.locator('[data-part="text"]')).toContainText('Hans text');
	await expect(clash.locator('[data-part="text"]')).toContainText('Hennes text');
	await clash.getByRole('button', { name: 'Använd det som är sparat' }).click();
	await expect(clash).toHaveCount(0);
	await expect(text(page)).toHaveValue('Hans text');

	// A change in a window that says nothing of itself is one's own, elsewhere.
	await text(page).fill('Hennes igen');
	const now = await stored(stage, made.id);
	await gateway.api(
		'PUT',
		`/companies/${beta.id}/vouchers/${made.id}`,
		body('Från ett program', '9000.00', '2026-04-02'),
		`"${now.etag}"`
	);
	await expect(clash).toContainText('Du (i ett annat fönster) har ändrat verifikationen');
	await clash.getByRole('button', { name: 'Lägg mina ändringar ovanpå' }).click();
	await expect(text(page)).toHaveValue('Hennes igen');
	await save(page).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	expect((await stored(stage, made.id)).text).toBe('Hennes igen');
	await dans.context().close();
});

test('a voucher that is removed or posted while it is open', async ({ page, stage }) => {
	await layOut(stage);
	const { gateway, beta } = stage;
	const made = await enter(stage, 'Hyra maj', '9000.00', '2026-05-01');
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${beta.id}/vouchers/${made.id}`);
	await text(page).fill('Hyra maj, ändrad');
	await expect(live(page)).toHaveAttribute('data-live', 'live');

	// Removed: what was written is still there, and can be saved as a new one.
	await gateway.api(
		'DELETE',
		`/companies/${beta.id}/vouchers/${made.id}`,
		undefined,
		`"${made.etag}"`
	);
	const gone = page.locator('[data-gone="removed"]');
	await expect(gone).toContainText('Verifikationen har tagits bort');
	await expect(text(page)).toHaveValue('Hyra maj, ändrad');
	await expect(page.getByRole('button', { name: 'Ta bort verifikationen' })).toHaveCount(0);
	await expectAccessible(page);
	await gone.getByRole('button', { name: 'Spara som en ny verifikation' }).click();
	await expect(gone).toHaveCount(0);
	await expect(page.getByText('Det här sparas som en ny verifikation.')).toBeVisible();
	await save(page).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	await expect(page.getByRole('row', { name: /Hyra maj, ändrad/ })).toBeVisible();

	// Posted: it can no longer be changed, and is shown as it stands.
	const next = await enter(stage, 'Hyra juni', '9000.00', '2026-01-10');
	await page.goto(`/c/${beta.id}/vouchers/${next.id}`);
	await text(page).fill('Hyra juni, ändrad');
	await expect(live(page)).toHaveAttribute('data-live', 'live');
	const plan = await gateway.api<{ etag: string }>(
		'GET',
		`/companies/${beta.id}/lock/plan?date=2026-01-31`
	);
	await gateway.api('POST', `/companies/${beta.id}/lock`, {
		date: '2026-01-31',
		plan_etag: plan.etag
	});
	await expect(page.locator('[data-gone="posted"]')).toContainText('Verifikationen har bokförts');
	await expect(text(page)).toHaveCount(0);
	await expect(page.getByText('Hyra juni', { exact: true })).toBeVisible();
	expect((await stored(stage, next.id)).posted).toBe(true);
});

test('a list of which more is shown says that it has changed', async ({ page, stage }) => {
	await layOut(stage);
	const { gateway, beta } = stage;
	// More than a page of them.
	for (let number = 1; number <= 52; ++number)
		await enter(stage, `Rad ${number}`, '10.00', '2026-08-01');
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${beta.id}/vouchers`);
	await expect(page.getByText('50 verifikationer visas')).toBeVisible();
	await expect(live(page)).toHaveAttribute('data-live', 'live');
	// The first page is read again by itself.
	await enter(stage, 'En ny överst', '10.00', '2026-08-02');
	await expect(page.getByRole('row', { name: /En ny överst/ })).toBeVisible();
	await expect(page.locator('[data-list-changed]')).toHaveCount(0);
	// With more of it shown, the reader chooses when.
	await page.getByRole('button', { name: 'Visa fler' }).click();
	await expect(page.getByRole('button', { name: 'Visa fler' })).toHaveCount(0);
	await enter(stage, 'Ännu en ny', '10.00', '2026-08-03');
	const changed = page.locator('[data-list-changed]');
	await expect(changed).toContainText('Listan har ändrats sedan den lästes.');
	await expect(page.getByRole('row', { name: /Ännu en ny/ })).toHaveCount(0);
	// From the top, where nothing that stays in place lies over a row.
	await page.getByRole('heading', { level: 1 }).scrollIntoViewIfNeeded();
	await expectAccessible(page);
	await changed.getByRole('button', { name: 'Läs om' }).click();
	await expect(page.getByRole('row', { name: /Ännu en ny/ })).toBeVisible();
	await expect(changed).toHaveCount(0);
});
