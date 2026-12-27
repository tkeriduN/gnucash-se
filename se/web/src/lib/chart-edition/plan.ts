// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import type { Schemas } from '#lib/api/client.js';
import { addDays, type IsoDate } from '#lib/dates.js';
import { fiscalYearOf } from '#lib/reports/period.js';

/**
 * The change of a company's chart of accounts to another edition
 * (design 19): the server says what the change would do, group by group,
 * and does it as it was looked at. Here is how the groups are shown, what
 * can be chosen in them, and the request that carries the choices.
 */
export type ChartEditionPlan = Schemas['ChartEditionPlan'];
export type ChartEditionRequest = Schemas['ChartEditionRequest'];
export type ChartEditionDone = Schemas['ChartEditionDone'];
export type NewName = ChartEditionPlan['names'][number];
export type Gone = ChartEditionPlan['gone'][number];
export type Own = ChartEditionPlan['own'][number];
export type Added = ChartEditionPlan['added'][number];
export type FiscalYear = Schemas['FiscalYear'];

/** The days that a change can be in force from: the first day of the
 *  fiscal year that today is in, and the first day of the one after it.
 *  A year that the company has laid out is taken as it is; otherwise the
 *  year is worked out from the day that the company's years begin on
 *  ("MM-DD"). A year that is closed is left out. */
export function firstDays(
	today: IsoDate,
	start: string,
	years: readonly Pick<FiscalYear, 'start' | 'end' | 'closed'>[]
): { current?: IsoDate; next: IsoDate } {
	const stored = years.find((year) => year.start <= today && today <= year.end);
	const now = stored ? { from: stored.start, to: stored.end, closed: stored.closed } : null;
	const worked = fiscalYearOf(today, start);
	const from = now?.from ?? worked.from;
	const to = now?.to ?? worked.to;
	return { ...(now?.closed ? {} : { current: from }), next: addDays(to, 1) };
}

/** The names that somebody has to choose between: the account has one
 *  name in the company and another in the chart. */
export function otherNames(plan: Pick<ChartEditionPlan, 'names'>): NewName[] {
	return plan.names.filter((one) => !one.only_number && one.old_name !== one.new_name);
}

/** The names that only differ by having the number of the account in front
 *  of them, as the names of older charts have. They are asked about once,
 *  for all of them. */
export function numberedNames(plan: Pick<ChartEditionPlan, 'names'>): NewName[] {
	return plan.names.filter((one) => one.only_number && one.old_name !== one.new_name);
}

/** The accounts that are gone and have vouchers: they are kept and marked,
 *  and each can be given an account in its place. */
export function goneUsed(plan: Pick<ChartEditionPlan, 'gone'>): Gone[] {
	return plan.gone.filter((one) => !one.heading && one.used);
}

/** The accounts that are gone and have no vouchers, and are not hidden
 *  already: they are hidden. */
export function goneUnused(plan: Pick<ChartEditionPlan, 'gone'>): Gone[] {
	return plan.gone.filter((one) => !one.heading && !one.used && !one.hidden);
}

/** The company's own accounts that nothing has been entered on and that
 *  show: they can be hidden as well. */
export function ownUnused(plan: Pick<ChartEditionPlan, 'own'>): Own[] {
	return plan.own.filter((one) => !one.heading && !one.used && !one.hidden);
}

/** Whether something stands on an account that is gone. */
export function hasBalance(one: Pick<Gone, 'balance'>): boolean {
	return one.balance !== undefined && Number(one.balance) !== 0;
}

/** A name without the number of the account in front of it, which is how
 *  the older charts write their names ("1930 Företagskonto"). */
export function plainName(key: string, name: string): string {
	return key !== '' && name.startsWith(`${key} `) ? name.slice(key.length + 1) : name;
}

/** An account that can take the place of one that is gone. */
export type Candidate = { key: string; name: string };

/** The accounts that are there after the change and are no headings, by
 *  number: those that are added, and those of @a accounts (the company's)
 *  that are not gone. */
export function candidates(
	plan: Pick<ChartEditionPlan, 'added' | 'gone'>,
	accounts: readonly Pick<Schemas['Account'], 'number' | 'name' | 'placeholder'>[]
): Candidate[] {
	const gone = new Set(plan.gone.map((one) => one.key));
	const all = new Map<string, string>();
	for (const account of accounts)
		if (account.number && !account.placeholder && !gone.has(account.number))
			all.set(account.number, plainName(account.number, account.name));
	for (const one of plan.added) if (!one.heading) all.set(one.key, plainName(one.key, one.name));
	return [...all]
		.map(([key, name]) => ({ key, name }))
		.sort((a, b) => a.key.localeCompare(b.key, 'sv', { numeric: true }));
}

/** What was chosen when the plan was looked at. */
export type Choices = {
	/** The keys of the accounts that get the name of the chart. */
	names: ReadonlySet<string>;
	/** The numbers are taken out of the names that begin with them. */
	numbered: boolean;
	/** The account in the place of one that is gone, by key; an empty text
	 *  is no replacement. */
	replacements: ReadonlyMap<string, string>;
	/** The company's own accounts without vouchers are hidden as well. */
	hideOwnUnused: boolean;
};

/** What stops the change from being asked for: a replacement that is not
 *  among the accounts that can be one, or that would move a balance on a
 *  day that is posted. */
export type Hindrance = { key: string; why: 'unknown' | 'itself' | 'posted' };

export function hindrances(
	plan: Pick<ChartEditionPlan, 'gone' | 'balances_movable'>,
	replacements: ReadonlyMap<string, string>,
	allowed: readonly Candidate[]
): Hindrance[] {
	const known = new Set(allowed.map((one) => one.key));
	const found: Hindrance[] = [];
	for (const one of goneUsed(plan)) {
		const by = replacements.get(one.key)?.trim() ?? '';
		if (!by) continue;
		if (by === one.key) found.push({ key: one.key, why: 'itself' });
		else if (!known.has(by)) found.push({ key: one.key, why: 'unknown' });
		else if (!plan.balances_movable && hasBalance(one)) found.push({ key: one.key, why: 'posted' });
	}
	return found;
}

/** The request that makes the change as it was looked at. */
export function request(plan: ChartEditionPlan, choices: Choices): ChartEditionRequest {
	const offered = [...otherNames(plan), ...numberedNames(plan)];
	const names = [
		...otherNames(plan).filter((one) => choices.names.has(one.key)),
		...(choices.numbered ? numberedNames(plan) : [])
	].map((one) => one.key);
	const every = offered.length > 0 && names.length === offered.length;
	const replacements = goneUsed(plan)
		.map((one) => ({ account: one.key, by: choices.replacements.get(one.key)?.trim() ?? '' }))
		.filter((one) => one.by !== '');
	return {
		template: plan.template,
		from: plan.from,
		plan_etag: plan.etag,
		...(every ? { all_names: true } : names.length > 0 ? { names } : {}),
		...(replacements.length > 0 ? { replacements } : {}),
		...(choices.hideOwnUnused ? { hide_own_unused: true } : {})
	};
}

/** Whether the plan would change anything at all. */
export function isEmpty(plan: ChartEditionPlan): boolean {
	return (
		plan.added.length === 0 &&
		plan.names.length === 0 &&
		plan.places.length === 0 &&
		plan.types.every((one) => !one.changed) &&
		plan.gone.length === 0 &&
		plan.back.length === 0
	);
}
