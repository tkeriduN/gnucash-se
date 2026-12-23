// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	choicesOf,
	detailOf,
	findingsTable,
	formOf,
	groupsOf,
	isChanged,
	queryOf,
	reportingCodeText,
	type Choices,
	type SieCheck
} from './import';

const check: SieCheck = {
	sha256: 'a'.repeat(64),
	encoding: 'cp437',
	encoding_certain: true,
	samples: [],
	kind: 'books',
	kind_reason: 'balances',
	has_vouchers: false,
	years: [],
	accounts: 2,
	new_accounts: 2,
	hidden_accounts: 0,
	shown_accounts: 0,
	other_names: [],
	series: [
		{ in_file: '', code: 'A', is_new: false, vouchers: 1, renumbered: false },
		{ in_file: 'B', code: 'B', is_new: true, vouchers: 1, renumbered: false }
	],
	vouchers: 2,
	balance_vouchers: 1,
	balance_entries: [],
	reconciliation: {
		closing: 'agrees',
		compared: 2,
		differing: 0,
		differences: [],
		opening: 'from-file',
		opening_differing: 0
	},
	changed_rows: { added: 0, removed: 0 },
	not_read: [],
	finding_counts: [],
	difference: '10.00',
	difference_account: '2099',
	lock_date: '2025-12-31',
	in_posted_period: 0,
	findings: [],
	more_findings: 0,
	stopped: false,
	to_confirm: false,
	etag: 'one'
};

describe('what is chosen for a SIE file', () => {
	it('is nothing as long as the form says what was suggested', () => {
		const form = formOf(check, {});
		expect(isChanged(form, check, {})).toBe(false);
		expect(queryOf(choicesOf(form, check, {}))).toEqual({});
	});

	it('is what differs from the suggestions', () => {
		const form = formOf(check, {});
		form.series[0] = ' V ';
		form.lock_date = '2025-06-30';
		expect(isChanged(form, check, {})).toBe(true);
		expect(queryOf(choicesOf(form, check, {}))).toEqual({
			series: '{"":"V"}',
			lock_date: '2025-06-30'
		});
	});

	it('is kept when something more is chosen', () => {
		const chosen: Choices = { kind: 'books', series: { '': 'V' }, lock_date: '2025-06-30' };
		const now: SieCheck = {
			...check,
			lock_date: '2025-06-30',
			series: [{ ...check.series[0], code: 'V' }, check.series[1]]
		};
		const form = formOf(now, chosen);
		form.difference_account = '2091';
		expect(choicesOf(form, now, chosen)).toEqual({
			kind: 'books',
			series: { '': 'V' },
			lock_date: '2025-06-30',
			difference_account: '2091'
		});
	});

	it('is let go when the file is taken for something else', () => {
		const chosen: Choices = { encoding: 'cp437', series: { '': 'V' }, lock_date: '2025-06-30' };
		const form = formOf(check, chosen);
		form.kind = 'vouchers';
		expect(queryOf(choicesOf(form, check, chosen))).toEqual({
			encoding: 'cp437',
			kind: 'vouchers'
		});
	});

	it('can be to go back to what is suggested', () => {
		const chosen: Choices = { lock_date: '2025-12-31', redate: true };
		const form = formOf(check, chosen);
		form.lock_date = '';
		form.redate = false;
		expect(queryOf(choicesOf(form, check, chosen))).toEqual({});
	});
});

describe('what was found in a SIE file', () => {
	it('is said once for each thing, with all of them counted', () => {
		const groups = groupsOf(
			{
				findings: [
					{ weight: 'remark', code: 'sie.reporting-code-not-read', detail: '1' },
					{ weight: 'stops', code: 'sie.date-invalid' },
					{ weight: 'remark', code: 'sie.reporting-code-not-read', detail: '2' },
					{ weight: 'remark', code: 'sie.changed-rows', detail: '1 / 2' }
				],
				finding_counts: [
					{ code: 'sie.reporting-code-not-read', weight: 'remark', effect: 'none', count: 1200 },
					{ code: 'sie.voucher-voided', weight: 'remark', effect: 'numbering', count: 3 },
					{ code: 'sie.date-invalid', weight: 'stops', effect: 'balances', count: 1 },
					{ code: 'sie.changed-rows', weight: 'remark', effect: 'none', count: 1 }
				]
			},
			'remark'
		);
		expect(groups.map(({ code, count, items }) => [code, count, items.length])).toEqual([
			['sie.voucher-voided', 3, 0],
			['sie.reporting-code-not-read', 1200, 2]
		]);
	});

	it('can be taken along to a spreadsheet, as texts', () => {
		expect(
			findingsTable(
				['Rad', 'Vad'],
				[
					[12, 'A "text"; with signs'],
					[undefined, '=1+1']
				]
			)
		).toBe('\uFEFFRad;Vad\r\n12;"A ""text""; with signs"\r\n;\'=1+1\r\n');
	});

	it('has its amounts as they are written here, and the rest as it is', () => {
		const said = (detail: string) =>
			detailOf({ weight: 'stops', code: 'a', detail }, 'sv').replace(/\s/g, ' ');
		expect(said('A 12: -1234.50')).toBe('A 12: −1 234,50');
		expect(said('1930: 10.00 / 20.00')).toBe('1930: 10,00 / 20,00');
		expect(said('2025-01-01 – 2025-12-31')).toBe('2025-01-01 – 2025-12-31');
		expect(said('5.1.2')).toBe('5.1.2');
	});
});

describe('the codes of an account in the income tax return', () => {
	it('say which is for which balance when there are two', () => {
		expect(reportingCodeText('7281')).toBe('7281');
		expect(reportingCodeText('7411/7510')).toBe('7411 (+) / 7510 (−)');
		expect(reportingCodeText('7281 7411/7510')).toBe('7281 7411 (+) / 7510 (−)');
		expect(reportingCodeText(undefined)).toBe('');
	});
});
