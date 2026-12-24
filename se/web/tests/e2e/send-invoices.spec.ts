// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test, type Gateway, type Taken } from './gateway';

/**
 * Invoices that are sent and reminded of, through the gateway and to the
 * SMTP server of the tests: design 16, the part on sending.
 */

type Invoice = { id: string; number: string; etag: string };
type Whole = Invoice & {
	deliveries: { way: string; to?: string[]; reminder?: string }[];
	reminders: { id: string; total: string; sent: boolean; compensation?: string }[];
};

/** A day so many days from now, in the time of this process. */
function day(offset: number): string {
	const at = new Date();
	at.setDate(at.getDate() + offset);
	const two = (value: number) => String(value).padStart(2, '0');
	return `${at.getFullYear()}-${two(at.getMonth() + 1)}-${two(at.getDate())}`;
}

/** The text of a message as it reads, quoted-printable undone. */
const readable = (message: Taken) =>
	Buffer.from(
		message.data
			.replace(/=\r\n/g, '')
			.replace(/=([0-9A-F]{2})/g, (_, hex: string) => String.fromCharCode(parseInt(hex, 16))),
		'latin1'
	).toString('utf8');

const invoices: Record<'fresh' | 'late', Invoice> = {
	fresh: { id: '', number: '', etag: '' },
	late: { id: '', number: '', etag: '' }
};

async function layOut(gateway: Gateway, company: string) {
	const books = `/companies/${company}`;
	for (const [number, name, type] of [
		['1510', 'Kundfordringar', 'asset'],
		['1930', 'Företagskonto', 'bank'],
		['2611', 'Utgående moms, 25 %', 'liability'],
		['3001', 'Försäljning, 25 % moms', 'income'],
		['3990', 'Övriga ersättningar', 'income'],
		['8313', 'Ränteintäkter', 'income']
	])
		await gateway.api('POST', `${books}/accounts`, { number, name, type });
	const settings = await fetch(`${gateway.url}/api/v1${books}/invoice-settings`, {
		headers: { Authorization: `Bearer ${gateway.key}` }
	});
	const saved = await fetch(`${gateway.url}/api/v1${books}/invoice-settings`, {
		method: 'PUT',
		headers: {
			Authorization: `Bearer ${gateway.key}`,
			'Content-Type': 'application/json',
			'If-Match': settings.headers.get('ETag')!
		},
		body: JSON.stringify({
			address: { street: 'Storgatan 1', postal_code: '111 22', city: 'Stockholm' },
			seat: 'Stockholm',
			vat_number: 'SE556000000101',
			pay_to: { bankgiro: '991-2346' },
			late_interest: 'agreed',
			late_interest_rate: '10',
			reminder_fee: '60'
		})
	});
	expect(saved.status, await saved.text()).toBe(200);
	await gateway.api('PUT', `${books}/mail-account`, {
		host: '127.0.0.1',
		port: gateway.mail.port,
		from_address: 'faktura@alfa.se'
	});
	const customer = await gateway.api<{ id: string }>('POST', `${books}/customers`, {
		name: 'Kunden AB',
		email: 'ekonomi@kunden.se',
		address: { street: 'Lillgatan 2', postal_code: '222 33', city: 'Lund' }
	});
	for (const [name, date] of [
		['late', day(-60)],
		['fresh', day(0)]
	] as const)
		invoices[name] = await issue(gateway, books, customer.id, date);
}

/** An invoice of 1 250 with its VAT, due thirty days after @a date. */
async function issue(gateway: Gateway, books: string, customer: string, date: string) {
	const draft = await gateway.api<Invoice>('POST', `${books}/invoices`, {
		customer,
		date,
		payment_days: 30,
		lines: [{ text: 'Rådgivning', quantity: '1', price: '1000', vat: '25' }]
	});
	const issued = await fetch(`${gateway.url}/api/v1${books}/invoices/${draft.id}/issue`, {
		method: 'POST',
		headers: {
			Authorization: `Bearer ${gateway.key}`,
			'If-Match': `"${draft.etag}"`,
			'Idempotency-Key': crypto.randomUUID()
		}
	});
	const text = await issued.text();
	expect(issued.ok, text).toBe(true);
	return JSON.parse(text) as Invoice;
}

test.describe.configure({ mode: 'serial' });

