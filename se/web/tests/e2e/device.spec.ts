// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test } from './gateway';

/**
 * A program that is let in with a code (docs/design/22-sign-in.md, section
 * 5): `gcse login` asks, its user types the code here and says yes or no.
 * The test is the program: it asks, and takes what it is given.
 */

type Codes = { device_code: string; user_code: string; verification_uri: string };
type Taken = { status: number; body: Record<string, unknown> };

async function ask(url: string, name: string): Promise<Codes> {
	const answer = await fetch(`${url}/api/v1/device-codes`, {
		method: 'POST',
		headers: { 'Content-Type': 'application/json' },
		body: JSON.stringify({ name })
	});
	expect(answer.status).toBe(201);
	return (await answer.json()) as Codes;
}

async function take(url: string, codes: Codes): Promise<Taken> {
	const answer = await fetch(`${url}/api/v1/device-codes/token`, {
		method: 'POST',
		headers: { 'Content-Type': 'application/json' },
		body: JSON.stringify({ device_code: codes.device_code })
	});
	return { status: answer.status, body: (await answer.json()) as Record<string, unknown> };
}

async function whoIs(url: string, token: string): Promise<Taken> {
	const answer = await fetch(`${url}/api/v1/session`, {
		headers: { Authorization: `Bearer ${token}` }
	});
	return { status: answer.status, body: (await answer.json()) as Record<string, unknown> };
}

test('a program is let in with the code that it shows, and out again', async ({ page, stage }) => {
	const { gateway } = stage;
	const codes = await ask(gateway.url, 'gcse on provdator');
	expect(codes.user_code).toMatch(/^[BCDFGHJKLMNPQRSTVWXZ]{4}-[BCDFGHJKLMNPQRSTVWXZ]{4}$/);
	expect(codes.verification_uri).toMatch(/\/device$/);

	await signIn(page, gateway, 'anna');
	await page.goto('/device');
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in ett program' })).toBeVisible();
	await expectAccessible(page);
	// As people type it: in lower case, without the hyphen.
	await page.getByLabel('Kod').fill(codes.user_code.replace('-', '').toLowerCase());
	await page.getByRole('button', { name: 'Fortsätt' }).click();

	// What asks is shown before anything is answered.
	const heading = page.getByRole('heading', { level: 1 });
	await expect(heading).toHaveText('gcse on provdator vill logga in som du');
	await expect(heading).toBeFocused();
	await expect(page.getByText(codes.user_code)).toBeVisible();
	await expect(page.getByText('Säg ja bara om du själv har startat inloggningen')).toBeVisible();
	expect((await take(gateway.url, codes)).body.status).toBe('pending');
	await expectAccessible(page);
	await picture(page, 'device-asks-sv-light');

	await page.getByRole('button', { name: 'Ja, logga in programmet' }).click();
	await expect(heading).toHaveText('Programmet är inloggat');
	await expectAccessible(page);

	// The program is given its token, once.
	await new Promise((resolve) => setTimeout(resolve, 5_100));
	const taken = await take(gateway.url, codes);
	expect(taken.status).toBe(200);
	expect(taken.body.status).toBe('approved');
	expect(taken.body.user).toBe('anna');
	const token = String(taken.body.token);
	expect(token).toMatch(/^gcsd_[0-9a-f]{64}$/);
	expect((await take(gateway.url, codes)).status).toBe(404);
	const who = await whoIs(gateway.url, token);
	expect(who.body).toMatchObject({ user: 'anna', login: 'device' });

	// It is listed under My account, by the name it gave, and ended there.
	await page.getByRole('link', { name: 'Till Mitt konto' }).click();
	const row = page.getByRole('row').filter({ hasText: 'gcse on provdator' });
	await expect(row).toContainText('Program som du har loggat in med kod');
	await picture(page, 'device-listed-sv-light');
	await row.getByRole('button', { name: 'Logga ut gcse on provdator' }).click();
	await expect(row).toHaveCount(0);
	expect((await whoIs(gateway.url, token)).status).toBe(401);
});

test('no is no', async ({ page, stage }) => {
	const { gateway } = stage;
	const codes = await ask(gateway.url, 'gcse on en annan dator');
	await signIn(page, gateway, 'bob');
	await page.goto('/device');
	await page.getByLabel('Kod').fill(codes.user_code);
	await page.getByRole('button', { name: 'Fortsätt' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText(
		'gcse on en annan dator vill logga in som du'
	);
	await page.getByRole('button', { name: 'Nej', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('Programmet loggades inte in');
	const taken = await take(gateway.url, codes);
	expect([taken.status, taken.body.code]).toEqual([403, 'device.denied']);
	// The code is used up: it is no code any more, here or for the program.
	await page.getByRole('button', { name: 'Skriv en annan kod' }).click();
	await page.getByLabel('Kod').fill(codes.user_code);
	await page.getByRole('button', { name: 'Fortsätt' }).click();
	await expect(page.getByRole('alert')).toContainText('Inget program väntar med den koden');
	expect((await take(gateway.url, codes)).status).toBe(404);
});

test('what is no code is not sent, and the page is for one who is signed in', async ({
	page,
	stage
}) => {
	const { gateway } = stage;
	// Not signed in: the form to sign in with, and then the page that was asked for.
	await page.goto('/device');
	await expect(page.getByRole('heading', { name: 'Logga in ett program' })).toHaveCount(0);
	await page.getByLabel('Användarnamn').fill('dan');
	await page.getByLabel('Lösenord', { exact: true }).fill(gateway.passwords.get('dan')!);
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in ett program' })).toBeVisible();

	let asked = 0;
	page.on('request', (request) => {
		if (request.url().includes('/device-codes/')) asked += 1;
	});
	const code = page.getByLabel('Kod');
	await code.fill('abc');
	await page.getByRole('button', { name: 'Fortsätt' }).click();
	await expect(page.getByRole('alert')).toContainText('En kod är åtta bokstäver');
	await expect(code).toHaveAttribute('aria-invalid', 'true');
	// Vowels are in no code.
	await code.fill('AEIO-UYAE');
	await page.getByRole('button', { name: 'Fortsätt' }).click();
	await expect(page.getByRole('alert')).toContainText('En kod är åtta bokstäver');
	expect(asked).toBe(0);
	await expectAccessible(page);
});

test('in English', async ({ page, stage }) => {
	const { gateway } = stage;
	const codes = await ask(gateway.url, 'gcse on a laptop');
	await signIn(page, gateway, 'anna');
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	await page.goto('/device');
	await expect(page.getByRole('heading', { level: 1, name: 'Sign a program in' })).toBeVisible();
	await page.getByLabel('Code').fill(codes.user_code);
	await page.getByRole('button', { name: 'Continue' }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText(
		'gcse on a laptop asks to sign in as you'
	);
	await expectAccessible(page);
	await page.getByRole('button', { name: 'No', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1 })).toHaveText('The program was not signed in');
});
