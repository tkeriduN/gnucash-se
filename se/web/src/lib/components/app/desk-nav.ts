// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import { resolve } from '$app/paths';
import type { Messages } from '#lib/i18n/index.svelte.js';

/** One of the pages outside the companies: the user's own account, and
 *  what an administrator of the organisation sees to. */
export type DeskPage = {
	id: string;
	label: (t: Messages) => string;
	href: string;
	/** The permission of the server's that the page needs, if any. */
	permission?: string;
};

/** The pages, in the order they are listed. They are the gateway's: a book
 *  host that is run on its own has no users to see to. */
export function deskPages(): DeskPage[] {
	return [
		{ id: 'companies', label: (t) => t.desk.companies, href: `${resolve('/(desk)')}?list` },
		{ id: 'account', label: (t) => t.desk.account, href: resolve('/(desk)/account') },
		{
			id: 'users',
			label: (t) => t.desk.users,
			href: resolve('/(desk)/admin/users'),
			permission: 'users.manage'
		},
		{
			id: 'sign-in',
			label: (t) => t.twoFactor.settingsTitle,
			href: resolve('/(desk)/admin/sign-in'),
			permission: 'users.manage'
		},
		{
			id: 'all-companies',
			label: (t) => t.desk.allCompanies,
			href: resolve('/(desk)/admin/companies'),
			permission: 'companies.create'
		},
		{
			id: 'mail',
			label: (t) => t.desk.mail,
			href: resolve('/(desk)/admin/mail'),
			permission: 'mail.manage'
		},
		{
			id: 'log',
			label: (t) => t.desk.log,
			href: resolve('/(desk)/admin/log'),
			permission: 'audit.read'
		},
		{
			id: 'organisation',
			label: (t) => t.organisations.pageNav,
			href: resolve('/(desk)/admin/organisation'),
			permission: 'users.manage'
		},
		// For whoever looks after the server: the organisations on it.
		{
			id: 'server',
			label: (t) => t.organisations.serverNav,
			href: resolve('/(desk)/server'),
			permission: 'organisations.manage'
		}
	];
}
