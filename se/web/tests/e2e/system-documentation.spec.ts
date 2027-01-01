// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Kept = { number: number; reason: string };
type Documentation = { changed: boolean; kept?: Kept; notes: { archive?: string } };

const books = (host: BookHost) => `/companies/${host.company}`;
const documentation = (host: BookHost) =>
	host.api<Documentation>('GET', `${books(host)}/system-documentation`);

/* A company with two accounts and nothing posted: no version of the
 * documentation has been kept. */
test.beforeAll(async ({ host }) => {
	for (const [number, name, type] of [
		['1930', 'Företagskonto', 'bank'],
		['5010', 'Lokalhyra', 'expense']
	] as const)
		await host.api('POST', `${books(host)}/accounts`, { number, name, type });
});

/* The tests of this file follow each other, as the work does. */
test.describe.configure({ mode: 'serial' });

test('the documentation is shown, with the chart of accounts and its sections', async ({
	signedIn: page
}) => {
	await page.getByRole('link', { name: 'Systemdokumentation', exact: true }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Systemdokumentation' })).toBeVisible();
	await expect(page.getByText('Ingen version är sparad än.')).toBeVisible();

	// The document itself: the company, the program, and eleven sections.
	const paper = page.getByRole('article');
	await expect(paper.getByRole('heading', { level: 2 })).toHaveText('Systemdokumentation');
	await expect(paper).toContainText('Testbolaget AB');
	await expect(paper).toContainText('GnuCash SE');
	const contents = page.getByRole('navigation', { name: 'Innehåll' });
	await expect(contents.getByRole('link')).toHaveCount(11);
	await expect(contents.getByRole('link').first()).toHaveText(
		'1. Företaget och bokföringssystemet'
	);
	await expect(contents.getByRole('link').nth(1)).toHaveText('2. Kontoplan');
	await expect(contents.getByRole('link').nth(7)).toHaveText('8. Arkivplan');
	const chart = paper.getByRole('table', { name: 'Konton', exact: true });
	await expect(chart.getByRole('row').filter({ hasText: '1930' })).toContainText('Företagskonto');
	await expect(chart.getByRole('row').filter({ hasText: '5010' })).toContainText('Lokalhyra');
	await expect(paper.getByRole('region', { name: '7. Behandlingsregler' })).toContainText(
		'BFNAR 2013:2 punkt 9.9 och 9.10'
	);
	// What the company has not written says so.
	await expect(paper).toContainText(
		'Företaget har inte lagt till några uppgifter om var säkerhetskopior och pappershandlingar förvaras.'
	);
	await expectAccessible(page);

	// The table of contents goes to the section.
	await contents.getByRole('link', { name: '8. Arkivplan' }).click();
	await expect(page).toHaveURL(/#section-archive$/);
	await expect(paper.getByRole('heading', { level: 3, name: '8. Arkivplan' })).toBeInViewport();
	await picture(page, 'system-documentation');
});

test('the company writes its own words, and a version is kept', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/system-documentation'));
	const paper = page.getByRole('article');
	const notes = page.getByRole('region', { name: 'Företagets egna uppgifter' });
	const archive = notes.getByLabel('Var säkerhetskopior och handlingar förvaras');
	// Folded until it is asked for.
	await expect(archive).toBeHidden();
	await notes.getByRole('heading', { name: 'Företagets egna uppgifter' }).click();
	await expect(archive).toHaveValue('');
	await expect(notes).toContainText('Visas i avsnitt 8. Arkivplan.');
	await expect(notes.getByRole('button', { name: 'Spara uppgifterna' })).toBeDisabled();

	// What is too long is said before anything is sent.
	await archive.fill('a'.repeat(4001));
	await expect(notes.getByText('Texten är 1 tecken för lång.')).toBeVisible();
	await notes.getByRole('button', { name: 'Spara uppgifterna' }).click();
	await expect(archive).toBeFocused();
	await expect(archive).toHaveAttribute('aria-invalid', 'true');
	expect((await documentation(host)).notes.archive).toBeUndefined();
	await notes.getByRole('button', { name: 'Återställ' }).click();
	await expect(archive).toHaveValue('');

	await archive.fill('Säkerhetskopior i kassaskåpet.\nPapper i pärm 3.');
	await notes.getByLabel('Vem som sköter bokföringen').fill('Anna bokför varje vecka.');
	await expect(notes.getByText('Det finns ändringar som inte är sparade.')).toBeVisible();
	await expectAccessible(page);
	// With the keyboard: the form is sent from the button.
	await notes.getByRole('button', { name: 'Spara uppgifterna' }).focus();
	await page.keyboard.press('Enter');
	await expect(page.getByText('Uppgifterna är sparade.')).toBeVisible();
	await expect(notes.getByRole('button', { name: 'Spara uppgifterna' })).toBeDisabled();
	await expect(paper.getByRole('region', { name: '8. Arkivplan' })).toContainText(
		'Papper i pärm 3.'
	);
	await expect(
		paper.getByRole('region', { name: '4. Samlingsplan och informationsflöden' })
	).toContainText('Anna bokför varje vecka.');
	expect((await documentation(host)).notes.archive).toBe(
		'Säkerhetskopior i kassaskåpet.\nPapper i pärm 3.'
	);

	// Kept as it is shown; and not again while it says the same.
	await page.getByRole('button', { name: 'Spara som ny version' }).click();
	await expect(page.getByText('Sparad som version 1.')).toBeVisible();
	await expect(page.getByText(/Det här är det som sparades som version 1 den /)).toBeVisible();
	await expect(page.getByRole('button', { name: 'Spara som ny version' })).toHaveCount(0);
	const now = await documentation(host);
	expect([now.changed, now.kept?.number, now.kept?.reason]).toEqual([false, 1, 'request']);
	await expectAccessible(page);
});

test('a version says what it said when the books have changed', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/system-documentation'));
	const paper = page.getByRole('article');
	await expect(page.getByText(/Det här är det som sparades som version 1 den /)).toBeVisible();

	// Somebody adds an account: the page says so without being read again.
	await host.api('POST', `${books(host)}/accounts`, {
		number: '6570',
		name: 'Bankkostnader',
		type: 'expense'
	});
	await expect(
		page.getByText(/Dokumentationen har ändrats sedan version 1 sparades den /)
	).toBeVisible();
	await expect(paper.getByRole('table', { name: 'Konton', exact: true })).toContainText(
		'Bankkostnader'
	);
	await expect(page.getByRole('button', { name: 'Spara som ny version' })).toBeVisible();

	// The version that was kept, by the address.
	const choice = page.getByLabel('Visa', { exact: true });
	await expect(choice.getByRole('option')).toHaveText([
		'Som den är nu',
		/^Version 1, \d{4}-\d{2}-\d{2} \d{2}:\d{2} \(på begäran\)$/
	]);
	await choice.selectOption('1');
	await expect(page).toHaveURL(/[?&]version=1$/);
	await expect(
		page.getByText(/^Version 1, sparad .* på begäran\. En sparad version/)
	).toBeVisible();
	await expect(paper.getByRole('table', { name: 'Konton', exact: true })).toContainText(
		'Lokalhyra'
	);
	await expect(paper.getByRole('table', { name: 'Konton', exact: true })).not.toContainText(
		'Bankkostnader'
	);
	await expect(paper).toContainText('Papper i pärm 3.');
	// A version is not written in.
	await expect(page.getByRole('region', { name: 'Företagets egna uppgifter' })).toHaveCount(0);
	await expect(page.getByRole('button', { name: 'Spara som ny version' })).toHaveCount(0);
	await expectAccessible(page);
	await picture(page, 'system-documentation-version');

	await page.goBack();
	await expect(paper.getByRole('table', { name: 'Konton', exact: true })).toContainText(
		'Bankkostnader'
	);
	await expect(choice).toHaveValue('');

	// One that there is not.
	await page.goto(host.companyPath('/system-documentation?version=9'));
	await expect(
		page.getByRole('alert').filter({ hasText: 'Den versionen finns inte.' })
	).toBeVisible();
	await page.getByRole('button', { name: 'Visa som den är nu' }).click();
	await expect(paper.getByRole('table', { name: 'Konton', exact: true })).toContainText(
		'Bankkostnader'
	);
});

