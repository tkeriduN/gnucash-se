// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { readFileSync } from 'node:fs';
import type { Page } from '@playwright/test';
import { expect, expectAccessible, picture, test, type BookHost } from './bookhost';

type Voucher = {
	id: string;
	text: string;
	voucher?: string;
	posted: boolean;
	date: string;
	lines: { text?: string; objects?: { code: string }[] }[];
};

/* A SIE file is in code page 437: the letters that the files here have. */
const letters: Record<string, number> = { å: 0x86, ä: 0x84, ö: 0x94, Å: 0x8f, Ä: 0x8e, Ö: 0x99 };
const sie = (text: string) =>
	Buffer.from([...text].map((letter) => letters[letter] ?? letter.charCodeAt(0)));

/* The books of a small company for last year: the result of the year before
 * has not been moved, a number is missing, and a voucher has a project. */
const year = new Date().getFullYear() - 1;
const books = sie(`#FLAGGA 0
#PROGRAM "Gamla programmet" 7.1
#FORMAT PC8
#GEN ${year + 1}0115
#SIETYP 4
#ORGNR 556000-0000
#FNAMN "Testbolaget AB"
#RAR 0 ${year}0101 ${year}1231
#DIM 6 "Projekt"
#OBJEKT 6 "47" "Ombyggnad"
#KONTO 1930 "Företagskonto"
#KONTO 2081 "Aktiekapital"
#KONTO 3001 "Försäljning"
#KONTO 5010 "Lokalhyra"
#IB 0 1930 60000.00
#IB 0 2081 -50000.00
#UB 0 1930 68500.00
#UB 0 2081 -50000.00
#RES 0 3001 -12500.00
#RES 0 5010 4000.00
#VER A 1 ${year}0120 "Försäljning januari" ${year}0121 "Åsa"
{
   #TRANS 1930 {} 12500.00
   #TRANS 3001 {6 "47"} -12500.00
}
#VER A 3 ${year}0201 "Hyra"
{
   #TRANS 5010 {} 4000.00
   #TRANS 1930 {} -4000.00
}
`);

const pay = sie(`#FLAGGA 0
#PROGRAM "Löneprogrammet" 3.0
#FORMAT PC8
#SIETYP 4
#ORGNR 556000-0000
#FNAMN "Testbolaget AB"
#DIM 6 "Projekt"
#OBJEKT 6 "48" "Utställning"
#KONTO 7010 "Löner"
#KONTO 1930 "Företagskonto"
#VER L 1 ${year}1125 "Löner november"
{
   #TRANS 7010 {6 "48"} 1000.00 "" "Anna Öberg"
   #TRANS 1930 {} -1000.00
}
`);

const file = (name: string, buffer: Buffer) => ({
	name,
	mimeType: 'application/octet-stream',
	buffer
});
const choose = (page: Page, name: string, buffer: Buffer) =>
	page.locator('input[type="file"]').setInputFiles(file(name, buffer));
const vouchersOf = async (host: BookHost) =>
	(await host.api<{ items: Voucher[] }>('GET', `/companies/${host.company}/vouchers?limit=1000`))
		.items;
const finding = (page: Page, code: string) => page.locator(`[data-finding="${code}"]`);

