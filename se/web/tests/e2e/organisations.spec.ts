// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test, type Stage } from './gateway';

/**
 * A server with more than one organisation
 * (docs/design/24-organisations-and-operation.md): beside the one of the
 * stage there is Kundbyrån AB, which Eva administers and which has no
 * company yet, and Anna looks after the server.
 */
const desk = (page: Page) => page.getByRole('navigation', { name: 'Konto och administration' });

const laidOut = new WeakSet<Stage>();

async function second(stage: Stage) {
	if (laidOut.has(stage)) return;
	const { gateway } = stage;
	gateway.run('organisation', 'add', '--name', 'Kundbyrån AB', '--short-name', 'kund');
	const added = gateway.run<{ link: string }>(
		'user',
		'add',
		'eva',
		'--display-name',
		'Eva Gran',
		'--admin',
		'--organisation',
		'kund'
	);
	const token = /#set-password=([0-9a-f]{64})$/.exec(added.link)![1];
	await gateway.choosePassword('eva', token, 'eva-har-ett-långt-lösenord');
	gateway.run('user', 'set', 'anna', '--server-owner', 'yes');
	laidOut.add(stage);
}

test('a guest is asked in, says yes, works there and leaves', async ({ page, stage, browser }) => {
	const { gateway } = stage;
	await second(stage);

	// Eva asks Dan, whose account is the other organisation's, in.
	await signIn(page, gateway, 'eva');
	await desk(page).getByRole('link', { name: 'Användare' }).click();
	const users = page.getByRole('table', { name: 'Användare' });
	await expect(users.getByRole('row')).toHaveCount(2);
	await page.getByRole('button', { name: 'Bjud in gäst' }).click();
	const dialog = page.getByRole('dialog');
	await dialog.getByLabel('Användarnamn').fill('ingen-sådan');
	await dialog.getByRole('button', { name: 'Bjud in gäst' }).click();
	await expect(dialog.getByRole('alert')).toContainText('Användaren finns inte.');
	await dialog.getByLabel('Användarnamn').fill('dan');
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Bjud in gäst' }).click();
	const row = users.getByRole('row', { name: /dan/ });
	await expect(row).toContainText('Gäst');
	await expect(row).toContainText('Har inte svarat');
	await expectAccessible(page);
	await picture(page, 'organisations-guest-sv-light');

	// Dan is told, and says yes under his account.
	const other = await browser.newContext({ baseURL: gateway.url });
	const dans = await other.newPage();
	await signIn(dans, gateway, 'dan');
	await expect(dans.getByTestId('invitations')).toContainText('Kundbyrån AB har bjudit in dig.');
	await expect(dans.getByLabel('Organisation', { exact: true })).toHaveCount(0);
	await dans.getByRole('link', { name: 'Svara under Mitt konto' }).click();
	const own = dans.getByRole('table', { name: 'Organisationer' });
	await expect(own.getByRole('row', { name: /Kundbyrån AB/ })).toContainText('Inbjuden av eva');
	await expect(own.getByRole('row', { name: /Testbyrån AB/ })).toContainText('Hem');
	await expectAccessible(dans);
	await picture(dans, 'organisations-invitation-sv-light');
	await dans.getByRole('button', { name: 'Tacka ja till Kundbyrån AB' }).click();
	await expect(own.getByRole('row', { name: /Kundbyrån AB/ })).toContainText('Gäst');
	await expect(dans.getByTestId('invitations')).toHaveCount(0);

	// He chooses where what belongs to no company is asked; it is
	// remembered when the page is read again.
	const chooser = dans.getByLabel('Organisation', { exact: true });
	await expect(chooser).toHaveValue('testbyran-ab');
	await chooser.selectOption({ label: 'Kundbyrån AB' });
	await expect(own.getByRole('row', { name: /Kundbyrån AB/ })).toContainText('Vald');
	await dans.reload();
	await expect(dans.getByLabel('Organisation', { exact: true })).toHaveValue('kund');
	await expectAccessible(dans);

	// Eva sees that he has answered, and makes him an administrator there.
	await page.reload();
	const dansRow = page.getByRole('table', { name: 'Användare' }).getByRole('row', { name: /dan/ });
	await expect(dansRow).toContainText('Aktiv');
	await dansRow.getByRole('button', { name: 'Åtgärder för dan' }).click();
	// What is his home's to change is not offered here.
	await expect(page.getByRole('menuitem', { name: 'Ändra namn och e-post' })).toHaveCount(0);
	await expect(page.getByRole('menuitem', { name: 'Stäng av' })).toHaveCount(0);
	await page.getByRole('menuitem', { name: 'Gör till administratör' }).click();
	await expect(dansRow).toContainText('Administratör');
	await dans.reload();
	await expect(desk(dans).getByRole('link', { name: 'Användare' })).toBeVisible();
	// At home he administers nothing.
	await dans.getByLabel('Organisation', { exact: true }).selectOption({ label: 'Testbyrån AB' });
	await expect(desk(dans).getByRole('link')).toHaveText(['Företag', 'Mitt konto']);

	// And he leaves.
	await desk(dans).getByRole('link', { name: 'Mitt konto' }).click();
	await dans.getByRole('button', { name: 'Lämna Kundbyrån AB' }).click();
	const leaving = dans.getByRole('dialog');
	await expect(leaving.getByRole('heading', { name: 'Lämna Kundbyrån AB?' })).toBeVisible();
	await expectAccessible(dans);
	await leaving.getByRole('button', { name: 'Lämna' }).click();
	await expect(dans.getByText('Du har lämnat Kundbyrån AB.')).toBeVisible();
	await expect(dans.getByRole('table', { name: 'Organisationer' })).toHaveCount(0);
	await page.reload();
	await expect(page.getByRole('table', { name: 'Användare' }).getByRole('row')).toHaveCount(2);
	await other.close();
});

