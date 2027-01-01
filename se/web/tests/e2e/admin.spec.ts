// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test, type Gateway } from './gateway';

const desk = (page: Page) => page.getByRole('navigation', { name: 'Konto och administration' });

/** What the gateway says of a caller with this key or cookie-less request. */
async function sessionStatus(gateway: Gateway, key: string): Promise<number> {
	const response = await fetch(`${gateway.url}/api/v1/session`, {
		headers: { Authorization: `Bearer ${key}` }
	});
	return response.status;
}

async function signInStatus(gateway: Gateway, username: string, password: string) {
	const response = await fetch(`${gateway.url}/api/v1/session`, {
		method: 'POST',
		headers: { 'Content-Type': 'application/json', Origin: gateway.url },
		body: JSON.stringify({ username, password })
	});
	return response.status;
}

test('the account of one who is signed in: keys, browsers and the password', async ({
	page,
	stage,
	browser
}) => {
	const { gateway } = stage;
	await signIn(page, gateway, 'dan');
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	// Dan administers no organisation: his own account is what there is.
	await expect(desk(page).getByRole('link')).toHaveText(['Företag', 'Mitt konto']);
	await desk(page).getByRole('link', { name: 'Mitt konto' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Mitt konto' })).toBeVisible();
	await expect(page).toHaveTitle('Mitt konto – GnuCash SE');
	await expect(page.getByText('Dan Falk · dan')).toBeVisible();
	await expect(page.getByText('Du har inga nycklar.')).toBeVisible();
	await expectAccessible(page);

	// A key for a program: for one company, to read, shown once.
	await page.getByRole('button', { name: 'Ny nyckel' }).click();
	const dialog = page.getByRole('dialog');
	await dialog.getByLabel('Namn').fill('Löneprogrammet');
	await dialog.getByLabel('Företag').selectOption({ label: 'Alfa AB' });
	await dialog.getByLabel('Högsta roll').selectOption({ label: 'Läsare' });
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Skapa' }).click();
	await expect(dialog.getByRole('heading', { name: 'Nyckeln är skapad' })).toBeVisible();
	const key = await dialog.getByLabel('Nyckel').inputValue();
	expect(key).toMatch(/^gcse_[0-9a-f]{16}_[0-9a-f]{64}$/);
	await expectAccessible(page);
	await picture(page, 'gateway-account-key-sv-light');
	expect(await sessionStatus(gateway, key)).toBe(200);
	await dialog.getByRole('button', { name: 'Klar' }).click();
	const keys = page.getByRole('table', { name: 'API-nycklar' });
	const row = keys.getByRole('row', { name: /Löneprogrammet/ });
	await expect(row).toContainText('Alfa AB');
	await expect(row).toContainText('Läsare');
	await expect(row).toContainText('Giltig');
	// The key is nowhere on the page once the dialog is closed.
	await expect(page.getByText(key)).toHaveCount(0);
	await row.getByRole('button', { name: 'Återkalla Löneprogrammet' }).click();
	await expect(row).toContainText('Återkallad');
	expect(await sessionStatus(gateway, key)).toBe(401);

	// Another browser that Dan is signed in with, and signs out from here.
	const other = await browser.newContext({ baseURL: gateway.url });
	const elsewhere = await other.newPage();
	await signIn(elsewhere, gateway, 'dan');
	await expect(elsewhere.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	await page.reload();
	const sessions = page.getByRole('table', { name: 'Inloggade webbläsare' });
	await expect(sessions.getByRole('row')).toHaveCount(3);
	await expect(sessions.getByText('Den här')).toHaveCount(1);
	await expectAccessible(page);
	await picture(page, 'gateway-account-sv-light');
	await sessions.getByRole('button', { name: /^Logga ut / }).click();
	await expect(sessions.getByRole('row')).toHaveCount(2);
	await elsewhere.reload();
	await expect(elsewhere.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await other.close();

	// A new password, with the one of now.
	const old = gateway.passwords.get('dan')!;
	const chosen = 'dan-har-bytt-lösenord-själv';
	await page.getByLabel('Nuvarande lösenord').fill('inte-dans-lösenord');
	await page.getByLabel('Nytt lösenord').fill(chosen);
	await page.getByRole('button', { name: 'Byt lösenord' }).click();
	await expect(page.getByRole('alert')).toHaveText('Det nuvarande lösenordet stämmer inte.');
	await expect(page.getByLabel('Nuvarande lösenord')).toHaveAttribute('aria-invalid', 'true');
	await expectAccessible(page);
	await page.getByLabel('Nuvarande lösenord').fill(old);
	await page.getByRole('button', { name: 'Byt lösenord' }).click();
	await expect(page.getByText('Lösenordet är bytt.')).toBeVisible();
	gateway.passwords.set('dan', chosen);
	// The session went on under a new cookie: loaded again he is still in,
	// and what he does next is taken (the value against other sites is new).
	await page.reload();
	await expect(page.getByRole('heading', { level: 1, name: 'Mitt konto' })).toBeVisible();
	await page.getByRole('button', { name: 'Ny nyckel' }).click();
	await page.getByRole('dialog').getByLabel('Namn').fill('Efter bytet');
	await page.getByRole('dialog').getByRole('button', { name: 'Skapa' }).click();
	await expect(page.getByRole('heading', { name: 'Nyckeln är skapad' })).toBeVisible();
	expect(await signInStatus(gateway, 'dan', old)).toBe(401);
	expect(await signInStatus(gateway, 'dan', chosen)).toBe(201);
});

test('an administrator adds a user, who chooses a password with the link', async ({
	page,
	stage,
	browser
}) => {
	const { gateway } = stage;
	await signIn(page, gateway, 'anna');
	await expect(desk(page).getByRole('link')).toHaveText([
		'Företag',
		'Mitt konto',
		'Användare',
		'Inloggning',
		'Alla företag',
		'E-post',
		'Logg',
		'Organisationen'
	]);
	await desk(page).getByRole('link', { name: 'Användare' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Användare' })).toBeVisible();
	const users = page.getByRole('table', { name: 'Användare' });
	await expect(users.getByRole('row', { name: /^anna/ })).toContainText('Administratör');
	await expect(users.getByRole('row', { name: /^cia/ })).toContainText('Har inte valt lösenord');
	await expectAccessible(page);
	await picture(page, 'gateway-users-sv-light');

	await page.getByRole('button', { name: 'Ny användare' }).click();
	const dialog = page.getByRole('dialog');
	await dialog.getByLabel('Användarnamn').fill('Eva Lind');
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Lägg till' }).click();
	await expect(dialog.getByRole('alert')).toContainText('Ett användarnamn har 3–64 tecken');
	await dialog.getByLabel('Användarnamn').fill('eva');
	await dialog.getByLabel('Namn', { exact: true }).fill('Eva Lind');
	await dialog.getByRole('button', { name: 'Lägg till' }).click();

	// The link is handed over; whoever adds the user never sees a password.
	await expect(page.getByRole('heading', { name: 'Länk för eva' })).toBeVisible();
	const link = await page.getByRole('dialog').getByRole('textbox', { name: 'Länk' }).inputValue();
	const token = /#set-password=([0-9a-f]{64})$/.exec(link)![1];
	await expectAccessible(page);
	await picture(page, 'gateway-user-link-sv-light');
	await page.getByRole('dialog').getByRole('button', { name: 'Klar' }).click();
	await expect(page.getByText(token)).toHaveCount(0);
	const row = users.getByRole('row', { name: /^eva/ });
	await expect(row).toContainText('Eva Lind');
	await expect(row).toContainText('Har inte valt lösenord');

	const other = await browser.newContext({ baseURL: gateway.url });
	const evas = await other.newPage();
	await evas.goto(gateway.linkUrl(token));
	await evas.getByLabel('Nytt lösenord').fill('eva-väljer-sitt-eget-lösenord');
	await evas.getByRole('button', { name: 'Spara lösenordet' }).click();
	await expect(evas.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	gateway.passwords.set('eva', 'eva-väljer-sitt-eget-lösenord');
	await signIn(evas, gateway, 'eva');
	await expect(evas.getByText('Du har ingen roll i något företag ännu.')).toBeVisible();
	// She administers nothing, and is told so if she tries the address.
	await expect(desk(evas).getByRole('link')).toHaveText(['Företag', 'Mitt konto']);
	await evas.goto('/admin/users');
	await expect(evas.getByRole('alert')).toContainText('Din roll tillåter inte det här.');

	// Disabled, she is out at once; let in again, the password holds.
	await page.reload();
	await expect(row).toContainText('Aktiv');
	await row.getByRole('button', { name: 'Åtgärder för eva' }).click();
	await page.getByRole('menuitem', { name: 'Stäng av' }).click();
	await expect(row).toContainText('Avstängd');
	await evas.reload();
	await expect(evas.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	expect(await signInStatus(gateway, 'eva', gateway.passwords.get('eva')!)).toBe(401);
	await row.getByRole('button', { name: 'Åtgärder för eva' }).click();
	await page.getByRole('menuitem', { name: 'Släpp in igen' }).click();
	await expect(row).toContainText('Aktiv');
	expect(await signInStatus(gateway, 'eva', gateway.passwords.get('eva')!)).toBe(201);
	await other.close();

	// Another name; and a new link for one who has forgotten.
	await row.getByRole('button', { name: 'Åtgärder för eva' }).click();
	await page.getByRole('menuitem', { name: 'Ändra namn och e-post' }).click();
	await page.getByRole('dialog').getByLabel('Namn').fill('Eva Lind-Berg');
	await page.getByRole('dialog').getByRole('button', { name: 'Spara' }).click();
	await expect(row).toContainText('Eva Lind-Berg');
	await row.getByRole('button', { name: 'Åtgärder för eva' }).click();
	await page.getByRole('menuitem', { name: 'Ny länk för lösenord' }).click();
	await expect(page.getByRole('heading', { name: 'Länk för eva' })).toBeVisible();
	expect(
		await page.getByRole('dialog').getByRole('textbox', { name: 'Länk' }).inputValue()
	).not.toContain(token);
	await page.getByRole('dialog').getByRole('button', { name: 'Klar' }).click();

	// The last administrator stays one.
	await users
		.getByRole('row', { name: /^anna/ })
		.getByRole('button', { name: 'Åtgärder för anna' })
		.click();
	await page.getByRole('menuitem', { name: 'Stäng av' }).click();
	await expect(
		page.getByText('Den sista administratören kan inte stängas av eller fråntas rollen.')
	).toBeVisible();
	await expect(users.getByRole('row', { name: /^anna/ })).toContainText('Aktiv');
});

test('an administrator makes a company and sees to the members of every one', async ({
	page,
	stage
}) => {
	const { gateway, beta } = stage;
	await signIn(page, gateway, 'anna');
	await desk(page).getByRole('link', { name: 'Alla företag' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Alla företag' })).toBeVisible();
	const companies = page.getByRole('table', { name: 'Alla företag' });
	await expect(companies.getByRole('row', { name: /^Alfa AB/ })).toContainText('Administratör');
	await expectAccessible(page);

	// A new company, with the chart of accounts that is offered first.
	await page.getByRole('button', { name: 'Nytt företag' }).click();
	const dialog = page.getByRole('dialog');
	await expect(dialog.getByLabel('Kontoplan')).toHaveValue('bas-2026-ab-k2');
	await dialog.getByRole('button', { name: 'Skapa' }).click();
	await expect(dialog.getByRole('alert')).toHaveText('Företaget behöver ett namn.');
	await dialog.getByLabel('Företagets namn').fill('Gamma Handel AB');
	await dialog.getByLabel('Organisationsnummer').fill('556000-0003');
	await expectAccessible(page);
	await picture(page, 'gateway-new-company-sv-light');
	await dialog.getByRole('button', { name: 'Skapa' }).click();
	await expect(page.getByText('Gamma Handel AB är skapat.')).toBeVisible({ timeout: 30_000 });
	const gamma = companies.getByRole('row', { name: /^Gamma Handel AB/ });
	await expect(gamma).toContainText('556000-0003');
	await expect(gamma).toContainText('Klart', { timeout: 30_000 });
	await expectAccessible(page);
	await picture(page, 'gateway-all-companies-sv-light');
	await gamma.getByRole('link', { name: 'Öppna Gamma Handel AB' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Gamma Handel AB' })).toBeVisible();
	await page.getByRole('link', { name: 'Kontoplan', exact: true }).click();
	// A chart of this size takes its time in a build without optimisation.
	await expect(page.getByText('1280 av 1280')).toBeVisible({ timeout: 20_000 });
	await expect(page.getByText('Kassa och bank')).toBeVisible();

	// The members of a company, from the list of them all.
	await page.goto('/admin/companies');
	await companies.getByRole('link', { name: 'Medlemmar i Beta AB' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Medlemmar i Beta AB' })).toBeVisible();
	const members = page.getByRole('table', { name: 'Medlemmar' });
	await expect(members.getByRole('row', { name: /^dan/ })).toBeVisible();
	await page.getByLabel('Användarnamn').fill('nobody');
	await page.getByRole('button', { name: 'Lägg till' }).click();
	await expect(page.getByRole('alert')).toHaveText('Användaren finns inte.');
	await page.getByLabel('Användarnamn').fill('Bob');
	await page.getByLabel('Roll', { exact: true }).selectOption({ label: 'Registrerare' });
	await page.getByRole('button', { name: 'Lägg till' }).click();
	const bob = members.getByRole('row', { name: /^bob/ });
	await expect(bob).toContainText('Bob Ek');
	await expect(bob.getByLabel('Roll för bob')).toHaveValue('clerk');
	await expectAccessible(page);
	await picture(page, 'gateway-members-sv-light');
	await bob.getByLabel('Roll för bob').selectOption({ label: 'Läsare' });
	await expect(page.getByText('Rollen är sparad.').first()).toBeVisible();
	const listed = await gateway.api<{ items: { username: string; role: string }[] }>(
		'GET',
		`/companies/${beta.id}/members`
	);
	expect(listed.items.find((one) => one.username === 'bob')?.role).toBe('reader');
	await bob.getByRole('button', { name: 'Ta bort bob' }).click();
	await expect(members.getByRole('row', { name: /^bob/ })).toHaveCount(0);
	// What was done is in the company's part of the log.
	const log = page.getByRole('table', { name: 'Senaste ändringar' });
	await expect(log.getByRole('row').nth(1)).toContainText('Tog bort roll i företag');
	await expect(log.getByRole('row').nth(1)).toContainText('anna');
});

test('an administrator takes a company away, when its name is written', async ({ page, stage }) => {
	const { gateway } = stage;
	const made = await gateway.api<{ id: string }>('POST', '/companies', { name: 'Prov och fel AB' });
	await signIn(page, gateway, 'anna');
	await page.goto(`/admin/companies/${made.id}`);
	await page.getByRole('button', { name: 'Ta bort företaget …' }).click();
	const dialog = page.getByRole('dialog', { name: 'Ta bort Prov och fel AB?' });
	const name = dialog.getByLabel('Skriv företagets namn för att bekräfta');
	await name.fill('Prov AB');
	await dialog.getByRole('button', { name: 'Ta bort' }).click();
	await expect(dialog.getByRole('alert')).toHaveText('Namnet är inte företagets.');
	await expect(name).toBeFocused();
	await expectAccessible(page);
	await picture(page, 'gateway-remove-company-sv-light');
	await name.fill('Prov och fel AB');
	await name.press('Enter');
	await expect(page.getByText('Prov och fel AB är borttaget.')).toBeVisible({ timeout: 30_000 });
	const companies = page.getByRole('table', { name: 'Alla företag' });
	await expect(companies.getByRole('row', { name: /^Alfa AB/ })).toBeVisible();
	await expect(companies.getByRole('row', { name: /^Prov och fel AB/ })).toHaveCount(0);
});

test('the administrator of a company sees to its members, and of no other', async ({
	page,
	stage
}) => {
	const { gateway, alfa, beta } = stage;
	await signIn(page, gateway, 'dan');
	await page.goto(`/c/${beta.id}`);
	await expect(page.getByRole('heading', { level: 1, name: 'Beta AB' })).toBeVisible();
	const menu = page.getByRole('navigation', { name: 'Huvudmeny' });
	await menu.getByRole('link', { name: 'Medlemmar' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Medlemmar' })).toBeVisible();
	const members = page.getByRole('table', { name: 'Medlemmar' });
	await page.getByLabel('Användarnamn').fill('cia');
	await page.getByRole('button', { name: 'Lägg till' }).click();
	await expect(members.getByRole('row', { name: /^cia/ })).toContainText('Cia Dahl');
	await expectAccessible(page);

	// The user menu leads to his own account, and to nothing of the organisation's.
	await page.getByRole('button', { name: 'dan', exact: true }).click();
	await expect(page.getByRole('menuitem', { name: 'Mitt konto' })).toBeVisible();
	await expect(page.getByRole('menuitem', { name: 'Användare' })).toHaveCount(0);
	await page.keyboard.press('Escape');

	// In Alfa he reads: no such view, and the address says why.
	await page.goto(`/c/${alfa.id}`);
	await expect(page.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	await expect(menu.getByRole('link', { name: 'Medlemmar' })).toHaveCount(0);
	await page.goto(`/c/${alfa.id}/members`);
	await expect(page.getByText('Din roll tillåter inte det här.')).toBeVisible();
});

test('the log says who did what, for the organisation and for one company', async ({
	page,
	stage
}) => {
	const { gateway, beta } = stage;
	await gateway.api('PUT', `/companies/${beta.id}/members/bob`, { role: 'reader' });
	await gateway.api('DELETE', `/companies/${beta.id}/members/bob`);
	await signIn(page, gateway, 'anna');
	await page.getByRole('link', { name: /Alfa AB/ }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	// From a company, by the user menu.
	await page.getByRole('button', { name: 'anna' }).click();
	await page.getByRole('menuitem', { name: 'Logg', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Logg' })).toBeVisible();
	const log = page.getByRole('table', { name: 'Logg' });
	await expect(log.getByRole('row').nth(1)).toContainText('Loggade in');
	await expect(log.getByRole('row').nth(1)).toContainText('anna');
	await expect(log.getByRole('row', { name: /Tog bort roll i företag/ }).first()).toContainText(
		'Beta AB'
	);
	await expectAccessible(page);
	await picture(page, 'gateway-log-sv-light');

	// What is about one company.
	await page.getByLabel('Företag').selectOption({ label: 'Beta AB' });
	await expect(log.getByRole('row').nth(1)).toContainText('Tog bort roll i företag');
	const rows = await log.getByRole('row').count();
	expect(rows).toBeGreaterThan(2);
	for (let index = 1; index < rows; index += 1)
		await expect(log.getByRole('row').nth(index)).toContainText('Beta AB');
	// No link, key or password is in it.
	const whole = await log.innerText();
	expect(whole).not.toMatch(/[0-9a-f]{64}/);
});
