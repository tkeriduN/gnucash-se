// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { NewParty, Party } from './registers';

/** A customer or a supplier as it is typed. The fields are flat here and
 *  have the names of the API, those of the parts with a dot before them. */
export type PartyForm = {
	number: string;
	name: string;
	person: boolean;
	organisation_number: string;
	vat_number: string;
	'address.street': string;
	'address.postal_code': string;
	'address.city': string;
	'address.country': string;
	contact: string;
	email: string;
	phone: string;
	language: '' | 'sv' | 'en';
	currency: string;
	vat: NonNullable<NewParty['vat']>;
	payment_days: string;
	'pay_to.bankgiro': string;
	'pay_to.plusgiro': string;
	'pay_to.iban': string;
	'pay_to.bic': string;
	account: string;
	note: string;
	hidden: boolean;
};

export function partyForm(party: Party | null): PartyForm {
	return {
		number: party?.number ?? '',
		name: party?.name ?? '',
		person: party?.person ?? false,
		organisation_number: party?.organisation_number ?? '',
		vat_number: party?.vat_number ?? '',
		'address.street': party?.address.street ?? '',
		'address.postal_code': party?.address.postal_code ?? '',
		'address.city': party?.address.city ?? '',
		'address.country': party?.address.country ?? '',
		contact: party?.contact ?? '',
		email: party?.email ?? '',
		phone: party?.phone ?? '',
		language: party?.language ?? '',
		currency: party?.currency ?? '',
		vat: party?.vat ?? 'domestic',
		payment_days: party?.payment_days === undefined ? '' : String(party.payment_days),
		'pay_to.bankgiro': party?.pay_to.bankgiro ?? '',
		'pay_to.plusgiro': party?.pay_to.plusgiro ?? '',
		'pay_to.iban': party?.pay_to.iban ?? '',
		'pay_to.bic': party?.pay_to.bic ?? '',
		account: party?.account ?? '',
		note: party?.note ?? '',
		hidden: party?.hidden ?? false
	};
}

/** The number of days that was typed; undefined for none, null when it is
 *  not one. */
export function daysOf(text: string): number | undefined | null {
	const typed = text.trim();
	if (typed === '') return undefined;
	return /^\d{1,3}$/.test(typed) ? Number(typed) : null;
}

export function toNewParty(form: PartyForm): NewParty {
	const word = (text: string) => text.trim() || undefined;
	return {
		number: word(form.number),
		name: form.name.trim(),
		person: form.person || undefined,
		organisation_number: word(form.organisation_number),
		vat_number: word(form.vat_number),
		address: {
			street: word(form['address.street']),
			postal_code: word(form['address.postal_code']),
			city: word(form['address.city']),
			country: word(form['address.country'])?.toUpperCase()
		},
		contact: word(form.contact),
		email: word(form.email),
		phone: word(form.phone),
		language: form.language || undefined,
		currency: word(form.currency)?.toUpperCase(),
		vat: form.vat,
		payment_days: daysOf(form.payment_days) ?? undefined,
		pay_to: {
			bankgiro: word(form['pay_to.bankgiro']),
			plusgiro: word(form['pay_to.plusgiro']),
			iban: word(form['pay_to.iban']),
			bic: word(form['pay_to.bic'])
		},
		account: word(form.account),
		note: word(form.note),
		hidden: form.hidden || undefined
	};
}
