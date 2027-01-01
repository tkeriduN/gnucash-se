// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { codesAsText, pictureOf, tidyCode } from './two-factor';

describe('the picture of a QR code', () => {
	it('is an address that an image can show', () => {
		const picture = pictureOf(
			'<svg xmlns="http://www.w3.org/2000/svg"><path d="M0 0h1v1z"/></svg>'
		);
		expect(picture.startsWith('data:image/svg+xml,')).toBe(true);
		expect(decodeURIComponent(picture.slice('data:image/svg+xml,'.length))).toContain('<path');
	});

	it('leaves nothing of the picture outside the address', () => {
		expect(pictureOf('<svg>#"\'</svg>')).not.toMatch(/[#"<>]/);
	});
});

describe('a code as it was typed', () => {
	it('loses the spaces that people and apps put in it', () => {
		expect(tidyCode(' 123 456 ')).toBe('123456');
		expect(tidyCode('123\u00a0456')).toBe('123456');
	});

	it('keeps a recovery code as it is', () => {
		expect(tidyCode('abcd-efgh-jkmn')).toBe('abcd-efgh-jkmn');
	});
});

describe('the recovery codes as text', () => {
	it('has one code on each line under the heading', () => {
		expect(codesAsText('Codes', ['aaaa-bbbb-cccc', 'dddd-eeee-ffff'])).toBe(
			'Codes\n\naaaa-bbbb-cccc\ndddd-eeee-ffff\n'
		);
	});
});
