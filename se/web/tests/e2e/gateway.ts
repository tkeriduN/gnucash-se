// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, type Page } from '@playwright/test';
import { spawn, spawnSync, type ChildProcess } from 'node:child_process';
import {
	chmodSync,
	existsSync,
	mkdirSync,
	mkdtempSync,
	readdirSync,
	readFileSync,
	rmSync,
	writeFileSync
} from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { BookHost, test as base } from './bookhost';

/**
 * A gateway to test the web client against: gcse-gateway with users and
 * companies of its own, book hosts for the companies and the built client,
 * on a port of its own. The same idea as se/gateway/test/gateway.py.
 * Design: docs/design/11-gateway.md.
 */
export type Company = { id: string; name: string };

/** A message that the SMTP server of the tests took: its envelope, and the
 *  message as it came. */
export type Taken = { from: string; to: string[]; tls: boolean; data: string };

/**
 * An SMTP server to send to: se/gateway/test/smtp-sink.py with STARTTLS
 * and a certificate of its own, which the gateway is told to trust. It
 * keeps what it takes as files, and refuses mail to the addresses that it
 * is given.
 */
export class MailSink {
	readonly directory: string;
	readonly certificate: string;
	port = 0;
	#process: ChildProcess | undefined;

	constructor(directory: string) {
		this.directory = join(directory, 'mail');
		mkdirSync(join(this.directory, 'out'), { recursive: true });
		this.certificate = join(this.directory, 'sink.pem');
		const made = spawnSync(
			'openssl',
			[
				'req',
				'-x509',
				'-newkey',
				'ec',
				'-pkeyopt',
				'ec_paramgen_curve:P-256',
				'-nodes',
				'-keyout',
				join(this.directory, 'sink.key'),
				'-out',
				this.certificate,
				'-days',
				'2',
				'-subj',
				'/CN=localhost',
				'-addext',
				'subjectAltName=DNS:localhost,IP:127.0.0.1'
			],
			{ encoding: 'utf8' }
		);
		if (made.status !== 0) throw new Error(`openssl: ${made.stderr}`);
	}

	async start(...refuse: string[]) {
		// Playwright runs in se/web, as for the built client.
		const script = resolve('../gateway/test/smtp-sink.py');
		const child = spawn(
			'python3',
			[
				'-I',
				script,
				'--out',
				join(this.directory, 'out'),
				'--starttls',
				this.certificate,
				join(this.directory, 'sink.key'),
				...(refuse.length > 0 ? ['--refuse', ...refuse] : [])
			],
			{ stdio: ['ignore', 'pipe', 'inherit'] }
		);
		this.#process = child;
		const first = await new Promise<string>((resolveLine, reject) => {
			let seen = '';
			child.stdout.on('data', (chunk: Buffer) => {
				seen += chunk.toString();
				if (seen.includes('\n')) resolveLine(seen.split('\n')[0]);
			});
			child.on('exit', (code) => reject(new Error(`smtp-sink.py ended with ${code}`)));
		});
		this.port = (JSON.parse(first) as { port: number }).port;
	}

	stop() {
		this.#process?.kill();
	}

	/** What it has taken, in the order it came. */
	messages(): Taken[] {
		const out = join(this.directory, 'out');
		return readdirSync(out)
			.filter((name) => name.endsWith('.json'))
			.map((name) => Number(name.slice(0, -5)))
			.sort((a, b) => a - b)
			.map((number) => ({
				...(JSON.parse(readFileSync(join(out, `${number}.json`), 'utf8')) as Omit<Taken, 'data'>),
				data: readFileSync(join(out, `${number}.eml`), 'latin1')
			}));
	}
}

export class Gateway {
	readonly directory = mkdtempSync(join(tmpdir(), 'gcse-web-gateway-'));
	readonly config = join(this.directory, 'gateway.conf');
	url = '';
	/** The password of every user that add() gives one to. */
	readonly passwords = new Map<string, string>();
	/** The SMTP server that the mail accounts of the tests send to. */
	readonly mail = new MailSink(this.directory);
	#process: ChildProcess | undefined;
	#key = '';

	/** An API key of the administrator, for calls that api() cannot make. */
	get key(): string {
		return this.#key;
	}

