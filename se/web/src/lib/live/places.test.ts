// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import { mainWindow, placeOf } from './places';

describe('where a window is', () => {
	it('is a thing of a kind', () => {
		expect(placeOf('vouchers/a1')).toEqual({ kind: 'voucher', id: 'a1' });
		expect(placeOf('invoices/i7')).toEqual({ kind: 'invoice', id: 'i7' });
		expect(placeOf('supplier-invoices/s3')).toEqual({ kind: 'supplierInvoice', id: 's3' });
		expect(placeOf('company')).toEqual({ kind: 'settings', id: 'company' });
		expect(placeOf('invoice-settings')?.kind).toBe('settings');
	});

	it('is nowhere when it is nothing that is known', () => {
		for (const resource of ['', 'vouchers', 'vouchers/', '/a1', 'accounts/1930', 'vouchers/a/b'])
			expect(placeOf(resource), resource).toBeNull();
	});

	it('shows a person by the window where they change something', () => {
		const windows = [
			{ resource: '', editing: false },
			{ resource: 'vouchers/a1', editing: false },
			{ resource: 'invoices/i7', editing: true }
		];
		expect(mainWindow(windows)?.resource).toBe('invoices/i7');
		expect(mainWindow(windows.slice(0, 2))?.resource).toBe('vouchers/a1');
		expect(mainWindow(windows.slice(0, 1))?.resource).toBe('');
		expect(mainWindow([])).toBeUndefined();
	});
});