/* The tests of this file follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

test('a company without vouchers is offered to move in', async ({ signedIn: page }) => {
	const start = page.getByRole('region', { name: 'Kom igång' });
	await expect(start).toBeVisible();
	await expectAccessible(page);
	await start.getByRole('link', { name: 'Importera från SIE' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'SIE-import' })).toBeVisible();
	await expect(page.getByText('Inget är importerat än.')).toBeVisible();
	await expectAccessible(page);
});

test('what is not a SIE file is said to be that', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/sie'));
	await choose(page, 'sida.html', Buffer.from('<html></html>'));
	await expect(finding(page, 'sie.not-a-sie-file')).toBeVisible();
	await expect(page.getByRole('button', { name: 'Importera', exact: true })).toHaveCount(0);
	await expectAccessible(page);
});

test('the books are checked, decided on and imported', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/sie'));
	await choose(page, `bokföring ${year}.se`, books);
	const review = page.getByRole('heading', { name: `Granskning av bokföring ${year}.se` });
	await expect(review).toBeFocused();
	await expect(page.getByRole('radio', { name: 'Företagets bokföring' })).toBeChecked();
	await expect(page.getByTestId('sie-vouchers')).toHaveText('2');
	await expect(page.getByText('Gamla programmet 7.1')).toBeVisible();
	await expect(page.locator('#sie-samples')).toContainText('Försäljning januari');
	// The answer to what somebody who moves in asks comes first.
	const verdict = page.getByTestId('sie-verdict');
	await expect(verdict).toContainText('Saldona stämmer med filen');
	await expect(verdict).toContainText('Alla 4 konton med saldo i filen');
	await expect(page.getByTestId('sie-left')).toContainText('Allt i filen läses in.');
	await expect(page.getByTestId('sie-balances')).toContainText('Ingående balans');
	const series = page.getByRole('region', { name: 'Verifikationsserier' });
	await expect(series.getByText('Saknas i filen: 2')).toBeVisible();
	await expect(finding(page, 'sie.opening-not-balanced')).toContainText('10 000,00 → 2099');
	await expectAccessible(page);
	await picture(page, 'sie-review');

	// Another account and another last day: the file is looked at again first.
	const account = page.getByLabel(/^Konto för skillnaden/);
	await expect(account).toHaveValue('2099');
	await account.fill('2091');
	await expect(page.getByText('Du har ändrat valen.')).toBeVisible();
	await expect(page.getByRole('button', { name: 'Importera', exact: true })).toHaveCount(0);
	const last = page.getByLabel('Lås bokföringen till och med');
	await last.fill(`${year}1231`);
	await last.press('Enter');
	await expect(finding(page, 'sie.opening-not-balanced')).toContainText('2091');
	await expect(last).toHaveValue(`${year}-12-31`);

	// It is not imported until what was asked is answered.
	const bringIn = page.getByRole('button', { name: 'Importera', exact: true });
	await bringIn.click();
	const answer = page.getByRole('checkbox', { name: /^Jag har kontrollerat detta/ });
	await expect(answer).toBeFocused();
	await expect(answer).toHaveAttribute('aria-invalid', 'true');
	expect(await vouchersOf(host)).toHaveLength(0);
	await answer.press('Space');
	await bringIn.press('Enter');
	const dialog = page.getByRole('dialog', { name: 'Importera bokföringen?' });
	await expect(dialog).toContainText(`3 verifikationer blir bokförda`);
	await expect(dialog).toContainText(`till och med ${year}-12-31`);
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Importera' }).click();

	const done = page.locator('#sie-done');
	await expect(done).toBeFocused();
	await expect(done).toContainText('Import 1 är klar');
	await expect(done).toContainText('3 verifikationer är bokförda');
	const imports = page.getByRole('region', { name: 'SIE-importer, senaste först' });
	await expect(imports.getByRole('row')).toHaveCount(2);
	await expectAccessible(page);
	await picture(page, 'sie-done');

	const made = await vouchersOf(host);
	expect(made.map((one) => one.voucher).sort()).toEqual(['A 1', 'A 3', 'IB 1']);
	expect(made.every((one) => one.posted)).toBe(true);
	expect(await host.api('POST', `/companies/${host.company}/verify`)).toEqual({ issues: [] });
});

test('an imported voucher says where it comes from', async ({ signedIn: page, host }) => {
	const first = (await vouchersOf(host)).find((one) => one.voucher === 'A 1')!;
	await page.goto(host.companyPath(`/vouchers/${first.id}`));
	await expect(page.getByRole('link', { name: 'SIE-import 1' })).toBeVisible();
	const said = page.locator('dl').filter({ hasText: 'Nummer i filen' });
	await expect(said).toContainText('A 1');
	await expect(said).toContainText(`${year}-01-21`);
	await expect(said).toContainText('Åsa');
	await expect(page.getByRole('cell', { name: 'Projekt 47 Ombyggnad' })).toBeVisible();
	await expectAccessible(page);
});

test('the same books are not read in again', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/sie'));
	await choose(page, 'igen.se', books);
	await expect(finding(page, 'sie.year-has-vouchers')).toBeVisible();
	await expect(finding(page, 'sie.imported-before')).toBeVisible();
	await expect(page.getByRole('button', { name: 'Importera', exact: true })).toHaveCount(0);
});

test('vouchers with a date in a posted period get the first open day', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/sie'));
	await choose(page, 'lön.si', pay);
	await expect(
		page.getByRole('radio', { name: 'Verifikationer från ett annat system' })
	).toBeChecked();
	await expect(finding(page, 'sie.date-in-posted-period')).toContainText(`${year}-11-25`);
	// The series of the file is not here: one that is has to be chosen.
	const series = page.getByLabel('Serie här för L');
	if ((await series.inputValue()) !== 'A') await series.fill('A');
	await page
		.getByRole('checkbox', {
			name: `Datera 1 verifikation i en bokförd period till ${year + 1}-01-01`
		})
		.check();
	await page.getByRole('button', { name: 'Granska med de nya valen' }).click();
	await expect(finding(page, 'sie.date-in-posted-period')).toHaveCount(0);
	const answer = page.getByRole('checkbox', { name: /^Jag har kontrollerat detta/ });
	if (await answer.count()) await answer.check();
	await page.getByRole('button', { name: 'Importera', exact: true }).click();
	await expect(page.locator('#sie-done')).toContainText('1 preliminär verifikation är inlagd.');

	const draft = (await vouchersOf(host)).find((one) => !one.posted)!;
	expect(draft.date).toBe(`${year + 1}-01-01`);
	// What the line is about stays on it when the voucher is written again.
	await page.goto(host.companyPath(`/vouchers/${draft.id}`));
	await expect(page.getByText('Projekt 48 Utställning')).toBeVisible();
	await expectAccessible(page);
	await page.getByLabel('Text', { exact: true }).fill('Löner för november');
	await page.getByRole('button', { name: 'Spara verifikationen' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Verifikationer' })).toBeVisible();
	const now = (await vouchersOf(host)).find((one) => one.id === draft.id)!;
	expect(now.text).toBe('Löner för november');
	expect(now.lines.flatMap((line) => line.objects?.map((object) => object.code) ?? [])).toEqual([
		'48'
	]);
});

test('an import that got no answer can be asked for again', async ({ signedIn: page, host }) => {
	await page.goto(host.companyPath('/sie'));
	const another = sie(pay.toString('latin1').replace(`L 1 ${year}1125`, `L 2 ${year + 1}0102`));
	await choose(page, 'lön 2.si', another);
	await expect(page.getByRole('heading', { name: 'Granskning av lön 2.si' })).toBeVisible();
	const answer = page.getByRole('checkbox', { name: /^Jag har kontrollerat detta/ });
	if (await answer.count()) await answer.check();
	// The server does it, and the answer is lost on the way.
	await page.route('**/sie/imports?*', async (route) => {
		await route.fetch();
		await route.abort();
	});
	const bringIn = page.getByRole('button', { name: 'Importera', exact: true });
	await bringIn.click();
	await expect(page.getByRole('alert')).toContainText('samma import görs inte två gånger');
	await page.unroute('**/sie/imports?*');
	await bringIn.click();
	await expect(page.locator('#sie-done')).toContainText('Import 3 är klar');
	expect((await vouchersOf(host)).filter((one) => !one.posted)).toHaveLength(2);
});

