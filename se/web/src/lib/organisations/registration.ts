// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2027 Isak Adamssvärd

/**
 * What the page to register at reads out of addresses, and how what an
 * organisation has of what it may have is put in words.
 * Design: docs/design/24-organisations-and-operation.md, section 3.
 */

/** The token of the link that confirms an address: what follows
 *  `#confirm=`, if it is a token. */
export function confirmToken(hash: string): string {
	const match = /^#confirm=([0-9a-f]{64})$/.exec(hash);
	return match ? match[1] : '';
}

/** The address on this site where the password of the link is chosen.
 *  Nothing of the link but its token is used, so that an answer cannot
 *  send the browser anywhere else. */
export function passwordAddress(url: string): string {
	const match = /#set-password=([0-9a-f]{64})$/.exec(url);
	return match ? `/#set-password=${match[1]}` : '';
}

/** How much of a limit is used, from 0 to 1; nothing where there is no
 *  limit. A limit of nothing is full. */
export function share(used: number, limit: number | null | undefined): number | null {
	if (limit === null || limit === undefined) return null;
	if (limit <= 0) return 1;
	return Math.min(1, Math.max(0, used / limit));
}

/** Whether nothing more is taken of what the limit is for. */
export function atLimit(used: number, limit: number | null | undefined): boolean {
	return limit !== null && limit !== undefined && used >= limit;
}

const megabyte = 1024 * 1024;

/** A limit of storage as it is typed: whole megabytes. */
export function megabytesOf(bytes: number | null | undefined): string {
	return bytes === null || bytes === undefined ? '' : String(Math.round(bytes / megabyte));
}

/** A quota as it is typed, as the API takes it: a whole number that is
 *  not negative, null for nothing typed (no limit), and undefined for
 *  what is no number. */
export function quotaOf(typed: string, unit = 1): number | null | undefined {
	const text = typed.trim();
	if (!text) return null;
	if (!/^[0-9]{1,9}$/.test(text)) return undefined;
	return Number(text) * unit;
}

export type QuotaFields = { companies: string; users: string; storage: string; mail: string };
export type Quotas = {
	companies: number | null;
	users: number | null;
	storage: number | null;
	mail_per_hour: number | null;
};

/** What is typed of an organisation's quotas, as the fields of a form. */
export function quotaFields(quotas: Quotas): QuotaFields {
	return {
		companies: quotas.companies === null ? '' : String(quotas.companies),
		users: quotas.users === null ? '' : String(quotas.users),
		storage: megabytesOf(quotas.storage),
		mail: quotas.mail_per_hour === null ? '' : String(quotas.mail_per_hour)
	};
}

/** The quotas that differ from what the organisation has, as the API
 *  takes them; nothing if one of the fields is no number. Storage is
 *  typed in megabytes and is left alone if the megabytes are the same. */
export function quotaChange(fields: QuotaFields, before: Quotas): Partial<Quotas> | null {
	const companies = quotaOf(fields.companies);
	const users = quotaOf(fields.users);
	const storage = quotaOf(fields.storage, megabyte);
	const mail = quotaOf(fields.mail);
	if (companies === undefined || users === undefined || storage === undefined || mail === undefined)
		return null;
	const change: Partial<Quotas> = {};
	if (companies !== before.companies) change.companies = companies;
	if (users !== before.users) change.users = users;
	if (megabytesOf(storage) !== megabytesOf(before.storage)) change.storage = storage;
	if (mail !== before.mail_per_hour) change.mail_per_hour = mail;
	return change;
}
