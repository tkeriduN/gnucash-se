// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, unwrap, type Schemas } from '#lib/api/client.js';
import type { Language } from '#lib/i18n/index.svelte.js';
import { formatApi } from '#lib/money.js';

export type SieCheck = Schemas['SieCheck'];
export type SieImport = Schemas['SieImport'];
export type SieFinding = Schemas['SieFinding'];
export type Encoding = SieCheck['encoding'];
export type Kind = SieCheck['kind'];

/**
 * What somebody has chosen for a SIE file. What is not in it is left to
 * the server to suggest, so that a suggestion follows what it is made
 * from: the character set, what the file is taken for and the books.
 */
export type Choices = {
	encoding?: Encoding;
	kind?: Kind;
	/** The series here for series in the file, by their name there. */
	series?: Record<string, string>;
	difference_account?: string;
	lock_date?: string;
	redate?: boolean;
};

/** What the form shows: what was chosen, and otherwise what is suggested. */
export type Form = {
	encoding: Encoding;
	kind: Kind;
	/** In the order of the check's series. */
	series: string[];
	difference_account: string;
	lock_date: string;
	redate: boolean;
};

export function formOf(check: SieCheck, chosen: Choices): Form {
	return {
		encoding: check.encoding,
		kind: check.kind,
		series: check.series.map((one) => one.code),
		difference_account: check.difference_account ?? '',
		lock_date: check.lock_date ?? '',
		redate: chosen.redate ?? false
	};
}

/** Whether the form says anything else than what was checked. */
export function isChanged(form: Form, check: SieCheck, chosen: Choices): boolean {
	return JSON.stringify(form) !== JSON.stringify(formOf(check, chosen));
}

/**
 * The choices that the form comes to. When the file is to be read in
 * another way, what was chosen for what it was taken for is let go.
 */
export function choicesOf(form: Form, check: SieCheck, chosen: Choices): Choices {
	const choices: Choices = { encoding: chosen.encoding, kind: chosen.kind };
	if (form.encoding !== check.encoding) choices.encoding = form.encoding;
	if (form.kind !== check.kind) choices.kind = form.kind;
	if (form.encoding === check.encoding && form.kind === check.kind) {
		const series = { ...chosen.series };
		check.series.forEach((one, at) => {
			if (form.series[at].trim() !== one.code) series[one.in_file] = form.series[at].trim();
		});
		if (Object.keys(series).length > 0) choices.series = series;
		choices.difference_account = chosen.difference_account;
		if (form.difference_account.trim() !== (check.difference_account ?? ''))
			choices.difference_account = form.difference_account.trim() || undefined;
		choices.lock_date = chosen.lock_date;
		if (form.lock_date !== (check.lock_date ?? '')) choices.lock_date = form.lock_date || undefined;
		if (form.redate) choices.redate = true;
	}
	return choices;
}

/** The choices as the address of a request has them. */
export function queryOf(choices: Choices) {
	return {
		...(choices.encoding && { encoding: choices.encoding }),
		...(choices.kind && { kind: choices.kind }),
		...(choices.series && { series: JSON.stringify(choices.series) }),
		...(choices.difference_account && { difference_account: choices.difference_account }),
		...(choices.lock_date && { lock_date: choices.lock_date }),
		...(choices.redate && { redate: true })
	};
}

/* The body is the file as it is, and not JSON. */
const asItIs = {
	headers: { 'Content-Type': 'application/octet-stream' },
	bodySerializer: (body: unknown) => body as Blob
};

/** What importing the file would do. Nothing is changed by asking. */
export function checkSie(company: string, file: Blob, choices: Choices): Promise<SieCheck> {
	return unwrap(
		api.POST('/companies/{company}/sie/check', {
			params: { path: { company }, query: queryOf(choices) },
			body: file as unknown as string,
			...asItIs
		})
	);
}

/** Import the file, as it was checked: with the same choices, and the etag
 *  of that answer. The same key when it is asked again after no answer. */
export function importSie(
	company: string,
	file: Blob,
	choices: Choices,
	about: { name: string; etag: string; confirmed: boolean; key: string }
): Promise<SieImport> {
	return unwrap(
		api.POST('/companies/{company}/sie/imports', {
			params: {
				path: { company },
				query: {
					name: about.name,
					plan_etag: about.etag,
					...(about.confirmed && { confirmed: true }),
					...queryOf(choices)
				},
				header: { 'Idempotency-Key': about.key }
			},
			body: file as unknown as string,
			...asItIs
		})
	);
}

/** Findings with the same code together, in the order they were found. */
export function byCode(
	findings: readonly SieFinding[],
	weight: SieFinding['weight']
): { code: string; items: SieFinding[] }[] {
	const groups = new Map<string, SieFinding[]>();
	for (const finding of findings)
		if (finding.weight === weight)
			groups.set(finding.code, [...(groups.get(finding.code) ?? []), finding]);
	return [...groups].map(([code, items]) => ({ code, items }));
}

/** What a finding is about, with its amounts written as amounts are here:
 *  the server gives them as in the API, "-1234.50". */
export function detailOf(finding: SieFinding, language: Language): string {
	return (finding.detail ?? '').replace(/(?<![\w.])-?\d+\.\d{2}(?![\d.])/g, (amount) =>
		formatApi(amount, { language })
	);
}