test('the page holds together on a narrow screen, in the dark and in English', async ({
	signedIn: page,
	host
}) => {
	await page.setViewportSize({ width: 390, height: 800 });
	await page.emulateMedia({ colorScheme: 'dark' });
	await page.goto(host.companyPath('/system-documentation'));
	await expect(page.getByRole('article')).toContainText('Bankkostnader');
	await expectAccessible(page);
	// Nothing but the tables is wider than the screen.
	expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(
		true
	);
	await picture(page, 'system-documentation-narrow-dark');

	// The page in English; the document stays in the language of the company.
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	await page.goto(host.companyPath('/system-documentation'));
	await expect(page.getByRole('heading', { level: 1, name: 'System documentation' })).toBeVisible();
	await expect(
		page.getByText(/The documentation has changed since version 1 was kept on /)
	).toBeVisible();
	await expect(page.getByRole('region', { name: 'The company’s own words' })).toBeVisible();
	await expect(page.getByRole('article').getByRole('heading', { level: 2 })).toHaveText(
		'Systemdokumentation'
	);
	await expect(page.getByRole('article')).toHaveAttribute('lang', 'sv');
});

test('one who only reads sees the documentation and nothing to change it with', async ({
	page
}) => {
	const reader = new BookHost();
	await reader.start('Läsbolaget AB', { role: 'reader' });
	try {
		await page.goto(await reader.loginUrl());
		await expect(page.getByRole('heading', { level: 1, name: 'Läsbolaget AB' })).toBeVisible();
		await page.goto(`${reader.url}${reader.companyPath('/system-documentation')}`);
		await expect(page.getByRole('article')).toContainText('Läsbolaget AB');
		await expect(
			page.getByText('Uppgifterna ändras av en administratör eller redovisare.')
		).toBeVisible();
		await expect(page.getByRole('region', { name: 'Företagets egna uppgifter' })).toHaveCount(0);
		await expect(page.getByRole('button', { name: 'Spara som ny version' })).toHaveCount(0);
	} finally {
		await reader.stop();
	}
});
