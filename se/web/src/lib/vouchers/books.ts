// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, unwrap, type Schemas } from '#lib/api/client.js';
import type { DraftAccount, DraftContext } from './draft';

/** What a voucher is written against: the chart, the series, the lock. */
export type Books = {
	context: DraftContext;
	series: Schemas['Series'][];
	defaultSeries: string;
};

export async function loadBooks(company: Schemas['Company']): Promise<Books> {
	const path = { params: { path: { company: company.id } } };
	const [accounts, series] = await Promise.all([
		unwrap(api.GET('/companies/{company}/accounts', path)),
		unwrap(api.GET('/companies/{company}/series', path))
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
		defaultSeries: company.default_series
	};
}
