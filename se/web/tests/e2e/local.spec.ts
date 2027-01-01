// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, test, type Page } from '@playwright/test';
import { spawn, spawnSync, type ChildProcess } from 'node:child_process';
import { chmodSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { BookHost, expectAccessible, picture } from './bookhost';
import { Gateway } from './gateway';

/**
 * The program on a person's own machine: gcse-gateway with profile =
 * local, and a browser that is let in with a one-time code as gcse-desktop
 * lets it in. Design: docs/design/23-local-mode-and-packages.md, section 3.
 */
class Program {
	readonly directory = mkdtempSync(join(tmpdir(), 'gcse-web-local-'));
	readonly data = join(this.directory, 'data');
	readonly config = join(this.directory, 'gateway.conf');
	url = '';
	#process: ChildProcess | undefined;
	/** What the program ended with, when it has. */
	ended: Promise<number | null> = Promise.resolve(null);

	#environment(): NodeJS.ProcessEnv {
		// In the container that the tests run in, root is the only user.
		return process.getuid?.() === 0
			? { ...process.env, GCSE_GATEWAY_ALLOW_ROOT: 'yes' }
			: process.env;
	}

	async start() {
		writeFileSync(
			this.config,
			[
				'profile = local',
				`data-dir = ${this.data}`,
				'listen = 127.0.0.1:0',
				`server-binary = ${BookHost.binary()}`,
				`web-root = ${BookHost.webRoot()}`,
				'[book-hosts]',
				'first-backoff-ms = 100',
				// The tests end it themselves.
				'[local]',
				'quit-after-ms = 0',
				''
			].join('\n'),
			{ mode: 0o600 }
		);
		chmodSync(this.config, 0o600);
		const made = spawnSync(Gateway.binary(), ['init', '--config', this.config, '--json'], {
			env: this.#environment(),
			encoding: 'utf8'
		});
		if (made.status !== 0) throw new Error(`gcse-gateway init: ${made.stderr || made.stdout}`);
		const child = spawn(Gateway.binary(), ['serve', '--config', this.config, '--quiet'], {
			env: this.#environment(),
			stdio: ['ignore', 'pipe', 'inherit']
		});
		this.#process = child;
		this.ended = new Promise((done) => child.on('exit', (code) => done(code)));
		const ready = await new Promise<string>((resolveLine, reject) => {
			let seen = '';
			child.stdout.on('data', (chunk: Buffer) => {
				seen += chunk.toString();
				if (seen.includes('\n')) resolveLine(seen.split('\n')[0]);
			});
			child.on('exit', (code) => reject(new Error(`gcse-gateway ended with ${code}`)));
		});
		this.url = (JSON.parse(ready) as { url: string }).url;
	}

	/** The address that the program opens a browser at: with a code that
	 *  lets it in, once. */
	async address(path = '/'): Promise<string> {
		const running = JSON.parse(readFileSync(join(this.data, 'run', 'local.json'), 'utf8')) as {
			secret: string;
		};
		const response = await fetch(`${this.url}/api/v1/local/codes`, {
			method: 'POST',
			headers: { Authorization: `Bearer ${running.secret}` }
		});
		if (response.status !== 201) throw new Error(`local/codes: ${response.status}`);
		return `${this.url}${path}#code=${((await response.json()) as { code: string }).code}`;
	}

	async stop() {
		const child = this.#process;
		if (child && child.exitCode === null) {
			child.kill('SIGTERM');
			await this.ended;
		}
		rmSync(this.directory, { recursive: true, force: true });
	}
}

test.describe.configure({ mode: 'serial' });

let program: Program;

test.beforeAll(async () => {
	program = new Program();
	await program.start();
});

test.afterAll(async () => {
	await program.stop();
});

/** The page with the companies, in a browser that the program let in. */
async function start(page: Page) {
	await page.goto(await program.address());
	await expect(page.getByRole('heading', { level: 1, name: 'Företag' })).toBeVisible();
}

const companies = (page: Page) => page.getByRole('list', { name: 'Företagen på den här datorn' });

