// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { chromium, type Locator, type Page } from '@playwright/test';
import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

/* The browser itself shows PDF files, which the smaller one that the other
 * tests run in cannot. */
test.use({ channel: 'chromium' });

type Voucher = {
	id: string;
	text: string;
	etag: string;
	documents?: { id: string; name: string; struck: boolean; reason?: string }[];
};
type Document = { id: string; name: string; vouchers: { id: string }[] };

const accounts: Record<string, string> = {};
let receipt: Buffer;
let invoice: Buffer;

/** A receipt as a picture and an invoice as a PDF file, drawn here. */
async function draw() {
	const browser = await chromium.launch();
	const page = await browser.newPage({ viewport: { width: 420, height: 560 } });
	await page.setContent(`<body style="font:18px monospace;padding:24px">
		<h1 style="font-size:24px">Kontorsbutiken</h1><p>2026-03-12 14:03</p>
		<p>Papper A4 .......... 200,00<br>Pärmar ............. 120,00</p>
		<p>Moms 25 % ........... 80,00</p><h2>Summa 400,00</h2></body>`);
	receipt = await page.screenshot({ type: 'png' });
	await page.setContent(`<body style="font:16px sans-serif">
		<h1>Faktura 4711</h1><p>Fastighetsbolaget AB</p>
		<p>Lokalhyra mars 2026</p><h2>Att betala: 12 000,00 kr</h2></body>`);
	invoice = await page.pdf({ format: 'A4' });
	await browser.close();
}

async function enter(host: BookHost, date: string, text: string, amount: string) {
	return host.api<Voucher>('POST', `/companies/${host.company}/vouchers`, {
		date,
		text,
		lines: [
			{ account: accounts['5010'], amount },
			{ account: accounts['1930'], amount: `-${amount}` }
		]
	});
}

const voucherOf = (host: BookHost, id: string) =>
	host.api<Voucher>('GET', `/companies/${host.company}/vouchers/${id}`);

async function inboxOf(host: BookHost): Promise<Document[]> {
	const page = await host.api<{ items: Document[] }>(
		'GET',
		`/companies/${host.company}/documents?inbox=true`
	);
	return page.items;
}

const panel = (page: Page): Locator => page.getByRole('region', { name: 'Underlag' });

/** Let go of a file over the page, as from the desktop. */
async function drop(page: Page, name: string, content: Buffer) {
	await expect(panel(page).getByRole('button', { name: 'Välj filer' })).toBeVisible();
	const data = await page.evaluateHandle(
		([name, content]) => {
			const transfer = new DataTransfer();
			const bytes = Uint8Array.from(atob(content), (letter) => letter.charCodeAt(0));
			transfer.items.add(new File([bytes], name));
			return transfer;
		},
		[name, content.toString('base64')]
	);
	await page.dispatchEvent('body', 'dragenter', { dataTransfer: data });
	await expect(page.locator('[data-dropping]')).toBeVisible();
	await page.dispatchEvent('body', 'drop', { dataTransfer: data });
	await expect(page.locator('[data-dropping]')).toHaveCount(0);
}

test.beforeAll(async ({ host }) => {
	await draw();
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['5010', 'Lokalhyra', 'expense']
	]) {
		const made = await host.api<{ id: string }>('POST', `/companies/${host.company}/accounts`, {
			number,
			name,
			type
		});
		accounts[number] = made.id;
	}
});

