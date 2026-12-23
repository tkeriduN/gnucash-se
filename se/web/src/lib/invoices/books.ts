// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, unwrap, type Schemas } from '#lib/api/client.js';
import type { DraftAccount } from '#lib/vouchers/draft.js';
import { loadBooks } from '#lib/vouchers/books.js';

/** What invoices are written against: the ways to tax a line, the
 *  settings, and the accounts. */
export type Invoicing = {
	rules: Schemas['InvoiceRules'];
	settings: Schemas['InvoiceSettings'];
	accounts: ReadonlyMap<string, DraftAccount>;
	/** The company's own currency. */
	currency: string;
	lockDate: string;
};

export async function loadInvoicing(company: Schemas['Company']): Promise<Invoicing> {
	const path = { params: { path: { company: company.id } } };
	const [rules, settings, books] = await Promise.all([
		unwrap(api.GET('/companies/{company}/invoice-rules', path)),
		unwrap(api.GET('/companies/{company}/invoice-settings', path)),
		loadBooks(company)
	]);
	return {
		rules,
		settings,
		accounts: books.context.accounts,
		currency: company.currency,
		lockDate: company.lock_date ?? ''
	};
}

/** The accounts that can be posted on, by number: for the fields where one
 *  is chosen. Those in @a used are there although they are hidden. */
export function choosable(
	accounts: ReadonlyMap<string, DraftAccount>,
	used: readonly string[] = []
): DraftAccount[] {
	return [...accounts.values()]
		.filter((account) => !account.placeholder && (!account.hidden || used.includes(account.id)))
		.sort(
			(x, y) =>
				x.number.localeCompare(y.number, 'sv', { numeric: true }) ||
				x.name.localeCompare(y.name, 'sv')
		);
}
