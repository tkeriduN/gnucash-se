// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { collision, differing, onTop, says } from './collision';
import { emptyLine, type Draft, type DraftLine } from './draft';

const line = (account: string, debit: string, credit: string, text = ''): DraftLine => ({
	...emptyLine(),
	account,
	debit,
	credit,
	text
});

const voucher = (more: Partial<Draft> = {}): Draft => ({
	id: 'v1',
	etag: 'e1',
	date: '2026-03-01',
	series: 'A',
	text: 'Hyra mars',
	vatPeriod: '',
	lines: [line('a-5010', '8000', ''), line('a-1930', '', '8000')],
	...more
});

describe('what a voucher says', () => {
	it('is the same however the amounts were typed', () => {
		const typed = voucher({
			lines: [line('a-5010', '8 000,00', ''), line('a-1930', '', '8000.0')]
		});
		expect(differing(voucher(), typed)).toEqual([]);
	});

	it('is the same with or without the line to write on', () => {
		const more = voucher();
		more.lines.push(emptyLine());
		expect(differing(voucher(), more)).toEqual([]);
		expect(says(more, 'lines')).toBe(says(voucher(), 'lines'));
	});

	it('differs in the parts that differ', () => {
		expect(differing(voucher(), voucher({ date: '2026-03-02' }))).toEqual(['date']);
		expect(differing(voucher(), voucher({ text: 'Hyra april', series: 'B' }))).toEqual([
			'series',
			'text'
		]);
		expect(differing(voucher(), voucher({ text: ' Hyra mars ' }))).toEqual([]);
		expect(differing(voucher(), voucher({ vatPeriod: '202603' }))).toEqual(['vatPeriod']);
		expect(differing(voucher({ vatPeriod: undefined }), voucher())).toEqual([]);
	});

	it('differs in the lines when one of them does, in any way', () => {
		const lines = (...all: DraftLine[]) => voucher({ lines: all });
		const base = voucher();
		expect(differing(base, lines(line('a-5010', '8000', ''), line('a-1940', '', '8000')))).toEqual([
			'lines'
		]);
		expect(differing(base, lines(line('a-5010', '9000', ''), line('a-1930', '', '9000')))).toEqual([
			'lines'
		]);
		expect(differing(base, lines(line('a-5010', '', '8000'), line('a-1930', '8000', '')))).toEqual([
			'lines'
		]);
		expect(differing(base, lines(line('a-1930', '', '8000'), line('a-5010', '8000', '')))).toEqual([
			'lines'
		]);
		expect(
			differing(base, lines(line('a-5010', '8000', '', 'lokal'), line('a-1930', '', '8000')))
		).toEqual(['lines']);
		// A line that is half written is not one that says the same.
		expect(differing(base, lines(line('a-5010', '8000', ''), line('a-1930', '', '')))).toEqual([
			'lines'
		]);
	});
});

describe('two who changed the same voucher', () => {
	const base = voucher();

	it('did not collide when they changed different parts', () => {
		const mine = voucher({ text: 'Hyra mars, lokal 2' });
		const theirs = voucher({ etag: 'e2', date: '2026-03-05' });
		expect(collision(base, mine, theirs)).toEqual({ theirs: ['date'], mine: ['text'], both: [] });
		expect(onTop(base, mine, theirs)).toMatchObject({
			etag: 'e2',
			date: '2026-03-05',
			text: 'Hyra mars, lokal 2'
		});
	});

	it('collided where both changed a part to different things', () => {
		const mine = voucher({ text: 'Mitt', date: '2026-03-07' });
		const theirs = voucher({ etag: 'e2', text: 'Deras', date: '2026-03-07' });
		expect(collision(base, mine, theirs)).toEqual({
			theirs: ['date', 'text'],
			mine: ['date', 'text'],
			both: ['text']
		});
		// Mine on top: the part that both changed is as it is here.
		expect(onTop(base, mine, theirs).text).toBe('Mitt');
	});

	it('takes the lines from one of them, whole', () => {
		const mine = voucher({ lines: [line('a-5010', '9000', ''), line('a-1930', '', '9000')] });
		const theirs = voucher({
			etag: 'e2',
			text: 'Deras',
			lines: [line('a-5020', '8000', ''), line('a-1930', '', '8000')]
		});
		expect(collision(base, mine, theirs).both).toEqual(['lines']);
		const merged = onTop(base, mine, theirs);
		expect(merged.lines).toBe(mine.lines);
		expect(merged.text).toBe('Deras');
		// With nothing changed here, theirs is all there is.
		expect(onTop(base, voucher(), theirs).lines).toBe(theirs.lines);
		expect(collision(base, voucher(), theirs).mine).toEqual([]);
	});

	it('is saved as a change of their version', () => {
		const theirs = voucher({ etag: 'e2' });
		expect(onTop(base, voucher({ text: 'x' }), theirs)).toMatchObject({ id: 'v1', etag: 'e2' });
	});
});
