// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	atLimit,
	confirmToken,
	megabytesOf,
	passwordAddress,
	quotaChange,
	quotaFields,
	quotaOf,
	share
} from './registration.js';

const token = 'ab'.repeat(32);

describe('the link that confirms an address', () => {
	it('is read out of the fragment', () => {
		expect(confirmToken(`#confirm=${token}`)).toBe(token);
	});
	it('is nothing when the fragment is something else', () => {
		expect(confirmToken('')).toBe('');
		expect(confirmToken(`#confirm=${token}0`)).toBe('');
		expect(confirmToken('#confirm=javascript:alert(1)')).toBe('');
		expect(confirmToken(`#set-password=${token}`)).toBe('');
	});
});

describe('the address where the password is chosen', () => {
	it('is on this site, whatever site the link names', () => {
		expect(passwordAddress(`https://bok.example/#set-password=${token}`)).toBe(
			`/#set-password=${token}`
		);
		expect(passwordAddress(`https://elsewhere.example/x#set-password=${token}`)).toBe(
			`/#set-password=${token}`
		);
	});
	it('is nothing for what is no such link', () => {
		expect(passwordAddress('https://bok.example/')).toBe('');
		expect(passwordAddress('javascript:alert(1)')).toBe('');
		expect(passwordAddress(`https://bok.example/#set-password=${token}&x=1`)).toBe('');
	});
});

describe('what is used of a limit', () => {
	it('is a share of it', () => {
		expect(share(5, 20)).toBe(0.25);
		expect(share(30, 20)).toBe(1);
		expect(share(0, 0)).toBe(1);
	});
	it('is nothing without a limit', () => {
		expect(share(5, null)).toBeNull();
		expect(share(5, undefined)).toBeNull();
	});
	it('is at the limit when no more is taken', () => {
		expect(atLimit(20, 20)).toBe(true);
		expect(atLimit(19, 20)).toBe(false);
		expect(atLimit(1000, null)).toBe(false);
		expect(atLimit(0, 0)).toBe(true);
	});
});

describe('a quota as it is typed', () => {
	it('is a whole number, or no limit when nothing is typed', () => {
		expect(quotaOf('12')).toBe(12);
		expect(quotaOf(' 0 ')).toBe(0);
		expect(quotaOf('')).toBeNull();
		expect(quotaOf('500', 1024 * 1024)).toBe(500 * 1024 * 1024);
	});
	it('is refused when it is no number', () => {
		expect(quotaOf('-1')).toBeUndefined();
		expect(quotaOf('1.5')).toBeUndefined();
		expect(quotaOf('many')).toBeUndefined();
		expect(quotaOf('1234567890')).toBeUndefined();
	});
	it('shows storage in whole megabytes', () => {
		expect(megabytesOf(500 * 1024 * 1024)).toBe('500');
		expect(megabytesOf(null)).toBe('');
	});
});

describe('a change of quotas', () => {
	const before = { companies: 5, users: null, storage: 100 * 1024 * 1024, mail_per_hour: 50 };

	it('begins as what the organisation has', () => {
		expect(quotaFields(before)).toEqual({ companies: '5', users: '', storage: '100', mail: '50' });
	});
	it('is nothing when nothing is typed anew', () => {
		expect(quotaChange(quotaFields(before), before)).toEqual({});
	});
	it('names only what differs', () => {
		expect(quotaChange({ companies: '', users: '10', storage: '100', mail: '50' }, before)).toEqual(
			{ companies: null, users: 10 }
		);
		expect(quotaChange({ companies: '5', users: '', storage: '200', mail: '' }, before)).toEqual({
			storage: 200 * 1024 * 1024,
			mail_per_hour: null
		});
	});
	it('is refused as a whole when a field is no number', () => {
		expect(
			quotaChange({ companies: 'x', users: '', storage: '100', mail: '50' }, before)
		).toBeNull();
	});
	it('leaves storage alone when the megabytes are the same', () => {
		const odd = { ...before, storage: 100 * 1024 * 1024 + 17 };
		expect(quotaChange(quotaFields(odd), odd)).toEqual({});
	});
});
