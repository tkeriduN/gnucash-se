// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { chromium, expect, type Locator, type Page } from '@playwright/test';

/** A receipt as a picture, with a shop and a sum of its own, and an
 *  invoice as a PDF file: drawn when they are asked for. */
export async function drawReceipt(shop: string, total: string): Promise<Buffer> {
	const browser = await chromium.launch();
	const page = await browser.newPage({ viewport: { width: 420, height: 560 } });
	await page.setContent(`<body style="font:18px monospace;padding:24px">
		<h1 style="font-size:24px">${shop}</h1><p>2026-03-12 14:03</p>
		<p>Varor 25 % moms</p><h2>Summa ${total}</h2></body>`);
	const picture = await page.screenshot({ type: 'png', scale: 'css' });
	await browser.close();
	return picture;
}

export async function drawInvoice(): Promise<Buffer> {
	const browser = await chromium.launch();
	const page = await browser.newPage();
	await page.setContent(`<body style="font:16px sans-serif">
		<h1>Faktura 4711</h1><p>Fastighetsbolaget AB</p>
		<p>Lokalhyra mars 2026</p><h2>Att betala: 12 000,00 kr</h2></body>`);
	const file = await page.pdf({ format: 'A4' });
	await browser.close();
	return file;
}

/** The part of a page that has the documents. */
export const documentsOf = (page: Page, name: string | RegExp = 'Underlag'): Locator =>
	page.getByRole('region', { name });

/** Let go of files over the page, as from the desktop. */
export async function drop(page: Page, files: Record<string, Buffer>) {
	await expect(page.getByRole('button', { name: 'Välj filer' })).toBeVisible();
	const data = await page.evaluateHandle(
		(files) => {
			const transfer = new DataTransfer();
			for (const [name, content] of files) {
				const bytes = Uint8Array.from(atob(content), (letter) => letter.charCodeAt(0));
				transfer.items.add(new File([bytes], name));
			}
			return transfer;
		},
		Object.entries(files).map(([name, content]) => [name, content.toString('base64')])
	);
	await page.dispatchEvent('body', 'dragenter', { dataTransfer: data });
	await expect(page.locator('[data-dropping]')).toBeVisible();
	await page.dispatchEvent('body', 'drop', { dataTransfer: data });
	await expect(page.locator('[data-dropping]')).toHaveCount(0);
}
