// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { createHmac } from 'node:crypto';
import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test, type Gateway } from './gateway';

/**
 * The second factor (docs/design/22-sign-in.md, section 2): turned on with
 * an authenticator app, asked for when signing in, recovery codes, reset
 * by an administrator, and asked of everyone by the organisation.
 */

/** An authenticator app: the codes of a secret (RFC 6238), each one once. */
class Authenticator {
	readonly #key: Buffer;
	#last = 0;

	constructor(secret: string) {
		const letters = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ234567';
		let bits = '';
		for (const letter of secret.replace(/[\s=]/g, '').toUpperCase())
			bits += letters.indexOf(letter).toString(2).padStart(5, '0');
		this.#key = Buffer.from((bits.match(/.{8}/g) ?? []).map((byte) => Number.parseInt(byte, 2)));
	}

	at(step: number): string {
		const counter = Buffer.alloc(8);
		counter.writeBigUInt64BE(BigInt(step));
		const mac = createHmac('sha1', this.#key).update(counter).digest();
		const value = (mac.readUInt32BE(mac[19] & 15) & 0x7fffffff) % 1_000_000;
		return String(value).padStart(6, '0');
	}

	/** A code that has not been used: that of now, or of the half minute
	 *  after, which the server takes as well. */
	next(): string {
		const now = Math.floor(Date.now() / 30_000);
		this.#last = Math.max(now, this.#last + 1);
		return this.at(this.#last);
	}

	/** A code that is certainly not good now. */
	wrong(): string {
		return this.at(Math.floor(Date.now() / 30_000) - 20);
	}
}

/** A user of their own for a test, with a password. */
async function newUser(gateway: Gateway, username: string, displayName: string) {
	const made = await gateway.api<{ link: { url: string } }>('POST', '/users', {
		username,
		display_name: displayName
	});
	const token = /#set-password=([0-9a-f]{64})$/.exec(made.link.url)![1];
	await gateway.choosePassword(username, token, `${username}-har-ett-långt-lösenord`);
}

/** The first step of signing in: the name and the password. */
async function typePassword(page: Page, gateway: Gateway, username: string) {
	await page.goto('/');
	await page.getByLabel('Användarnamn').fill(username);
	await page.getByLabel('Lösenord', { exact: true }).fill(gateway.passwords.get(username)!);
	await page.getByRole('button', { name: 'Logga in' }).click();
}

/** Go through turning the factor on, where the form for it is shown. */
async function turnOn(page: Page, gateway: Gateway, username: string) {
	await page.locator('#two-factor-password').fill(gateway.passwords.get(username)!);
	await page.getByRole('button', { name: 'Fortsätt' }).click();
	const secret = await page.getByLabel('Nyckel').inputValue();
	expect(secret).toMatch(/^[A-Z2-7]{32}$/);
	const app = new Authenticator(secret);
	return { app, secret };
}

async function recoveryCodes(page: Page): Promise<string[]> {
	// They come with the server's answer: wait for them.
	await expect(page.locator('#recovery-codes li')).toHaveCount(10);
	const codes = await page.locator('#recovery-codes li').allTextContents();
	expect(codes).toHaveLength(10);
	for (const code of codes) expect(code).toMatch(/^[a-z0-9]{4}-[a-z0-9]{4}-[a-z0-9]{4}$/);
	return codes;
}

test('a user turns two-step verification on and signs in with a code', async ({ page, stage }) => {
	const { gateway } = stage;
	await newUser(gateway, 'eva', 'Eva Lind');
	await signIn(page, gateway, 'eva');
	await page.goto('/account');
	const section = page.getByRole('region', { name: /Tvåstegsverifiering/ });
	await expect(section.getByRole('heading', { level: 2 })).toContainText('Av');
	await section.getByRole('button', { name: 'Slå på tvåstegsverifiering' }).click();

	// The password again, and a wrong one is no way in.
	await page.locator('#two-factor-password').fill('inte-evas-lösenord');
	await page.getByRole('button', { name: 'Fortsätt' }).click();
	await expect(section.getByRole('alert')).toHaveText('Det nuvarande lösenordet stämmer inte.');

	// The secret as a QR code and as text; the first code proves the app.
	const { app, secret } = await turnOn(page, gateway, 'eva');
	const qr = section.getByRole('img', { name: 'QR-kod med nyckeln till autentiseringsappen' });
	await expect(qr).toBeVisible();
	expect(await qr.getAttribute('src')).toMatch(/^data:image\/svg\+xml,/);
	const code = page.getByLabel('Skriv koden som appen visar nu');
	await expect(code).toHaveAttribute('autocomplete', 'one-time-code');
	await expectAccessible(page);
	await picture(page, 'two-factor-setup-sv-light');
	await code.fill(app.wrong());
	await section.getByRole('button', { name: 'Slå på', exact: true }).click();
	await expect(section.getByRole('alert')).toContainText('Koden stämmer inte.');
	// Typed with a space in it, as apps show them.
	const first = app.next();
	await code.fill(`${first.slice(0, 3)} ${first.slice(3)}`);
	await section.getByRole('button', { name: 'Slå på', exact: true }).click();

	// The recovery codes, shown this once; nothing of the secret is left.
	await expect(section.getByText('Tvåstegsverifiering är på.')).toBeVisible();
	const codes = await recoveryCodes(page);
	await expect(page.getByText(secret)).toHaveCount(0);
	await expectAccessible(page);
	await picture(page, 'two-factor-recovery-codes-sv-light');
	await section.getByRole('button', { name: 'Jag har sparat koderna' }).click();
	await expect(section.getByRole('heading', { level: 2 })).toContainText('På');
	await expect(section.getByText('10 reservkoder är kvar.')).toBeVisible();
	await expect(page.locator('#recovery-codes')).toHaveCount(0);

	// Signing in asks for a code now, and the password alone lets nobody in.
	await page.context().clearCookies();
	await typePassword(page, gateway, 'eva');
	await expect(page.getByRole('heading', { level: 1, name: 'Tvåstegsverifiering' })).toBeVisible();
	await expect(page.getByText('Loggar in som eva.')).toBeVisible();
	const asked = page.getByLabel('Kod', { exact: true });
	await expect(asked).toBeFocused();
	await expect(asked).toHaveAttribute('autocomplete', 'one-time-code');
	await expectAccessible(page);
	await picture(page, 'two-factor-sign-in-sv-light');
	await asked.fill(app.wrong());
	await asked.press('Enter');
	await expect(page.getByRole('alert')).toContainText('Koden stämmer inte.');
	await expect(asked).toHaveValue('');
	await page.goto('/account');
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();

	// The code that turned the factor on is used up; the next one is good.
	await typePassword(page, gateway, 'eva');
	await page.getByLabel('Kod', { exact: true }).fill(first);
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('alert')).toContainText('Koden stämmer inte.');
	await page.getByLabel('Kod', { exact: true }).fill(app.next());
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();

	// A recovery code signs in once, and only once.
	await page.context().clearCookies();
	await typePassword(page, gateway, 'eva');
	await page.getByLabel('Kod', { exact: true }).fill(codes[0].toUpperCase());
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	await page.context().clearCookies();
	await typePassword(page, gateway, 'eva');
	await page.getByLabel('Kod', { exact: true }).fill(codes[0]);
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('alert')).toContainText('Koden stämmer inte.');
	// Back to the start is a way out of the second step.
	await page.getByRole('button', { name: 'Tillbaka' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await expect(page.getByLabel('Lösenord', { exact: true })).toHaveValue('');

	// New recovery codes ask for the password and a code; the old are void.
	await typePassword(page, gateway, 'eva');
	await page.getByLabel('Kod', { exact: true }).fill(codes[1]);
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	await page.goto('/account');
	await expect(section.getByText('8 reservkoder är kvar.')).toBeVisible();
	await section.getByRole('button', { name: 'Nya reservkoder …' }).click();
	const dialog = page.getByRole('dialog');
	await dialog.locator('#two-factor-ask-password').fill(gateway.passwords.get('eva')!);
	await dialog.getByLabel('Kod', { exact: true }).fill(codes[2]);
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Gör nya koder' }).click();
	await expect(dialog.getByRole('heading', { name: 'Nya reservkoder' })).toBeVisible();
	const fresh = await recoveryCodes(page);
	expect(fresh).not.toContain(codes[3]);
	await dialog.getByRole('button', { name: 'Jag har sparat koderna' }).click();
	await expect(section.getByText('10 reservkoder är kvar.')).toBeVisible();

	// Turned off with the password and a code: an old recovery code is none.
	await section.getByRole('button', { name: 'Stäng av' }).click();
	await dialog.locator('#two-factor-ask-password').fill(gateway.passwords.get('eva')!);
	await dialog.getByLabel('Kod', { exact: true }).fill(codes[3]);
	await dialog.getByRole('button', { name: 'Stäng av' }).click();
	await expect(dialog.getByRole('alert')).toContainText('Koden stämmer inte.');
	await dialog.locator('#two-factor-ask-password').fill(gateway.passwords.get('eva')!);
	await dialog.getByLabel('Kod', { exact: true }).fill(fresh[0]);
	await dialog.getByRole('button', { name: 'Stäng av' }).click();
	await expect(page.getByText('Tvåstegsverifiering är avstängd.')).toBeVisible();
	await expect(section.getByRole('heading', { level: 2 })).toContainText('Av');
	await page.context().clearCookies();
	await signIn(page, gateway, 'eva');
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
});

test('an administrator resets the second factor of one who has lost it', async ({
	page,
	stage,
	browser
}) => {
	const { gateway } = stage;
	await newUser(gateway, 'fia', 'Fia Holm');
	const hers = await browser.newContext({ baseURL: gateway.url });
	const fia = await hers.newPage();
	await signIn(fia, gateway, 'fia');
	await fia.goto('/account');
	await fia.getByRole('button', { name: 'Slå på tvåstegsverifiering' }).click();
	const { app } = await turnOn(fia, gateway, 'fia');
	await fia.getByLabel('Skriv koden som appen visar nu').fill(app.next());
	await fia.getByRole('button', { name: 'Slå på', exact: true }).click();
	await fia.getByRole('button', { name: 'Jag har sparat koderna' }).click();

	await signIn(page, gateway, 'anna');
	await page.goto('/admin/users');
	const users = page.getByRole('table', { name: 'Användare' });
	const row = users.getByRole('row', { name: /^fia/ });
	await expect(row.getByRole('cell').nth(3)).toHaveText('På');
	// One without a factor has nothing to reset.
	await users.getByRole('button', { name: 'Åtgärder för bob' }).click();
	await expect(page.getByRole('menuitem', { name: /Återställ tvåstegsverifiering/ })).toHaveCount(
		0
	);
	await page.keyboard.press('Escape');
	await users.getByRole('button', { name: 'Åtgärder för fia' }).click();
	await page.getByRole('menuitem', { name: 'Återställ tvåstegsverifiering …' }).click();
	const dialog = page.getByRole('dialog');
	await expect(
		dialog.getByRole('heading', { name: 'Återställ tvåstegsverifiering för fia?' })
	).toBeVisible();
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Återställ' }).click();
	await expect(page.getByText('Tvåstegsverifieringen för fia är återställd.')).toBeVisible();
	await expect(row.getByRole('cell').nth(3)).toHaveText('Av');

	// She was signed out everywhere, and signs in with the password alone.
	await fia.reload();
	await expect(fia.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await signIn(fia, gateway, 'fia');
	await expect(fia.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	await page.goto('/admin/log');
	await expect(page.getByText('Återställde tvåstegsverifiering').first()).toBeVisible();
	await hers.close();
});

test('the organisation asks everyone for two-step verification', async ({
	page,
	stage,
	browser
}) => {
	const { gateway, alfa } = stage;
	const his = await browser.newContext({ baseURL: gateway.url });
	const bob = await his.newPage();
	await signIn(bob, gateway, 'bob');
	await expect(bob.getByRole('heading', { level: 1, name: 'Alfa AB' })).toBeVisible();

	await signIn(page, gateway, 'anna');
	await page.goto('/admin/sign-in');
	await expect(page.getByRole('heading', { level: 1, name: 'Inloggning' })).toBeVisible();
	await expect(page.getByText(/^0 av \d+ aktiva användare har slagit på/)).toBeVisible();
	const required = page.getByRole('checkbox', { name: 'Kräv tvåstegsverifiering av alla' });
	await expect(required).not.toBeChecked();
	await expectAccessible(page);
	await picture(page, 'two-factor-settings-sv-light');
	await required.click();
	await page.getByRole('button', { name: 'Spara' }).click();

	// It holds for the administrator at once: nothing but turning one on.
	const enrol = page.getByRole('heading', { level: 1, name: 'Slå på tvåstegsverifiering' });
	await expect(enrol).toBeVisible();
	await expect(page.getByText('Organisationen kräver tvåstegsverifiering.')).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'two-factor-enrol-sv-light');
	await page.goto('/admin/users');
	await expect(enrol).toBeVisible();
	const annas = await turnOn(page, gateway, 'anna');
	await page.getByLabel('Skriv koden som appen visar nu').fill(annas.app.next());
	await page.getByRole('button', { name: 'Slå på', exact: true }).click();
	const codes = await recoveryCodes(page);
	await page.getByRole('button', { name: 'Jag har sparat koderna' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Användare' })).toBeVisible();

	// And for one who was signed in already: his company is out of reach.
	await bob.goto(`/c/${alfa.id}/vouchers`);
	await expect(
		bob.getByRole('heading', { level: 1, name: 'Slå på tvåstegsverifiering' })
	).toBeVisible();
	const bobs = await turnOn(bob, gateway, 'bob');
	await bob.getByLabel('Skriv koden som appen visar nu').fill(bobs.app.next());
	await bob.getByRole('button', { name: 'Slå på', exact: true }).click();
	await bob.getByRole('button', { name: 'Jag har sparat koderna' }).click();
	await expect(bob.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();

	// Where it is asked for it cannot be turned off.
	await page.goto('/account');
	const section = page.getByRole('region', { name: /Tvåstegsverifiering/ });
	await expect(
		section.getByText(/Organisationen kräver tvåstegsverifiering av alla/)
	).toBeVisible();
	await expect(section.getByRole('button', { name: 'Nya reservkoder …' })).toBeVisible();
	await expect(section.getByRole('button', { name: 'Stäng av' })).toHaveCount(0);

	// Asked for no more: the factors that are on stay on.
	await page.goto('/admin/sign-in');
	await expect(required).toBeChecked();
	await required.click();
	await page.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Inställningen är sparad.')).toBeVisible();
	await page.goto('/account');
	await section.getByRole('button', { name: 'Stäng av' }).click();
	const dialog = page.getByRole('dialog');
	await dialog.locator('#two-factor-ask-password').fill(gateway.passwords.get('anna')!);
	await dialog.getByLabel('Kod', { exact: true }).fill(codes[0]);
	await dialog.getByRole('button', { name: 'Stäng av' }).click();
	await expect(page.getByText('Tvåstegsverifiering är avstängd.')).toBeVisible();
	await his.close();
});
