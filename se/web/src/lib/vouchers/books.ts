// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, unwrap, type Schemas } from '#lib/api/client.js';
import { reportedPeriods, type VatPeriod } from '#lib/vat/periods.js';
import type { DraftAccount, DraftContext } from './draft';

/** What a voucher is written against: the chart, the series, the lock,
 *  and the VAT periods that it can be said to belong to. */
export type Books = {
	context: DraftContext;
	series: Schemas['Series'][];
	defaultSeries: string;
	/** Those that have been reported, the latest first. */
	vatPeriods: VatPeriod[];
};

/** The VAT periods that have been reported. They are not needed to write
 *  a voucher: without them it goes by its date. */
async function loadVatPeriods(company: Schemas['Company']): Promise<VatPeriod[]> {
	if (!company.vat_period || company.vat_period === 'none') return [];
	try {
		const read = await unwrap(
			api.GET('/companies/{company}/vat/periods', { params: { path: { company: company.id } } })
		);
		return reportedPeriods(read.items);
	} catch {
		return [];
	}
}

export async function loadBooks(company: Schemas['Company']): Promise<Books> {
	const path = { params: { path: { company: company.id } } };
	const [accounts, series, vatPeriods] = await Promise.all([
		unwrap(api.GET('/companies/{company}/accounts', path)),
		unwrap(api.GET('/companies/{company}/series', path)),
		loadVatPeriods(company)
	]);
	return {
		context: {
			accounts: new Map(
				accounts.items.map((account): [string, DraftAccount] => [account.id, account])
			),
			currency: company.currency,
			lockDate: company.lock_date ?? ''
		},
		series: series.items,
		defaultSeries: company.default_series,
		vatPeriods
	};
}