test('an invitation is withdrawn, and a guest is taken away', async ({ page, stage, browser }) => {
	const { gateway } = stage;
	await second(stage);
	await signIn(page, gateway, 'eva');
	await desk(page).getByRole('link', { name: 'Användare' }).click();
	await page.getByRole('button', { name: 'Bjud in gäst' }).click();
	await page.getByRole('dialog').getByLabel('Användarnamn').fill('bob');
	await page.getByRole('dialog').getByRole('button', { name: 'Bjud in gäst' }).click();
	const users = page.getByRole('table', { name: 'Användare' });
	const row = users.getByRole('row', { name: /bob/ });
	await expect(row).toContainText('Har inte svarat');

	// Bob says no: he is asked in no more.
	const other = await browser.newContext({ baseURL: gateway.url });
	const bobs = await other.newPage();
	await signIn(bobs, gateway, 'bob');
	await bobs.getByRole('link', { name: 'Svara under Mitt konto' }).click();
	await bobs.getByRole('button', { name: 'Tacka nej till Kundbyrån AB' }).click();
	await expect(bobs.getByText('Du har tackat nej till Kundbyrån AB.')).toBeVisible();
	await page.reload();
	await expect(users.getByRole('row')).toHaveCount(2);

	// Asked in again, and the invitation is withdrawn before he answers.
	await page.getByRole('button', { name: 'Bjud in gäst' }).click();
	await page.getByRole('dialog').getByLabel('Användarnamn').fill('bob');
	await page.getByRole('dialog').getByRole('button', { name: 'Bjud in gäst' }).click();
	await row.getByRole('button', { name: 'Åtgärder för bob' }).click();
	await page.getByRole('menuitem', { name: 'Dra tillbaka inbjudan' }).click();
	const asking = page.getByRole('dialog');
	await expect(
		asking.getByRole('heading', { name: 'Ta bort bob ur organisationen?' })
	).toBeVisible();
	await expectAccessible(page);
	await asking.getByRole('button', { name: 'Ta bort' }).click();
	await expect(page.getByText('bob är inte längre med i organisationen.')).toBeVisible();
	await expect(users.getByRole('row')).toHaveCount(2);
	await bobs.reload();
	await expect(bobs.getByTestId('invitations')).toHaveCount(0);
	await other.close();
});