const whole = (gateway: Gateway, company: string, id: string) =>
	gateway.api<Whole>('GET', `/companies/${company}/invoices/${id}`);
const dialog = (page: Page, name: string | RegExp) => page.getByRole('dialog', { name });

test('an invoice is mailed as it was issued, and marked as sent', async ({ page, stage }) => {
	const { gateway, alfa } = stage;
	await layOut(gateway, alfa.id);
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${alfa.id}/invoices/${invoices.fresh.id}`);
	const sent = page.getByRole('region', { name: 'Skickat' });
	await expect(sent).toContainText('Fakturan är inte skickad.');
	await page.getByRole('button', { name: 'Skicka …' }).click();
	const letter = dialog(page, 'Skicka med e-post');
	// To the customer, in the language of the invoice.
	await expect(letter.getByLabel('Till')).toHaveValue('ekonomi@kunden.se');
	await expect(letter.getByLabel('Ämne')).toHaveValue(
		`Faktura ${invoices.fresh.number} från Alfa AB`
	);
	await expect(letter.getByLabel('Meddelande')).toHaveValue(
		new RegExp(`Betala senast ${day(30)} med OCR-nummer \\d+\\.`)
	);
	await expectAccessible(page);
	const before = gateway.mail.messages().length;
	await letter.getByRole('button', { name: 'Skicka', exact: true }).click();
	await expect(letter).toBeHidden();
	await expect(sent).toContainText('ekonomi@kunden.se');
	const message = gateway.mail.messages()[before];
	expect(message.to).toEqual(['ekonomi@kunden.se']);
	expect(readable(message)).toContain(`Här kommer faktura ${invoices.fresh.number}`);
	expect(readable(message)).toContain('JVBERi0');
	const told = await whole(gateway, alfa.id, invoices.fresh.id);
	expect(told.deliveries).toHaveLength(1);
	expect(told.deliveries[0]).toMatchObject({ way: 'mail', to: ['ekonomi@kunden.se'] });
});

test('an invoice that is overdue is reminded of, with interest and a fee', async ({
	page,
	stage
}) => {
	const { gateway, alfa } = stage;
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${alfa.id}`);
	await page.getByRole('link', { name: 'Förfallna kundfakturor: 1' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Påminnelser' })).toBeVisible();
	const row = page.getByRole('row').filter({ hasText: invoices.late.number });
	await expect(row).toContainText('30');
	await expect(row).toContainText('Aldrig');
	await expectAccessible(page);
	await picture(page, 'reminders-sv-light');
	await row.getByRole('button', { name: /^Påminn …/ }).click();

	const reminder = dialog(page, `Påminnelse om faktura ${invoices.late.number}`);
	await expect(reminder.getByLabel('Påminnelseavgift')).toHaveValue('60,00');
	await expect(reminder.getByLabel('Begär dröjsmålsränta')).toBeChecked();
	// 1 250 for thirty days at ten percent a year is 10.27.
	await expect(reminder.getByTestId('reminder-total')).toHaveText(/1\s320,27\s+SEK/);
	await expect(reminder).toContainText('Fakturan är inte märkt som skickad.');
	await expectAccessible(page);
	await picture(page, 'reminder-sv-light');
	await reminder.getByLabel('Påminnelseavgift').fill('75');
	await expect(reminder.getByText('En påminnelseavgift får vara högst 60 kr.')).toBeVisible();
	await reminder.getByLabel('Påminnelseavgift').fill('');
	await expect(reminder.getByTestId('reminder-total')).toHaveText(/1\s260,27\s+SEK/);
	await reminder.getByLabel('Påminnelseavgift').fill('60');
	await expect(reminder.getByTestId('reminder-total')).toHaveText(/1\s320,27\s+SEK/);
	const before = gateway.mail.messages().length;
	await reminder.getByRole('button', { name: 'Skapa och skicka …' }).click();

	const letter = dialog(page, 'Skicka med e-post');
	await expect(letter.getByLabel('Ämne')).toHaveValue(
		`Påminnelse om faktura ${invoices.late.number} från Alfa AB`
	);
	await expect(letter.getByLabel('Meddelande')).toHaveValue(/Betala 1\s320,27 SEK senast/);
	await letter.getByRole('button', { name: 'Skicka', exact: true }).click();
	await expect(letter).toBeHidden();
	await expect(row).toContainText(`${day(0)} (1 gång)`);
	expect(readable(gateway.mail.messages()[before])).toContain('JVBERi0');
	const told = await whole(gateway, alfa.id, invoices.late.id);
	expect(told.reminders).toMatchObject([{ total: '1320.27', sent: true }]);
	expect(told.deliveries).toMatchObject([{ way: 'mail', reminder: told.reminders[0].id }]);
});

test('what was sent in another way is marked, and a reminder not sent is taken away', async ({
	page,
	stage
}) => {
	const { gateway, alfa } = stage;
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${alfa.id}/invoices/${invoices.late.id}`);
	const sent = page.getByRole('region', { name: 'Skickat' });
	await page.getByRole('button', { name: 'Märk fakturan som skickad' }).click();
	const marking = dialog(page, 'Märk som skickad');
	await marking.getByLabel('Datum').fill(day(-59));
	await expectAccessible(page);
	await marking.getByRole('button', { name: 'Märk som skickad' }).click();
	await expect(sent.getByRole('listitem').filter({ hasText: 'Post' })).toContainText(day(-59));

	await page.getByRole('button', { name: 'Påminn …' }).click();
	const again = dialog(page, /^Påminnelse om faktura/);
	// No fee is suggested the second time; that of the first is still owed.
	await expect(again.getByText('Avgifter för tidigare påminnelser')).toBeVisible();
	await expect(again.getByLabel('Påminnelseavgift')).toHaveValue('');
	await again.getByRole('button', { name: 'Skapa', exact: true }).click();
	const reminders = page.getByRole('region', { name: 'Påminnelser' });
	await expect(reminders.getByRole('listitem')).toHaveCount(2);
	await expectAccessible(page);
	await picture(page, 'invoice-reminded-sv-light');
	await page.emulateMedia({ colorScheme: 'dark' });
	await expectAccessible(page);
	await page.emulateMedia({ colorScheme: 'light' });
	// Only the last one, and it has not been sent.
	await expect(reminders.getByRole('button', { name: /^Ta bort/ })).toHaveCount(1);
	await reminders.getByRole('button', { name: 'Ta bort Påminnelse 2' }).click();
	await page.getByRole('dialog').getByRole('button', { name: 'Ta bort' }).click();
	await expect(reminders.getByRole('listitem')).toHaveCount(1);
});

test('a payment takes the interest and the fee that were asked for', async ({ page, stage }) => {
	const { gateway, alfa } = stage;
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${alfa.id}/invoices/${invoices.late.id}`);
	await page.getByRole('button', { name: 'Registrera betalning' }).click();
	const payment = page.getByRole('dialog');
	await expect(
		payment.getByText('Påminnelserna har också begärt 10,27 i ränta och 60,00 i avgift.')
	).toBeVisible();
	await payment.getByRole('button', { name: 'Fyll i det' }).click();
	await expect(payment.getByLabel('Ränta')).toHaveValue('10,27');
	await expect(payment.getByLabel('Påminnelseavgift')).toHaveValue('60,00');
	await expect(payment.getByRole('table').last()).toContainText(/1930.*1\s320,27/);
	await expect(payment.getByRole('table').last()).toContainText(/3990/);
	await payment.getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(page.getByTestId('invoice-open')).toHaveText(/^0,00/);
	await expect(page.getByRole('button', { name: 'Påminn …' })).toHaveCount(0);
});

