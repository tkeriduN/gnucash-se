// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';

/** Customers and suppliers: they say the same things, but are two
 *  registers with addresses of their own. */
export type PartyKind = 'customer' | 'supplier';
export type Party = Schemas['Customer'] | Schemas['Supplier'];
/** The ways that they are taxed differ in one word: `export` of the one
 *  is `import` of the other. */
export type NewParty = Omit<Schemas['NewCustomer'], 'vat'> & {
	vat?: 'domestic' | 'construction' | 'eu' | 'export' | 'import';
};
export type Article = Schemas['Article'];

export type Page<T> = { items: T[]; next?: string };
export type Asked = { text?: string; hidden?: boolean; limit?: number; after?: string };

const query = ({ text, hidden, limit, after }: Asked) => ({
	...(text ? { text } : {}),
	...(hidden ? { hidden } : {}),
	...(limit ? { limit } : {}),
	...(after ? { after } : {})
});

export function listParties(
	company: string,
	kind: PartyKind,
	asked: Asked = {}
): Promise<Page<Party>> {
	const params = { path: { company }, query: query(asked) };
	return kind === 'customer'
		? unwrap(api.GET('/companies/{company}/customers', { params }))
		: unwrap(api.GET('/companies/{company}/suppliers', { params }));
}

export function readParty(company: string, kind: PartyKind, id: string): Promise<Party> {
	return kind === 'customer'
		? unwrap(
				api.GET('/companies/{company}/customers/{customer}', {
					params: { path: { company, customer: id } }
				})
			)
		: unwrap(
				api.GET('/companies/{company}/suppliers/{supplier}', {
					params: { path: { company, supplier: id } }
				})
			);
}

/** Saves a party: a new one, or in the place of @a before. */
export function saveParty(
	company: string,
	kind: PartyKind,
	content: NewParty,
	before: Party | null
): Promise<Party> {
	const created = { path: { company }, header: { 'Idempotency-Key': idempotencyKey() } };
	const match = { 'If-Match': `"${before?.etag ?? ''}"` };
	if (kind === 'customer') {
		const body = content as Schemas['NewCustomer'];
		return before
			? unwrap(
					api.PUT('/companies/{company}/customers/{customer}', {
						params: { path: { company, customer: before.id }, header: match },
						body
					})
				)
			: unwrap(api.POST('/companies/{company}/customers', { params: created, body }));
	}
	const body = content as Schemas['NewSupplier'];
	return before
		? unwrap(
				api.PUT('/companies/{company}/suppliers/{supplier}', {
					params: { path: { company, supplier: before.id }, header: match },
					body
				})
			)
		: unwrap(api.POST('/companies/{company}/suppliers', { params: created, body }));
}

export async function removeParty(company: string, kind: PartyKind, party: Party) {
	const header = { 'If-Match': `"${party.etag}"` };
	if (kind === 'customer')
		await unwrap(
			api.DELETE('/companies/{company}/customers/{customer}', {
				params: { path: { company, customer: party.id }, header }
			})
		);
	else
		await unwrap(
			api.DELETE('/companies/{company}/suppliers/{supplier}', {
				params: { path: { company, supplier: party.id }, header }
			})
		);
}

export function listArticles(company: string, asked: Asked = {}): Promise<Page<Article>> {
	return unwrap(
		api.GET('/companies/{company}/articles', {
			params: { path: { company }, query: query(asked) }
		})
	);
}

export function readArticle(company: string, id: string): Promise<Article> {
	return unwrap(
		api.GET('/companies/{company}/articles/{article}', {
			params: { path: { company, article: id } }
		})
	);
}

export function saveArticle(
	company: string,
	body: Schemas['NewArticle'],
	before: Article | null
): Promise<Article> {
	return before
		? unwrap(
				api.PUT('/companies/{company}/articles/{article}', {
					params: {
						path: { company, article: before.id },
						header: { 'If-Match': `"${before.etag}"` }
					},
					body
				})
			)
		: unwrap(
				api.POST('/companies/{company}/articles', {
					params: { path: { company }, header: { 'Idempotency-Key': idempotencyKey() } },
					body
				})
			);
}

export async function removeArticle(company: string, article: Article) {
	await unwrap(
		api.DELETE('/companies/{company}/articles/{article}', {
			params: {
				path: { company, article: article.id },
				header: { 'If-Match': `"${article.etag}"` }
			}
		})
	);
}

/** One thing in a register, as it is shown where it is chosen. */
export type Choice = { id: string; number: string; name: string; detail?: string };

export const partyChoice = (party: Party): Choice => ({
	id: party.id,
	number: party.number,
	name: party.name,
	detail: party.address.city
});
export const articleChoice = (article: Article): Choice => ({
	id: article.id,
	number: article.number,
	name: article.name,
	detail: article.unit
});
