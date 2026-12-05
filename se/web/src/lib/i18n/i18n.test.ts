// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { en } from './en';
import { sv } from './sv';

/** Every path to a text, e.g. "nav.accounts". */
function paths(node: object, prefix = ''): string[] {
	return Object.entries(node).flatMap(([key, value]) =>
		typeof value === 'object' && value !== null
			? paths(value as object, `${prefix}${key}.`)
			: [`${prefix}${key}`]
	);
}

describe('the languages', () => {
	it('have the same texts', () => {
		expect(paths(en).sort()).toEqual(paths(sv).sort());
	});

	it('leave no text empty', () => {
		for (const catalogue of [sv, en])
			for (const path of paths(catalogue)) {
				// "errors" has keys with dots in them; they are looked up whole below.
				if (path.startsWith('errors.')) continue;
				const value = path
					.split('.')
					.reduce<unknown>((node, key) => (node as Record<string, unknown>)[key], catalogue);
				expect(
					typeof value === 'function' || (typeof value === 'string' && value.length > 0),
					path
				).toBe(true);
			}
		for (const catalogue of [sv, en])
			for (const [code, text] of Object.entries(catalogue.errors))
				expect(text.length, code).toBeGreaterThan(0);
	});
});

/**
 * The codes that the server refuses with are what the client translates.
 * They are read out of the server's own source, so that a new code there
 * without a text here fails this test and not a user.
 */
function serverCodes(): string[] {
	const sources = [
		'../core/gcse-core.cpp',
		'../server/app.cpp',
		'../server/json-io.cpp',
		'../server/server.cpp'
	];
	const families = [
		'request',
		'auth',
		'session',
		'cursor',
		'method',
		'precondition',
		'idempotency',
		'server',
		'storage',
		'process',
		'company',
		'account',
		'voucher',
		'series',
		'lock',
		'correction',
		'fiscal-year',
		'result',
		'date',
		'amount',
		'currency'
	];
	const pattern = new RegExp(`"((?:${families.join('|')})\\.[a-z]+(?:-[a-z]+)*)"`, 'g');
	const codes = new Set<string>(['not-found', 'conflict', 'reload-required']);
	for (const source of sources)
		for (const match of readFileSync(
			new URL(`../../../${source}`, import.meta.url),
			'utf8'
		).matchAll(pattern))
			// The same families name permissions ("company.read") and files.
			if (!/\.(read|write|hpp)$/.test(match[1])) codes.add(match[1]);
	return [...codes].sort();
}

describe("the server's error codes", () => {
	const codes = serverCodes();

	it('are found in the source', () => {
		expect(codes.length).toBeGreaterThan(60);
		expect(codes).toContain('voucher.unbalanced');
		expect(codes).toContain('session.ended');
	});

	it.each(codes)('%s has a text in both languages', (code) => {
		expect(sv.errors, 'sv').toHaveProperty([code]);
		expect(en.errors, 'en').toHaveProperty([code]);
	});

	it('are the only codes with a text', () => {
		const known = new Set([...codes, 'unknown', 'network']);
		expect(Object.keys(sv.errors).filter((code) => !known.has(code))).toEqual([]);
	});
});
