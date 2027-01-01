// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';

/**
 * The system documentation (docs/design/25-system-documentation.md): the
 * server puts the document together, and a version that was kept is shown
 * as it was kept. What is here is what the page needs besides: where the
 * company's own words go, and whether they have been changed.
 */
export type Document = Schemas['SystemDocumentationDocument'];
export type Section = Schemas['SystemDocumentationSection'];
export type Block = Schemas['SystemDocumentationBlock'];
export type Notes = Schemas['SystemDocumentationNotes'];
export type Version = Schemas['SystemDocumentationVersion'];

/** The names that the company's own words are written under, as the
 *  request has them. */
export const noteFields = ['bookkeeping', 'archive', 'other_systems', 'other'] as const;
export type NoteField = (typeof noteFields)[number];
export type NotesForm = Record<NoteField, string>;

/** A note is at most this many characters. */
export const longestNote = 4000;

/** The field of the request for the name that a block of the document has
 *  ("other-systems" there, "other_systems" here). */
export function fieldOf(name: string | undefined): NoteField | undefined {
	const field = (name ?? '').replace('-', '_');
	return noteFields.find((one) => one === field);
}

/** The company's own words as the form has them. */
export function notesForm(notes: Notes | undefined): NotesForm {
	return {
		bookkeeping: notes?.bookkeeping ?? '',
		archive: notes?.archive ?? '',
		other_systems: notes?.other_systems ?? '',
		other: notes?.other ?? ''
	};
}

/** Whether the form says what @a notes say. */
export function sameNotes(form: NotesForm, notes: Notes | undefined): boolean {
	const saved = notesForm(notes);
	return noteFields.every((field) => tidy(form[field]) === tidy(saved[field]));
}

/** What is sent: without the line breaks of another system, and without
 *  the empty lines after the last word. */
export function tidy(text: string): string {
	return text.replace(/\r\n?/g, '\n').replace(/\s+$/, '');
}

/** In characters, as the server counts them, and not in the units of
 *  JavaScript's strings. */
export function lengthOf(text: string): number {
	return [...tidy(text)].length;
}

/** The first note that is longer than a note can be. */
export function tooLong(form: NotesForm): NoteField | undefined {
	return noteFields.find((field) => lengthOf(form[field]) > longestNote);
}

/** Where each of the company's own words is in the document: the title it
 *  has there, and the section with its number. Those that the document
 *  has no place for are not in the answer. */
export type NotePlace = { field: NoteField; title: string; section: string; empty: string };

export function notePlaces(document: Document): NotePlace[] {
	const places: NotePlace[] = [];
	document.sections.forEach((section, index) => {
		for (const block of section.blocks) {
			const field = block.type === 'note' ? fieldOf(block.name) : undefined;
			if (field && !places.some((one) => one.field === field))
				places.push({
					field,
					title: block.title ?? '',
					section: heading(section, index),
					empty: block.empty ?? ''
				});
		}
	});
	return places;
}

/** "3. How the accounts are used". */
export function heading(section: Section, index: number): string {
	return `${index + 1}. ${section.title}`;
}

/** The id of the element that a section is, for the table of contents. */
export function anchor(section: Section): string {
	return `section-${section.id}`;
}

/** The cells of a row, as many as there are columns. */
export function cells(row: readonly string[], columns: number): string[] {
	return Array.from({ length: columns }, (_, index) => row[index] ?? '');
}

/** The version that the address asks for: a number from 1, or nothing for
 *  the document as it is now. */
export function askedVersion(text: string | null): number | undefined {
	if (!text || !/^[1-9][0-9]{0,8}$/.test(text)) return undefined;
	return Number(text);
}
