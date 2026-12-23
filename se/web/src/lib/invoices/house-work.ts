// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { fromApi, sum, toApi } from '#lib/money.js';
import { numbers, word } from './typed';

/** The invoices that can be in one request: ROT and RUT are asked for by
 *  themselves, and so is each year that the customers paid. */
export type ClaimGroup = {
	key: string;
	kind: 'rot' | 'rut';
	year: number;
	rows: Schemas['HouseWorkClaimable']['invoices'];
};

/** The groups, the year that is first due to be asked for first. */
export function claimGroups(claimable: Schemas['HouseWorkClaimable']): ClaimGroup[] {
	const groups: Record<string, ClaimGroup> = {};
	for (const row of claimable.invoices) {
		const key = `${row.year}-${row.kind}`;
		(groups[key] ??= { key, kind: row.kind, year: row.year, rows: [] }).rows.push(row);
	}
	return Object.values(groups).sort((a, b) => a.key.localeCompare(b.key));
}

/** The last day that the tax agency takes a request for what the customers
 *  paid in @a year. */
export const lastDay = (year: number) => `${year + 1}-01-31`;

/** An invoice of a decision, with what is typed that was paid of it. */
export type AgencyRow = { invoice: string; number: string; asked: string; amount: string };

/** The invoices of a request, each once: it has a case for every buyer. */
export function agencyRows(claim: Schemas['HouseWorkClaim']): AgencyRow[] {
	const rows: AgencyRow[] = [];
	for (const one of claim.cases) {
		const row = rows.find((there) => there.invoice === one.invoice);
		if (row) row.asked = toApi(fromApi(row.asked) + fromApi(one.amount));
		else rows.push({ invoice: one.invoice, number: one.number, asked: one.amount, amount: '' });
	}
	return rows;
}

/** What the tax agency paid, or got back, for the server. */
export function toAgencyPayment(
	claim: string,
	date: string,
	account: string,
	rows: readonly AgencyRow[]
): { payment: Schemas['NewPayment']; problems: string[]; parts: number[] } {
	const problems: string[] = [];
	const number = numbers((field) => problems.push(field));
	// Of a request, what nothing is said of was paid in full.
	const parts = rows.flatMap((row, index) => (!claim || row.amount.trim() ? [index] : []));
	return {
		payment: {
			type: claim ? 'claim' : 'repaid',
			claim: claim || undefined,
			date: word(date),
			account: word(account),
			parts: parts.map((index) => ({
				invoice: rows[index].invoice,
				amount: number(rows[index].amount, `parts[${index}].amount`)
			}))
		},
		problems,
		parts
	};
}

/** The field of the form that the server means. */
export function agencyField(field: string, parts: readonly number[]): string {
	const match = /^parts\[(\d+)\](.*)$/.exec(field);
	if (!match) return field;
	const index = parts[Number(match[1])];
	return index === undefined ? field : `parts[${index}].amount`;
}

/** What came in, or went back, of an invoice in a payment of the tax
 *  agency: what it owes less, less what the customer owes instead. */
export function agencyPaid(part: Schemas['SettledPart']): string {
	return toApi(sum([fromApi(part.state ?? '0'), fromApi(part.amount)]));
}

/** Where the browser gets the file for the tax agency. */
export function claimFile(company: string, claim: string): string {
	const path = [company, claim].map(encodeURIComponent);
	return `/api/v1/companies/${path[0]}/house-work/claims/${path[1]}/file`;
}
