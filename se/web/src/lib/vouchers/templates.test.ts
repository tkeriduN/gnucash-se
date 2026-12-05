// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { fromApi, toApi, zero } from '#lib/money.js';
import { emptyDraft, emptyLine, totals } from './draft';
import {
	applyTemplate,
	currencyDecimals,
	emptyForm,
	findTemplate,
	formFieldOfServer,
	formOf,
	formOfDraft,
	percentOf,
	shareText,
	spread,
	toNewTemplate,
	validateTemplate,
	type Template
} from './templates';

const template = (
	name: string,
	lines: Template['lines'],
	more: Partial<Template> = {}
): Template => ({
	id: name,
	name,
	text: '',
	lines,
	etag: 'e',
	...more
});

/** A purchase with 25 % VAT on top, paid from the bank: the amount is
 *  what was paid. */
const purchase = template(
	'Inköp 25 % moms',
	[
		{ account: 'bank', share: 'percent', side: 'credit', value: '100' },
		{ account: 'vat', share: 'percent', side: 'debit', value: '20' },
		{ account: 'cost', share: 'rest', text: 'Varor' }
	],
	{ text: 'Inköp', series: 'B' }
);

const amounts = (lines: { amount: bigint }[]) => lines.map((line) => toApi(line.amount));

describe('a percentage of an amount', () => {
	it('is worked out in whole numbers, to the decimals of the currency', () => {
		expect(toApi(percentOf(fromApi('1250.00'), '20'))).toBe('250.00');
		expect(toApi(percentOf(fromApi('100.00'), '12.5'))).toBe('12.50');
		expect(toApi(percentOf(fromApi('0.10'), '33.333333'))).toBe('0.03');
		// A third of a krona is 33 öre; two thirds is 67.
		expect(toApi(percentOf(fromApi('1.00'), '33.333333'))).toBe('0.33');
		expect(toApi(percentOf(fromApi('1.00'), '66.666667'))).toBe('0.67');
		// Amounts that no floating point number holds.
		expect(toApi(percentOf(fromApi('99999999999.99'), '100'))).toBe('99999999999.99');
		expect(toApi(percentOf(fromApi('0.07'), '10'))).toBe('0.01');
	});

	it('rounds a half away from zero, as the server does', () => {
		expect(toApi(percentOf(fromApi('0.10'), '25'))).toBe('0.03'); // 0.025
		expect(toApi(percentOf(fromApi('0.10'), '5'))).toBe('0.01'); // 0.005
		expect(toApi(percentOf(fromApi('0.09'), '5'))).toBe('0.00'); // 0.0045
		expect(toApi(percentOf(fromApi('-0.10'), '25'))).toBe('-0.03');
	});

	it('follows the currency: none for yen, three for dinars', () => {
		expect(toApi(percentOf(fromApi('1005'), '10', 0))).toBe('101.00');
		expect(toApi(percentOf(fromApi('1.0005'), '50', 3))).toBe('0.50');
		expect(toApi(percentOf(fromApi('1.001'), '50', 3))).toBe('0.501');
		expect(currencyDecimals('SEK')).toBe(2);
		expect(currencyDecimals('JPY')).toBe(0);
		expect(currencyDecimals('not a currency')).toBe(2);
	});
});

describe('a template used with an amount', () => {
	it('spreads it, and the rest line takes what is left', () => {
		expect(amounts(spread(purchase, fromApi('1250.00')))).toEqual([
			'-1250.00',
			'250.00',
			'1000.00'
		]);
	});

	it('balances to the öre whatever the percentages round to', () => {
		const thirds = template('Tredjedelar', [
			{ account: 'a', share: 'percent', side: 'debit', value: '33.333333' },
			{ account: 'b', share: 'percent', side: 'debit', value: '33.333333' },
			{ account: 'c', share: 'rest' },
			{ account: 'bank', share: 'percent', side: 'credit', value: '100' }
		]);
		for (const amount of ['100.00', '0.01', '0.02', '1.00', '99.99', '12345.67']) {
			const lines = spread(thirds, fromApi(amount));
			expect(
				lines.reduce((sum, line) => sum + line.amount, zero),
				amount
			).toBe(zero);
			// Nothing finer than an öre.
			for (const line of lines) expect(line.amount % 10_000n, amount).toBe(zero);
		}
		expect(amounts(spread(thirds, fromApi('100.00')))).toEqual([
			'33.33',
			'33.33',
			'33.34',
			'-100.00'
		]);
	});

	it('keeps fixed amounts as they are, and puts the rest on the side that balances', () => {
		const rent = template('Hyra', [
			{ account: 'rent', share: 'amount', side: 'debit', value: '12000.00' },
			{ account: 'fee', share: 'amount', side: 'debit', value: '50.00' },
			{ account: 'bank', share: 'rest' }
		]);
		expect(amounts(spread(rent, zero))).toEqual(['12000.00', '50.00', '-12050.00']);
		const refund = template('Återbetalning', [
			{ account: 'cost', share: 'percent', side: 'credit', value: '100' },
			{ account: 'bank', share: 'rest' }
		]);
		expect(amounts(spread(refund, fromApi('80.00')))).toEqual(['-80.00', '80.00']);
	});

	it('becomes the lines of the voucher that is being written', () => {
		const draft = emptyDraft('2026-03-10', 'A');
		draft.text = 'Skrivet förut';
		draft.lines[0].debit = '5';
		applyTemplate(draft, purchase, fromApi('1250.00'));
		expect(draft.date).toBe('2026-03-10');
		expect(draft.text).toBe('Inköp');
		expect(draft.series).toBe('B');
		expect(draft.lines.map((line) => [line.account, line.debit, line.credit, line.text])).toEqual([
			['bank', '', '1250,00', ''],
			['vat', '250,00', '', ''],
			['cost', '1000,00', '', 'Varor']
		]);
		expect(totals(draft).difference).toBe(zero);
	});

	it('without an amount gives the accounts, to be filled in', () => {
		const draft = emptyDraft('2026-03-10', 'A');
		draft.text = 'Behålls';
		applyTemplate(draft, template('Konton', purchase.lines), zero);
		expect(draft.text).toBe('Behålls');
		expect(draft.series).toBe('A');
		expect(draft.lines.map((line) => [line.account, line.debit, line.credit])).toEqual([
			['bank', '', ''],
			['vat', '', ''],
			['cost', '', '']
		]);
	});
});

