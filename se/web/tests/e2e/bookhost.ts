// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import AxeBuilder from '@axe-core/playwright';
import { expect, test as base, type Page } from '@playwright/test';
import { spawn, spawnSync, type ChildProcess } from 'node:child_process';
import { existsSync, mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';

/**
 * A book host to test the web client against: gcse-server with a new
 * company and the built client, on a port of its own. The same idea as
 * se/server/test/bookhost.py.
 */
export class BookHost {
	readonly directory = mkdtempSync(join(tmpdir(), 'gcse-web-'));
	url = '';
	company = '';
	token = '';
	#process: ChildProcess | undefined;

	static binary(): string {
		const binary = process.env.GCSE_SERVER_BIN;
		if (!binary || !existsSync(binary))
			throw new Error(
				'GCSE_SERVER_BIN does not name gcse-server; run the tests through util/se/web-env.'
			);
		return binary;
	}

	static webRoot(): string {
		const root = resolve('build');
		if (!existsSync(join(root, 'index.html')))
			throw new Error('The client is not built; run "npm run build" first.');
		return root;
	}

	/** The system has Swedish where the build image is used; elsewhere the
	 *  company is an English one, as in the server's own tests. */
	static language(): string {
		return process.env.GCSE_TEST_LANGUAGE === 'en' ? 'en' : 'sv';
	}

	async start(name = 'Testbolaget AB', options: { role?: string } = {}) {
		const env = {
			...process.env,
			GCSE_STORAGE_URI: `sqlite3://${this.directory}/book.gnucash`
		};
		const language = ['--language', BookHost.language()];
		const created = spawnSync(
			BookHost.binary(),
			['create', '--name', name, '--organisation-number', '556000-0000', ...language],
			{ env, encoding: 'utf8' }
		);
		if (created.status !== 0) throw new Error(`gcse-server create: ${created.stderr}`);

		const connection = join(this.directory, 'connection.json');
		const child = spawn(
			BookHost.binary(),
			[
				'serve',
				'--listen',
				'127.0.0.1:0',
				'--connection-file',
				connection,
				'--web-root',
				BookHost.webRoot(),
				'--quiet',
				...(options.role ? ['--role', options.role] : []),
				...language
			],
			{ env, stdio: ['ignore', 'pipe', 'inherit'] }
		);
		this.#process = child;
		const ready = await new Promise<string>((resolveLine, reject) => {
			let seen = '';
			child.stdout.on('data', (chunk: Buffer) => {
				seen += chunk.toString();
				if (seen.includes('\n')) resolveLine(seen.split('\n')[0]);
			});
			child.on('exit', (code) => reject(new Error(`gcse-server ended with ${code}`)));
		});
		const line = JSON.parse(ready) as { url: string; company: string };
		this.url = line.url;
		this.company = line.company;
		this.token = (JSON.parse(readFileSync(connection, 'utf8')) as { token: string }).token;
	}

	async stop() {
		const child = this.#process;
		if (child && child.exitCode === null) {
			child.kill('SIGTERM');
			await new Promise((done) => child.on('exit', done));
		}
		rmSync(this.directory, { recursive: true, force: true });
	}

	/** A call to the API as the holder of the token: for laying out what a
	 *  test starts from. Returns the answer's JSON. */
	async api<T = unknown>(method: string, path: string, body?: unknown): Promise<T> {
		const response = await fetch(`${this.url}/api/v1${path}`, {
			method,
			headers: {
				Authorization: `Bearer ${this.token}`,
				...(body === undefined ? {} : { 'Content-Type': 'application/json' })
			},
			body: body === undefined ? undefined : JSON.stringify(body)
		});
		if (!response.ok)
			throw new Error(`${method} ${path}: ${response.status} ${await response.text()}`);
		return (response.status === 204 ? undefined : await response.json()) as T;
	}

	/** The address that logs a browser in: what "gcse open" gives. */
	async loginUrl(): Promise<string> {
		return (await this.api<{ url: string }>('POST', '/session/codes')).url;
	}

	companyPath(path = ''): string {
		return `/c/${this.company}${path}`;
	}
}

/**
 * One book host for each test file. A worker runs one file after another,
 * so the host of the file before is stopped when the next file asks.
 */
class Hosts {
	#file = '';
	#host: BookHost | undefined;

	async for(file: string): Promise<BookHost> {
		if (file !== this.#file || !this.#host) {
			await this.stop();
			this.#host = new BookHost();
			await this.#host.start();
			this.#file = file;
		}
		return this.#host;
	}

	async stop() {
		await this.#host?.stop();
		this.#host = undefined;
	}
}

type Fixtures = { host: BookHost; signedIn: Page; violations: string[] };

export const test = base.extend<Fixtures, { hosts: Hosts }>({
	hosts: [
		// eslint-disable-next-line no-empty-pattern -- Playwright reads the pattern for what to give
		async ({}, use) => {
			const hosts = new Hosts();
			await use(hosts);
			await hosts.stop();
		},
		{ scope: 'worker' }
	],

	host: async ({ hosts }, use, testInfo) => {
		await use(await hosts.for(testInfo.file));
	},

	baseURL: async ({ host }, use) => {
		await use(host.url);
	},

	/* What the browser refused because of the content security policy, and
	 * what went wrong in the page: a test that causes either fails. */
	violations: [
		async ({ page }, use) => {
			const violations: string[] = [];
			await page.addInitScript(() => {
				document.addEventListener('securitypolicyviolation', (event) => {
					console.error(`CSP: ${event.violatedDirective} ${event.blockedURI}`);
				});
			});
			page.on('console', (message) => {
				if (message.type() === 'error' && message.text().startsWith('CSP:'))
					violations.push(message.text());
			});
			page.on('pageerror', (error) => violations.push(`page error: ${error.message}`));
			await use(violations);
			expect(violations).toEqual([]);
		},
		{ auto: true }
	],

	/* A page that is logged in and shows the company. */
	signedIn: async ({ page, host }, use) => {
		await page.goto(await host.loginUrl());
		await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
		await use(page);
	}
});

export { expect };
export type { Fixtures };

/** No accessibility violations that a machine can find (WCAG 2.2 AA). */
export async function expectAccessible(page: Page) {
	/* What moves is judged when it has come to rest: a notice that fades
	 * in, or a colour on its way to another, has for a moment a contrast
	 * that is neither the one it had nor the one it gets. */
	await page.evaluate(async () => {
		const ending = document
			.getAnimations()
			.filter((animation) => Number.isFinite(animation.effect?.getComputedTiming().endTime));
		await Promise.all(ending.map((animation) => animation.finished.catch(() => undefined)));
	});
	const results = await new AxeBuilder({ page })
		.withTags(['wcag2a', 'wcag2aa', 'wcag21a', 'wcag21aa', 'wcag22aa'])
		.analyze();
	expect(
		results.violations.map(
			(violation) =>
				`${violation.id}: ${violation.help} (${violation.nodes.map((node) => node.target.join(' ')).join('; ')})`
		)
	).toEqual([]);
	// What is wide scrolls by itself: the page is never wider than the window.
	const wider = await page.evaluate(
		() => document.documentElement.scrollWidth - document.documentElement.clientWidth
	);
	expect(wider, 'pixels that the page is wider than the window').toBeLessThanOrEqual(0);
}

/** A picture for people to look at, in the directory that CI keeps. */
export async function picture(page: Page, name: string) {
	await page.screenshot({ path: `screenshots/${name}.png`, fullPage: true });
}
