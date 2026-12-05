// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import BookOpenIcon from '@lucide/svelte/icons/book-open';
import FilePlusIcon from '@lucide/svelte/icons/file-plus';
import FileStackIcon from '@lucide/svelte/icons/file-stack';
import LayoutDashboardIcon from '@lucide/svelte/icons/layout-dashboard';
import ListTreeIcon from '@lucide/svelte/icons/list-tree';
import type { Component } from 'svelte';
import { resolve } from '$app/paths';
import type { Messages } from '#lib/i18n/index.svelte.js';

/** One place in the client that the sidebar and the command palette lead to. */
export type Destination = {
	id: string;
	label: (t: Messages) => string;
	href: string;
	icon: Component;
	/** The permission that the view needs, if any. */
	permission?: string;
};

/** The views of a company, in the order of the sidebar. */
export function destinations(company: string): Destination[] {
	return [
		{
			id: 'overview',
			label: (t) => t.nav.overview,
			href: resolve('/c/[company]', { company }),
			icon: LayoutDashboardIcon
		},
		{
			id: 'new-voucher',
			label: (t) => t.nav.newVoucher,
			href: resolve('/c/[company]/vouchers/new', { company }),
			icon: FilePlusIcon,
			permission: 'vouchers.write'
		},
		{
			id: 'vouchers',
			label: (t) => t.nav.vouchers,
			href: resolve('/c/[company]/vouchers', { company }),
			icon: BookOpenIcon,
			permission: 'vouchers.read'
		},
		{
			id: 'templates',
			label: (t) => t.nav.templates,
			href: resolve('/c/[company]/templates', { company }),
			icon: FileStackIcon,
			permission: 'vouchers.read'
		},
		{
			id: 'accounts',
			label: (t) => t.nav.accounts,
			href: resolve('/c/[company]/accounts', { company }),
			icon: ListTreeIcon,
			permission: 'accounts.read'
		}
	];
}