describe('a template by its name', () => {
	const all = [template('Hyra', []), template('Hyresintäkt', []), purchase];

	it('is found whatever the case, or by the beginning that tells it apart', () => {
		expect(findTemplate(all, 'hyra')).toBe(all[0]);
		expect(findTemplate(all, ' HYRA ')).toBe(all[0]);
		expect(findTemplate(all, 'hyres')).toBe(all[1]);
		expect(findTemplate(all, 'INKÖP')).toBe(purchase);
		expect(findTemplate(all, 'hy')).toBe('ambiguous');
		expect(findTemplate(all, 'lön')).toBe('unknown');
		expect(findTemplate(all, '')).toBe('unknown');
	});
});

describe('a template while it is written', () => {
	it('starts with a line that shares and one that takes the rest', () => {
		const form = emptyForm();
		expect(form.lines.map((line) => line.share)).toEqual(['percent', 'rest']);
		expect(validateTemplate(form).map((problem) => problem.code)).toEqual([
			'name-missing',
			'too-few-lines'
		]);
	});

	it('says everything that is wrong at once', () => {
		const form = formOf(purchase);
		form.name = 'x'.repeat(61);
		form.lines[0].value = '0';
		form.lines[1].account = '';
		form.lines[2].share = 'percent';
		form.lines[2].value = '1000,01';
		const [first, second, third] = form.lines.map((line) => line.key);
		expect(validateTemplate(form)).toEqual([
			{ field: 'name', code: 'name-too-long' },
			{ field: `lines[${first}].value`, code: 'value-invalid' },
			{ field: `lines[${second}].account`, code: 'account-missing' },
			{ field: `lines[${third}].value`, code: 'value-invalid' },
			{ field: 'lines', code: 'rest-line' }
		]);
		// Sixty letters are sixty letters, whatever bytes they take.
		form.name = 'å'.repeat(60);
		expect(validateTemplate(form)[0].field).not.toBe('name');
	});

	it('goes to the API with numbers as short as they get, and back', () => {
		const form = formOf(purchase);
		form.name = '  Inköp med moms ';
		form.lines[1].value = '12,50';
		form.lines[0].share = 'amount';
		form.lines[0].value = '1 250';
		form.lines.push({ ...form.lines[0], key: 9999, account: '', value: '', text: ' ' });
		expect(validateTemplate(form)).toEqual([]);
		const { template: sent, keys } = toNewTemplate(form);
		expect(sent).toEqual({
			name: 'Inköp med moms',
			text: 'Inköp',
			series: 'B',
			lines: [
				{ account: 'bank', share: 'amount', side: 'credit', value: '1250' },
				{ account: 'vat', share: 'percent', side: 'debit', value: '12.5' },
				{ account: 'cost', share: 'rest', text: 'Varor' }
			]
		});
		expect(keys).toEqual(form.lines.slice(0, 3).map((line) => line.key));
		expect(formFieldOfServer('lines[1].value', keys)).toBe(`lines[${keys[1]}].value`);
		expect(formFieldOfServer('lines[2].account', keys)).toBe(`lines[${keys[2]}].account`);
		expect(formFieldOfServer('lines[7].account', keys)).toBe('lines');
		expect(formFieldOfServer('name', keys)).toBe('name');
		expect(formFieldOfServer('lines', keys)).toBe('lines');
		expect(formOf(purchase).lines[0]).toMatchObject({
			share: 'percent',
			side: 'credit',
			value: '100'
		});
	});

	it('can be made of the voucher that is being written', () => {
		const draft = emptyDraft('2026-03-10', 'B');
		draft.text = ' Hyra mars ';
		draft.lines = [
			{ ...emptyLine(), account: 'rent', debit: '12 000', text: 'Lokal' },
			{ ...emptyLine(), account: 'vat', debit: '3000,00' },
			{ ...emptyLine(), account: 'bank', credit: '15000' },
			emptyLine()
		];
		const form = formOfDraft(draft);
		expect(form).toMatchObject({ name: '', text: 'Hyra mars', series: 'B' });
		expect(
			form.lines.map((line) => [line.account, line.share, line.side, line.value, line.text])
		).toEqual([
			['rent', 'amount', 'debit', '12000,00', 'Lokal'],
			['vat', 'amount', 'debit', '3000,00', ''],
			['bank', 'rest', 'credit', '', '']
		]);
		// Nothing written yet: the same two lines as a new template.
		expect(formOfDraft(emptyDraft('2026-03-10', 'A')).lines.map((line) => line.share)).toEqual([
			'percent',
			'rest'
		]);
	});

	it('is shown in a few characters', () => {
		const show = (amount: bigint) => toApi(amount).replace('.', ',');
		expect(purchase.lines.map((line) => shareText(line, show))).toEqual([
			'\u2212100\u00a0%',
			'20\u00a0%',
			'='
		]);
		expect(shareText({ share: 'amount', side: 'debit', value: '250.00' }, show)).toBe('250,00');
		expect(shareText({ share: 'percent', side: 'debit', value: '12.5' }, show)).toBe('12,5\u00a0%');
	});
});