test('an organisation has a page of its own to sign in at', async ({ page, stage }) => {
	const { gateway } = stage;
	await second(stage);
	await page.goto('/o/kund');
	await expect(page.getByTestId('sign-in-organisation')).toHaveText(
		'Du loggar in hos Kundbyrån AB.'
	);
	await expectAccessible(page);
	await picture(page, 'organisations-sign-in-sv-light');
	await page.getByLabel('Användarnamn').fill('eva');
	await page.getByLabel('Lösenord', { exact: true }).fill(gateway.passwords.get('eva')!);
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();
	await expect(page).toHaveURL(/\/$/);

	// The address of the page is where the administrator reads it.
	await desk(page).getByRole('link', { name: 'Organisationen' }).click();
	await expect(page.getByTestId('sign-in-address')).toHaveText(`${gateway.url}/o/kund`);
	await page.getByLabel('Namn').fill('Kundbyrån i Ekshärad AB');
	await page.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Namnet är ändrat.')).toBeVisible();
	await expectAccessible(page);
	await page.getByLabel('Namn').fill('Kundbyrån AB');
	await page.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByRole('button', { name: 'Spara' })).toBeDisabled();

	// An organisation that is not hers is none that she is told of.
	await page.goto('/o/testbyran-ab');
	await expect(
		page.getByRole('heading', { name: 'Du är inte med i den organisationen' })
	).toBeVisible();
	await expectAccessible(page);
	await page.getByRole('link', { name: 'Till startsidan' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Välj företag' })).toBeVisible();

	// And one that there is none of says so where one signs in.
	await page.getByRole('button', { name: 'Logga ut' }).click();
	await page.goto('/o/finns-inte');
	await expect(page.getByText('Det finns ingen organisation med den adressen.')).toBeVisible();
});

test('whoever looks after the server adds, changes and shuts organisations', async ({
	page,
	stage,
	browser
}) => {
	const { gateway } = stage;
	await second(stage);
	// Nobody else is shown the page.
	await signIn(page, gateway, 'eva');
	await expect(desk(page).getByRole('link', { name: 'Servern' })).toHaveCount(0);
	await page.getByRole('button', { name: 'Logga ut' }).click();

	await signIn(page, gateway, 'anna');
	await desk(page).getByRole('link', { name: 'Servern' }).click();
	await expect(
		page.getByRole('heading', { level: 1, name: 'Organisationer på servern' })
	).toBeVisible();
	const table = page.getByRole('table', { name: 'Organisationer på servern' });
	await expect(table.getByRole('row')).toHaveCount(3);
	await expectAccessible(page);

	// A new one, with a new user as its administrator: the link is shown once.
	await page.getByRole('button', { name: 'Ny organisation' }).click();
	const dialog = page.getByRole('dialog');
	await dialog.getByLabel('Namn *', { exact: true }).fill('Tredje Byrån AB');
	await dialog.getByLabel('Användarnamn').fill('tora');
	await dialog.getByLabel('Namn', { exact: true }).fill('Tora Ny');
	await expectAccessible(page);
	await picture(page, 'organisations-new-sv-light');
	await dialog.getByRole('button', { name: 'Lägg till' }).click();
	await expect(dialog.getByRole('heading', { name: 'Tredje Byrån AB är upplagd' })).toBeVisible();
	const link = await dialog.getByLabel('Länk för tora').inputValue();
	expect(link).toMatch(/#set-password=[0-9a-f]{64}$/);
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Klar' }).click();
	const third = table.getByRole('row', { name: /Tredje Byrån AB/ });
	await expect(third).toContainText('tredje-byran-ab');
	await expect(third).toContainText('Aktiv');

	// The short name that another has is not given twice.
	await third.getByRole('button', { name: 'Åtgärder för Tredje Byrån AB' }).click();
	await page.getByRole('menuitem', { name: 'Ändra namn, kortnamn och gränser' }).click();
	await dialog.getByLabel('Kortnamn').fill('kund');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(dialog.getByRole('alert')).toContainText(
		'Kortnamnet används av en annan organisation.'
	);
	await dialog.getByLabel('Kortnamn').fill('tredje');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(third).toContainText('tredje');
	await expect(page.getByText('Organisationen är ändrad.')).toBeVisible();

	// Shut, Kundbyrån lets nobody do anything; opened, it does again.
	const kund = table.getByRole('row', { name: /Kundbyrån AB/ });
	await kund.getByRole('button', { name: 'Åtgärder för Kundbyrån AB' }).click();
	await page.getByRole('menuitem', { name: 'Stäng av' }).click();
	await expect(dialog.getByRole('heading', { name: 'Stäng av Kundbyrån AB?' })).toBeVisible();
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Stäng av' }).click();
	await expect(kund).toContainText('Avstängd');
	await expectAccessible(page);
	await picture(page, 'organisations-server-sv-light');

	const other = await browser.newContext({ baseURL: gateway.url });
	const evas = await other.newPage();
	await signIn(evas, gateway, 'eva');
	await desk(evas).getByRole('link', { name: 'Användare' }).click();
	await expect(
		evas.getByRole('alert').filter({ hasText: 'Det gick inte att läsa in.' })
	).toContainText('Organisationen är avstängd');
	await kund.getByRole('button', { name: 'Åtgärder för Kundbyrån AB' }).click();
	await page.getByRole('menuitem', { name: 'Öppna igen' }).click();
	await expect(kund).toContainText('Aktiv');
	await evas.reload();
	await expect(evas.getByRole('table', { name: 'Användare' })).toBeVisible();
	await other.close();

	// What was done to the server is in its log, and nothing else is.
	const log = page.getByRole('table', { name: 'Serverns logg' });
	await expect(log.getByRole('row', { name: /Lade upp organisation/ }).first()).toContainText(
		'Tredje Byrån AB'
	);
	await expect(log.getByRole('row', { name: /Ändrade organisation/ }).first()).toContainText(
		'Kundbyrån AB'
	);
	await expect(log.getByText('Loggade in')).toHaveCount(0);

	// The organisations' own logs are not the owner's to read through the
	// page; her own organisation's is, as its administrator.
	await desk(page).getByRole('link', { name: 'Logg', exact: true }).click();
	await expect(page.getByRole('table', { name: 'Logg', exact: true })).toBeVisible();
});
