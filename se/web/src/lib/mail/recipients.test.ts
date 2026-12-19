// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { recipientIndex, splitRecipients } from './recipients';

describe('splitRecipients', () => {
	it('takes commas, semicolons, spaces and line breaks', () => {
		expect(splitRecipients('a@x.se, b@y.se;c@z.se\n d@w.se')).toEqual([
			'a@x.se',
			'b@y.se',
			'c@z.se',
			'd@w.se'
		]);
	});
	it('gives nothing for nothing', () => {
		expect(splitRecipients('  , ; ')).toEqual([]);
	});
});

describe('recipientIndex', () => {
	it('reads the index of a recipient', () => {
		expect(recipientIndex('to[3]')).toBe(3);
		expect(recipientIndex('subject')).toBe(-1);
	});
});