/** Set up a company from the page; the dialog is left open, saying so. */
async function setUp(page: Page, name: string, beginWith: string) {
	await page.getByRole('button', { name: 'Nytt företag' }).click();
	const dialog = page.getByRole('dialog');
	await dialog.getByLabel('Företagets namn').fill(name);
	await dialog.getByLabel('Börja med').selectOption({ label: beginWith });
	await dialog.getByRole('button', { name: 'Skapa' }).click();
	await expect(dialog.getByRole('heading', { name: `${name} är upplagt.` })).toBeVisible({
		timeout: 20_000
	});
	return dialog;
}

test('the browser that the program opens is let in, and asked for nothing', async ({ page }) => {
	await start(page);
	await expect(page).toHaveTitle('GnuCash SE');
	// The code is out of the address, and good no more.
	expect(page.url()).toBe(`${program.url}/`);
	await expect(page.getByText('Här finns inga företag ännu.', { exact: false })).toBeVisible();
	// Nobody signs in here, so nobody signs out; and there are no users to see to.
	await expect(page.getByRole('button', { name: 'Logga ut' })).toHaveCount(0);
	await expect(
		page.getByRole('navigation', { name: 'Konto och administration' }).getByRole('link')
	).toHaveCount(0);
	await expect(page.getByText('Det finns inga säkerhetskopior i mappen.')).toBeVisible();
	// Where everything is, is said.
	await expect(page.getByText(join(program.data, 'companies'), { exact: true })).toBeVisible();
	await expect(page.getByText(join(program.data, 'backups'), { exact: true })).toBeVisible();
	await expectAccessible(page);
	await picture(page, 'local-start-empty-sv-light');

	// A browser that the program did not open is told to start the program.
	const other = await page.context().browser()!.newContext();
	const stranger = await other.newPage();
	await stranger.goto(`${program.url}/`);
	await expect(stranger.getByRole('heading', { name: 'Öppna GnuCash SE igen' })).toBeVisible();
	await expect(stranger.getByText('gcse open')).toHaveCount(0);
	await expect(stranger.getByLabel('Lösenord')).toHaveCount(0);
	await expectAccessible(stranger);
	// And so is one with a code that has been used.
	await stranger.goto(`${program.url}/#code=${'0'.repeat(32)}`);
	await expect(stranger.getByRole('heading', { name: 'Öppna GnuCash SE igen' })).toBeVisible();
	await other.close();
});

test('a company is set up, and has a window of its own', async ({ page, context }) => {
	await start(page);
	const dialog = await setUp(page, 'Lokalbolaget AB', 'Ingen (lägg upp konton själv)');
	await expectAccessible(page);
	const [company] = await Promise.all([
		page.waitForEvent('popup'),
		dialog.getByRole('link', { name: 'Öppna företaget' }).click()
	]);
	await expect(company).toHaveTitle(/Lokalbolaget AB/, { timeout: 20_000 });
	await expect(company.getByRole('navigation', { name: 'Huvudmeny' })).toBeVisible();
	// In the company there is no way to another one but the list, no user
	// and nobody to give a role.
	await expect(company.getByRole('button', { name: /Byt företag/ })).toHaveCount(0);
	await expect(company.getByRole('link', { name: 'Medlemmar' })).toHaveCount(0);
	await expect(company.getByRole('button', { name: 'local' })).toHaveCount(0);
	await expect(company.getByRole('link', { name: 'Alla företag' })).toBeVisible();
	await expectAccessible(company);

	// The list has the company. Opened again, its window is gone to as it
	// is: what was begun in it is not started over.
	await expect(dialog).toHaveCount(0);
	await expect(companies(page).getByRole('listitem')).toHaveCount(1);
	await company.getByRole('link', { name: 'Kontoplan', exact: true }).click();
	await expect(company).toHaveURL(/\/accounts$/);
	await companies(page).getByRole('link', { name: /Öppna/ }).click();
	await expect.poll(() => context.pages().length).toBe(2);
	await expect(company).toHaveURL(/\/accounts$/);

	// A second company has a second window.
	const second = await setUp(
		page,
		'Andra Lokalbolaget AB',
		'Bokföring från ett annat program (SIE-fil)'
	);
	const [other] = await Promise.all([
		page.waitForEvent('popup'),
		second.getByRole('link', { name: 'Öppna företaget och läs in SIE-filen' }).click()
	]);
	await expect(other).toHaveURL(/\/sie$/);
	await expect(other).toHaveTitle(/Andra Lokalbolaget AB/, { timeout: 20_000 });
	expect(context.pages().length).toBe(3);
	await expect(company).toHaveTitle(/Lokalbolaget AB/);
	await expect(companies(page).getByRole('listitem')).toHaveCount(2);
	await other.close();
	await company.close();
});

