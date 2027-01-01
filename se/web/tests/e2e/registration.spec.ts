// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

import type { Page } from '@playwright/test';
import { expectAccessible, picture } from './bookhost';
import { expect, signIn, test, type Gateway, type Stage, type Taken } from './gateway';

/**
 * A server that takes registrations after its owner's yes, and gives an
 * organisation so much and no more
 * (docs/design/24-organisations-and-operation.md, section 3): somebody asks
 * for an organisation, shows the address to be theirs with the link that is
 * sent to it, and is let in or not by Anna, who looks after the server; and
 * what an organisation has of what it may have is shown to its
 * administrator and changed by the owner.
 */
test.use({ registration: 'approval' });

const desk = (page: Page) => page.getByRole('navigation', { name: 'Konto och administration' });

/** The text of a message as it reads, quoted-printable undone. */
/* The dialog that is open: the one that was just closed is still in the
 * page while it fades. */
function openDialog(page: Page) {
	return page.locator('[role="dialog"][data-state="open"]');
}

function readable(message: Taken): string {
	return message.data
		.replace(/=\r\n/g, '')
		.replace(/=([0-9A-F]{2})/g, (_, hex: string) => String.fromCharCode(parseInt(hex, 16)));
}

/** What the last message to an address has where the pattern has its
 *  group: the token of a link. It is waited for: mail is sent after the
 *  answer. */
async function sentTo(gateway: Gateway, to: string, pattern: RegExp): Promise<string> {
	let found = '';
	await expect
		.poll(() => {
			for (const message of gateway.mail.messages()) {
				if (!message.to.includes(to)) continue;
				const token = pattern.exec(readable(message))?.[1];
				if (token) found = token;
			}
			return found;
		})
		.not.toBe('');
	return found;
}

const confirmLink = /\/register#confirm=([0-9a-f]{64})/;
const passwordLink = /\/#set-password=([0-9a-f]{64})/;

const owned = new WeakSet<Stage>();

/** Anna looks after the server. */
function owner(stage: Stage) {
	if (owned.has(stage)) return;
	stage.gateway.run('user', 'set', 'anna', '--server-owner', 'yes');
	owned.add(stage);
}

/** Fill the form in and send it. */
async function ask(
	page: Page,
	wanted: { organisation: string; name: string; username: string; email: string },
	labels = {
		organisation: 'Organisationens namn',
		name: 'Ditt namn',
		username: 'Användarnamn',
		email: 'E-postadress',
		submit: 'Registrera'
	}
) {
	await page.getByLabel(labels.organisation).fill(wanted.organisation);
	await page.getByLabel(labels.name).fill(wanted.name);
	await page.getByLabel(labels.username).fill(wanted.username);
	await page.getByLabel(labels.email).fill(wanted.email);
	await page.getByRole('button', { name: labels.submit, exact: true }).click();
}