	static binary(): string {
		const binary = process.env.GCSE_GATEWAY_BIN ?? join(dirname(BookHost.binary()), 'gcse-gateway');
		if (!existsSync(binary))
			throw new Error(`${binary} is not gcse-gateway; build it, or name it in GCSE_GATEWAY_BIN.`);
		return binary;
	}

	#environment(): NodeJS.ProcessEnv {
		// In the container that the tests run in, root is the only user.
		return process.getuid?.() === 0
			? { ...process.env, GCSE_GATEWAY_ALLOW_ROOT: 'yes' }
			: process.env;
	}

	/** Run a command of gcse-gateway to its end; what it says, as JSON. */
	run<T = Record<string, unknown>>(...args: string[]): T {
		const done = spawnSync(Gateway.binary(), [...args, '--config', this.config, '--json'], {
			env: this.#environment(),
			encoding: 'utf8'
		});
		if (done.status !== 0)
			throw new Error(`gcse-gateway ${args.join(' ')}: ${done.stderr || done.stdout}`);
		return JSON.parse(done.stdout) as T;
	}

	/** A new gateway, with nobody in it. */
	init() {
		writeFileSync(
			this.config,
			[
				`data-dir = ${join(this.directory, 'data')}`,
				// Where it listens is not known until it does; the links that
				// its commands print are taken apart by the tests.
				'public-url = http://127.0.0.1:8743',
				'listen = 127.0.0.1:0',
				`server-binary = ${BookHost.binary()}`,
				`web-root = ${BookHost.webRoot()}`,
				'[book-hosts]',
				'first-backoff-ms = 100',
				// The SMTP server of the tests is on this machine, with a
				// certificate of its own.
				'[mail]',
				'allow-private-hosts = yes',
				`ca-file = ${this.mail.certificate}`,
				''
			].join('\n'),
			{ mode: 0o600 }
		);
		chmodSync(this.config, 0o600);
		this.run('init', '--organisation', 'Testbyrån AB');
	}

	/** Add a user; gives the token of the link that they choose a password
	 *  with. */
	addUser(username: string, displayName: string, administrator = false): string {
		const added = this.run<{ link: string }>(
			'user',
			'add',
			username,
			'--display-name',
			displayName,
			...(administrator ? ['--admin'] : [])
		);
		return /#set-password=([0-9a-f]{64})$/.exec(added.link)![1];
	}

	addCompany(name: string, administrator: string, organisationNumber = ''): Company {
		return this.run<Company>(
			'company',
			'add',
			'--name',
			name,
			'--administrator',
			administrator,
			'--language',
			BookHost.language(),
			...(organisationNumber ? ['--organisation-number', organisationNumber] : [])
		);
	}

	setMember(company: Company, username: string, role: string) {
		this.run('member', 'set', company.id, username, role);
	}

	/** Start serving, and wait until every company can be worked with. */
	async start(administrator: string) {
		await this.mail.start('nej@exempel.se');
		this.#key = this.run<{ token: string }>('key', 'add', administrator).token;
		const child = spawn(Gateway.binary(), ['serve', '--config', this.config, '--quiet'], {
			env: this.#environment(),
			stdio: ['ignore', 'pipe', 'inherit']
		});
		this.#process = child;
		const ready = await new Promise<string>((resolveLine, reject) => {
			let seen = '';
			child.stdout.on('data', (chunk: Buffer) => {
				seen += chunk.toString();
				if (seen.includes('\n')) resolveLine(seen.split('\n')[0]);
			});
			child.on('exit', (code) => reject(new Error(`gcse-gateway ended with ${code}`)));
		});
		this.url = (JSON.parse(ready) as { url: string }).url;
		await expect
			.poll(
				async () => {
					const companies = await this.api<{ items: { state: string }[] }>('GET', '/companies');
					return companies.items.every((company) => company.state === 'ready');
				},
				{ timeout: 60_000 }
			)
			.toBe(true);
	}

	async stop() {
		const child = this.#process;
		if (child && child.exitCode === null) {
			child.kill('SIGTERM');
			await new Promise((done) => child.on('exit', done));
		}
		this.mail.stop();
		rmSync(this.directory, { recursive: true, force: true });
	}

	/** A call to the API with the administrator's key: for laying out what
	 *  a test starts from. */
	async api<T = unknown>(method: string, path: string, body?: unknown, etag?: string): Promise<T> {
		const response = await fetch(`${this.url}/api/v1${path}`, {
			method,
			headers: {
				Authorization: `Bearer ${this.#key}`,
				...(method === 'POST' ? { 'Idempotency-Key': crypto.randomUUID() } : {}),
				...(etag ? { 'If-Match': etag } : {}),
				...(body === undefined ? {} : { 'Content-Type': 'application/json' })
			},
			body: body === undefined ? undefined : JSON.stringify(body)
		});
		if (!response.ok)
			throw new Error(`${method} ${path}: ${response.status} ${await response.text()}`);
		return (response.status === 204 ? undefined : await response.json()) as T;
	}

	/** Choose a password with the token of a link, as the page that the
	 *  link opens does. */
	async choosePassword(username: string, token: string, password: string) {
		const response = await fetch(`${this.url}/api/v1/password-link`, {
			method: 'POST',
			headers: { 'Content-Type': 'application/json', Origin: this.url },
			body: JSON.stringify({ token, password })
		});
		if (response.status !== 204)
			throw new Error(`password-link: ${response.status} ${await response.text()}`);
		this.passwords.set(username, password);
	}

	/** The address that a link to choose a password with has here. */
	linkUrl(token: string): string {
		return `${this.url}/#set-password=${token}`;
	}
}

