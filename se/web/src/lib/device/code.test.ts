// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { isCode, tidyCode } from './code.js';

describe('the code of a program that asks to be let in', () => {
	it('is written in upper case, in two groups', () => {
		expect(tidyCode('bcdfghjk')).toBe('BCDF-GHJK');
		expect(tidyCode('BCDF-GHJK')).toBe('BCDF-GHJK');
		expect(tidyCode(' bcdf ghjk\n')).toBe('BCDF-GHJK');
		expect(tidyCode('The code: bcdf-ghjk.')).toBe('THEC-ODEBCDFGHJK');
		expect(tidyCode('bcd')).toBe('BCD');
		expect(tidyCode('')).toBe('');
	});

	it('is eight letters out of twenty', () => {
		expect(isCode('BCDF-GHJK')).toBe(true);
		expect(isCode('BCDFGHJK')).toBe(true);
		expect(isCode('BCDF-GHJ')).toBe(false);
		expect(isCode('BCDF-GHJKL')).toBe(false);
		// Vowels and Y are in no code.
		expect(isCode('BCDF-GHJA')).toBe(false);
		expect(isCode('BCDF-GHJY')).toBe(false);
		expect(isCode('bcdf-ghjk')).toBe(false);
		expect(isCode('')).toBe(false);
	});
});