test('somebody registers, shows the address to be theirs, and is let in by the owner', async ({
	page,
	stage
}) => {
	const { gateway } = stage;
	owner(stage);

	// The way there is on the page that one signs in on.
	await page.goto('/');
	await expect(page.getByText('Inget konto?')).toBeVisible();
	await page.getByRole('link', { name: 'Registrera en organisation' }).click();
	await expect(
		page.getByRole('heading', { level: 1, name: 'Registrera en organisation' })
	).toBeVisible();
	await expect(page).toHaveTitle('Registrera en organisation – GnuCash SE');
	await expect(
		page.getByText('sedan godkänns registreringen av den som sköter servern')
	).toBeVisible();

	// What a browser and a password manager fill in by themselves.
	await expect(page.getByLabel('Organisationens namn')).toHaveAttribute(
		'autocomplete',
		'organization'
	);
	await expect(page.getByLabel('Ditt namn')).toHaveAttribute('autocomplete', 'name');
	const username = page.getByLabel('Användarnamn');
	await expect(username).toHaveAttribute('autocomplete', 'username');
	await expect(username).toHaveAttribute('spellcheck', 'false');
	const email = page.getByLabel('E-postadress');
	await expect(email).toHaveAttribute('type', 'email');
	await expect(email).toHaveAttribute('autocomplete', 'email');
	// Nothing is sent before there is something in what has to be there.
	await expect(page.getByRole('button', { name: 'Registrera', exact: true })).toBeDisabled();
	await expectAccessible(page);

	// A user name is one person's on the whole server.
	await ask(page, {
		organisation: 'Nya Byrån AB',
		name: 'Nora Ny',
		username: 'anna',
		email: 'nora@exempel.se'
	});
	await expect(page.getByRole('alert')).toHaveText(
		'Användarnamnet är upptaget. Ett användarnamn återanvänds aldrig.'
	);
	await expect(username).toHaveAttribute('aria-invalid', 'true');
	await expectAccessible(page);
	await picture(page, 'registration-form-sv-light');

	await username.fill('nora');
	await page.getByRole('button', { name: 'Registrera', exact: true }).click();
	await expect(
		page.getByRole('heading', { level: 1, name: 'Bekräfta din e-postadress' })
	).toBeVisible();
	await expect(page.getByRole('status')).toHaveText(
		'Ett brev är skickat till nora@exempel.se. Öppna länken i brevet för att bekräfta adressen.'
	);
	await expect(page.getByText(/^Länken gäller till /)).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'registration-sent-sv-light');

	// The link of the message: the address is Nora's, and the token is out
	// of the address of the page as soon as it is read.
	const token = await sentTo(gateway, 'nora@exempel.se', confirmLink);
	await page.goto('/');
	await page.goto(`/register#confirm=${token}`);
	await expect(
		page.getByRole('heading', { level: 1, name: 'Väntar på godkännande' })
	).toBeVisible();
	expect(page.url()).toBe(`${gateway.url}/register`);
	await expect(page.getByRole('status')).toHaveText(
		'E-postadressen är bekräftad. Du får ett brev när den som sköter servern har svarat.'
	);
	await expectAccessible(page);

	// The link was good once.
	await page.goto('/');
	await page.goto(`/register#confirm=${token}`);
	await expect(page.getByRole('heading', { level: 1, name: 'Länken gäller inte' })).toBeVisible();
	await expect(page.getByRole('alert')).toHaveText(
		'Länken är redan använd, för gammal eller felaktig.'
	);
	await expectAccessible(page);
	await page.getByRole('button', { name: 'Börja om' }).click();
	await expect(page.getByLabel('Organisationens namn')).toBeVisible();

	// Nora is nobody yet: there is nothing to sign in to.
	await page.getByRole('link', { name: 'Till inloggningen' }).click();
	// Both pages ask for a user name: wait until it is the one to sign in on.
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	await page.getByLabel('Användarnamn').fill('nora');
	await page.getByLabel('Lösenord', { exact: true }).fill('nora-har-inget-lösenord-än');
	await page.getByRole('button', { name: 'Logga in' }).click();
	await expect(page.getByRole('alert')).toBeVisible();

	// Anna is shown who waits, and says yes.
	await signIn(page, gateway, 'anna');
	await desk(page).getByRole('link', { name: 'Servern' }).click();
	const section = page.getByRole('region', { name: 'Registreringar' });
	await expect(section).toContainText('De som har bekräftat sin e-postadress väntar på ditt svar.');
	const waiting = section.getByRole('row', { name: /Nya Byrån AB/ });
	await expect(waiting).toContainText('nora');
	await expect(waiting).toContainText('Nora Ny');
	await expect(waiting).toContainText('nora@exempel.se');
	await expectAccessible(page);
	await picture(page, 'registration-waiting-sv-light');
	await waiting.getByRole('button', { name: 'Godkänn Nya Byrån AB' }).click();
	const dialog = openDialog(page);
	await expect(dialog.getByRole('heading', { name: 'Godkänn Nya Byrån AB?' })).toBeVisible();
	await expect(dialog).toContainText(
		'Organisationen läggs upp, och nora blir dess administratör och får en länk för att välja lösenord.'
	);
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Godkänn', exact: true }).click();
	await expect(dialog.getByRole('heading', { name: 'Nya Byrån AB är upplagd' })).toBeVisible();
	await expect(dialog).toContainText('Ett brev är skickat till nora@exempel.se.');
	// The link went by mail, and is not shown to Anna.
	await expect(dialog.getByLabel('Länk för nora')).toHaveCount(0);
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Klar' }).click();
	await expect(waiting).toContainText('Godkänd');
	await expect(waiting.getByRole('button')).toHaveCount(0);

	// The organisation is there, with what the server gives a new one.
	const made = page
		.getByRole('table', { name: 'Organisationer på servern' })
		.getByRole('row', { name: /Nya Byrån AB/ });
	await expect(made).toContainText('nya-byran-ab');
	await expect(made).toContainText('0 / 2');
	await expect(made).toContainText('1 / 3');
	await expect(
		page
			.getByRole('table', { name: 'Serverns logg' })
			.getByRole('row', { name: /Godkände registrering/ })
			.first()
	).toContainText('anna');
	await expectAccessible(page);
	await page.getByRole('button', { name: 'Logga ut' }).click();

	// Nora chooses a password with the link that she was sent, signs in,
	// and administers an organisation with nothing in it yet.
	const link = await sentTo(gateway, 'nora@exempel.se', passwordLink);
	await page.goto(gateway.linkUrl(link));
	await expect(page.getByRole('heading', { level: 1, name: 'Välj lösenord' })).toBeVisible();
	const chosen = 'nora-väljer-själv-sitt-lösenord';
	await page.getByLabel('Nytt lösenord').fill(chosen);
	await page.getByRole('button', { name: 'Spara lösenordet' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Logga in' })).toBeVisible();
	gateway.passwords.set('nora', chosen);
	await signIn(page, gateway, 'nora');
	await desk(page).getByRole('link', { name: 'Organisationen' }).click();
	await expect(page.getByRole('heading', { level: 1, name: 'Organisationen' })).toBeVisible();
	await expect(page.locator('#organisation-name')).toHaveValue('Nya Byrån AB');
	const usage = page.getByTestId('usage');
	await expect(usage.getByRole('row', { name: /^Företag/ })).toContainText('2');
	await expect(usage.getByRole('row', { name: /^Användare och inbjudna/ })).toContainText('3');
	await expect(usage.getByRole('row', { name: /^Lagring/ })).toContainText('Ingen gräns');
	await expect(usage.getByText('Fullt')).toHaveCount(0);
	await expectAccessible(page);
});

test('a no makes nothing, in English and on a phone', async ({ page, stage }) => {
	const { gateway } = stage;
	owner(stage);
	await page.setViewportSize({ width: 390, height: 844 });
	await page.goto('/');
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	await page.goto('/register');
	await expect(
		page.getByRole('heading', { level: 1, name: 'Register an organisation' })
	).toBeVisible();
	await expectAccessible(page);
	await ask(
		page,
		{
			organisation: 'Mias Måleri',
			name: 'Mia Målare',
			username: 'mia',
			email: 'mia@exempel.se'
		},
		{
			organisation: 'Name of the organisation',
			name: 'Your name',
			username: 'User name',
			email: 'E-mail address',
			submit: 'Register'
		}
	);
	await expect(
		page.getByRole('heading', { level: 1, name: 'Confirm your e-mail address' })
	).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'registration-sent-en-phone');
	const token = await sentTo(gateway, 'mia@exempel.se', confirmLink);
	await page.goto('/');
	await page.goto(`/register#confirm=${token}`);
	await expect(page.getByRole('heading', { level: 1, name: 'Waiting for approval' })).toBeVisible();
	await expectAccessible(page);

	// Anna says no, in the dark.
	await page.emulateMedia({ colorScheme: 'dark' });
	await signInEnglish(page, gateway, 'anna');
	await page.goto('/server');
	const section = page.getByRole('region', { name: 'Registrations' });
	const waiting = section.getByRole('row', { name: /Mias Måleri/ });
	await expect(waiting).toContainText('mia@exempel.se');
	await expectAccessible(page);
	await picture(page, 'registration-waiting-en-phone-dark');
	await waiting.getByRole('button', { name: 'Refuse Mias Måleri' }).click();
	const dialog = openDialog(page);
	await expect(dialog.getByRole('heading', { name: 'Refuse Mias Måleri?' })).toBeVisible();
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Refuse', exact: true }).click();
	await expect(dialog.getByRole('heading', { name: 'Mias Måleri has been refused' })).toBeVisible();
	await expect(dialog).toContainText('A message has been sent to mia@exempel.se.');
	await dialog.getByRole('button', { name: 'Done' }).click();
	await expect(waiting).toContainText('Refused');
	await expect(
		page.getByRole('table', { name: 'Organisations on the server' }).getByRole('row', {
			name: /Mias Måleri/
		})
	).toHaveCount(0);
	await expectAccessible(page);
	await page.emulateMedia({ colorScheme: 'light' });

	// Mia is told, and got no link to choose a password with.
	await expect
		.poll(
			() =>
				gateway.mail.messages().filter((message) => message.to.includes('mia@exempel.se')).length
		)
		.toBe(2);
	const letters = gateway.mail
		.messages()
		.filter((message) => message.to.includes('mia@exempel.se'))
		.map(readable);
	expect(letters.some((text) => passwordLink.test(text))).toBe(false);
});

