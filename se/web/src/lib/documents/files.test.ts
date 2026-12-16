// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { contentAddress, formatSize, kindName, pastedFiles, showingOf } from './files';

describe('a document in the page', () => {
	it('is shown if the browser can do it without running anything', () => {
		expect(showingOf('image/jpeg')).toBe('picture');
		expect(showingOf('application/pdf')).toBe('pdf');
		for (const kind of ['image/svg+xml', 'text/html', 'text/plain', 'image/heic', ''])
			expect(showingOf(kind), kind).toBe('none');
	});

	it('is called what it is', () => {
		expect(kindName('application/pdf', 'faktura')).toBe('PDF');
		expect(kindName('application/zip', 'lista.xlsx')).toBe('XLSX');
		expect(kindName('application/zip', 'arkiv')).toBe('ZIP');
		expect(kindName('text/plain', 'konto.csv')).toBe('CSV');
		// What is in it goes before what it is called.
		expect(kindName('image/png', 'kvitto.pdf')).toBe('PNG');
		expect(kindName('application/octet-stream', 'utan ändelse')).toBe('');
	});

	it('has its address put together safely', () => {
		expect(contentAddress('b', 'a/../c?d')).toBe(
			'/api/v1/companies/b/documents/a%2F..%2Fc%3Fd/content'
		);
		expect(contentAddress('b', 'a', true)).toMatch(/content\?download=true$/);
	});
});

describe('a size', () => {
	it('is written for people, in their language', () => {
		expect(formatSize(1, 'sv')).toBe('1 B');
		expect(formatSize(860_160, 'sv')).toBe('840 kB');
		expect(formatSize(1_258_291, 'sv')).toBe('1,2 MB');
		expect(formatSize(1_258_291, 'en')).toBe('1.2 MB');
		expect(formatSize(25 * 1024 * 1024, 'sv')).toBe('25 MB');
	});
});

describe('what is pasted', () => {
	const pasted = (types: string[], files: File[]) =>
		pastedFiles({ types, files } as unknown as DataTransfer, (ending) => `Urklipp.${ending}`);

	it('is a file when there is no text', () => {
		const picture = new File(['x'], 'image.png', { type: 'image/png' });
		const named = new File(['y'], 'kvitto.pdf', { type: 'application/pdf' });
		const taken = pasted(['Files', 'text/html'], [picture, named]);
		expect(taken.map((file) => file.name)).toEqual(['Urklipp.png', 'kvitto.pdf']);
		expect(taken[0].type).toBe('image/png');
	});

	it('is text when there is text: a cell of a spreadsheet', () => {
		expect(pasted(['text/plain', 'Files'], [new File(['x'], 'image.png')])).toEqual([]);
	});
});