test('documents are put on a voucher and looked at beside it', async ({ signedIn: page, host }) => {
	const voucher = await enter(host, '2026-03-01', 'Hyra mars', '12000.00');
	await page.setViewportSize({ width: 1600, height: 900 });
	await page.goto(host.companyPath(`/vouchers/${voucher.id}`));
	await expect(panel(page)).toContainText('Högst 25 MB per fil.');

	// Something is changed before the documents come, and is not lost.
	await page.getByRole('textbox', { name: 'Text', exact: true }).fill('Hyra mars 2026');
	const chooser = page.waitForEvent('filechooser');
	await panel(page).getByRole('button', { name: 'Välj filer' }).press('Enter');
	await (
		await chooser
	).setFiles([
		{ name: 'Faktura 4711.pdf', mimeType: 'application/pdf', buffer: invoice },
		{ name: 'villkor.txt', mimeType: 'text/plain', buffer: Buffer.from('Trettio dagar.') }
	]);
	await expect(panel(page).getByRole('button', { name: /^villkor\.txt/ })).toHaveAttribute(
		'aria-pressed',
		'true'
	);
	await expect(panel(page)).toContainText('visas inte i webbläsaren');
	await expect(panel(page).getByRole('link', { name: 'Öppna i ny flik' })).toHaveCount(0);

	await panel(page)
		.getByRole('button', { name: /^Faktura 4711\.pdf/ })
		.click();
	const frame = panel(page).locator('iframe');
	await expect(frame).toHaveAttribute('title', 'Faktura 4711.pdf');
	// The browser's own viewer has taken over the frame: the page's policy
	// and the file's let it.
	await expect
		.poll(() => page.frames().some((one) => one.url().startsWith('chrome-extension:')))
		.toBe(true);

	await drop(page, 'kvitto.png', receipt);
	await expect(panel(page).getByRole('img', { name: 'kvitto.png' })).toBeVisible();
	expect(
		await panel(page)
			.getByRole('img', { name: 'kvitto.png' })
			.evaluate((image: HTMLImageElement) => image.naturalWidth)
	).toBe(420);
	await expectAccessible(page);
	await picture(page, 'voucher-documents');

	// The change goes on from what the documents made of the voucher.
	await page.getByRole('button', { name: 'Spara verifikationen' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	const saved = await voucherOf(host, voucher.id);
	expect(saved.text).toBe('Hyra mars 2026');
	expect(saved.documents?.map((one) => one.name)).toEqual([
		'Faktura 4711.pdf',
		'villkor.txt',
		'kvitto.png'
	]);

	// One that was put on the wrong voucher is taken off again.
	await page.goto(host.companyPath(`/vouchers/${voucher.id}`));
	await panel(page).getByRole('button', { name: 'Koppla loss villkor.txt' }).click();
	await expect(panel(page).getByRole('button', { name: /^villkor\.txt/ })).toHaveCount(0);
	expect((await inboxOf(host)).map((one) => one.name)).toEqual(['villkor.txt']);
});

test('a change by someone else is not written over because of a document', async ({
	signedIn: page,
	host
}) => {
	const voucher = await enter(host, '2026-03-02', 'Två som ändrar', '10.00');
	await page.goto(host.companyPath(`/vouchers/${voucher.id}`));
	await page.getByRole('textbox', { name: 'Text', exact: true }).fill('Min text');
	const changed = await fetch(
		`${host.url}/api/v1/companies/${host.company}/vouchers/${voucher.id}`,
		{
			method: 'PUT',
			headers: {
				Authorization: `Bearer ${host.token}`,
				'Content-Type': 'application/json',
				'If-Match': `"${voucher.etag}"`
			},
			body: JSON.stringify({
				date: '2026-03-02',
				text: 'Någon annans text',
				lines: [
					{ account: accounts['5010'], amount: '10.00' },
					{ account: accounts['1930'], amount: '-10.00' }
				]
			})
		}
	);
	expect(changed.status).toBe(200);
	await drop(page, 'sent.png', receipt);
	await expect(panel(page).getByRole('img', { name: 'sent.png' })).toBeVisible();
	await page.getByRole('button', { name: 'Spara verifikationen' }).click();
	await expect(page.getByRole('alert')).toBeVisible();
	expect((await voucherOf(host, voucher.id)).text).toBe('Någon annans text');
});

test('documents are added before the voucher is saved', async ({ signedIn: page, host }) => {
	await page.setViewportSize({ width: 1600, height: 900 });
	await page.goto(host.companyPath('/vouchers/new'));
	await expect(page.locator('#voucher-date')).toBeFocused();
	await drop(page, 'kontorsmaterial.png', receipt);
	await expect(panel(page).getByRole('img', { name: 'kontorsmaterial.png' })).toBeVisible();
	// The same receipt is there already, and that is said.
	await expect(panel(page)).toContainText('Samma fil finns redan:');
	await expect(panel(page).getByRole('link', { name: /Hyra mars 2026/ })).toBeVisible();

	await drop(page, 'fel.png', receipt);
	await panel(page).getByRole('button', { name: 'Radera fel.png' }).click();
	await expect(panel(page).getByRole('button', { name: /^fel\.png/ })).toHaveCount(0);

	// It is there when the page has been left and is opened again.
	await page.reload();
	await expect(panel(page).getByRole('img', { name: 'kontorsmaterial.png' })).toBeVisible();

	await page.locator('#voucher-date').fill('2026-03-12');
	await page.getByRole('textbox', { name: 'Text', exact: true }).fill('Kontorsmaterial');
	await page.getByRole('combobox', { name: 'Konto Rad 1' }).fill('5010');
	await page.getByRole('textbox', { name: 'Debet Rad 1' }).fill('400');
	await page.getByRole('combobox', { name: 'Konto Rad 2' }).fill('1930');
	await page.getByRole('textbox', { name: 'Kredit Rad 2' }).fill('400');
	await picture(page, 'new-voucher-documents');
	await page.getByRole('textbox', { name: 'Kredit Rad 2' }).press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();
	// The next voucher starts without any.
	await expect(panel(page).getByRole('listitem')).toHaveCount(0);

	const page1 = await host.api<{ items: Voucher[] }>(
		'GET',
		`/companies/${host.company}/vouchers?text=Kontorsmaterial`
	);
	expect(page1.items[0].documents?.map((one) => one.name)).toEqual(['kontorsmaterial.png']);
	expect((await inboxOf(host)).some((one) => one.name === 'kontorsmaterial.png')).toBe(false);
});

test('a file that is still on its way is put on the voucher that it was added to', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/vouchers/new'));
	await expect(page.locator('#voucher-date')).toBeFocused();
	let letGo = () => {};
	const held = new Promise<void>((done) => (letGo = done));
	await page.route('**/documents?name=*', async (route) => {
		await held;
		await route.continue();
	});
	await drop(page, 'seg.png', receipt);
	await expect(page.getByRole('progressbar', { name: 'Uppladdning av seg.png' })).toBeVisible();
	await expectAccessible(page);
	await page.getByRole('textbox', { name: 'Text', exact: true }).fill('Seg uppladdning');
	await page.getByRole('combobox', { name: 'Konto Rad 1' }).fill('5010');
	await page.getByRole('textbox', { name: 'Debet Rad 1' }).fill('5');
	await page.getByRole('combobox', { name: 'Konto Rad 2' }).fill('1930');
	await page.getByRole('textbox', { name: 'Kredit Rad 2' }).fill('5');
	await page.getByRole('textbox', { name: 'Kredit Rad 2' }).press('Control+Enter');
	await expect(page.getByText('Verifikationen sparades.')).toBeVisible();
	letGo();
	await expect
		.poll(async () => {
			const found = await host.api<{ items: Voucher[] }>(
				'GET',
				`/companies/${host.company}/vouchers?text=Seg`
			);
			return found.items[0].documents?.map((one) => one.name);
		})
		.toEqual(['seg.png']);
	// It is not among those of the next voucher.
	await expect(panel(page).getByRole('listitem')).toHaveCount(0);
});

test('a file that is too large is not sent, and a failed one can be tried again', async ({
	signedIn: page,
	host
}) => {
	const voucher = await enter(host, '2026-03-03', 'Stora filer', '10.00');
	await page.route('**/api/v1/server', async (route) => {
		const answer = await route.fetch();
		await route.fulfill({
			json: { ...((await answer.json()) as object), max_document_size: 100 * 1024 }
		});
	});
	await page.goto(host.companyPath(`/vouchers/${voucher.id}`));
	await expect(panel(page)).toContainText('Högst 100 kB per fil.');
	await drop(page, 'stor.bin', Buffer.alloc(101 * 1024, 1));
	await expect(panel(page).getByRole('alert')).toContainText('för stor');
	await expect(panel(page).getByRole('button', { name: /Försök igen/ })).toHaveCount(0);
	await panel(page).getByRole('button', { name: 'Avbryt stor.bin' }).click();

	await page.route('**/documents?name=*', (route) => route.abort(), { times: 1 });
	await drop(page, 'kvitto.png', receipt);
	await expect(panel(page).getByRole('alert')).toBeVisible();
	await expectAccessible(page);
	await panel(page).getByRole('button', { name: 'Försök igen kvitto.png' }).click();
	await expect(panel(page).getByRole('img', { name: 'kvitto.png' })).toBeVisible();
	expect((await voucherOf(host, voucher.id)).documents).toHaveLength(1);
});

test('a picture that is pasted gets a name', async ({ signedIn: page, host }) => {
	const voucher = await enter(host, '2026-03-04', 'Urklipp', '10.00');
	await page.goto(host.companyPath(`/vouchers/${voucher.id}`));
	await expect(panel(page)).toBeVisible();
	const paste = (withText: boolean) =>
		page.evaluate(
			([content, withText]) => {
				const transfer = new DataTransfer();
				const bytes = Uint8Array.from(atob(content), (letter) => letter.charCodeAt(0));
				transfer.items.add(new File([bytes], 'image.png', { type: 'image/png' }));
				if (withText) transfer.setData('text/plain', '12 000');
				const event = new ClipboardEvent('paste', {
					clipboardData: transfer,
					bubbles: true,
					cancelable: true
				});
				document.body.dispatchEvent(event);
				return event.defaultPrevented;
			},
			[receipt.toString('base64'), withText] as const
		);
	// A cell from a spreadsheet: the text is what was meant.
	expect(await paste(true)).toBe(false);
	expect(await paste(false)).toBe(true);
	await expect(
		panel(page).getByRole('img', { name: /^Urklipp \d{4}-\d\d-\d\d \d\d\.\d\d\.png$/ })
	).toBeVisible();
	expect((await voucherOf(host, voucher.id)).documents).toHaveLength(1);
});

test('the list says which vouchers have documents', async ({ signedIn: page, host }) => {
	await enter(host, '2026-03-05', 'Utan underlag', '10.00');
	await page.goto(host.companyPath('/vouchers'));
	const table = page.getByRole('table', { name: 'Verifikationer, senaste först' });
	await expect(table.getByRole('row').filter({ hasText: 'Hyra mars 2026' })).toContainText(
		'2 underlag'
	);
	await page.getByLabel('Underlag', { exact: true }).selectOption('without');
	await expect(table.getByRole('row').filter({ hasText: 'Utan underlag' })).toBeVisible();
	await expect(table.getByRole('row').filter({ hasText: 'Hyra mars 2026' })).toHaveCount(0);
	await page.getByLabel('Underlag', { exact: true }).selectOption('with');
	await expect(table.getByRole('row').filter({ hasText: 'Hyra mars 2026' })).toBeVisible();
	await expect(table.getByRole('row').filter({ hasText: 'Utan underlag' })).toHaveCount(0);
	await expectAccessible(page);
	await picture(page, 'voucher-list-documents');
});

test('on a posted voucher the wrong document is struck out, with a reason', async ({
	signedIn: page,
	host
}) => {
	const found = await host.api<{ items: Voucher[] }>(
		'GET',
		`/companies/${host.company}/vouchers?text=Hyra%20mars`
	);
	const plan = await host.api<{ etag: string }>(
		'GET',
		`/companies/${host.company}/lock/plan?date=2026-03-31`
	);
	await host.api('POST', `/companies/${host.company}/lock`, {
		date: '2026-03-31',
		plan_etag: plan.etag
	});
	await page.setViewportSize({ width: 1600, height: 900 });
	await page.goto(host.companyPath(`/vouchers/${found.items[0].id}`));
	// What comes late can be added; nothing can be taken away.
	await drop(page, 'sen.png', receipt);
	await expect(panel(page).getByRole('img', { name: 'sen.png' })).toBeVisible();
	await expect(panel(page).getByRole('button', { name: /Koppla loss/ })).toHaveCount(0);

	await panel(page).getByRole('button', { name: 'Markera kvitto.png som felaktigt' }).click();
	const dialog = page.getByRole('dialog', { name: 'Markera underlaget som felaktigt' });
	await dialog.getByRole('button', { name: 'Markera som felaktigt' }).click();
	await expect(dialog.getByRole('textbox', { name: /Anledning/ })).toBeFocused();
	await expect(dialog).toContainText('Skriv varför underlaget är fel.');
	await expectAccessible(page);
	await dialog.getByRole('textbox', { name: /Anledning/ }).fill('Hör till en annan verifikation');
	await dialog.getByRole('button', { name: 'Markera som felaktigt' }).click();
	await expect(dialog).toBeHidden();
	await expect(panel(page)).toContainText('Felaktigt.');
	await expect(panel(page)).toContainText('Hör till en annan verifikation');
	await expect(
		panel(page).getByRole('button', { name: 'Markera kvitto.png som felaktigt' })
	).toHaveCount(0);
	await expectAccessible(page);
	await picture(page, 'posted-voucher-documents');
});

test('on a narrow screen the document is below the voucher', async ({ signedIn: page, host }) => {
	const found = await host.api<{ items: Voucher[] }>(
		'GET',
		`/companies/${host.company}/vouchers?text=Kontorsmaterial`
	);
	await page.setViewportSize({ width: 390, height: 844 });
	await page.goto(host.companyPath(`/vouchers/${found.items[0].id}`));
	const image = panel(page).getByRole('img', { name: 'kontorsmaterial.png' });
	await expect(image).toBeVisible();
	const width = await page.evaluate(() => document.documentElement.scrollWidth);
	expect(width).toBeLessThanOrEqual(390);
	expect((await image.boundingBox())!.width).toBeLessThanOrEqual(390);
	await expectAccessible(page);
	await picture(page, 'voucher-documents-narrow');
});
