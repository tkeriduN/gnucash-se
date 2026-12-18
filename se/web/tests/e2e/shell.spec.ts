// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, expectAccessible, picture, test } from './bookhost';

test('the views are reached from the keyboard', async ({ signedIn: page, host }) => {
	// The command palette: by name, without the mouse.
	await page.keyboard.press('Control+k');
	const palette = page.getByRole('dialog');
	await expect(palette).toBeVisible();
	await page.keyboard.type('konto');
	await page.keyboard.press('Enter');
	await expect(page).toHaveURL(host.companyPath('/accounts'));
	await expect(page.getByRole('heading', { level: 1, name: 'Kontoplan' })).toBeVisible();
	await expect(page.getByRole('link', { name: 'Kontoplan', exact: true })).toHaveAttribute(
		'aria-current',
		'page'
	);

	// The sidebar, by tabbing to it.
	await page.getByRole('link', { name: 'Ny verifikation' }).focus();
	await page.keyboard.press('Enter');
	await expect(page).toHaveURL(host.companyPath('/vouchers/new'));
	await expect(page.getByRole('link', { name: 'Ny verifikation' })).toHaveAttribute(
		'aria-current',
		'page'
	);
	await expect(page.getByRole('link', { name: 'Verifikationer' })).not.toHaveAttribute(
		'aria-current',
		'page'
	);

	// The help for the keyboard, and Escape to close it.
	await page.keyboard.press('Control+/');
	await expect(page.getByRole('dialog', { name: 'Tangentbordet' })).toBeVisible();
	await expectAccessible(page);
	await page.keyboard.press('Escape');
	await expect(page.getByRole('dialog')).toBeHidden();

	// The sidebar folds away and comes back.
	const sidebar = page.locator('[data-slot="sidebar"]').first();
	await expect(sidebar).toHaveAttribute('data-state', 'expanded');
	await page.keyboard.press('Control+b');
	await expect(sidebar).toHaveAttribute('data-state', 'collapsed');
	await page.keyboard.press('Control+b');
	await expect(sidebar).toHaveAttribute('data-state', 'expanded');
});

test("the language and the theme are the user's choice, and kept", async ({ signedIn: page }) => {
	await expect(page.locator('html')).toHaveAttribute('lang', 'sv');
	await page.getByRole('button', { name: 'Utseende' }).click();
	await page.getByRole('menuitemradio', { name: 'English' }).click();
	await expect(page.locator('html')).toHaveAttribute('lang', 'en');
	await expect(page.getByRole('link', { name: 'Chart of accounts', exact: true })).toBeVisible();

	// The menu stays open, so that both can be set in one go.
	await page.getByRole('menuitemradio', { name: 'Dark' }).click();
	await page.keyboard.press('Escape');
	await expect(page.getByRole('menu')).toBeHidden();
	await expect(page.locator('meta[name="color-scheme"]')).toHaveAttribute('content', 'dark');
	const background = await page.evaluate(() => getComputedStyle(document.body).backgroundColor);
	await expectAccessible(page);
	await picture(page, 'overview-en-dark');

	// Loaded again: the same language and theme, before anything is drawn.
	await page.reload();
	await expect(page.locator('html')).toHaveAttribute('lang', 'en');
	await expect(page.locator('meta[name="color-scheme"]')).toHaveAttribute('content', 'dark');
	await expect(page.getByRole('link', { name: 'Chart of accounts', exact: true })).toBeVisible();
	expect(await page.evaluate(() => getComputedStyle(document.body).backgroundColor)).toBe(
		background
	);

	// Back to following the system.
	await page.getByRole('button', { name: 'Appearance' }).click();
	await page.getByRole('menuitemradio', { name: /Follow the system/ }).click();
	await expect(page.locator('meta[name="color-scheme"]')).toHaveAttribute('content', 'light dark');
});

test('the source of the program is offered', async ({ signedIn: page }) => {
	const source = page.getByRole('link', { name: /Källkod/ });
	await expect(source).toHaveAttribute('href', /^https:\/\//);
});

test('a page that is left alone leaves the server alone', async ({ signedIn: page, host }) => {
	// What a view asks the server, it asks once; nothing asks again on its own.
	for (const path of ['', '/accounts', '/vouchers', '/vouchers/new', '/reports/trial-balance']) {
		await page.goto(host.companyPath(path));
		await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
		await page.waitForLoadState('networkidle');
		let asked = 0;
		const count = (request: { url(): string }) => {
			if (request.url().includes('/api/v1/')) ++asked;
		};
		page.on('request', count);
		await page.waitForTimeout(1500);
		page.off('request', count);
		expect(asked, `requests while ${path || 'the overview'} was left alone`).toBe(0);
	}
});
