// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import {
	at,
	concerns,
	initials,
	isOwn,
	makeWindowName,
	others,
	parseChange,
	parsePresence,
	Readings,
	type Present
} from './events';

describe('what the server tells', () => {
	it('reads a change', () => {
		expect(
			parseChange('{"resources":["vouchers","vouchers/a1"],"by":"anna","client":"w1"}')
		).toEqual({
			resources: ['vouchers', 'vouchers/a1'],
			by: 'anna',
			client: 'w1'
		});
		expect(parseChange('{"resources":["lock"]}')).toEqual({
			resources: ['lock'],
			by: '',
			client: ''
		});
		expect(parseChange('{"resources":["lock",7,null]}')?.resources).toEqual(['lock']);
	});

	it('takes nothing that is not a change', () => {
		for (const data of ['', 'x', '[]', '{}', '{"resources":"vouchers"}', 'null'])
			expect(parseChange(data), data).toBeNull();
	});

	it('reads who is here', () => {
		expect(
			parsePresence(
				'{"present":[{"client":"w1","user":"anna","name":"Anna Berg","resource":"vouchers/a1","editing":true},{"client":"w2","user":"bob"}]}'
			)
		).toEqual([
			{ client: 'w1', user: 'anna', name: 'Anna Berg', resource: 'vouchers/a1', editing: true },
			{ client: 'w2', user: 'bob', name: '', resource: '', editing: false }
		]);
		expect(parsePresence('{"present":[]}')).toEqual([]);
		// One that does not say who it is, is nobody.
		expect(parsePresence('{"present":[{"client":"w1"},7,null,{"user":"anna"}]}')).toEqual([]);
		for (const data of ['', '{}', '{"present":{}}', '[]'])
			expect(parsePresence(data), data).toBeNull();
	});
});

describe('the name of a window', () => {
	it('is one that the server takes', () => {
		let next = 0;
		const name = makeWindowName((bytes) => bytes.forEach((_, at) => (bytes[at] = next++ * 17)));
		expect(name).toMatch(/^[A-Za-z0-9_-]{16}$/);
		const other = makeWindowName((bytes) => bytes.fill(255));
		expect(other).toBe('_'.repeat(16));
	});
});

describe('whose change it was', () => {
	const change = { resources: ['vouchers'], by: 'anna', client: 'window-one' };

	it('is the window’s own when both the user and the window are', () => {
		expect(isOwn(change, 'anna', 'window-one')).toBe(true);
	});

	it('is somebody else’s whatever window they say it came from', () => {
		expect(isOwn(change, 'bob', 'window-one')).toBe(false);
		expect(isOwn(change, 'anna', 'window-two')).toBe(false);
		expect(isOwn({ ...change, client: '' }, 'anna', '')).toBe(false);
	});

	it('concerns those who show what it names', () => {
		const changed = new Set(['vouchers', 'vouchers/a1', 'history']);
		expect(concerns(['vouchers'], changed)).toBe(true);
		expect(concerns(['vouchers/a1'], changed)).toBe(true);
		expect(concerns(['vouchers/b2'], changed)).toBe(false);
		expect(concerns(['accounts', 'lock'], changed)).toBe(false);
		expect(concerns([], changed)).toBe(false);
	});
});

describe('who is here', () => {
	const window = (client: string, user: string, more: Partial<Present> = {}): Present => ({
		client,
		user,
		name: '',
		resource: '',
		editing: false,
		...more
	});
	const present = [
		window('w1', 'anna', { name: 'Anna Berg', resource: 'vouchers/a1' }),
		window('w2', 'anna', { name: 'Anna Berg', resource: 'vouchers/a1', editing: true }),
		window('w3', 'cia', { name: 'Örjan Ek', resource: 'vouchers/a1' }),
		window('w4', 'bob', { resource: 'vouchers/a1', editing: true }),
		window('w5', 'bob', { resource: 'accounts' })
	];

	it('is everyone but oneself, one for each user', () => {
		expect(others(present, 'anna').map((one) => [one.user, one.name, one.windows.length])).toEqual([
			['bob', 'bob', 2],
			['cia', 'Örjan Ek', 1]
		]);
		expect(others(present, 'dan')).toHaveLength(3);
		expect(others([], 'anna')).toEqual([]);
	});

	it('says who has the same thing open, those who change it first', () => {
		expect(at(present, 'vouchers/a1', 'anna', 'w1')).toEqual({
			people: [
				{ user: 'bob', name: 'bob', editing: true },
				{ user: 'cia', name: 'Örjan Ek', editing: false }
			],
			ownOtherWindow: true,
			ownOtherEditing: true
		});
		expect(at(present, 'vouchers/a1', 'anna', 'w2').ownOtherEditing).toBe(false);
		expect(at(present, 'accounts', 'anna', 'w1')).toEqual({
			people: [{ user: 'bob', name: 'bob', editing: false }],
			ownOtherWindow: false,
			ownOtherEditing: false
		});
		expect(at(present, '', 'anna', 'w1').people).toEqual([]);
		expect(at(present, 'vouchers/zz', 'anna', 'w1').people).toEqual([]);
	});

	it('has two letters for a person', () => {
		expect(initials('Anna Berg')).toBe('AB');
		expect(initials('örjan')).toBe('Ö');
		expect(initials('Anna Maria von Berg')).toBe('AB');
		expect(initials('  ')).toBe('?');
	});
});