/** Sign in through the form as it reads in English. */
async function signInEnglish(page: Page, gateway: Gateway, username: string) {
	await page.goto('/');
	await page.getByLabel('User name').fill(username);
	await page.getByLabel('Password', { exact: true }).fill(gateway.passwords.get(username)!);
	await page.getByRole('button', { name: 'Sign in' }).click();
	await expect(page.getByRole('button', { name: 'Sign in' })).toHaveCount(0);
}

test('an organisation has as much as the owner lets it have', async ({ page, stage }) => {
	const { gateway } = stage;
	owner(stage);
	await signIn(page, gateway, 'anna');

	// Anna's own organisation was the first, and has no limits.
	await desk(page).getByRole('link', { name: 'Organisationen' }).click();
	const usage = page.getByTestId('usage');
	const companies = usage.getByRole('row', { name: /^Företag/ });
	await expect(companies).toContainText('2');
	await expect(companies).toContainText('Ingen gräns');
	await expect(usage.getByText('Fullt')).toHaveCount(0);
	await expect(page.getByText(/^Lagringen mättes /)).toBeVisible();
	await expectAccessible(page);

	// As the server's owner she gives it two companies, which it has.
	await desk(page).getByRole('link', { name: 'Servern' }).click();
	const row = page
		.getByRole('table', { name: 'Organisationer på servern' })
		.getByRole('row', { name: /Testbyrån AB/ });
	await row.getByRole('button', { name: 'Åtgärder för Testbyrån AB' }).click();
	await page.getByRole('menuitem', { name: 'Ändra namn, kortnamn och gränser' }).click();
	const dialog = openDialog(page);
	const limit = dialog.getByLabel('Företag', { exact: true });
	await expect(limit).toHaveValue('');
	await expect(limit).toHaveAttribute('placeholder', 'Ingen gräns');
	// What is no number is not sent.
	await limit.fill('två');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(dialog.getByRole('alert')).toHaveText(
		'En gräns är ett heltal från 0, eller tomt för ingen gräns.'
	);
	await expectAccessible(page);
	await limit.fill('2');
	await dialog.getByLabel('Lagring (MB)').fill('500');
	await expectAccessible(page);
	await picture(page, 'quotas-edit-sv-light');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Organisationen är ändrad.')).toBeVisible();
	await expect(row).toContainText('2 / 2');
	await expect(row).toContainText('/ 500 MB');
	await expectAccessible(page);
	await picture(page, 'quotas-server-sv-light');

	// The organisation is shown that it is full, and gets no third company.
	await desk(page).getByRole('link', { name: 'Organisationen' }).click();
	await expect(companies).toContainText('Fullt');
	await expect(usage.getByRole('row', { name: /^Lagring/ })).toContainText('500 MB');
	await expectAccessible(page);
	await picture(page, 'quotas-usage-sv-light');
	await desk(page).getByRole('link', { name: 'Alla företag' }).click();
	await page.getByRole('button', { name: 'Nytt företag' }).click();
	await dialog.getByLabel('Företagets namn').fill('Gamma Handel AB');
	await dialog.getByRole('button', { name: 'Skapa' }).click();
	await expect(dialog.getByRole('alert')).toHaveText(
		'Organisationen har så många företag som den får ha. Den som sköter servern kan höja gränsen.'
	);
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Avbryt' }).click();

	// Without the limit it is as it was.
	await desk(page).getByRole('link', { name: 'Servern' }).click();
	await row.getByRole('button', { name: 'Åtgärder för Testbyrån AB' }).click();
	await page.getByRole('menuitem', { name: 'Ändra namn, kortnamn och gränser' }).click();
	await expect(limit).toHaveValue('2');
	await limit.fill('');
	await dialog.getByLabel('Lagring (MB)').fill('');
	await dialog.getByRole('button', { name: 'Spara' }).click();
	await expect(page.getByText('Organisationen är ändrad.').first()).toBeVisible();
	await expect(row).not.toContainText('2 / 2');
});
