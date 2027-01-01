// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

import { describe, expect, it } from 'vitest';
import {
	anchor,
	askedVersion,
	cells,
	fieldOf,
	heading,
	lengthOf,
	longestNote,
	notePlaces,
	notesForm,
	sameNotes,
	tidy,
	tooLong,
	type Document
} from './document.js';

const document: Document = {
	title: 'Systemdokumentation',
	language: 'sv',
	company: { name: 'Provbolaget AB', organisation_number: '556000-0175' },
	about: [{ label: 'Program', value: 'GnuCash SE 5.90' }],
	sections: [
		{
			id: 'system',
			title: 'Systemet',
			basis: 'BFNAR 2013:2 punkt 9.1',
			blocks: [
				{ type: 'text', text: 'Bokföringen förs i GnuCash SE.' },
				{
					type: 'note',
					name: 'bookkeeping',
					title: 'Hur bokföringen sköts',
					text: '',
					empty: 'Företaget har inte skrivit något här.'
				}
			]
		},
		{
			id: 'archive',
			title: 'Arkivplan',
			basis: '',
			blocks: [
				{
					type: 'table',
					title: 'Vad som lagras',
					columns: ['Vad', 'Var'],
					rows: [['Boken', 'Databasen']]
				},
				{ type: 'note', name: 'archive', title: 'Förvaring', text: 'Kassaskåpet.', empty: '' },
				{ type: 'note', name: 'archive', title: 'En gång till', text: '', empty: '' }
			]
		},
		{
			id: 'other',
			title: 'Övrigt',
			basis: '',
			blocks: [
				{ type: 'note', name: 'other-systems', title: 'Andra system', text: '', empty: 'Inga.' },
				{ type: 'note', name: 'something-else' as never, title: 'Okänt', text: '', empty: '' }
			]
		}
	]
};

describe('the company’s own words', () => {
	it('have a field for each name of the document', () => {
		expect(fieldOf('bookkeeping')).toBe('bookkeeping');
		expect(fieldOf('other-systems')).toBe('other_systems');
		expect(fieldOf('other')).toBe('other');
		expect(fieldOf('backups')).toBeUndefined();
		expect(fieldOf(undefined)).toBeUndefined();
	});

	it('are found where the document has them, once each', () => {
		expect(notePlaces(document)).toEqual([
			{
				field: 'bookkeeping',
				title: 'Hur bokföringen sköts',
				section: '1. Systemet',
				empty: 'Företaget har inte skrivit något här.'
			},
			{ field: 'archive', title: 'Förvaring', section: '2. Arkivplan', empty: '' },
			{ field: 'other_systems', title: 'Andra system', section: '3. Övrigt', empty: 'Inga.' }
		]);
	});

	it('are empty in the form when nothing is written', () => {
		expect(notesForm(undefined)).toEqual({
			bookkeeping: '',
			archive: '',
			other_systems: '',
			other: ''
		});
		expect(notesForm({ etag: 'a', archive: 'Pärm 3.' }).archive).toBe('Pärm 3.');
	});

	it('are changed when the form says something else', () => {
		const saved = { etag: 'a', archive: 'Pärm 3.', other: 'Rad 1\nRad 2  ' };
		const form = notesForm(saved);
		expect(sameNotes(form, saved)).toBe(true);
		// Line breaks of another system and empty lines at the end are not a change.
		expect(sameNotes({ ...form, other: 'Rad 1\r\nRad 2\n\n' }, saved)).toBe(true);
		expect(sameNotes({ ...form, archive: 'Pärm 4.' }, saved)).toBe(false);
		expect(sameNotes({ ...form, bookkeeping: 'x' }, saved)).toBe(false);
		expect(sameNotes(form, undefined)).toBe(false);
	});

	it('are sent without what is not seen', () => {
		expect(tidy('a\r\nb\rc\n \n')).toBe('a\nb\nc');
		expect(tidy('  a ')).toBe('  a');
	});

	it('are counted in characters', () => {
		expect(lengthOf('åäö')).toBe(3);
		expect(lengthOf('😀😀')).toBe(2);
		expect(lengthOf('a\r\nb\n\n')).toBe(3);
		const form = notesForm(undefined);
		expect(tooLong(form)).toBeUndefined();
		expect(tooLong({ ...form, archive: '😀'.repeat(longestNote) })).toBeUndefined();
		expect(tooLong({ ...form, archive: 'a'.repeat(longestNote + 1) })).toBe('archive');
		expect(tooLong({ ...form, other: 'a'.repeat(longestNote) + '\n\n' })).toBeUndefined();
	});
});

describe('the document', () => {
	it('numbers its sections', () => {
		expect(heading(document.sections[1], 1)).toBe('2. Arkivplan');
		expect(anchor(document.sections[1])).toBe('section-archive');
	});

	it('has as many cells in a row as there are columns', () => {
		expect(cells(['a'], 3)).toEqual(['a', '', '']);
		expect(cells(['a', 'b', 'c'], 2)).toEqual(['a', 'b']);
	});

	it('is asked for as it is now, or as a version', () => {
		expect(askedVersion(null)).toBeUndefined();
		expect(askedVersion('')).toBeUndefined();
		expect(askedVersion('3')).toBe(3);
		expect(askedVersion('0')).toBeUndefined();
		expect(askedVersion('03')).toBeUndefined();
		expect(askedVersion('1e3')).toBeUndefined();
		expect(askedVersion('-1')).toBeUndefined();
	});
});
