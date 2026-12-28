// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	certainMatches,
	chosenAccount,
	draftOfLine,
	enteredMatch,
	layoutOf,
	leftOf,
	missingRoles,
	pastedFile,
	rolesOf,
	voucherText,
	type BankAccount,
	type BankLine,
	type BankSuggestion
} from './bank.js';

function line(id: string, more: Partial<BankLine> = {}): BankLine {
	return {
		id,
		statement: 's',
		number: 1,
		bank_account: 'b',
		date: '2026-05-04',
		amount: '-8000.00',
		text: 'Hyra maj',
		parts: [],
		row: 2,
		state: 'todo',
		left: '-8000.00',
		matches: [],
		suggestions: [],
		...more
	};
}

function suggestion(more: Partial<BankSuggestion> & Pick<BankSuggestion, 'match'>): BankSuggestion {
	return { kind: 'voucher', certain: true, invoices: [], by: [], times: 0, of: 0, ...more };
}

describe('the columns of a table', () => {
	it('are told as the server read them', () => {
		expect(rolesOf({ date: 2, text: [1, 3], amount: 4, balance: 5 }, 5)).toEqual([
			'text',
			'date',
			'text',
			'amount',
			'balance'
		]);
		expect(rolesOf(undefined, 2)).toEqual(['', '']);
	});

	it('leave out what is outside the table', () => {
		expect(rolesOf({ date: 1, amount: 9 }, 2)).toEqual(['date', '']);
	});

	it('are sent as somebody pointed them out, from 1', () => {
		expect(layoutOf(['text', 'date', 'text', 'amount', ''], undefined)).toEqual({
			text: [1, 3],
			date: 2,
			amount: 4
		});
	});

	it('keep where the rows begin and how amounts are written', () => {
		const read = { header_row: 3, first_row: 4, decimal: ',', date_order: 'dmy', date: 1 } as const;
		expect(layoutOf(['', 'date', 'paid_in', 'paid_out'], read)).toEqual({
			header_row: 3,
			first_row: 4,
			decimal: ',',
			date_order: 'dmy',
			date: 2,
			paid_in: 3,
			paid_out: 4
		});
	});

	it('take the first when a role is given twice', () => {
		expect(layoutOf(['date', 'date', 'amount'], undefined)).toEqual({ date: 1, amount: 3 });
	});

	it('need a day and an amount', () => {
		expect(missingRoles(['text', ''])).toEqual(['date', 'amount']);
		expect(missingRoles(['date', 'paid_out'])).toEqual([]);
		expect(missingRoles(['amount'])).toEqual(['date']);
	});
});

describe('rows that were pasted', () => {
	it('are a file that ends with a line break', async () => {
		const file = pastedFile('2026-05-04\tHyra\t-8 000,00', 'pasted.txt');
		expect(file.name).toBe('pasted.txt');
		expect(await file.text()).toBe('2026-05-04\tHyra\t-8 000,00\n');
		expect(await pastedFile('a\n', 'x').text()).toBe('a\n');
	});
});

describe('a voucher for a line', () => {
	it('is named after the line, with who it was when the text does not say', () => {
		expect(voucherText({ text: ' Hyra   maj ', counterparty: '' })).toBe('Hyra maj');
		expect(voucherText({ text: 'Faktura 12', counterparty: 'Kund AB' })).toBe(
			'Kund AB, Faktura 12'
		);
		expect(voucherText({ text: 'KUND AB faktura 12', counterparty: 'Kund AB' })).toBe(
			'KUND AB faktura 12'
		);
		expect(voucherText({ text: '', counterparty: 'Kund AB' })).toBe('Kund AB');
	});

	it('begins with the money on the bank account, on the side that it went', () => {
		const out = draftOfLine(line('s-1'), 'bank', 'A');
		expect([out.date, out.series, out.text]).toEqual(['2026-05-04', 'A', 'Hyra maj']);
		expect(out.lines).toHaveLength(2);
		expect([out.lines[0].account, out.lines[0].debit, out.lines[0].credit]).toEqual([
			'bank',
			'',
			'8000,00'
		]);
		expect(out.lines[1].account).toBe('');
		const money_in = draftOfLine(line('s-2', { amount: '250.00', left: '250.00' }), 'bank', 'A');
		expect([money_in.lines[0].debit, money_in.lines[0].credit]).toEqual(['250,00', '']);
	});

	it('is for what is left of the line', () => {
		const part = line('s-1', { amount: '12500.00', left: '11250.00' });
		expect(draftOfLine(part, 'bank', 'A').lines[0].debit).toBe('11250,00');
		expect(leftOf(line('s-1', { left: undefined }))).toBe(0n);
		const entry = { date: '2026-05-04', text: 'x', lines: [] };
		expect(enteredMatch(part, entry)).toEqual({
			how: 'entered',
			lines: [{ line: 's-1', amount: '11250.00' }],
			entry
		});
	});
});

describe('what is accepted at once', () => {
	const voucher = (id: string, of: string) =>
		suggestion({ match: { how: 'voucher', lines: [{ line: of }], voucher: id } });

	it('is the first suggestion of a line, when it is certain', () => {
		const lines = [
			line('s-1', { suggestions: [voucher('v1', 's-1')] }),
			line('s-2', { suggestions: [{ ...voucher('v2', 's-2'), certain: false }] }),
			line('s-3', {
				suggestions: [{ ...voucher('v3', 's-3'), certain: false }, voucher('v4', 's-3')]
			}),
			line('s-4')
		];
		expect(certainMatches(lines).map((one) => one.line.id)).toEqual(['s-1']);
	});

	it('leaves out lines that are done', () => {
		const done = line('s-1', { state: 'done', suggestions: [voucher('v1', 's-1')] });
		expect(certainMatches([done])).toEqual([]);
	});

	it('sends a transfer once for its two lines', () => {
		const transfer = suggestion({
			kind: 'transfer',
			match: { how: 'entered', lines: [{ line: 'a-1' }, { line: 'b-1' }] }
		});
		const other = suggestion({
			kind: 'transfer',
			match: { how: 'entered', lines: [{ line: 'b-1' }, { line: 'a-1' }] }
		});
		const sent = certainMatches([
			line('a-1', { suggestions: [transfer] }),
			line('b-1', { suggestions: [other] })
		]);
		expect(sent.map((one) => one.line.id)).toEqual(['a-1']);
	});

	it('gives a voucher to one line only', () => {
		const sent = certainMatches([
			line('s-1', { suggestions: [voucher('v1', 's-1')] }),
			line('s-2', { suggestions: [voucher('v1', 's-2')] })
		]);
		expect(sent.map((one) => one.line.id)).toEqual(['s-1']);
	});
});

describe('the account that is shown', () => {
	const account = (id: string, hidden = false) => ({ id, hidden }) as BankAccount;

	it('is the one that was asked for', () => {
		expect(chosenAccount([account('a'), account('b')], 'b')?.id).toBe('b');
	});

	it('is otherwise the first that is not hidden', () => {
		expect(chosenAccount([account('a', true), account('b')], null)?.id).toBe('b');
		expect(chosenAccount([account('a', true)], 'gone')?.id).toBe('a');
		expect(chosenAccount([], null)).toBeUndefined();
	});
});