test('the settings say what late payment costs', async ({ page, stage }) => {
	const { gateway, alfa } = stage;
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${alfa.id}/settings/invoices`);
	const late = page.getByRole('region', { name: 'Dröjsmålsränta och påminnelser' });
	await expect(late.getByLabel('Räntesats, % per år')).toHaveValue('10');
	await late.getByLabel('Dröjsmålsränta', { exact: true }).selectOption('law');
	await expect(late.getByLabel('Räntesats, % per år')).toHaveCount(0);
	await late.getByLabel('Påminnelseavgift, SEK').fill('70');
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(late.getByLabel('Påminnelseavgift, SEK')).toBeFocused();
	await late.getByLabel('Påminnelseavgift, SEK').fill('60');
	await late.getByRole('button', { name: 'Lägg till referensränta' }).click();
	await late.getByLabel('Från och med').fill('2031-02-01');
	await late.getByLabel('Procent').fill('2,25');
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(late.getByLabel('Från och med')).toHaveAttribute('aria-invalid', 'true');
	await late.getByLabel('Från och med').fill('2031-01-01');
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(page.getByText('Fakturainställningarna är sparade')).toBeVisible();
	await expect(late.getByLabel('Procent')).toHaveValue('2,25');
	await expectAccessible(page);
});

test('a reader sees what was sent, and sends nothing', async ({ page, stage }) => {
	const { gateway, alfa } = stage;
	await signIn(page, gateway, 'bob');
	await page.goto(`/c/${alfa.id}/invoices/${invoices.late.id}`);
	await expect(page.getByRole('region', { name: 'Skickat' })).toContainText('Post');
	await expect(page.getByRole('button', { name: /^(Skicka|Märk|Påminn)/ })).toHaveCount(0);
});

test('a business is asked for the compensation that the law gives', async ({ page, stage }) => {
	const { gateway, alfa } = stage;
	const books = `/companies/${alfa.id}`;
	await signIn(page, gateway, 'anna');
	await page.goto(`/c/${alfa.id}/settings/invoices`);
	const late = page.getByRole('region', { name: 'Dröjsmålsränta och påminnelser' });
	const setting = late.getByLabel(
		'Begär förseningsersättning i påminnelser till företag och myndigheter'
	);
	await expect(setting).not.toBeChecked();
	await setting.check();
	await expectAccessible(page);
	await page.getByRole('button', { name: 'Spara', exact: true }).click();
	await expect(page.getByText('Fakturainställningarna är sparade')).toBeVisible();

	const customers = await gateway.api<{ items: { id: string }[] }>('GET', `${books}/customers`);
	const overdue = await issue(gateway, books, customers.items[0].id, day(-60));
	await page.goto(`/c/${alfa.id}/invoices/${overdue.id}`);
	await page.getByRole('button', { name: 'Påminn …' }).click();
	const reminder = dialog(page, `Påminnelse om faktura ${overdue.number}`);
	const asked = reminder.getByLabel('Begär förseningsersättning enligt lag');
	// In the place of the fee that the settings have.
	await expect(asked).toBeChecked();
	await expect(reminder.getByLabel('Påminnelseavgift')).toHaveValue('');
	await reminder.getByLabel('Begär dröjsmålsränta').uncheck();
	await expect(reminder.getByTestId('reminder-total')).toHaveText(/1\s700,00\s+SEK/);
	await expect(reminder.getByRole('row', { name: /Förseningsersättning/ })).toContainText('450,00');
	await expectAccessible(page);
	await picture(page, 'reminder-compensation-sv-light');
	await reminder.getByLabel('Påminnelseavgift').fill('60');
	await expect(
		reminder.getByText('En påminnelseavgift får inte tas ut vid sidan av förseningsersättningen.')
	).toBeVisible();
	await asked.uncheck();
	await expect(reminder.getByTestId('reminder-total')).toHaveText(/1\s310,00\s+SEK/);
	// Ticking it takes the fee away.
	await asked.check();
	await expect(reminder.getByLabel('Påminnelseavgift')).toHaveValue('');
	await expect(reminder.getByTestId('reminder-total')).toHaveText(/1\s700,00\s+SEK/);
	await reminder.getByRole('button', { name: 'Skapa', exact: true }).click();
	await expect(reminder).toBeHidden();
	const told = await whole(gateway, alfa.id, overdue.id);
	expect(told.reminders).toMatchObject([{ total: '1700.00', compensation: '450.00' }]);

	await page.getByRole('button', { name: 'Registrera betalning' }).click();
	const payment = page.getByRole('dialog');
	await expect(
		payment.getByText('Påminnelserna har också begärt 450,00 i förseningsersättning.')
	).toBeVisible();
	await payment.getByRole('button', { name: 'Fyll i det' }).click();
	await expect(payment.getByLabel('Påminnelseavgift eller förseningsersättning')).toHaveValue(
		'450,00'
	);
	await expect(payment.getByRole('table').last()).toContainText(/1930.*1\s700,00/);
	await expect(payment.getByRole('table').last()).toContainText(/3990/);
});
