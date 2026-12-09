// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test } from './gateway';

test('a user signs in with a name and a password', async ({ page, stage }) => {
	const { gateway, alfa } = stage;
	await page.goto('/');
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await expect(page).toHaveTitle('Logga in – GnuCash SE');
	// Here nobody is let in with "gcse open": there is a form.
	await expect(page.getByText('gcse open')).toHaveCount(0);
	const username = page.getByLabel('Användarnamn');
	const password = page.getByLabel('Lösenord', { exact: true });
	// The browser and a password manager are told what the fields are.
	await expect(username).toHaveAttribute('autocomplete', 'username');
	await expect(password).toHaveAttribute('autocomplete', 'current-password');
	await expect(password).toHaveAttribute('type', 'password');
	await expectAccessible(page);
	await picture(page, 'gateway-sign-in-sv-light');

	// A wrong password says no more than that it did not work.
	await username.fill('bob');
	await password.fill('inte-bobs-lösenord');
	await password.press('Enter');
	await expect(page.getByRole('alert')).toHaveText('Användarnamnet eller lösenordet stämmer inte.');
	await expect(password).toHaveValue('');
	await expect(username).toHaveValue('bob');
	await expectAccessible(page);

	// What was typed can be looked at.
	await password.fill(gateway.passwords.get('bob')!);
	await page.getByRole('button', { name: 'Visa lösenordet' }).click();
	await expect(password).toHaveAttribute('type', 'text');
	await page.getByRole('button', { name: 'Visa lösenordet' }).click();
	await expect(password).toHaveAttribute('type', 'password');

	// Bob has one company, and is taken straight to it.
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	expect(page.url()).toBe(`${gateway.url}/c/${alfa.id}`);
	await page.getByRole('button', { name: 'bob' }).click();
	await expect(page.getByText('bob · Läsare')).toBeVisible();
	await page.keyboard.press('Escape');

	// Loaded again he is still signed in; signed out he is not.
	await page.reload();
	await expect(page.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	await page.getByRole('button', { name: 'bob' }).click();
	await page.getByRole('menuitem', { name: 'Logga ut' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await page.goto(`/c/${alfa.id}`);
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
});

test('one who has several companies chooses, and goes from one to another', async ({
	page,
	stage
}) => {
	const { gateway, alfa, beta } = stage;
	await signIn(page, gateway, 'anna');
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	await expect(page).toHaveTitle('Välj företag – GnuCash SE');
	await expect(page.getByText('Inloggad som Anna Berg')).toBeVisible();
	const companies = page.getByRole('list', { name: 'Företag' }).getByRole('link');
	await expect(companies).toHaveCount(2);
	await expect(companies.nth(0)).toContainText('Alfa AB');
	await expect(companies.nth(0)).toContainText('556000-0001');
	await expect(companies.nth(0)).toContainText('Administratör');
	await expectAccessible(page);
	await picture(page, 'gateway-companies-sv-light');

	// With the keyboard alone.
	await companies.nth(1).focus();
	await page.keyboard.press('Enter');
	await expect(page.getByRole('heading', { level: 1, name: 'Beta AB' })).toBeVisible();
	expect(page.url()).toBe(`${gateway.url}/c/${beta.id}`);

	// From one company to the other, in the sidebar.
	const switcher = page.getByRole('button', { name: /^Byt företag:.*Beta AB$/ });
	await switcher.click();
	await expect(page.getByRole('menuitem', { name: /Beta AB/ })).toHaveAttribute(
		'aria-current',
		'true'
	);
	await expectAccessible(page);
	await picture(page, 'gateway-switch-company-sv-light');
	await page.getByRole('menuitem', { name: /Alfa AB/ }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	expect(page.url()).toBe(`${gateway.url}/c/${alfa.id}`);
	await expect(page.getByText('556000-0001')).toBeVisible();

	// And back to all of them.
	await page.getByRole('button', { name: /^Byt företag:.*Alfa AB$/ }).click();
	await page.getByRole('menuitem', { name: 'Alla företag' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	await page.getByRole('button', { name: 'Logga ut' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
});

test('what a user may do differs from company to company', async ({ page, stage }) => {
	const { gateway, alfa, beta } = stage;
	await signIn(page, gateway, 'dan');
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();

	// In Alfa Dan reads.
	await page.goto(`/c/${alfa.id}`);
	await expect(page.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	const menu = page.getByRole('navigation', { name: 'Huvudmeny' });
	await expect(menu.getByRole('link', { name: 'Verifikationer' })).toBeVisible();
	await expect(menu.getByRole('link', { name: 'Ny verifikation' })).toHaveCount(0);
	await page.getByRole('button', { name: 'dan' }).click();
	await expect(page.getByText('dan · Läsare')).toBeVisible();
	await page.keyboard.press('Escape');

	// In Beta he is the administrator, and what he does there is his:
	// a change goes through, signed by him.
	await page.goto(`/c/${beta.id}`);
	await expect(page.getByRole('heading', { level: 1, name: 'Beta AB' })).toBeVisible();
	await expect(menu.getByRole('link', { name: 'Ny verifikation' })).toBeVisible();
	await page.getByRole('button', { name: 'dan' }).click();
	await expect(page.getByText('dan · Administratör')).toBeVisible();
	await page.keyboard.press('Escape');
	const made = await page.evaluate(async (company) => {
		const session = (await (await fetch('/api/v1/session')).json()) as { csrf_token: string };
		const response = await fetch(`/api/v1/companies/${company}/accounts`, {
			method: 'POST',
			headers: { 'Content-Type': 'application/json', 'X-GCSE-CSRF': session.csrf_token },
			body: JSON.stringify({ number: '1930', name: 'Företagskonto', type: 'bank' })
		});
		return response.status;
	}, beta.id);
	expect(made).toBe(201);
	const history = await gateway.api<{ items: { signature?: string }[] }>(
		'GET',
		`/companies/${beta.id}/history?order=desc&limit=1`
	);
	expect(history.items[0].signature).toBe('dan');
	// The same in Alfa is refused by the server, whatever the page shows.
	const refused = await page.evaluate(async (company) => {
		const session = (await (await fetch('/api/v1/session')).json()) as { csrf_token: string };
		const response = await fetch(`/api/v1/companies/${company}/accounts`, {
			method: 'POST',
			headers: { 'Content-Type': 'application/json', 'X-GCSE-CSRF': session.csrf_token },
			body: JSON.stringify({ number: '1930', name: 'Företagskonto', type: 'bank' })
		});
		return response.status;
	}, alfa.id);
	expect(refused).toBe(403);
});

test('a link from an administrator lets the user choose a password', async ({
	page,
	stage,
	browser
}) => {
	const { gateway, ciasLink } = stage;
	const link = gateway.linkUrl(ciasLink);
	await page.goto(link);
	await expect(page.getByRole('heading', { level: 1, name: 'Välj lösenord' })).toBeVisible();
	await expect(page).toHaveTitle('Välj lösenord – GnuCash SE');
	// The token is out of the address as soon as it is read.
	expect(page.url()).toBe(`${gateway.url}/`);
	const password = page.getByLabel('Nytt lösenord');
	await expect(password).toHaveAttribute('autocomplete', 'new-password');
	await expectAccessible(page);
	await picture(page, 'gateway-choose-password-sv-light');

	// Too short a password is said to be so, and the link is still good.
	await password.fill('för kort');
	await page.getByRole('button', { name: 'Spara lösenordet' }).click();
	await expect(page.getByRole('alert')).toHaveText('Lösenordet ska ha minst 12 tecken.');
	await expect(password).toHaveAttribute('aria-invalid', 'true');
	await expectAccessible(page);

	const chosen = 'cia-väljer-själv-sitt-lösenord';
	await password.fill(chosen);
	await password.press('Enter');
	// Choosing does not sign in: that is done with the password.
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await expect(page.getByRole('status')).toContainText('Lösenordet är sparat.');
	await page.getByLabel('Användarnamn').fill('cia');
	await page.getByLabel('Lösenord', { exact: true }).fill(chosen);
	await page.getByRole('button', { name: 'Logga in' }).click();
	// Cia has no company yet, and is told so.
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	await expect(page.getByText('Du har ingen roll i något företag ännu.')).toBeVisible();
	await expectAccessible(page);

	// The link was good once.
	const other = await browser.newContext();
	const again = await other.newPage();
	await again.goto(link);
	await again.getByLabel('Nytt lösenord').fill('ett-helt-annat-lösenord');
	await again.getByRole('button', { name: 'Spara lösenordet' }).click();
	await expect(again.getByRole('heading', { level: 1, name: 'Länken gäller inte' })).toBeVisible();
	await expectAccessible(again);
	await again.getByRole('button', { name: 'Till inloggningen' }).click();
	await expect(again.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await other.close();
});

test('a session that the server has ended is said to be over', async ({ page, stage, context }) => {
	const { gateway, alfa } = stage;
	await signIn(page, gateway, 'bob');
	await expect(page.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	// The cookie is the gateway's: not for scripts, not for other sites.
	const cookies = await context.cookies();
	expect(cookies).toHaveLength(1);
	expect(cookies[0].name).toMatch(/^gcse_session_\d+$/);
	expect(cookies[0].httpOnly).toBe(true);
	expect(cookies[0].sameSite).toBe('Strict');
	expect(cookies[0].path).toBe('/');
	expect(await page.evaluate(() => document.cookie)).toBe('');

	// Bob is given a new link and uses it elsewhere: what the old password
	// had let in is let in no more.
	const link = await gateway.api<{ url: string }>('POST', '/users/bob/password-link');
	const token = /#set-password=([0-9a-f]{64})$/.exec(link.url)![1];
	await gateway.choosePassword('bob', token, 'bob-har-bytt-till-ett-nytt');
	await page.getByRole('link', { name: 'Kontoplan' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await expect(page.getByText('sessionen har varit oanvänd för länge')).toBeVisible();
	await signIn(page, gateway, 'bob');
	await expect(page.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	expect(page.url()).toBe(`${gateway.url}/c/${alfa.id}`);
});