test('the books of the year are taken out as a file', async ({ signedIn: page }) => {
	await page
		.getByRole('navigation', { name: 'Huvudmeny' })
		.getByRole('link', { name: 'SIE-export' })
		.click();
	await expect(page.getByRole('heading', { level: 1, name: 'SIE-export' })).toBeVisible();
	// The year that has ended is the one that is offered.
	await expect(page.getByLabel('Räkenskapsår')).toHaveValue(String(year));
	await expect(page.getByRole('radio', { name: /^Allt, med verifikationerna/ })).toBeChecked();
	const told = page.getByRole('region', { name: 'Det här kommer med i filen' });
	await expect(told).toContainText(`Räkenskapsåret ${year}-01-01 – ${year}-12-31.`);
	await expect(told).toContainText('2 verifikationer.');
	await expect(told).toContainText('Räkenskapsåret är inte avslutat');
	await expectAccessible(page);
	await picture(page, 'sie-export');

	const get = told.getByRole('link', { name: 'Hämta filen' });
	let downloading = page.waitForEvent('download');
	await get.click();
	let download = await downloading;
	expect(download.suggestedFilename()).toMatch(new RegExp(`${year} SIE4\\.se$`));
	let file = readFileSync(await download.path()).toString('latin1');
	expect(file.startsWith('#FLAGGA 0\r\n#KSUMMA\r\n#PROGRAM "GnuCash SE" ')).toBe(true);
	for (const part of [
		'#SIETYP 4\r\n',
		`#RAR 0 ${year}0101 ${year}1231\r\n`,
		'#VER A 1 ',
		'#KSUMMA '
	])
		expect(file).toContain(part);

	// Balances only: no vouchers are counted, and none are in the file.
	await page.getByRole('radio', { name: /^Årssaldon/ }).check();
	await expect(told).not.toContainText('verifikationer.');
	await expect(told).toContainText('SIE1.se');
	downloading = page.waitForEvent('download');
	await get.click();
	download = await downloading;
	expect(download.suggestedFilename()).toMatch(/SIE1\.se$/);
	file = readFileSync(await download.path()).toString('latin1');
	expect(file).toContain('#SIETYP 1\r\n');
	expect(file).not.toContain('#VER');
});

test('on a phone and in English and dark, the page is whole', async ({ signedIn: page, host }) => {
	await page.setViewportSize({ width: 390, height: 844 });
	await page.emulateMedia({ colorScheme: 'dark' });
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	await page.goto(host.companyPath('/sie'));
	await choose(page, 'books.se', books);
	await expect(finding(page, 'sie.year-has-vouchers')).toBeVisible();
	const overflow = await page.evaluate(
		() => document.documentElement.scrollWidth - document.documentElement.clientWidth
	);
	expect(overflow).toBe(0);
	await expectAccessible(page);
	await picture(page, 'sie-phone');
});
