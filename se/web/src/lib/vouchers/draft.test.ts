// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import type { Schemas } from '#lib/api/client.js';
import { toApi } from '#lib/money.js';
import {
	emptyDraft,
	emptyLine,
	fieldOfServer,
	fillRest,
	fromVoucher,
	isEmptyLine,
	keepLineToWriteOn,
	lineAmount,
	objectText,
	toNewVoucher,
	totals,
	validate,
	type Draft,
	type DraftAccount,
	type DraftContext
} from './draft';

const account = (id: string, number: string, more: Partial<DraftAccount> = {}): DraftAccount => ({
	id,
	number,
	name: `Konto ${number}`,
	currency: 'SEK',
	placeholder: false,
	hidden: false,
	...more
});

const context: DraftContext = {
	accounts: new Map(
		[
			account('bank', '1930'),
			account('rent', '5010'),
			account('vat', '2641'),
			account('euro', '1940', { currency: 'EUR' }),
			account('heading', '19', { placeholder: true })
		].map((one) => [one.id, one])
	),
	currency: 'SEK',
	lockDate: '2026-01-31'
};

/** A draft from lines written as [account, debit, credit]. */
function draft(lines: [string, string, string][], date = '2026-02-15'): Draft {
	const made = emptyDraft(date, 'A');
	made.lines = lines.map(([id, debit, credit]) => ({ ...emptyLine(), account: id, debit, credit }));
	return made;
}

const codes = (made: Draft) => validate(made, context).map((problem) => problem.code);

describe('a line', () => {
	it('says one amount on one side', () => {
		const line = emptyLine();
		expect(lineAmount(line)).toBeNull();
		expect(isEmptyLine(line)).toBe(true);
		line.debit = '12 000,50';
		expect(toApi(lineAmount(line)!)).toBe('12000.50');
		line.debit = '';
		line.credit = '99';
		expect(toApi(lineAmount(line)!)).toBe('-99.00');
		line.debit = '1';
		expect(lineAmount(line)).toBeNull(); // Both sides.
		line.credit = '';
		line.debit = '0';
		expect(lineAmount(line)).toBeNull(); // Nothing.
		line.debit = 'tolv';
		expect(lineAmount(line)).toBeNull();
		expect(isEmptyLine(line)).toBe(false);
	});
});

describe('the sums', () => {
	it('are those of the lines that say an amount', () => {
		const made = draft([
			['rent', '12000', ''],
			['vat', '3000,50', ''],
			['bank', '', '15000'],
			['', '', ''],
			['bank', 'x', '']
		]);
		const sums = totals(made);
		expect([toApi(sums.debit), toApi(sums.credit), toApi(sums.difference)]).toEqual([
			'15000.50',
			'15000.00',
			'0.50'
		]);
	});

	it('the rest is put on the side where it balances', () => {
		const made = draft([
			['rent', '12000', ''],
			['vat', '3000,50', ''],
			['bank', '', '']
		]);
		expect(fillRest(made, 2)).toBe(true);
		expect([made.lines[2].debit, made.lines[2].credit]).toEqual(['', '15000,50']);
		expect(totals(made).difference).toBe(0n);
		// Asked again on a line that has an amount: what the others leave.
		made.lines[0].debit = '10000';
		expect(fillRest(made, 2)).toBe(true);
		expect(made.lines[2].credit).toBe('13000,50');
		// On the debit side when the others are credit.
		const other = draft([
			['bank', '', '500'],
			['rent', '', '']
		]);
		fillRest(other, 1);
		expect([other.lines[1].debit, other.lines[1].credit]).toEqual(['500,00', '']);
		// Nothing to balance: nothing is put.
		expect(fillRest(draft([['rent', '', '']]), 0)).toBe(false);
	});

	it('there is always a line to go on in', () => {
		const made = emptyDraft('2026-02-15', 'A');
		keepLineToWriteOn(made);
		expect(made.lines.length).toBe(2);
		made.lines[1].account = 'bank';
		keepLineToWriteOn(made);
		expect(made.lines.length).toBe(3);
		expect(isEmptyLine(made.lines[2])).toBe(true);
	});
});

describe('what is wrong with a voucher', () => {
	it('nothing, when it is right', () => {
		expect(
			codes(
				draft([
					['rent', '12 000,00', ''],
					['bank', '', '12000'],
					['', '', '']
				])
			)
		).toEqual([]);
	});

	it('is said all at once', () => {
		const made = draft(
			[
				['', '100', ''],
				['heading', '', ''],
				['bank', '5', '5'],
				['gone', 'abc', ''],
				['rent', '', '-5']
			],
			'2026-02-30'
		);
		expect(
			validate(made, context).map((problem) => [problem.field.replace(/\d+/, 'N'), problem.code])
		).toEqual([
			['date', 'date.invalid'],
			['lines[N].account', 'line.account-missing'],
			['lines[N].account', 'line.account-unknown'],
			['lines[N].debit', 'line.amount-missing'],
			['lines[N].credit', 'line.both-sides'],
			['lines[N].account', 'line.account-unknown'],
			['lines[N].debit', 'line.amount-invalid'],
			['lines[N].credit', 'line.amount-invalid']
		]);
	});

	it('a date in a period that is posted', () => {
		const made = draft(
			[
				['rent', '1', ''],
				['bank', '', '1']
			],
			'2026-01-31'
		);
		expect(codes(made)).toEqual(['voucher.date-locked']);
		made.date = '2026-02-01';
		expect(codes(made)).toEqual([]);
		expect(validate(made, { ...context, lockDate: '' })).toEqual([]);
	});

	it('too few lines, or lines that do not balance', () => {
		expect(codes(emptyDraft('2026-02-15', 'A'))).toEqual(['voucher.too-few-lines']);
		expect(codes(draft([['rent', '1', '']]))).toEqual(['voucher.too-few-lines']);
		expect(
			codes(
				draft([
					['rent', '100', ''],
					['bank', '', '99,99']
				])
			)
		).toEqual(['voucher.unbalanced']);
		// Not said to be unbalanced while a line still lacks its amount.
		expect(
			codes(
				draft([
					['rent', '100', ''],
					['bank', '', '']
				])
			)
		).toEqual(['line.amount-missing']);
	});

	it('an account in another currency needs the amount there', () => {
		const made = draft([
			['euro', '1150', ''],
			['bank', '', '1150']
		]);
		expect(codes(made)).toEqual(['line.foreign-missing']);
		made.lines[0].foreign = 'hundra';
		expect(codes(made)).toEqual(['line.foreign-invalid']);
		made.lines[0].foreign = '100';
		expect(codes(made)).toEqual([]);
	});
});

