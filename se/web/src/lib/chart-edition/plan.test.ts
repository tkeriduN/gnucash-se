// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	candidates,
	firstDays,
	goneUnused,
	goneUsed,
	hasBalance,
	hindrances,
	isEmpty,
	numberedNames,
	otherNames,
	ownUnused,
	plainName,
	request,
	type ChartEditionPlan,
	type Choices,
	type Gone,
	type NewName
} from './plan';

const name = (key: string, old: string, now: string, onlyNumber = false): NewName => ({
	account: `id-${key}`,
	key,
	old_name: old,
	new_name: now,
	only_number: onlyNumber
});

const gone = (key: string, more: Partial<Gone> = {}): Gone => ({
	account: `id-${key}`,
	key,
	name: `Konto ${key}`,
	heading: false,
	used: true,
	hidden: false,
	...more
});

const plan = (more: Partial<ChartEditionPlan> = {}): ChartEditionPlan => ({
	template: 'bas-2026-ab-k2',
	from: '2027-01-01',
	checksum: 'c'.repeat(64),
	from_known: true,
	balances_movable: true,
	currency: 'SEK',
	etag: 'e'.repeat(64),
	added: [],
	names: [],
	places: [],
	types: [],
	gone: [],
	back: [],
	own: [],
	look: [],
	...more
});

const choices = (more: Partial<Choices> = {}): Choices => ({
	names: new Set(),
	numbered: false,
	replacements: new Map(),
	hideOwnUnused: false,
	...more
});

describe('the days that a change can be in force from', () => {
	it('are the first days of this fiscal year and of the next', () => {
		expect(firstDays('2026-12-27', '01-01', [])).toEqual({
			current: '2026-01-01',
			next: '2027-01-01'
		});
		expect(firstDays('2026-12-27', '07-01', [])).toEqual({
			current: '2026-07-01',
			next: '2027-07-01'
		});
	});

	it('follow a year that the company has laid out', () => {
		const years = [{ start: '2026-03-01', end: '2027-06-30', closed: false }];
		expect(firstDays('2026-12-27', '07-01', years)).toEqual({
			current: '2026-03-01',
			next: '2027-07-01'
		});
	});

	it('leave out a year that is closed', () => {
		const years = [{ start: '2026-01-01', end: '2026-12-31', closed: true }];
		expect(firstDays('2026-12-27', '01-01', years)).toEqual({ next: '2027-01-01' });
	});
});

describe('the names of a plan', () => {
	const names = [
		name('19', '19 Kassa och bank', 'Kassa och bank', true),
		name('1930', 'Checkräkningskonto', 'Företagskonto'),
		name('2650', '2650 Moms', 'Moms', true),
		name('3001', 'Försäljning', 'Försäljning inom Sverige'),
		// A heading that gets its number and keeps its name.
		{ ...name('20', 'Eget kapital', 'Eget kapital'), number: '20' }
	];

	it('are chosen one by one where they are other names', () => {
		expect(otherNames({ names }).map((one) => one.key)).toEqual(['1930', '3001']);
	});

	it('are asked about once where only the number differs', () => {
		expect(numberedNames({ names }).map((one) => one.key)).toEqual(['19', '2650']);
	});
});

describe('the accounts that are not in the chart', () => {
	const all = [
		gone('19', { heading: true, used: false }),
		gone('1940', { balance: '300.00' }),
		gone('3050'),
		gone('5090', { used: false }),
		gone('5091', { used: false, hidden: true })
	];

	it('are kept when they have vouchers, and hidden when they have none', () => {
		expect(goneUsed({ gone: all }).map((one) => one.key)).toEqual(['1940', '3050']);
		expect(goneUnused({ gone: all }).map((one) => one.key)).toEqual(['5090']);
	});

	it('have a balance to move or not', () => {
		expect(hasBalance(all[1])).toBe(true);
		expect(hasBalance(all[2])).toBe(false);
		expect(hasBalance(gone('1941', { balance: '0.00' }))).toBe(false);
		expect(hasBalance(gone('1942', { balance: '-0.01' }))).toBe(true);
	});

	it("leave the company's own alone, but for those that can be hidden", () => {
		const own = [
			{ account: 'a', key: '1935', name: 'Sparkonto', heading: false, used: true, hidden: false },
			{ account: 'b', key: '5095', name: 'Eget', heading: false, used: false, hidden: false },
			{ account: 'c', key: '5096', name: 'Dolt', heading: false, used: false, hidden: true },
			{ account: 'd', key: '59', name: 'Rubrik', heading: true, used: false, hidden: false }
		];
		expect(ownUnused({ own }).map((one) => one.key)).toEqual(['5095']);
	});
});