test('a company goes out to a file and comes back', async ({ page }) => {
	await start(page);
	const row = companies(page)
		.getByRole('listitem')
		.filter({ hasText: /^\s*Lokalbolaget AB/ });
	await row.getByRole('button', { name: /Säkerhetskopiera/ }).click();
	await expect(
		page.getByText(/Säkerhetskopian Lokalbolaget-AB-\d{4}-\d\d-\d\d\.gcse-backup är sparad\./)
	).toBeVisible({
		timeout: 20_000
	});
	const backups = page.getByRole('table', { name: 'Säkerhetskopior' });
	const file = backups.getByRole('row', { name: /Lokalbolaget AB/ });
	await expect(file).toHaveCount(1);
	await expectAccessible(page);
	await picture(page, 'local-start-sv-light');

	// Not over the company that is here.
	await file.getByRole('button', { name: /Läs in/ }).click();
	await expect(
		page.getByText('Företaget finns redan på den här datorn.', { exact: false })
	).toBeVisible();

	// Taken away, with its name typed; and back from the file.
	await row.getByRole('button', { name: /Ta bort/ }).click();
	const dialog = page.getByRole('dialog');
	await expect(dialog.getByRole('heading', { name: 'Ta bort Lokalbolaget AB?' })).toBeVisible();
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Ta bort' }).click();
	await expect(dialog.getByRole('alert')).toHaveText('Namnet är inte företagets.');
	await dialog.getByLabel('Skriv företagets namn för att bekräfta').fill('Lokalbolaget AB');
	await dialog.getByRole('button', { name: 'Ta bort' }).click();
	await expect(dialog).toHaveCount(0);
	await expect(companies(page).getByRole('listitem')).toHaveCount(1);
	await file.getByRole('button', { name: /Läs in/ }).click();
	await expect(page.getByText('Lokalbolaget AB är inläst från säkerhetskopian.')).toBeVisible({
		timeout: 20_000
	});
	await expect(companies(page).getByRole('listitem')).toHaveCount(2);
});

test('it fits a telephone, in the dark and in English', async ({ page }) => {
	await page.setViewportSize({ width: 390, height: 844 });
	await page.emulateMedia({ colorScheme: 'dark' });
	await start(page);
	await expect(companies(page).getByRole('listitem')).toHaveCount(2);
	await expectAccessible(page);
	await page.evaluate(() => localStorage.setItem('gcse-language', 'en'));
	await page.reload();
	await expect(page.getByRole('heading', { level: 1, name: 'Companies' })).toBeVisible();
	await expect(page.getByRole('button', { name: 'New company' })).toBeVisible();
	await expect(page.getByRole('button', { name: 'Quit GnuCash SE' })).toBeVisible();
	await expectAccessible(page);
	await page.evaluate(() => localStorage.removeItem('gcse-language'));
});

test('the program is ended from the page', async ({ page }) => {
	await start(page);
	await page.getByRole('button', { name: 'Avsluta GnuCash SE' }).click();
	const dialog = page.getByRole('dialog');
	await expectAccessible(page);
	await dialog.getByRole('button', { name: 'Avsluta', exact: true }).click();
	await expect(
		page.getByRole('heading', { level: 1, name: 'GnuCash SE har avslutats' })
	).toBeVisible();
	expect(await program.ended).toBe(0);
	await expectAccessible(page);
});
