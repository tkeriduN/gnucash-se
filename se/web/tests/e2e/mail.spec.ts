// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test, type Gateway, type Taken } from './gateway';

/**
 * Mail through the gateway, to the SMTP server of the tests: a company's
 * account, a report sent as a PDF, what the mail server refuses, the log
 * of what was sent, and the link of a new user sent from the server's
 * account. Design 15, sections 7 to 11.
 */

/** The text of a message as it reads, quoted-printable undone. */
function readable(message: Taken): string {
	return message.data
		.replace(/=\r\n/g, '')
		.replace(/=([0-9A-F]{2})/g, (_, hex: string) => String.fromCharCode(parseInt(hex, 16)));
}

/** Set up the mail account in the form on the page, to the test's server. */
async function setUp(page: Page, gateway: Gateway, from: string) {
	await page.getByRole('button', { name: 'Ställ in e-post' }).click();
	await page.getByLabel('Server (SMTP)').fill('127.0.0.1');
	await page.getByLabel('Port', { exact: true }).fill(String(gateway.mail.port));
	await expect(page.getByLabel('Kryptering')).toHaveValue('starttls');
	await page.getByLabel('Avsändarnamn').fill('Alfa AB');
	await page.getByLabel('Avsändaradress').fill(from);
	await page.getByLabel('Signatur').fill('Alfa AB\nStorgatan 1');
	// The settings have a form of their own above, with a button of the same name.
	const form = page.locator('form').filter({ has: page.locator('#mail-host') });
	await form.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(page.getByText('E-postkontot är sparat.')).toBeVisible();
}

test('a company sets up its mail account, tries it, and sends a report as a PDF', async ({
	page,
	stage
}) => {
	const { gateway, alfa } = stage;
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${alfa.id}/settings`);
	const section = page.getByRole('region', { name: 'E-post' });
	await expect(section.getByText('Inget e-postkonto är inställt.')).toBeVisible();
	await setUp(page, gateway, 'info@alfa.se');
	await expect(section).toContainText(`127.0.0.1:${gateway.mail.port}`);
	await expect(section).toContainText('Alfa AB <info@alfa.se>');
	await expect(section).toContainText('Ingen inloggning');
	await expectAccessible(page);
	await picture(page, 'mail-account-sv-light');

	// A test message, and what the mail server said of it.
	const before = gateway.mail.messages().length;
	await section.getByLabel('Till', { exact: true }).fill('anna@exempel.se');
	await section.getByRole('button', { name: 'Skicka testmeddelande' }).click();
	await expect(section.getByRole('status')).toHaveText(
		'Testmeddelandet är skickat till anna@exempel.se.'
	);
	const tried = gateway.mail.messages()[before];
	expect(tried.to).toEqual(['anna@exempel.se']);
	expect(tried.tls).toBe(true);
	expect(tried.from).toBe('info@alfa.se');

	// The trial balance, sent to two: the gateway asks for the PDF itself.
	await page.goto(`/c/${alfa.id}/reports/trial-balance`);
	await page.getByRole('button', { name: 'Skicka …' }).click();
	const dialog = page.getByRole('dialog', { name: 'Skicka med e-post' });
	await expect(dialog.getByLabel('Ämne')).toHaveValue(
		/^Saldobalans \d{4}-\d{2}-\d{2} – \d{4}-\d{2}-\d{2} – Alfa AB$/
	);
	await expect(dialog.getByLabel('Meddelande')).toHaveValue(/Här kommer saldobalans för/);
	await expect(dialog).toContainText('Saldobalans');
	await dialog.getByLabel('Till').fill('revisor@exempel.se, vd@exempel.se');
	await expectAccessible(page);
	await picture(page, 'mail-send-sv-light');
	await dialog.getByRole('button', { name: 'Skicka', exact: true }).click();
	await expect(page.getByText('Skickat till revisor@exempel.se, vd@exempel.se.')).toBeVisible();
	await expect(dialog).toBeHidden();
	const sent = gateway.mail.messages()[before + 1];
	expect(sent.to).toEqual(['revisor@exempel.se', 'vd@exempel.se']);
	const text = readable(sent);
	expect(text).toMatch(/Content-Type: application\/pdf/);
	// What a PDF begins with, in base64.
	expect(text).toContain('JVBERi0');
	expect(text).toContain('Storgatan 1');

	// The log: the message with its attachment, and the test.
	await page.getByRole('link', { name: 'Skickat', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Skickat' })).toBeVisible();
	const rows = page.getByRole('table', { name: 'Skickat' }).getByRole('row');
	await expect(rows).toHaveCount(3);
	await expect(rows.nth(1)).toContainText('revisor@exempel.se, vd@exempel.se');
	await expect(rows.nth(1)).toContainText(/\.pdf \(\d/);
	await expect(rows.nth(1)).toContainText(/SHA-256 [0-9a-f]{64}/);
	await expect(rows.nth(1)).toContainText('Skickat');
	await expect(rows.nth(2)).toContainText('Test');
	await expectAccessible(page);
	await picture(page, 'mail-sent-sv-light');
});

test('what the mail server refuses is said, and is in the log', async ({ page, stage }) => {
	const { gateway, alfa } = stage;
	await gateway.api('PUT', `/companies/${alfa.id}/mail-account`, {
		host: '127.0.0.1',
		port: gateway.mail.port,
		from_address: 'info@alfa.se'
	});
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${alfa.id}/reports/balance`);
	await page.getByRole('button', { name: 'Skicka …' }).click();
	const dialog = page.getByRole('dialog', { name: 'Skicka med e-post' });
	await dialog.getByLabel('Till').fill('nej@exempel.se');
	await dialog.getByRole('button', { name: 'Skicka', exact: true }).click();
	await expect(dialog.getByText('E-postservern tog inte emot meddelandet.')).toBeVisible();
	await expect(dialog.getByText(/E-postservern svarade: 550 5\.1\.1/)).toBeVisible();
	// Nothing typed: said at the field.
	await dialog.getByLabel('Till').fill('');
	await dialog.getByRole('button', { name: 'Skicka', exact: true }).click();
	await expect(dialog.getByLabel('Till')).toBeFocused();
	await expect(dialog.getByText('Vem ska meddelandet till?')).toBeVisible();
	await dialog.getByRole('button', { name: 'Avbryt' }).click();

	await page.goto(`/c/${alfa.id}/sent`);
	const refused = page.getByRole('table', { name: 'Skickat' }).getByRole('row').nth(1);
	await expect(refused).toContainText('nej@exempel.se');
	await expect(refused).toContainText('Inte skickat');
	await expect(refused).toContainText('550 5.1.1');
});