describe('what can take the place of an account', () => {
	const the = plan({
		added: [
			{ key: '19', number: '19', name: 'Kassa och bank', type: 'asset', heading: true },
			{ key: '1920', number: '1920', name: 'PlusGiro', type: 'bank', heading: false }
		],
		gone: [gone('1940', { balance: '300.00' }), gone('3050')]
	});
	const accounts = [
		{ number: '1930', name: '1930 Företagskonto', placeholder: false },
		{ number: '1940', name: 'Övriga bankkonton', placeholder: false },
		{ number: '20', name: 'Eget kapital', placeholder: true },
		{ number: '', name: 'Utan nummer', placeholder: false },
		{ number: '10', name: 'Tidigt', placeholder: false }
	];
	const allowed = candidates(the, accounts);

	it('is an account that is there afterwards, and no heading', () => {
		expect(allowed).toEqual([
			{ key: '10', name: 'Tidigt' },
			{ key: '1920', name: 'PlusGiro' },
			{ key: '1930', name: 'Företagskonto' }
		]);
	});

	it('is named without the number that older charts write in front', () => {
		expect(plainName('1930', '1930 Företagskonto')).toBe('Företagskonto');
		expect(plainName('1930', 'Företagskonto')).toBe('Företagskonto');
		expect(plainName('19', '1930 Företagskonto')).toBe('1930 Företagskonto');
		expect(plainName('', ' Utan nummer')).toBe(' Utan nummer');
	});

	it('is said when it is not', () => {
		const wanted = new Map([
			['1940', '1920'],
			['3050', ' 1999 ']
		]);
		expect(hindrances(the, wanted, allowed)).toEqual([{ key: '3050', why: 'unknown' }]);
		expect(hindrances(the, new Map([['1940', '1940']]), allowed)).toEqual([
			{ key: '1940', why: 'itself' }
		]);
		expect(hindrances(the, new Map([['1940', '']]), allowed)).toEqual([]);
	});

	it('moves no balance on a day that is posted', () => {
		const posted = { ...the, balances_movable: false };
		const wanted = new Map([
			['1940', '1920'],
			['3050', '1930']
		]);
		expect(hindrances(posted, wanted, allowed)).toEqual([{ key: '1940', why: 'posted' }]);
	});
});

describe('the request that makes the change', () => {
	const the = plan({
		names: [
			name('19', '19 Kassa och bank', 'Kassa och bank', true),
			name('1930', 'Checkräkningskonto', 'Företagskonto'),
			name('3001', 'Försäljning', 'Försäljning inom Sverige')
		],
		gone: [gone('1940', { balance: '300.00' }), gone('3050'), gone('5090', { used: false })]
	});

	it('names the plan and nothing that was not chosen', () => {
		expect(request(the, choices())).toEqual({
			template: 'bas-2026-ab-k2',
			from: '2027-01-01',
			plan_etag: 'e'.repeat(64)
		});
	});

	it('names the accounts that get their new names', () => {
		expect(request(the, choices({ names: new Set(['3001', '9999']) })).names).toEqual(['3001']);
		expect(request(the, choices({ numbered: true })).names).toEqual(['19']);
	});

	it('says so when every name is taken', () => {
		const every = request(the, choices({ names: new Set(['1930', '3001']), numbered: true }));
		expect(every.all_names).toBe(true);
		expect(every.names).toBeUndefined();
	});

	it('carries the replacements that were given, and only for accounts with vouchers', () => {
		const made = request(
			the,
			choices({
				replacements: new Map([
					['1940', ' 1920 '],
					['3050', ''],
					['5090', '5010']
				]),
				hideOwnUnused: true
			})
		);
		expect(made.replacements).toEqual([{ account: '1940', by: '1920' }]);
		expect(made.hide_own_unused).toBe(true);
	});
});

describe('a plan', () => {
	it('is empty when the company has the chart already', () => {
		expect(isEmpty(plan())).toBe(true);
		expect(
			isEmpty(
				plan({
					types: [
						{
							account: 'a',
							key: '1930',
							old_type: 'asset',
							new_type: 'bank',
							changed: false
						}
					]
				})
			)
		).toBe(true);
		expect(isEmpty(plan({ gone: [gone('1940')] }))).toBe(false);
		expect(isEmpty(plan({ back: [{ account: 'a', key: '1940', name: 'Bank' }] }))).toBe(false);
		expect(isEmpty(plan({ names: [name('1930', 'A', 'B')] }))).toBe(false);
	});
});
