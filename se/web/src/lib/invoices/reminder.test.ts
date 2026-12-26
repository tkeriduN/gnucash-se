// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import type { Schemas } from '#lib/api/client.js';
import { beginReminder, daysLate, emptyReminder, toNewReminder } from './reminder';

const worked = {
	fee: '60.00',
	periods: [{ from: '2026-06-04' }],
	remarks: []
} as unknown as Schemas['ReminderWorkedOut'];

describe('a reminder that is written', () => {
	it('leaves fee and interest to the server until it has said', () => {
		expect(toNewReminder(emptyReminder()).reminder).toEqual({});
	});

	it('has what the server suggested, and only the first time', () => {
		const form = emptyReminder();
		beginReminder(form, worked, 'sv');
		expect(form).toMatchObject({ fee: '60,00', interest: true, compensation: false });
		expect(toNewReminder(form).reminder).toMatchObject({
			fee: '60.00',
			interest: true,
			compensation: false
		});
		form.fee = '';
		beginReminder(form, worked, 'sv');
		expect(toNewReminder(form).reminder.fee).toBe('');
	});

	it('asks for the compensation when the server suggested it, until it is unticked', () => {
		const form = emptyReminder();
		beginReminder(form, { ...worked, fee: undefined, compensation: '450.00' }, 'sv');
		expect(form).toMatchObject({ fee: '', compensation: true });
		expect(toNewReminder(form).reminder).toMatchObject({ fee: '', compensation: true });
		form.compensation = false;
		expect(toNewReminder(form).reminder.compensation).toBe(false);
	});

	it('names the field that is no number', () => {
		const form = { ...emptyReminder(), begun: true, fee: 'sextio' };
		expect(toNewReminder(form).problem).toBe('fee');
	});
});

it('counts the days that an invoice is late', () => {
	expect(daysLate('2026-03-28', '2026-04-02')).toBe(5);
	expect(daysLate('2026-04-02', '2026-04-02')).toBe(0);
});
