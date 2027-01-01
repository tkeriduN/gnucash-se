// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test } from './gateway';

/**
 * Signing in through a sign-in service (OpenID Connect): the gateway of
 * this file listens where it says that it is, and beside it runs the
 * service of the tests (se/gateway/test/sign-in-service.py), which shows a
 * page with a link for each person it knows. Its certificate is its own,
 * which the browser is told not to mind; the gateway is told to trust it.
 * Design: docs/design/22-sign-in.md, section 3.
 */
test.use({ signInService: true, ignoreHTTPSErrors: true });

const serviceName = 'Byråns konto';

test('an administrator adds a sign-in service, and users sign in through it', async ({
	page,
	browser,
	stage
}) => {
	test.slow();
	const { gateway, alfa } = stage;
	const service = gateway.service;
	service.tell('main', {
		client_id: 'gcse-web',
		client_secret: 'attrappens-hemlighet-i-testet',
		people: {
			bob: { sub: 'bob-1', email: 'bob@exempel.se', email_verified: true, name: 'Bob Ek' },
			eve: { sub: 'eve-1', email: 'eve@exempel.se', email_verified: true, name: 'Eve Holm' },
			nej: { sub: 'nej-1', deny: true }
		}
	});

	// Without a service the sign-in page has only the form.
	await page.goto('/');
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await expect(page.getByRole('link', { name: /^Logga in med / })).toHaveCount(0);

	// Anna gives Bob the address that the service knows him by.
	await signIn(page, gateway, 'anna');
	await page.goto('/admin/users');
	await page.getByRole('button', { name: 'Åtgärder för bob' }).click();
	await page.getByRole('menuitem', { name: 'Ändra namn och e-post' }).click();
	await page.getByLabel('E-postadress').fill('bob@exempel.se');
	await page.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByRole('cell', { name: 'bob@exempel.se' })).toBeVisible();
	// Nobody is linked to a service yet: there is no column for it.
	await expect(page.getByRole('columnheader', { name: 'Inloggningstjänst' })).toHaveCount(0);

	// She adds the service.
	await page.goto('/admin/sign-in');
	await expect(page.getByRole('heading', { level: 2, name: 'Inloggningstjänster' })).toBeVisible();
	await expect(page.getByText('Ingen inloggningstjänst är upplagd.')).toBeVisible();
	await expectAccessible(page);
	await page.getByRole('button', { name: 'Lägg till tjänst' }).click();
	const dialog = page.getByRole('dialog', { name: 'Lägg till inloggningstjänst' });
	await expect(dialog.getByText('Adressen visas när kortnamnet är ifyllt.')).toBeVisible();
	await dialog.locator('#service-name').fill(serviceName);
	await dialog.getByLabel('Kortnamn').fill('main');
	// What has to be registered with the service is shown, to copy.
	await expect(dialog.getByLabel('Adress att registrera hos tjänsten')).toHaveValue(
		`${gateway.url}/sign-in/main/callback`
	);
	const secret = dialog.getByLabel('Klienthemlighet');
	await expect(secret).toHaveAttribute('type', 'password');
	await dialog.getByLabel('Klient-id').fill('gcse-web');
	await secret.fill('attrappens-hemlighet-i-testet');
	await dialog.getByLabel('Koppla användare på bekräftad e-postadress').check();
	await expectAccessible(page);

	// An address that is not https is not one.
	await dialog.getByLabel('Utfärdare').fill('http://127.0.0.1:9/main');
	await dialog.getByRole('button', { name: 'Lägg till' }).click();
	await expect(dialog.getByRole('alert')).toContainText(
		'Uppgifterna om inloggningstjänsten godtogs inte.'
	);
	await expect(dialog.getByLabel('Utfärdare')).toHaveAttribute('aria-invalid', 'true');
	// What was typed is still there, the secret too.
	await expect(secret).toHaveValue('attrappens-hemlighet-i-testet');

	await dialog.getByLabel('Utfärdare').fill(service.issuer('main'));
	await picture(page, 'gateway-sign-in-service-add-sv-light');
	await dialog.getByRole('button', { name: 'Lägg till' }).click();
	await expect(dialog).toHaveCount(0);
	const row = page.getByRole('row', { name: new RegExp(serviceName) });
	await expect(row).toContainText('main');
	await expect(row).toContainText(service.issuer('main'));
	await expect(row).toContainText('På');
	await expect(row).toContainText('Kopplar på e-postadress');
	await expect(page.getByText('attrappens-hemlighet-i-testet')).toHaveCount(0);
	await expectAccessible(page);
	await picture(page, 'gateway-sign-in-services-sv-light');

	// Bob's browser: the sign-in page has a way through the service.
	const his = await browser.newContext({ baseURL: gateway.url, ignoreHTTPSErrors: true });
	const bob = await his.newPage();
	await bob.goto('/');
	const through = bob.getByRole('link', { name: `Logga in med ${serviceName}` });
	await expect(through).toBeVisible();
	await expectAccessible(bob);
	await picture(bob, 'gateway-sign-in-with-service-sv-light');
	await through.click();
	// He is at the service now, which asks who he is.
	await expect(bob.getByRole('heading', { name: 'Sign in at main' })).toBeVisible();
	expect(bob.url().startsWith(`${service.issuer('main')}/auth?`)).toBe(true);
	await bob.getByRole('link', { name: 'bob', exact: true }).click();
	// Back, signed in, and taken to his one company; nothing of the way
	// here is left in the address.
	await expect(bob.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();
	expect(bob.url()).toBe(`${gateway.url}/c/${alfa.id}`);
	await bob.getByRole('button', { name: 'bob' }).click();
	await expect(bob.getByText('bob · Läsare')).toBeVisible();
	await bob.keyboard.press('Escape');
	// His account says how this browser was let in.
	await bob.goto('/account');
	await expect(
		bob.getByRole('row', { name: /Den här/ }).getByText('Genom inloggningstjänst')
	).toBeVisible();
	await expectAccessible(bob);
	await his.close();

	// One whom the service knows and this server does not is told so, and
	// the reason is taken out of the address.
	const hers = await browser.newContext({ baseURL: gateway.url, ignoreHTTPSErrors: true });
	const eve = await hers.newPage();
	await eve.goto('/');
	await eve.getByRole('link', { name: `Logga in med ${serviceName}` }).click();
	await eve.getByRole('link', { name: 'eve', exact: true }).click();
	await expect(eve.getByRole('alert')).toHaveText(
		'Inloggningstjänsten känner dig, men du har ingen användare här. Be en administratör lägga till dig.'
	);
	expect(eve.url()).toBe(`${gateway.url}/`);
	await expect(eve.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await expectAccessible(eve);
	await picture(eve, 'gateway-sign-in-service-refused-sv-light');
	// One whom the service turns away.
	await eve.getByRole('link', { name: `Logga in med ${serviceName}` }).click();
	await eve.getByRole('link', { name: 'nej', exact: true }).click();
	await expect(eve.getByRole('alert')).toHaveText('Inloggningen avbröts hos inloggningstjänsten.');
	await hers.close();

	// Anna sees who is linked, and what happened.
	await page.goto('/admin/users');
	await expect(page.getByRole('columnheader', { name: 'Inloggningstjänst' })).toBeVisible();
	await expect(page.getByRole('row', { name: /^bob/ })).toContainText(serviceName);
	await page.goto('/admin/log');
	await expect(page.getByText('Lade till inloggningstjänst')).toBeVisible();
	await expect(page.getByText('Kopplades till inloggningstjänst')).toBeVisible();
	await expect(
		page.getByText('Misslyckad inloggning genom inloggningstjänst').first()
	).toBeVisible();

	// She takes Bob's link away.
	await page.goto('/admin/users');
	await page.getByRole('button', { name: 'Åtgärder för bob' }).click();
	await page.getByRole('menuitem', { name: `Ta bort kopplingen till ${serviceName} …` }).click();
	const unlink = page.getByRole('dialog', {
		name: `Ta bort kopplingen mellan bob och ${serviceName}?`
	});
	await expectAccessible(page);
	await unlink.getByRole('button', { name: 'Ta bort kopplingen' }).click();
	await expect(page.getByText(`bob är inte längre kopplad till ${serviceName}.`)).toBeVisible();
	await expect(page.getByRole('columnheader', { name: 'Inloggningstjänst' })).toHaveCount(0);

	// A service that is turned off is no longer on the sign-in page.
	await page.goto('/admin/sign-in');
	await page.getByRole('button', { name: `Åtgärder för ${serviceName}` }).click();
	await page.getByRole('menuitem', { name: 'Ändra …' }).click();
	const change = page.getByRole('dialog', { name: `Ändra ${serviceName}` });
	// The short name is what it is, and the secret is not read back.
	await expect(change.getByLabel('Kortnamn')).toHaveCount(0);
	await expect(change.getByLabel('Klienthemlighet')).toHaveValue('');
	await expect(change.getByText('Lämna tomt för att behålla den som är sparad.')).toBeVisible();
	await change.getByLabel('På', { exact: true }).uncheck();
	await change.getByRole('button', { name: 'Spara' }).click();
	await expect(change).toHaveCount(0);
	await expect(page.getByRole('row', { name: new RegExp(serviceName) })).toContainText('Av');
	const other = await browser.newContext({ baseURL: gateway.url });
	const anyone = await other.newPage();
	await anyone.goto('/');
	await expect(anyone.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await expect(anyone.getByRole('link', { name: /^Logga in med / })).toHaveCount(0);
	await other.close();

	// And taken away it is gone.
	await page.getByRole('button', { name: `Åtgärder för ${serviceName}` }).click();
	await page.getByRole('menuitem', { name: 'Ta bort …' }).click();
	const removal = page.getByRole('dialog', { name: `Ta bort ${serviceName}?` });
	await expect(removal).toContainText('Knappen försvinner från inloggningssidan.');
	await removal.getByRole('button', { name: 'Ta bort', exact: true }).click();
	await expect(page.getByText('Ingen inloggningstjänst är upplagd.')).toBeVisible();
});

test('the sign-in services read well in English, in the dark and on a phone', async ({
	page,
	stage
}) => {
	const { gateway } = stage;
	await signIn(page, gateway, 'anna');
	await page.setViewportSize({ width: 390, height: 844 });
	await page.emulateMedia({ colorScheme: 'dark' });
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	await page.goto('/admin/sign-in');
	await expect(page.getByRole('heading', { level: 2, name: 'Sign-in services' })).toBeVisible();
	await page.getByRole('button', { name: 'Add service' }).click();
	const dialog = page.getByRole('dialog', { name: 'Add a sign-in service' });
	await dialog.getByLabel('Short name').fill('main');
	await expect(dialog.getByLabel('Address to register with the service')).toHaveValue(
		`${gateway.url}/sign-in/main/callback`
	);
	await expectAccessible(page);
	await picture(page, 'gateway-sign-in-service-add-en-dark-phone');
	expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);
});
