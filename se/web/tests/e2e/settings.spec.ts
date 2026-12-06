// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { BookHost, expect, expectAccessible, picture, test } from './bookhost';

type Company = {
	name: string;
	organisation_number?: string;
	default_series: string;
	deferral: string;
	report_layout?: string;
	etag: string;
};
type Series = { code: string; description: string; period_type: string; is_default: boolean };

const companyOf = (host: BookHost) => host.api<Company>('GET', `/companies/${host.company}`);
const seriesOf = async (host: BookHost) =>
	(await host.api<{ items: Series[] }>('GET', `/companies/${host.company}/series`)).items;

/* The tests of this file follow each other: the series one adds the next chooses. */
test.describe.configure({ mode: 'serial' });

test('a voucher series is added from the keyboard', async ({ signedIn: page, host }) => {
	await page.getByRole('link', { name: 'Inställningar' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Inställningar' })).toBeVisible();
	const series = page.getByRole('table', { name: 'Verifikationsserier' });
	await expect(series.getByRole('row')).toHaveCount(2);
	await expect(series.getByRole('row').nth(1)).toContainText('föreslås');
	await expectAccessible(page);

	await page.getByRole('button', { name: 'Lägg till serie' }).focus();
	await page.keyboard.press('Enter');
	const dialog = page.getByRole('dialog', { name: 'Lägg till serie' });
	const code = dialog.getByLabel('Serie *');
	// A code that cannot be one is said to be wrong, in the field.
	await code.fill('lön!');
	await code.press('Enter');
	await expect(
		dialog.getByText('Seriens kod får vara högst åtta bokstäver och siffror.')
	).toBeVisible();
	await expect(code).toBeFocused();
	// One that is there already is refused by the server, in the same place.
	await code.fill('a');
	await code.press('Enter');
	await expect(dialog.getByText('Serien finns redan.')).toBeVisible();
	await expect(code).toBeFocused();
	await expectAccessible(page);

	await code.fill('lon');
	await dialog.getByLabel('Beskrivning').fill('Löner');
	await dialog.getByLabel('Numrering').selectOption('continuous');
	await dialog.getByLabel('Beskrivning').press('Enter');
	await expect(page.getByText('Serien LON är tillagd.')).toBeVisible();
	const row = series.getByRole('row').filter({ hasText: 'LON' });
	await expect(row).toContainText('Löner');
	await expect(row).toContainText('Löpande utan avbrott');
	expect(await seriesOf(host)).toContainEqual({
		code: 'LON',
		description: 'Löner',
		period_type: 'continuous',
		is_default: false
	});
});

test("the company's details are changed, and only what was changed is sent", async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/settings'));
	const before = await companyOf(host);
	const name = page.getByLabel('Företagets namn *');
	await expect(name).toHaveValue('Testbolaget AB');
	await expect(page.getByText('Det finns ändringar som inte är sparade.')).toHaveCount(0);

	// The company needs a name: an empty one is not sent.
	await name.fill('');
	await name.press('Enter');
	await expect(page.getByText('Företaget behöver ett namn.')).toBeVisible();
	await expect(name).toBeFocused();
	await expect(name).toHaveAttribute('aria-invalid', 'true');

	await name.fill('Testbolaget Nya AB');
	await page.getByLabel('Organisationsnummer').fill('556111-2222');
	await page.getByLabel('Verifikationsserie som föreslås').selectOption('LON');
	await page.getByLabel('Anståndsregel').selectOption('quarter');
	await page.getByLabel('Rapportuppställning').selectOption('bas-2026');
	await expect(page.getByText('Det finns ändringar som inte är sparade.')).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'settings');
	await name.press('Enter');
	await expect(page.getByText('Inställningarna är sparade.')).toBeVisible();

	expect(await companyOf(host)).toMatchObject({
		name: 'Testbolaget Nya AB',
		organisation_number: '556111-2222',
		default_series: 'LON',
		deferral: 'quarter',
		report_layout: 'bas-2026'
	});
	expect((await companyOf(host)).etag).not.toBe(before.etag);
	// The rest of the client has the new name, and the form is at rest again.
	await expect(page.getByText('Testbolaget Nya AB').first()).toBeVisible();
	await expect(page.getByText('Det finns ändringar som inte är sparade.')).toHaveCount(0);
	await expect(
		page
			.getByRole('table', { name: 'Verifikationsserier' })
			.getByRole('row')
			.filter({ hasText: 'LON' })
	).toContainText('föreslås');
});

test('a change made by someone else in the meantime is shown, not written over', async ({
	signedIn: page,
	host
}) => {
	await page.goto(host.companyPath('/settings'));
	const name = page.getByLabel('Företagets namn *');
	await expect(name).toHaveValue('Testbolaget Nya AB');
	await name.fill('Mitt namn AB');

	// Someone else changes the company while the form is open.
	const now = await companyOf(host);
	const response = await fetch(`${host.url}/api/v1/companies/${host.company}`, {
		method: 'PATCH',
		headers: {
			Authorization: `Bearer ${host.token}`,
			'Content-Type': 'application/json',
			'If-Match': `"${now.etag}"`
		},
		body: JSON.stringify({ name: 'Någon annans namn AB' })
	});
	expect(response.status).toBe(200);

	await name.press('Enter');
	await expect(
		page.getByText('Någon annan har ändrat företagets uppgifter under tiden.')
	).toBeVisible();
	await expect(name).toHaveValue('Någon annans namn AB');
	expect((await companyOf(host)).name).toBe('Någon annans namn AB');
});

test('one who may only read sees the settings and nothing to change them with', async ({
	page
}) => {
	const reader = new BookHost();
	await reader.start('Läsbolaget AB', { role: 'reader' });
	try {
		await page.goto(await reader.loginUrl());
		await page.getByRole('link', { name: 'Inställningar' }).click();
		await expect(page.getByRole('heading', { level: 1, name: 'Inställningar' })).toBeVisible();
		await expect(page.getByText('Uppgifterna ändras av en administratör.')).toBeVisible();
		await expect(page.getByLabel('Företagets namn *')).toHaveCount(0);
		await expect(page.getByRole('button', { name: 'Lägg till serie' })).toHaveCount(0);
		await expect(page.getByRole('button', { name: 'Spara' })).toHaveCount(0);
		await expectAccessible(page);
	} finally {
		await reader.stop();
	}
});