test('a reader makes PDFs but sends nothing, and sees no mail account', async ({ page, stage }) => {
	const { gateway, alfa } = stage;
	await signIn(page, gateway, 'bob');
	await page.goto(`/c/${alfa.id}/reports/trial-balance`);
	await expect(page.getByRole('button', { name: 'PDF', exact: true })).toBeEnabled();
	await expect(page.getByRole('button', { name: 'Skicka …' })).toHaveCount(0);
	await expect(page.getByRole('link', { name: 'Skickat', exact: true })).toHaveCount(0);
	await page.goto(`/c/${alfa.id}/settings`);
	await expect(page.getByRole('heading', { level: 1, name: 'Inställningar' })).toBeVisible();
	await expect(page.getByRole('region', { name: 'E-post' })).toHaveCount(0);
});

test('the link of a new user goes by mail, and is not shown', async ({ page, stage }) => {
	const { gateway } = stage;
	await signIn(page, gateway, 'anna');
	await page.goto('/admin/mail');
	await expect(page.getByRole('heading', { level: 1, name: 'Serverns e-postkonto' })).toBeVisible();
	await setUp(page, gateway, 'konton@byran.se');
	await expectAccessible(page);

	await page.getByRole('link', { name: 'Användare', exact: true }).click();
	const before = gateway.mail.messages().length;
	await page.getByRole('button', { name: 'Ny användare' }).click();
	const dialog = page.getByRole('dialog', { name: 'Ny användare' });
	await dialog.getByLabel('Användarnamn').fill('fia');
	await dialog.getByLabel('Namn', { exact: true }).fill('Fia Gran');
	await dialog.getByLabel('E-postadress').fill('fia@exempel.se');
	await expect(dialog.getByLabel('Skicka länken med e-post')).toBeChecked();
	await dialog.getByRole('button', { name: 'Lägg till' }).click();
	await expect(page.getByRole('heading', { name: 'Länken till fia är skickad' })).toBeVisible();
	await expect(page.getByText('Länken gick med e-post till fia@exempel.se.')).toBeVisible();
	await expect(page.getByRole('dialog').getByLabel('Länk')).toHaveCount(0);
	await page.getByRole('dialog').getByRole('button', { name: 'Klar' }).click();
	await expect(
		page.getByRole('table', { name: 'Användare' }).getByRole('row', { name: /^fia/ })
	).toContainText('fia@exempel.se');

	const invitation = gateway.mail.messages()[before];
	expect(invitation.to).toEqual(['fia@exempel.se']);
	expect(invitation.from).toBe('konton@byran.se');
	expect(readable(invitation)).toMatch(/#set-password=[0-9a-f]{64}/);

	// The server's log has it.
	await page.getByRole('link', { name: 'E-post', exact: true }).click();
	const row = page.getByRole('table', { name: 'Skickat' }).getByRole('row').nth(1);
	await expect(row).toContainText('fia@exempel.se');
	await expect(row).toContainText('Inbjudan');
});
