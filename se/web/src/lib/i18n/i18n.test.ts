// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { en } from './en';
import { sv } from './sv';

/** Every path to a text, as the keys that lead to it. (A key may have a
 *  dot in it, as the error codes do.) */
function paths(node: object, prefix: string[] = []): string[][] {
	return Object.entries(node).flatMap(([key, value]) =>
		typeof value === 'object' && value !== null
			? paths(value as object, [...prefix, key])
			: [[...prefix, key]]
	);
}

const named = (keys: string[][]) => keys.map((path) => path.join(' > ')).sort();

describe('the languages', () => {
	it('have the same texts', () => {
		expect(named(paths(en))).toEqual(named(paths(sv)));
	});

	it('leave no text empty', () => {
		for (const catalogue of [sv, en])
			for (const path of paths(catalogue)) {
				const value = path.reduce<unknown>(
					(node, key) => (node as Record<string, unknown>)[key],
					catalogue
				);
				expect(
					typeof value === 'function' || (typeof value === 'string' && value.length > 0),
					path.join(' > ')
				).toBe(true);
			}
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
		'../core/chart-edition.cpp',
		'../core/bank.cpp',
		'../core/bank-matching.cpp',
		'../core/cash-method.cpp',
		'../core/claims.cpp',
		'../core/invoicing.cpp',
		'../core/invoices.cpp',
		'../core/payments.cpp',
		'../core/reminders.cpp',
		'../core/supplier-invoices.cpp',
		'../core/number-format.cpp',
		'../server/invoicing-routes.cpp',
		'../server/tax-form-routes.cpp',
		'../server/chart-edition-routes.cpp',
		'../server/system-documentation.cpp',
		'../server/routes.cpp',
		'../server/app.cpp',
		'../server/json-io.cpp',
		'../server/server.cpp',
		'../common/transport.cpp',
		// What the gateway answers itself (docs/design/11-gateway.md).
		'../gateway/front.cpp',
		'../gateway/admin.cpp',
		'../gateway/two-factor.cpp',
		'../gateway/sign-in.cpp',
		'../gateway/companies.cpp',
		'../gateway/backup.cpp',
		'../gateway/store.cpp',
		'../gateway/mail.cpp',
		'../gateway/mailing.cpp'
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
		'chart',
		'chart-edition',
		'report-layout',
		'report',
		'pdf',
		'voucher',
		'template',
		'document',
		'documents',
		'series',
		'lock',
		'correction',
		'fiscal-year',
		'result',
		'date',
		'amount',
		'vat',
		'sru',
		'sru-filing',
		'sru-file',
		'sie-export',
		'system-documentation',
		'sie',
		'presence',
		'device',
		'bank',
		'bank-account',
		'bank-statement',
		'bank-line',
		'bank-match',
		'currency',
		'upstream',
		'link',
		'password',
		'two-factor',
		'sign-in-service',
		'identity',
		'organisation',
		'quota',
		'registration',
		'user',
		'key',
		'member',
		'mail',
		'backup',
		'address',
		'article',
		'customer',
		'supplier',
		'supplier-invoice',
		'email',
		'house-work',
		'invoice',
		'invoice-settings',
		'cash-closing',
		'invoicing',
		'payment',
		'language',
		'late-interest',
		'reference-rate',
		'reminder',
		'logo',
		'number-format',
		'payment-days',
		'payment',
		'vat-code',
		'vat-number'
	];
	// Put together from two parts where they are given.
	const assembled = [
		...['customer', 'supplier'].flatMap((party) =>
			['in-use', 'name-missing', 'not-found', 'number-taken'].map((code) => `${party}.${code}`)
		),
		...[
			'brace',
			'character',
			'empty',
			'no-number',
			'not-here',
			'too-long',
			'two-numbers',
			'unknown-variable'
		].map((code) => `number-format.${code}`)
	];
	// What is remarked on and not refused (texts of their own), and a field.
	const remarks = new Set([
		'vat-number.missing',
		'organisation-number.check-digit',
		'plusgiro.check-digit',
		'address.country',
		'invoice.country-unusual',
		'invoice.entered-at-once',
		'invoice.no-payment-means',
		'invoice.vat-unusual',
		'payment.overpaid',
		'payment.overpaid-supplier',
		'supplier-invoice.booked-later',
		'supplier-invoice.no-payment-means',
		'supplier-invoice.no-vat-box',
		'supplier-invoice.number-used',
		'supplier-invoice.reference-check-digit',
		'supplier-invoice.vat-unusual',
		'payment.loss-without-vat',
		'reference-rate.unknown',
		'house-work.over-limit',
		'house-work.credited-after-claim',
		'house-work.refused',
		'reminder.fee-again',
		'reminder.fee-not-agreed',
		'reminder.invoice-not-sent',
		// What is found in the rows of a tax form: the server says it in words.
		'sru.form-unknown',
		'sru.fields-of-other-period',
		'sru.year-not-ended',
		'sru.year-not-posted',
		'sru.not-in-kronor',
		'sru.identity-missing',
		'sru.sender-incomplete',
		'sru.changed',
		// What is said of a SIE file of the books: the page has texts of its own.
		'sie-export.opening-not-zero',
		'sie-export.year-open'
	]);
	const logged = new Set([
		'user.created',
		'user.changed',
		'password.changed',
		'password.chosen',
		'link.created',
		'company.created',
		'company.removed',
		'company.backed-up',
		'member.set',
		'member.removed',
		'key.created',
		'key.revoked',
		'device.approved',
		'mail.account-set',
		'mail.account-removed',
		'two-factor.enabled',
		'two-factor.disabled',
		'two-factor.reset',
		'two-factor.recovery-codes',
		'two-factor.recovery-used',
		'sign-in-service.added',
		'sign-in-service.changed',
		'sign-in-service.removed',
		'organisation.created',
		'organisation.changed',
		'registration.asked',
		'registration.confirmed',
		'registration.approved',
		'registration.refused',
		// In the log of the book host, when the PDF of an invoice has to wait.
		'invoice.logo-unreadable',
		'document.file-unwritable'
	]);
	const pattern = new RegExp(`"((?:${families.join('|')})\\.[a-z]+(?:-[a-z]+)*)"`, 'g');
	const codes = new Set<string>(['not-found', 'conflict', 'reload-required', ...assembled]);
	for (const source of sources)
		for (const match of readFileSync(
			new URL(`../../../${source}`, import.meta.url),
			'utf8'
		).matchAll(pattern))
			// The same families name permissions ("company.read"), files
			// ("mail.key", the key of the server in a backup of it), and
			// what is written in the gateway's log ("user.created").
			if (
				!/\.(read|write|hpp|manage|send|png|jpg|issue|key)$/.test(match[1]) &&
				!logged.has(match[1]) &&
				!remarks.has(match[1])
			)
				codes.add(match[1]);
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

describe('what is found in a statement from a bank', () => {
	const found = new Set<string>();
	for (const source of ['core/bank-statement.cpp', 'core/bank-import.cpp'])
		for (const match of readFileSync(
			new URL(`../../../../${source}`, import.meta.url),
			'utf8'
		).matchAll(/"(bank\.[a-z]+(?:-[a-z]+)*)"/g))
			if (match[1] !== 'bank.hpp') found.add(match[1]);

	it('is found in the source', () => {
		expect(found.size).toBeGreaterThan(20);
	});

	it.each([...found].sort())('%s has a text in both languages', (code) => {
		expect(sv.bank.import.findings, 'sv').toHaveProperty([code]);
		expect(en.bank.import.findings, 'en').toHaveProperty([code]);
	});

	it('is all that has a text', () => {
		expect(Object.keys(sv.bank.import.findings).filter((code) => !found.has(code))).toEqual([]);
	});
});

describe('what is found in a SIE file', () => {
	const found = new Set<string>();
	for (const source of ['core/sie.cpp', 'core/sie-import.cpp'])
		for (const match of readFileSync(
			new URL(`../../../../${source}`, import.meta.url),
			'utf8'
		).matchAll(/"(sie\.[a-z]+(?:-[a-z]+)*)"/g))
			if (match[1] !== 'sie.hpp') found.add(match[1]);

	it('is found in the source', () => {
		expect(found.size).toBeGreaterThan(40);
	});

	it.each([...found].sort())('%s has a text in both languages', (code) => {
		expect(sv.sie.findings, 'sv').toHaveProperty([code]);
		expect(en.sie.findings, 'en').toHaveProperty([code]);
	});

	it('is all that has a text', () => {
		expect(Object.keys(sv.sie.findings).filter((code) => !found.has(code))).toEqual([]);
	});
});
