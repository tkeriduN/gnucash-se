// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { expect, test, type Browser, type Page } from '@playwright/test';
import { spawnSync } from 'node:child_process';
import { writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { Gateway, type Company } from '../e2e/gateway';

/**
 * The pictures of the README: a gateway with a small consultancy's books
 * for the first months of a year, shown in the English interface. The
 * company and what is in it are made here, through the API, so that the
 * pictures can be taken again whenever the interface changes.
 */
const out = '../../docs/images';
const password = 'a-password-for-the-pictures';

type Account = { id: string; number?: string };

/** A voucher as the API takes it: lines of [account number, amount]. */
function voucher(ids: Map<string, string>, date: string, text: string, lines: [string, string][]) {
	return {
		date,
		text,
		lines: lines.map(([number, amount]) => {
			const account = ids.get(number);
			if (!account) throw new Error(`the chart has no account ${number}`);
			return { account, amount };
		})
	};
}

async function books(gateway: Gateway, company: Company) {
	const base = `/companies/${company.id}`;
	const accounts = await gateway.api<{ items: Account[] }>('GET', `${base}/accounts`);
	const ids = new Map(accounts.items.map((account) => [account.number ?? '', account.id]));
	const enter = (date: string, text: string, lines: [string, string][]) =>
		gateway.api('POST', `${base}/vouchers`, voucher(ids, date, text, lines));
	const rent = (date: string, month: string) =>
		enter(date, `Office rent ${month}`, [
			['5010', '8000.00'],
			['2641', '2000.00'],
			['1930', '-10000.00']
		]);
	const invoice = (date: string, number: number, customer: string, net: number) =>
		enter(date, `Invoice ${number} ${customer}`, [
			['1510', (net * 1.25).toFixed(2)],
			['3001', (-net).toFixed(2)],
			['2611', (-net * 0.25).toFixed(2)]
		]);
	const paid = (date: string, number: number, net: number) =>
		enter(date, `Payment of invoice ${number}`, [
			['1930', (net * 1.25).toFixed(2)],
			['1510', (-net * 1.25).toFixed(2)]
		]);

	await rent('2026-01-02', 'January');
	await invoice('2026-01-12', 1001, 'Bergström & Co', 42000);
	await enter('2026-01-19', 'Office supplies', [
		['6110', '640.00'],
		['2641', '160.00'],
		['1930', '-800.00']
	]);
	await paid('2026-01-28', 1001, 42000);
	await rent('2026-02-02', 'February');
	await invoice('2026-02-10', 1002, 'Lindqvist Bygg', 36500);
	await enter('2026-02-16', 'Telephone and broadband', [
		['6212', '560.00'],
		['2641', '140.00'],
		['1930', '-700.00']
	]);
	await paid('2026-02-27', 1002, 36500);
	await rent('2026-03-02', 'March');
	await invoice('2026-03-11', 1003, 'Bergström & Co', 51000);
	await enter('2026-03-31', 'Bank charges', [
		['6570', '95.00'],
		['1930', '-95.00']
	]);
	// The first quarter is posted; April is still preliminary.
	const plan = await gateway.api<{ etag: string }>('GET', `${base}/lock/plan?date=2026-03-31`);
	await gateway.api('POST', `${base}/lock`, { date: '2026-03-31', plan_etag: plan.etag });
	await rent('2026-04-01', 'April');
	await paid('2026-04-08', 1003, 51000);
	await invoice('2026-04-14', 1004, 'Havsvik Marin', 28000);
	return ids;
}

/** Invoices of a trading company: paid, open, late, and from suppliers. */
async function invoicing(gateway: Gateway, company: Company) {
	const base = `/companies/${company.id}`;
	type Made = { id: string; etag: string };
	const post = (path: string, body: unknown) => gateway.api<Made>('POST', base + path, body);
	const send = (method: string, path: string, body: unknown, etag: string) =>
		gateway.api<Made>(method, base + path, body, etag);
	const accounts = await gateway.api<{ items: Account[] }>('GET', `${base}/accounts`);
	const ids = new Map(accounts.items.map((account) => [account.number ?? '', account.id]));
	const settings = await gateway.api<Made>('GET', `${base}/invoice-settings`);
	await send(
		'PUT',
		'/invoice-settings',
		{
			address: { street: 'Hamngatan 14', postal_code: '411 14', city: 'Göteborg' },
			seat: 'Göteborg',
			vat_number: 'SE556000000101',
			f_tax: true,
			email: 'faktura@fjallvind.example',
			pay_to: { bankgiro: '991-2346' },
			invoice_numbers: { format: 'F-{nr:3}' }
		},
		settings.etag
	);
	const customer = (name: string, street: string, postal_code: string, city: string) =>
		post('/customers', { name, language: 'en', address: { street, postal_code, city } });
	const marine = await customer('Havsvik Marin AB', 'Kajen 12', '826 50', 'Söderhamn');
	const build = await customer('Lindqvist Bygg AB', 'Almvägen 3', '753 20', 'Uppsala');
	const cafe = await customer('Bryggan Café HB', 'Torget 1', '222 33', 'Lund');
	const issue = async (body: object) => {
		const draft = await post('/invoices', body);
		return send('POST', `/invoices/${draft.id}/issue`, undefined, draft.etag);
	};
	const pay = (date: string, invoice: Made, amount?: string) =>
		post('/payments', { date, account: ids.get('1930'), parts: [{ invoice: invoice.id, amount }] });
	const goods = (text: string, quantity: string, price: string, more = {}) => ({
		text,
		quantity,
		unit: 'pcs',
		price,
		vat: '25',
		...more
	});
	await issue({
		customer: cafe.id,
		date: '2026-01-20',
		lines: [goods('Coffee table', '4', '1890')]
	});
	const second = await issue({
		customer: build.id,
		date: '2026-02-24',
		lines: [goods('Work lamp, LED', '12', '640')]
	});
	await pay('2026-03-20', second);
	await issue({ customer: build.id, date: '2026-03-09', lines: [goods('Ladder', '3', '2150')] });
	const shown = await issue({
		customer: marine.id,
		date: '2026-04-14',
		your_reference: 'Karin Alm',
		our_reference: 'Anna Lindberg',
		lines: [
			goods('Deck chair, teak', '16', '1450', { discount: '10' }),
			goods('Parasol, 3 m', '4', '2390'),
			goods('Handbook on teak care', '16', '95', { vat: '6' })
		]
	});
	await pay('2026-04-24', shown, '10000');
	const supplier = async (name: string, bankgiro: string) =>
		(await post('/suppliers', { name, pay_to: { bankgiro } })).id;
	const wood = await supplier('Nordiska Trämöbler AB', '5555-5551');
	const harbour = await supplier('Hamnfastigheter AB', '991-2346');
	const bill = (from: string, number: string, date: string, due: string, total: string) =>
		post('/supplier-invoices', {
			supplier: from,
			number,
			date,
			due,
			total,
			lines: [{ account: ids.get(from === wood ? '4010' : '5010'), vat: '25' }]
		});
	await bill(wood, '20418', '2026-03-28', '2026-04-27', '46250');
	await bill(harbour, '2026-204', '2026-04-15', '2026-05-15', '15000');
	await bill(wood, '20466', '2026-04-20', '2026-05-20', '18125');
	return shown.id;
}

/** A receipt as somebody would photograph it: a shop, its rows and a sum. */
async function receipt(browser: Browser, shop: string, rows: [string, string][], total: string) {
	const page = await browser.newPage({
		viewport: { width: 460, height: 600 },
		deviceScaleFactor: 2
	});
	const lines = [...rows, ['Total SEK', total]]
		.map(([what, amount]) => `<tr><td>${what}<td align=right>${amount}`)
		.join('');
	await page.setContent(`<body style="margin:0;padding:36px;font:17px monospace;background:#fdfcf8">
		<h1 style="font-size:25px;margin:0 0 6px">${shop}</h1>
		<p>2026-04-20 10:42<br>Receipt 11873</p><hr>
		<table style="width:100%;border-spacing:0 10px">${lines}</table><hr>
		<p>Card payment. Thank you!</p></body>`);
	const drawn = await page.screenshot({ type: 'png' });
	await page.close();
	return drawn;
}

async function picture(page: Page, name: string) {
	// What moves is pictured when it has come to rest.
	await page.evaluate(async () => {
		const ending = document
			.getAnimations()
			.filter((animation) => Number.isFinite(animation.effect?.getComputedTiming().endTime));
		await Promise.all(ending.map((animation) => animation.finished.catch(() => undefined)));
	});
	await page.screenshot({ path: `${out}/${name}.png` });
}

test('the pictures of the README', async ({ browser }) => {
	const gateway = new Gateway();
	try {
		gateway.init();
		const annas = gateway.addUser('anna', 'Anna Lindberg', true);
		const erics = gateway.addUser('eric', 'Eric Holm');
		gateway.addUser('maria', 'Maria Sjöberg');
		const add = (name: string, number: string) =>
			gateway.run<Company>(
				'company',
				'add',
				'--name',
				name,
				'--organisation-number',
				number,
				'--chart',
				'bas-2026-ab-k2',
				'--language',
				'en',
				'--administrator',
				'anna'
			);
		const company = add('Nordlys Konsult AB', '559000-1234');
		const other = add('Fjällvind Handel AB', '559000-5678');
		const moving = gateway.run<Company>(
			'company',
			'add',
			'--name',
			'Flyttbolaget i Norr AB',
			'--organisation-number',
			'559000-4321',
			'--language',
			'en',
			'--administrator',
			'anna'
		);
		gateway.setMember(company, 'eric', 'accountant');
		gateway.setMember(company, 'maria', 'reader');
		gateway.setMember(other, 'eric', 'clerk');
		await gateway.start('anna');
		await gateway.choosePassword('anna', annas, password);
		await gateway.choosePassword('eric', erics, password);
		const ids = await books(gateway, company);
		const invoice = await invoicing(gateway, other);

		const context = await browser.newContext({ baseURL: gateway.url });
		await context.addInitScript(() => localStorage.setItem('gcse-language', 'en'));
		const page = await context.newPage();
		const at = `/c/${company.id}`;
		const table = () => expect(page.getByRole('table').first()).toBeVisible();

		await page.goto('/');
		await expect(page.getByRole('button', { name: 'Sign in' })).toBeVisible();
		await picture(page, 'sign-in');
		await page.getByLabel('User name').fill('anna');
		await page.getByLabel('Password', { exact: true }).fill(password);
		await page.getByRole('button', { name: 'Sign in' }).click();
		await expect(page.getByRole('heading', { level: 1, name: 'Choose a company' })).toBeVisible();
		await picture(page, 'companies');

		// Registration: a voucher typed on the quick line, shown before it is taken.
		await page.goto(`${at}/vouchers/new`);
		await page.locator('#quick-line').fill('15 Office supplies 6110:640 2641:160 1930:=');
		await expect(page.locator('#quick-line-preview')).toBeVisible();
		await picture(page, 'new-voucher');

		await page.goto(`${at}/vouchers`);
		await table();
		await page.locator('#list-search').fill('invoice');
		await page.locator('#list-search').press('Enter');
		await expect(page.getByRole('row').filter({ hasText: 'Invoice 1004' })).toBeVisible();
		await expect(page.getByRole('row').filter({ hasText: 'Office rent' })).toHaveCount(0);
		await picture(page, 'vouchers');

		await page.goto(
			`${at}/reports/ledger?from=2026-01-01&to=2026-04-30&drafts=1&account=${ids.get('1930')}`
		);
		await table();
		await picture(page, 'ledger');

		await page.goto(`${at}/reports/balance?from=2026-01-01&to=2026-03-31`);
		await table();
		await picture(page, 'balance-report');

		// The same report as the PDF that the server makes, its first page.
		const draw = async (page: Page, address: string, name: string) => {
			const pdf = await page.request.get(address);
			expect(pdf.headers()['content-type']).toBe('application/pdf');
			const file = join(gateway.directory, `${name}.pdf`);
			writeFileSync(file, await pdf.body());
			const drawn = spawnSync('pdftoppm', [
				'-png',
				'-r',
				'110',
				'-singlefile',
				file,
				`${out}/${name}`
			]);
			expect(drawn.status).toBe(0);
		};
		await draw(
			page,
			`/api/v1/companies/${company.id}/reports/balance?from=2026-01-01&to=2026-03-31&format=pdf&language=en`,
			'balance-report-pdf'
		);

		// Sent by mail from the company's own account, to the SMTP server of
		// the script.
		await gateway.api('PUT', `/companies/${company.id}/mail-account`, {
			host: '127.0.0.1',
			port: gateway.mail.port,
			from_name: 'Nordlys Konsult AB',
			from_address: 'ekonomi@nordlys.example'
		});
		await page.getByRole('button', { name: 'Send …' }).click();
		const send = page.getByRole('dialog', { name: 'Send by e-mail' });
		await send.getByLabel('To').fill('auditor@revision.example');
		await picture(page, 'send-report');
		await send.getByRole('button', { name: 'Send', exact: true }).click();
		await expect(page.getByText('Sent to auditor@revision.example.')).toBeVisible();
		await expect(send).toBeHidden();

		// Invoices: one that is issued and paid in part, its PDF, and what is owed.
		await page.setViewportSize({ width: 1280, height: 1100 });
		await page.goto(`/c/${other.id}/invoices/${invoice}`);
		await expect(page.getByRole('heading', { level: 1, name: /F-004/ })).toBeVisible();
		await table();
		await picture(page, 'invoice');
		await page.setViewportSize({ width: 1280, height: 800 });
		await draw(page, `/api/v1/companies/${other.id}/invoices/${invoice}/pdf`, 'invoice-pdf');
		await page.goto(`/c/${other.id}/reports/receivables?date=2026-04-30`);
		await table();
		await picture(page, 'receivables');
		await page.goto(`/c/${other.id}/to-pay`);
		await table();
		await picture(page, 'to-pay');

		// VAT is reported by the quarter. The chart has come with the boxes.
		await page.goto(`${at}/settings`);
		await page.getByLabel('VAT is reported').selectOption('quarter');
		await page.locator('#company-vat-start').fill('2026-01-01');
		await page.getByRole('button', { name: 'Save', exact: true }).click();
		await expect(page.getByText('There are changes that are not saved.')).toHaveCount(0);
		await page.goto(`${at}/vat/202603`);
		await expect(page.locator('[data-box="49"]')).toBeVisible();
		await picture(page, 'vat-report');

		// A company that moves in: the file is checked, and not imported yet.
		const file = join(tmpdir(), 'books 2025.se');
		expect(
			spawnSync('../../util/se/example-sie', [
				file,
				'--empty-vouchers=4',
				'--changed-rows=12',
				'--full-chart'
			]).status
		).toBe(0);
		await page.goto(`/c/${moving.id}/sie`);
		await page.locator('input[type=file]').setInputFiles(file);
		await expect(page.getByRole('heading', { name: 'Check of books 2025.se' })).toBeVisible();
		await expect(page.getByTestId('sie-vouchers')).toHaveText('300');
		await page.setViewportSize({ width: 1280, height: 1240 });
		await picture(page, 'sie-import');
		await page.setViewportSize({ width: 1280, height: 800 });

		await page.goto(`${at}/posting`);
		await page.locator('#posting-date').fill('2026-04-30');
		await page.locator('#posting-date').press('Enter');
		await expect(page.locator('#posting-plan').getByRole('table')).toBeVisible();
		await picture(page, 'posting');

		await page.goto(`${at}/history`);
		await table();
		await picture(page, 'history');

		// The system documentation, as the program writes it from the books.
		await page.goto(`${at}/system-documentation`);
		await expect(page.locator('#section-system')).toBeVisible();
		await expect(page.locator('[data-documentation-state]')).toBeVisible();
		await picture(page, 'system-documentation');

		// Two at the same voucher: Eric has it open in a browser of his own.
		const some = await gateway.api<{ items: { id: string }[] }>(
			'GET',
			`/companies/${company.id}/vouchers?limit=1`
		);
		const same = `${at}/vouchers/${some.items[0].id}`;
		const hisBrowser = await browser.newContext({ baseURL: gateway.url, locale: 'en-GB' });
		await hisBrowser.addInitScript(() => localStorage.setItem('gcse-language', 'en'));
		const his = await hisBrowser.newPage();
		await his.goto('/');
		await his.getByLabel('User name').fill('eric');
		await his.getByLabel('Password', { exact: true }).fill(password);
		await his.getByRole('button', { name: 'Sign in' }).click();
		await expect(his.getByRole('heading', { level: 1, name: 'Choose a company' })).toBeVisible();
		await his.goto(same);
		await expect(his.getByRole('heading', { level: 1 })).toBeVisible();
		await page.goto(same);
		await expect(page.locator('[data-presence]')).toContainText('Eric Holm');
		await picture(page, 'presence');
		await hisBrowser.close();

		// The inbox: a receipt to the left, the voucher it becomes to the right.
		await page.setViewportSize({ width: 1600, height: 1000 });
		await page.goto(`${at}/documents`);
		const files = {
			'Office supplies.png': await receipt(
				browser,
				'Pappershörnan',
				[
					['Paper A4, 5 boxes', '720.00'],
					['Toner', '480.00'],
					['VAT 25 %', '300.00']
				],
				'1 500.00'
			),
			'Train to Malmö.png': await receipt(browser, 'Södra Tåg', [['1 ticket', '612.00']], '612.00'),
			'Lunch with Havsvik.png': await receipt(
				browser,
				'Bryggan',
				[['Lunch, 2', '310.00']],
				'310.00'
			)
		};
		await page
			.locator('input[type=file]')
			.first()
			.setInputFiles(
				Object.entries(files).map(([name, buffer]) => ({ name, mimeType: 'image/png', buffer }))
			);
		await expect(page.getByRole('heading', { name: 'The inbox (3)' })).toBeVisible();
		await expect(page.getByRole('img', { name: 'Office supplies.png' })).toBeVisible();
		await page.locator('#quick-line').fill('2026-04-20 Office supplies 6110:1200 2641:300 1930:=');
		await expect(page.locator('#quick-line-preview')).toBeVisible();
		await expect(page.getByText('was added.')).toHaveCount(0);
		await picture(page, 'inbox');

		// The bank: a statement is read in, and its lines are taken one by one.
		// The fee of March is in the books already; when that is said, the fee
		// of April is suggested to be entered in the same way.
		await gateway.api('POST', `/companies/${company.id}/bank-accounts`, {
			name: 'Business account',
			account: ids.get('1930'),
			bank: 'Nordbanken'
		});
		await page.goto(`${at}/bank/import`);
		await page.locator('input[type=file]').setInputFiles({
			name: 'statement 2026-04.csv',
			mimeType: 'text/csv',
			buffer: Buffer.from(
				[
					'Datum;Text;Belopp;Saldo',
					'2026-03-31;Månadsavgift företagspaket;-95,00;66 530,00',
					'2026-04-01;Hyra kontor april;-10 000,00;56 530,00',
					'2026-04-09;Bg 5050-1055 Bergström & Co;63 750,00;120 280,00',
					'2026-04-20;Kortköp 4821 Kjell & Company;-1 249,00;119 031,00',
					'2026-04-24;Telia Sverige AB;-700,00;118 331,00',
					'2026-04-30;Månadsavgift företagspaket;-95,00;118 236,00',
					''
				].join('\n'),
				'utf8'
			)
		});
		await page.getByRole('button', { name: 'Read in 6 lines' }).click();
		await page.getByRole('link', { name: 'To the lines' }).click();
		const lines = page.getByTestId('bank-lines');
		await expect(lines.getByRole('button')).toHaveCount(6);
		await page.getByTestId('bank-suggestions').getByRole('button', { name: 'Accept' }).click();
		await expect(lines.getByRole('button')).toHaveCount(5);
		await lines.getByRole('button', { name: /2026-04-30/ }).click();
		await expect(page.getByTestId('bank-suggestions')).toContainText('6570');
		// The notice of the line that was accepted would lie over the form.
		await expect(page.getByText('The line is done.')).toBeHidden({ timeout: 15_000 });
		await picture(page, 'bank');
		await page.setViewportSize({ width: 1280, height: 800 });

		// The tax return: the company says what it is, and the rows of the year
		// are shown with the accounts behind them. The chart has come with the
		// reporting codes.
		const details = await gateway.api<{ etag: string }>('GET', `/companies/${company.id}`);
		await gateway.api(
			'PATCH',
			`/companies/${company.id}`,
			{ legal_form: 'limited-company' },
			details.etag
		);
		await page.goto(`${at}/sru/2026`);
		await expect(
			page.getByRole('table', { name: 'The fields of the form for 2026-01-01 – 2026-12-31' })
		).toBeVisible();
		await picture(page, 'tax-return');

		// A company with an older chart, and what the newer one would change.
		// The names of accounts are Swedish: they are those of BAS.
		expect(
			spawnSync('../../util/se/example-chart', [gateway.url], {
				env: { ...process.env, GCSE_KEY: gateway.key }
			}).status
		).toBe(0);
		const everyone = await gateway.api<{ items: Company[] }>('GET', '/companies?all=true');
		const older = everyone.items.find((one) => one.name === 'Äldre Kontoplanen AB');
		await page.goto(`/c/${older?.id}/accounts/edition`);
		await page.getByRole('button', { name: 'Show what would change' }).click();
		await expect(page.getByTestId('plan-heading')).toBeVisible();
		await page
			.getByRole('heading', { name: 'Accounts that are no longer there' })
			.evaluate((heading) => heading.scrollIntoView({ block: 'start' }));
		await picture(page, 'chart-edition');

		await page.goto('/admin/users');
		await table();
		await picture(page, 'users');

		await page.goto(`/admin/companies/${company.id}`);
		await table();
		await expect(page.getByRole('table').nth(1)).toBeVisible();
		await picture(page, 'members');
		await context.close();
	} finally {
		await gateway.stop();
	}
});
