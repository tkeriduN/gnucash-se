// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { readFileSync } from 'node:fs';
import { expect, expectAccessible, picture, test, type BookHost } from './bookhost';

/* A company that moves here with several years of books from a program that
 * leaves vouchers without rows, says what was changed after it was entered,
 * and has the whole of a chart of accounts and pairs of reporting codes. */

const last = new Date().getFullYear() - 1;

/** The books of a year in which 1,000 was sold: 1930 opens with so much. The
 *  result of the year before is moved to 2091 by a voucher. */
function books(year: number, opening: number, about: { number?: string; closing?: number } = {}) {
	const closing = about.closing ?? opening + 1000;
	return Buffer.from(
		`#FLAGGA 0
#PROGRAM "Gamla programmet" 8.0
#FORMAT PC8
#GEN ${year + 1}0115
#SIETYP 4
#ORGNR ${about.number ?? '556000-0000'}
#FNAMN "Testbolaget AB"
#RAR 0 ${year}0101 ${year}1231
#KONTO 1910 "Kassa"
#KONTO 1930 "Bank"
#SRU 1930 7281
#KONTO 2091 "Balanserat resultat"
#KONTO 2099 "Resultat"
#KONTO 2150 "Reserver"
#SRU 2150 7411/7510
#KONTO 3001 "Sales"
#KONTO 3002 "Sales two"
#KONTO 8999 "Result"
${opening ? `#IB 0 1930 ${opening}.00\n#IB 0 2091 ${1000 - opening}.00\n#IB 0 2099 -1000.00` : ''}
#UB 0 1930 ${closing}.00
${opening ? `#UB 0 2091 -${opening}.00` : ''}
#UB 0 2099 -1000.00
#RES 0 3001 -1000.00
#RES 0 8999 1000.00
#PBUDGET 0 ${year}01 3001 {} -900.00
#VER A 1 ${year}0120 "Sold"
{
   #TRANS 1930 {} 1000.00
   #BTRANS 3002 {} -1000.00
   #RTRANS 3001 {} -1000.00
   #TRANS 3001 {} -1000.00
}
#VER A 2 ${year}0201 "Written by mistake"
{
}
#VER A 3 ${year}0202 "Once more"
{
}
#VER A 4 ${year}1231 "The result"
{
   #TRANS 8999 {} 1000.00
   #TRANS 2099 {} -1000.00
}
${opening ? `#VER A 5 ${year}0101 "Moved"\n{\n#TRANS 2099 {} 1000.00\n#TRANS 2091 {} -1000.00\n}` : ''}
`
	);
}

const files = (...ones: [string, Buffer][]) =>
	ones.map(([name, buffer]) => ({ name, mimeType: 'application/octet-stream', buffer }));
const choose = (page: Page, ...ones: [string, Buffer][]) =>
	page.locator('input[type="file"]').setInputFiles(files(...ones));
const finding = (page: Page, code: string) => page.locator(`[data-finding="${code}"]`);
const bringIn = (page: Page) => page.getByRole('button', { name: 'Importera', exact: true });

async function change(host: BookHost, body: object) {
	const company = await host.api<{ etag: string }>('GET', `/companies/${host.company}`);
	const answer = await fetch(`${host.url}/api/v1/companies/${host.company}`, {
		method: 'PATCH',
		headers: {
			Authorization: `Bearer ${host.token}`,
			'Content-Type': 'application/json',
			'If-Match': `"${company.etag}"`
		},
		body: JSON.stringify(body)
	});
	expect(answer.status).toBe(200);
}

test.describe.configure({ mode: 'serial' });

test('a file whose balances are not those of its vouchers says which', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/sie'));
	await choose(page, ['fel.se', books(last, 0, { closing: 1200 })]);
	const verdict = page.getByTestId('sie-verdict');
	await expect(verdict).toContainText('1 konto avviker från filen');
	const row = verdict.getByRole('row', { name: /^1930/ });
	await expect(row).toContainText('1 200,00');
	await expect(row).toContainText('−200,00');
	await expect(finding(page, 'sie.closing-differs')).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'sie-differs');
});

test('what is said of a file is said once, and with what it means', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/sie'));
	await choose(page, ['ett.se', books(last, 0)]);
	await expect(page.getByText(/^Importen går till Testbolaget AB, som inte har/)).toBeVisible();
	await expect(page.getByTestId('sie-verdict')).toContainText('Saldona stämmer med filen');

	const left = page.getByTestId('sie-left');
	await expect(left).toContainText('1 rad lades till och 1 togs bort');
	await expect(left).toContainText('Budget (1 belopp)');

	// Two vouchers without rows: one remark, that has them when it is unfolded.
	const voided = finding(page, 'sie.voucher-voided');
	await expect(voided).toContainText('(2 st)');
	await expect(voided).toContainText('gäller numreringen');
	await expect(voided.getByText('A 2')).toBeHidden();
	await voided.locator('summary').click();
	await expect(voided.getByText('A 2')).toBeVisible();
	await expect(page.getByText(/Saknas i filen/)).toHaveCount(0);

	// What nothing is on is made, and is hidden.
	await expect(page.getByTestId('sie-new-accounts')).toContainText(/varav \d som inte används/);
	await expect(finding(page, 'sie.reporting-code-not-read')).toHaveCount(0);
	await expect(page.getByText(/Senare år läser du in/)).toBeVisible();
	await expect(page.getByText('Importen kan inte ångras.')).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'sie-move-in');

	const [table] = await Promise.all([
		page.waitForEvent('download'),
		page.getByRole('button', { name: 'Ladda ned anmärkningarna (CSV)' }).click()
	]);
	expect(table.suggestedFilename()).toBe('ett anmärkningar.csv');
	const text = readFileSync(await table.path(), 'utf8');
	expect(text).toContain('Vikt;Verkan;Anmärkning');
	expect(text).toContain('sie.voucher-voided');
});

test('the organisation number of the file is taken when there is none here', async ({
	signedIn: page,
	host
}) => {
	await change(host, { organisation_number: '' });
	await page.goto(host.companyPath('/sie'));
	await choose(page, ['ett.se', books(last, 0)]);
	await page.getByRole('button', { name: 'Använd organisationsnumret 556000-0000' }).click();
	await expect(page.getByText('Organisationsnumret är sparat.')).toBeVisible();
	await expect(page.getByRole('button', { name: /^Använd organisationsnumret/ })).toHaveCount(0);
	const now = await host.api<{ organisation_number?: string }>('GET', `/companies/${host.company}`);
	expect(now.organisation_number).toBe('556000-0000');
});

test('several years are imported in order, and what does not belong is left out', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/sie'));
	await choose(
		page,
		['tre.se', books(last, 2000)],
		['annat bolag.se', books(last - 1, 1000, { number: '556000-1111' })],
		['två.se', books(last - 1, 1000)],
		['ett.se', books(last - 2, 0)]
	);
	const queue = page.getByRole('region', { name: 'Filer att importera' }).last();
	const rows = queue.getByRole('row');
	await expect(rows).toHaveCount(5);
	await expect(rows.nth(1)).toContainText('ett.se');
	await expect(rows.nth(1)).toContainText('Granskas');
	await expect(queue.getByRole('row', { name: /^annat bolag/ })).toContainText(
		'ett annat organisationsnummer'
	);
	await expect(rows.nth(4)).toContainText('tre.se');
	await expect(rows.nth(4)).toContainText('Väntar');
	// The first file is checked meanwhile, and the button to choose files
	// looks another way from then on.
	await expect(page.getByTestId('sie-verdict')).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'sie-queue');

	for (const [name, next] of [
		['ett.se', 'två.se'],
		['två.se', 'tre.se'],
		['tre.se', '']
	]) {
		await expect(page.getByRole('heading', { name: `Granskning av ${name}` })).toBeVisible();
		await expect(page.getByTestId('sie-verdict')).toContainText('Saldona stämmer med filen');
		if (name !== 'ett.se')
			await expect(page.getByTestId('sie-verdict')).toContainText(
				'Ingående balans stämmer med det som står här.'
			);
		const answer = page.getByRole('checkbox', { name: /^Jag har kontrollerat detta/ });
		if (await answer.count()) await answer.check();
		await bringIn(page).click();
		// Each one is agreed to by itself.
		const dialog = page.getByRole('dialog');
		await dialog.getByRole('button', { name: 'Importera' }).click();
		await expect(dialog).toHaveCount(0);
		await expect(queue.getByRole('row', { name: new RegExp(`^${name}`) })).toContainText(
			'Importerad som import'
		);
		if (next)
			await expect(queue.getByRole('row', { name: new RegExp(`^${next}`) })).toContainText(
				'Granskas'
			);
	}
	await expect(page.locator('#sie-done')).toContainText('3 filer är importerade');
	await expectAccessible(page);
	expect(await host.api('POST', `/companies/${host.company}/verify`)).toEqual({ issues: [] });
});

test('a voided voucher is in the list, with what the file says of it', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/vouchers'));
	const voided = page.getByRole('row').filter({ hasText: 'Written by mistake' }).first();
	await expect(voided).toContainText('A 2');
	await expect(voided).toContainText('Makulerad i Gamla programmet');
	await expectAccessible(page);
	await picture(page, 'vouchers-voided');
	await voided.getByRole('link').first().click();
	await expect(page.getByRole('heading', { level: 1 })).toContainText('A 2');
	await expect(page.getByText('Written by mistake')).toBeVisible();
	await expect(page.getByRole('link', { name: 'SIE-import 3' })).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'voucher-voided');
});

test('an account that nothing is on is hidden, and is found when it is asked for', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/accounts'));
	await expect(page.getByRole('cell', { name: '1930', exact: true })).toBeVisible();
	await expect(page.getByRole('cell', { name: '1910', exact: true })).toHaveCount(0);
	await page.getByLabel('Visa dolda').check();
	await expect(page.getByRole('cell', { name: '1910', exact: true })).toBeVisible();
	await expect(page.getByRole('row', { name: /2150/ })).toContainText('7411 (+) / 7510 (−)');

	await page.goto(host.companyPath('/reports/ledger'));
	const account = page.getByRole('combobox', { name: 'Konto' });
	await account.fill('19');
	const options = page.getByRole('listbox').getByRole('option');
	await expect(options.first()).toContainText('1930');
	await expect(options.last()).toContainText('1910');
	await expect(options.last()).toContainText('Dolt');
	await expectAccessible(page);
});