/** Sign in through the form, as a person does. */
export async function signIn(page: Page, gateway: Gateway, username: string) {
	await page.goto('/');
	await page.getByLabel('Användarnamn').fill(username);
	await page.getByLabel('Lösenord', { exact: true }).fill(gateway.passwords.get(username)!);
	await page.getByRole('button', { name: 'Logga in' }).click();
	// Signed in when the form is gone: what a test does next (another
	// address, say) must not get ahead of the answer.
	await expect(page.getByRole('button', { name: 'Logga in' })).toHaveCount(0);
}

/**
 * The gateway of the test file: Anna administers the organisation and
 * both companies; Bob reads in Alfa; Dan reads in Alfa and administers
 * Beta; Cia has a link and has not chosen a password.
 */
export type Stage = {
	gateway: Gateway;
	alfa: Company;
	beta: Company;
	/** The token of Cia's link. */
	ciasLink: string;
};

class Stages {
	#file = '';
	#stage: Stage | undefined;

	async for(file: string): Promise<Stage> {
		if (file !== this.#file || !this.#stage) {
			await this.stop();
			const gateway = new Gateway();
			gateway.init();
			const links = {
				anna: gateway.addUser('anna', 'Anna Berg', true),
				bob: gateway.addUser('bob', 'Bob Ek'),
				dan: gateway.addUser('dan', 'Dan Falk')
			};
			const ciasLink = gateway.addUser('cia', 'Cia Dahl');
			const alfa = gateway.addCompany('Alfa AB', 'anna', '556000-0001');
			const beta = gateway.addCompany('Beta AB', 'anna', '556000-0002');
			gateway.setMember(alfa, 'bob', 'reader');
			gateway.setMember(alfa, 'dan', 'reader');
			gateway.setMember(beta, 'dan', 'administrator');
			await gateway.start('anna');
			for (const [username, token] of Object.entries(links))
				await gateway.choosePassword(username, token, `${username}-har-ett-långt-lösenord`);
			this.#stage = { gateway, alfa, beta, ciasLink };
			this.#file = file;
		}
		return this.#stage;
	}

	async stop() {
		await this.#stage?.gateway.stop();
		this.#stage = undefined;
	}
}

export const test = base.extend<{ stage: Stage }, { stages: Stages }>({
	stages: [
		// eslint-disable-next-line no-empty-pattern -- Playwright reads the pattern for what to give
		async ({}, use) => {
			const stages = new Stages();
			await use(stages);
			await stages.stop();
		},
		{ scope: 'worker' }
	],

	stage: async ({ stages }, use, testInfo) => {
		await use(await stages.for(testInfo.file));
	},

	/* The pages are the gateway's, not a book host's. */
	baseURL: async ({ stage }, use) => {
		await use(stage.gateway.url);
	}
});

export { expect };
