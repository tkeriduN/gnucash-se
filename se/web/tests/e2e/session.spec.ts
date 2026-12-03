// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, expectAccessible, picture, test } from './bookhost';

test('a browser that is not logged in is told how to log in', async ({ page }) => {
	await page.goto('/');
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await expect(page.getByText('gcse open')).toBeVisible();
	await expect(page).toHaveTitle('Logga in – GnuCash SE');
	await expectAccessible(page);
	await picture(page, 'sign-in-sv-light');

	// An address of the client's own is the client, also when not logged in.
	await page.goto('/c/whatever/vouchers');
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
});

test('the one-time code logs the browser in, once', async ({ page, host, browser }) => {
	const url = await host.loginUrl();
	await page.goto(url);
	await expect(page.getByRole('heading', { level: 1, name: 'Testbolaget AB' })).toBeVisible();
	await expect(page).toHaveTitle('Testbolaget AB – GnuCash SE');
	// The code is out of the address, and the page is the company's.
	expect(page.url()).toBe(`${host.url}${host.companyPath()}`);
	await expect(page.getByText('556000-0000')).toBeVisible();
	await expect(page.getByText('Inget är bokfört än')).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'overview-sv-light');

	// Loaded again, the browser is still logged in: the cookie, not the code.
	await page.reload();
	await expect(page.getByRole('heading', { level: 1, name: 'Testbolaget AB' })).toBeVisible();

	// The same address in another browser logs nobody in.
	const other = await browser.newContext();
	const stranger = await other.newPage();
	await stranger.goto(url);
	await expect(
		stranger.getByRole('heading', { level: 1, name: 'Koden gäller inte' })
	).toBeVisible();
	expect(stranger.url()).not.toContain('code=');
	await other.close();
});

test('signing out ends the session', async ({ signedIn: page, host }) => {
	await page.getByRole('button', { name: 'local' }).click();
	await expect(page.getByText('Administratör')).toBeVisible();
	await page.getByRole('menuitem', { name: 'Logga ut' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();

	// And it is over on the server too: the page stays out after a reload.
	await page.goto(host.companyPath());
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
});

test('a session that the server no longer knows is said to be over', async ({
	page,
	host,
	context
}) => {
	await page.goto(await host.loginUrl());
	await expect(page.getByRole('heading', { level: 1, name: 'Testbolaget AB' })).toBeVisible();
	// As after a restart of the server: the cookie names a session that is gone.
	const cookies = await context.cookies();
	const session = cookies.find((cookie) => cookie.name.startsWith('gcse_session_'));
	expect(session?.httpOnly).toBe(true);
	expect(session?.sameSite).toBe('Strict');
	await context.addCookies([{ ...session!, value: '0'.repeat(64) }]);
	await page.reload();
	await expect(page.getByRole('heading', { level: 1, name: 'Sessionen är slut' })).toBeVisible();
	await expectAccessible(page);
});