describe('the readings that changes lead to', () => {
	beforeEach(() => vi.useFakeTimers());
	afterEach(() => vi.useRealTimers());

	it('collects what comes within a moment into one reading', () => {
		const readings = new Readings(150);
		const read = vi.fn();
		readings.subscribe(['vouchers', 'lock'], read);
		readings.changed(['vouchers', 'vouchers/a1'], false);
		readings.changed(['lock', 'history'], false);
		readings.changed(['vouchers'], false);
		expect(read).not.toHaveBeenCalled();
		vi.advanceTimersByTime(149);
		expect(read).not.toHaveBeenCalled();
		vi.advanceTimersByTime(1);
		expect(read).toHaveBeenCalledTimes(1);
		vi.advanceTimersByTime(1000);
		expect(read).toHaveBeenCalledTimes(1);
	});

	it('reads only for those who show what changed', () => {
		const readings = new Readings(10);
		const vouchers = vi.fn();
		const accounts = vi.fn();
		readings.subscribe(['vouchers'], vouchers);
		const end = readings.subscribe(['accounts'], accounts);
		readings.changed(['accounts', 'history'], false);
		vi.advanceTimersByTime(10);
		expect([vouchers.mock.calls.length, accounts.mock.calls.length]).toEqual([0, 1]);
		// And not for one that has ended.
		end();
		readings.changed(['accounts'], false);
		vi.advanceTimersByTime(10);
		expect(accounts).toHaveBeenCalledTimes(1);
	});

	it('leaves the window’s own changes to those who ask for them', () => {
		const readings = new Readings(10);
		const page = vi.fn();
		const frame = vi.fn();
		readings.subscribe(['vouchers'], page);
		readings.subscribe(['vouchers'], frame, true);
		readings.changed(['vouchers'], true);
		vi.advanceTimersByTime(10);
		expect([page.mock.calls.length, frame.mock.calls.length]).toEqual([0, 1]);
		// One of somebody else's in the same moment is for both.
		readings.changed(['vouchers'], true);
		readings.changed(['vouchers'], false);
		vi.advanceTimersByTime(10);
		expect([page.mock.calls.length, frame.mock.calls.length]).toEqual([1, 2]);
	});

	it('reads everything again when what happened is not known', () => {
		const readings = new Readings(10);
		const vouchers = vi.fn();
		const accounts = vi.fn();
		readings.subscribe(['vouchers'], vouchers);
		readings.subscribe(['accounts'], accounts);
		readings.reset();
		vi.advanceTimersByTime(10);
		expect([vouchers.mock.calls.length, accounts.mock.calls.length]).toEqual([1, 1]);
	});

	it('does not begin a reading that is under way, but does it once more', async () => {
		const readings = new Readings(10);
		let finish: () => void = () => {};
		const read = vi.fn(() => new Promise<void>((resolve) => (finish = resolve)));
		readings.subscribe(['vouchers'], read);
		readings.changed(['vouchers'], false);
		vi.advanceTimersByTime(10);
		expect(read).toHaveBeenCalledTimes(1);
		// Two more changes while it reads: one more reading, when it is done.
		readings.changed(['vouchers'], false);
		vi.advanceTimersByTime(10);
		readings.changed(['vouchers'], false);
		vi.advanceTimersByTime(10);
		expect(read).toHaveBeenCalledTimes(1);
		finish();
		await vi.advanceTimersByTimeAsync(0);
		expect(read).toHaveBeenCalledTimes(2);
		finish();
		await vi.advanceTimersByTimeAsync(0);
		expect(read).toHaveBeenCalledTimes(2);
	});

	it('goes on when a reading fails', async () => {
		const readings = new Readings(10);
		const failing = vi.fn(() => {
			throw new Error('no');
		});
		const refusing = vi.fn(() => Promise.reject(new Error('no')));
		const working = vi.fn();
		readings.subscribe(['vouchers'], failing);
		readings.subscribe(['vouchers'], refusing);
		readings.subscribe(['vouchers'], working);
		for (let round = 1; round <= 2; ++round) {
			readings.changed(['vouchers'], false);
			await vi.advanceTimersByTimeAsync(10);
			expect([failing, refusing, working].map((one) => one.mock.calls.length)).toEqual([
				round,
				round,
				round
			]);
		}
	});

	it('says whose changes they were', async () => {
		const readings = new Readings(10);
		let finish: () => void = () => {};
		const said: string[][] = [];
		readings.subscribe(['vouchers/a1'], (by) => {
			said.push(by);
			return new Promise<void>((resolve) => (finish = resolve));
		});
		readings.changed(['vouchers', 'vouchers/a1'], false, 'bob');
		readings.changed(['vouchers/a1'], false, 'anna');
		readings.changed(['vouchers/b2'], false, 'cia');
		vi.advanceTimersByTime(10);
		expect(said).toEqual([['anna', 'bob']]);
		// Those who change it while it is read are said at the reading after.
		readings.changed(['vouchers/a1'], false, 'dan');
		vi.advanceTimersByTime(10);
		readings.changed(['vouchers/a1'], false, 'eli');
		vi.advanceTimersByTime(10);
		finish();
		await vi.advanceTimersByTimeAsync(0);
		expect(said).toEqual([
			['anna', 'bob'],
			['dan', 'eli']
		]);
		// Nobody, when what happened is not known.
		finish();
		await vi.advanceTimersByTimeAsync(0);
		readings.reset();
		vi.advanceTimersByTime(10);
		expect(said[2]).toEqual([]);
	});

	it('reads nothing more once it is stopped', () => {
		const readings = new Readings(10);
		const read = vi.fn();
		readings.subscribe(['vouchers'], read);
		readings.changed(['vouchers'], false);
		readings.stop();
		vi.advanceTimersByTime(100);
		expect(read).not.toHaveBeenCalled();
	});
});
