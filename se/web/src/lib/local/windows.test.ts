// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { plainClick, showWindow, startWindow, windowOf } from './windows';

type Shown = { location: { href: string }; focused: number; focus(): void };

function browser(there: Record<string, string> = {}) {
	const windows = new Map<string, Shown>();
	const make = (href: string): Shown => ({
		location: { href },
		focused: 0,
		focus() {
			this.focused += 1;
		}
	});
	for (const [name, href] of Object.entries(there)) windows.set(name, make(href));
	return {
		windows,
		open(url: string, name: string) {
			if (!windows.has(name)) windows.set(name, make(url || 'about:blank'));
			return windows.get(name)!;
		}
	};
}

const company = '0123456789abcdef0123456789abcdef';

describe('the windows of the companies', () => {
	it('have a name each, and the list has one', () => {
		expect(windowOf(company)).toBe(`gcse-company-${company}`);
		expect(windowOf('a b/c"d')).toBe('gcse-company-abcd');
		expect(windowOf(company)).not.toBe(startWindow);
	});

	it('are opened at the address when they are not there', () => {
		const here = browser();
		expect(showWindow(here, company, 'http://127.0.0.1:8743/c/x')).toBe(true);
		const shown = here.windows.get(windowOf(company))!;
		expect(shown.location.href).toBe('http://127.0.0.1:8743/c/x');
		expect(shown.focused).toBe(1);
	});

	it('are left where they are when they are there', () => {
		const here = browser({ [windowOf(company)]: 'http://127.0.0.1:8743/c/x/vouchers/new' });
		expect(showWindow(here, company, 'http://127.0.0.1:8743/c/x')).toBe(true);
		const shown = here.windows.get(windowOf(company))!;
		expect(shown.location.href).toBe('http://127.0.0.1:8743/c/x/vouchers/new');
		expect(shown.focused).toBe(1);
	});

	it('are taken back from somewhere else', () => {
		const elsewhere = {
			location: {
				get href(): string {
					throw new Error('another site');
				},
				set href(value: string) {
					taken = value;
				}
			},
			focus() {}
		};
		let taken = '';
		expect(showWindow({ open: () => elsewhere }, company, 'http://127.0.0.1:8743/c/x')).toBe(true);
		expect(taken).toBe('http://127.0.0.1:8743/c/x');
	});

	it('are left to the link when the browser opens none', () => {
		expect(showWindow({ open: () => null }, company, '/c/x')).toBe(false);
		expect(
			showWindow(
				{
					open: () => {
						throw new Error('blocked');
					}
				},
				company,
				'/c/x'
			)
		).toBe(false);
	});
});

describe('a click', () => {
	const click = { button: 0, ctrlKey: false, metaKey: false, shiftKey: false, altKey: false };

	it("is the page's to deal with when it is plain", () => {
		expect(plainClick(click)).toBe(true);
	});

	it("is the browser's with a key or another button", () => {
		expect(plainClick({ ...click, button: 1 })).toBe(false);
		for (const key of ['ctrlKey', 'metaKey', 'shiftKey', 'altKey'] as const)
			expect(plainClick({ ...click, [key]: true })).toBe(false);
	});
});