describe('to and from the API', () => {
	it('sends the lines that are filled in, with signed amounts', () => {
		const made = draft([
			['rent', '12 000', ''],
			['', '', ''],
			['euro', '', '1150,5'],
			['bank', '', '10849,50']
		]);
		made.text = '  Hyra  ';
		made.lines[0].text = 'Lokal';
		made.lines[2].foreign = '100';
		const { voucher, keys } = toNewVoucher(made, context);
		expect(voucher).toEqual({
			date: '2026-02-15',
			text: 'Hyra',
			series: 'A',
			lines: [
				{ account: 'rent', amount: '12000.00', text: 'Lokal' },
				{ account: 'euro', amount: '-1150.50', foreign_amount: '-100.00' },
				{ account: 'bank', amount: '-10849.50' }
			]
		});
		expect(keys).toEqual([made.lines[0].key, made.lines[2].key, made.lines[3].key]);

		// What the server says about its lines is found on ours.
		expect(fieldOfServer('lines[1].foreign_amount', made, keys)).toBe(
			`lines[${made.lines[2].key}].foreign`
		);
		expect(fieldOfServer('lines[1].amount', made, keys)).toBe(`lines[${made.lines[2].key}].credit`);
		expect(fieldOfServer('lines[0].amount', made, keys)).toBe(`lines[${made.lines[0].key}].debit`);
		expect(fieldOfServer('lines[2].account', made, keys)).toBe(
			`lines[${made.lines[3].key}].account`
		);
		expect(fieldOfServer('date', made, keys)).toBe('date');
		expect(fieldOfServer('vat_period', made, keys)).toBe('vat_period');
		expect(fieldOfServer('lines', made, keys)).toBe('lines');
		expect(fieldOfServer('lines[9].amount', made, keys)).toBe('lines');
	});

	it('reads a voucher to change, and writes it back the same', () => {
		const voucher: Schemas['Voucher'] = {
			id: 'v1',
			etag: 'e1',
			date: '2026-02-15',
			text: 'Växling',
			series: 'B',
			posted: false,
			voided: false,
			entered_at: '2026-02-15T10:00:00Z',
			sequence: 7,
			vat_period: '202601',
			lines: [
				{
					account: 'euro',
					account_number: '1940',
					account_name: 'Euro',
					amount: '1150.00',
					foreign_amount: '100.00'
				},
				{
					account: 'bank',
					account_number: '1930',
					account_name: 'Bank',
					amount: '-1150.00',
					text: 'Uttag'
				}
			]
		};
		const made = fromVoucher(voucher);
		expect([made.id, made.etag, made.date, made.series, made.text]).toEqual([
			'v1',
			'e1',
			'2026-02-15',
			'B',
			'Växling'
		]);
		expect(
			made.lines.map((line) => [line.account, line.debit, line.credit, line.foreign, line.text])
		).toEqual([
			['euro', '1150,00', '', '100,00', ''],
			['bank', '', '1150,00', '', 'Uttag']
		]);
		expect(validate(made, context)).toEqual([]);
		expect(toNewVoucher(made, context).voucher).toEqual({
			date: '2026-02-15',
			text: 'Växling',
			vat_period: '202601',
			series: 'B',
			lines: [
				{ account: 'euro', amount: '1150.00', foreign_amount: '100.00' },
				{ account: 'bank', amount: '-1150.00', text: 'Uttag' }
			]
		});
	});

	it('keeps what a line is about, and shows it with the name of its kind', () => {
		const project = { dimension: '6', code: '47', name: 'Ombyggnad', dimension_name: 'Projekt' };
		const line = { account_number: '', account_name: '' };
		const made = fromVoucher({
			id: 'v1',
			etag: 'e1',
			date: '2026-02-15',
			text: '',
			series: 'A',
			posted: false,
			voided: false,
			entered_at: '2026-02-15T10:00:00Z',
			sequence: 7,
			lines: [
				{ ...line, account: 'rent', amount: '100.00', objects: [project] },
				{ ...line, account: 'bank', amount: '-100.00' }
			]
		});
		expect(toNewVoucher(made, context).voucher.lines).toEqual([
			{
				account: 'rent',
				amount: '100.00',
				objects: [{ dimension: '6', code: '47', name: 'Ombyggnad' }]
			},
			{ account: 'bank', amount: '-100.00' }
		]);
		expect(objectText(project)).toBe('Projekt 47 Ombyggnad');
		expect(objectText({ dimension: '30', code: 'X' })).toBe('30 X');
	});
});
