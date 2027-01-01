// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

import ArrowLeftRightIcon from '@lucide/svelte/icons/arrow-left-right';
import BanknoteIcon from '@lucide/svelte/icons/banknote';
import BellRingIcon from '@lucide/svelte/icons/bell-ring';
import BookOpenIcon from '@lucide/svelte/icons/book-open';
import BookOpenTextIcon from '@lucide/svelte/icons/book-open-text';
import BookTextIcon from '@lucide/svelte/icons/book-text';
import CalendarRangeIcon from '@lucide/svelte/icons/calendar-range';
import ChartColumnIcon from '@lucide/svelte/icons/chart-column';
import ClockAlertIcon from '@lucide/svelte/icons/clock-alert';
import ClockArrowUpIcon from '@lucide/svelte/icons/clock-arrow-up';
import ContactIcon from '@lucide/svelte/icons/contact';
import FileCheckIcon from '@lucide/svelte/icons/file-check';
import FileDownIcon from '@lucide/svelte/icons/file-down';
import FileInputIcon from '@lucide/svelte/icons/file-input';
import FileOutputIcon from '@lucide/svelte/icons/file-output';
import FilePlusIcon from '@lucide/svelte/icons/file-plus';
import FileStackIcon from '@lucide/svelte/icons/file-stack';
import HandCoinsIcon from '@lucide/svelte/icons/hand-coins';
import HammerIcon from '@lucide/svelte/icons/hammer';
import HistoryIcon from '@lucide/svelte/icons/history';
import InboxIcon from '@lucide/svelte/icons/inbox';
import LandmarkIcon from '@lucide/svelte/icons/landmark';
import LayoutDashboardIcon from '@lucide/svelte/icons/layout-dashboard';
import ListTreeIcon from '@lucide/svelte/icons/list-tree';
import LockIcon from '@lucide/svelte/icons/lock';
import PackageIcon from '@lucide/svelte/icons/package';
import ReceiptIcon from '@lucide/svelte/icons/receipt';
import ReceiptTextIcon from '@lucide/svelte/icons/receipt-text';
import ScaleIcon from '@lucide/svelte/icons/scale';
import ScrollTextIcon from '@lucide/svelte/icons/scroll-text';
import SendIcon from '@lucide/svelte/icons/send';
import SettingsIcon from '@lucide/svelte/icons/settings';
import TruckIcon from '@lucide/svelte/icons/truck';
import UsersIcon from '@lucide/svelte/icons/users';
import type { Component } from 'svelte';
import { resolve } from '$app/paths';
import type { Messages } from '#lib/i18n/index.svelte.js';

/** The parts of the menu, in its order. The first has no heading. */
export const groups = [
	'start',
	'books',
	'sales',
	'purchases',
	'reports',
	'registers',
	'system'
] as const;
export type Group = (typeof groups)[number];

/** One place in the client that the sidebar and the command palette lead to. */
export type Destination = {
	id: string;
	group: Group;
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
			group: 'start',
			label: (t) => t.nav.overview,
			href: resolve('/c/[company]', { company }),
			icon: LayoutDashboardIcon
		},
		{
			id: 'new-voucher',
			group: 'books',
			label: (t) => t.nav.newVoucher,
			href: resolve('/c/[company]/vouchers/new', { company }),
			icon: FilePlusIcon,
			permission: 'vouchers.write'
		},
		{
			id: 'vouchers',
			group: 'books',
			label: (t) => t.nav.vouchers,
			href: resolve('/c/[company]/vouchers', { company }),
			icon: BookOpenIcon,
			permission: 'vouchers.read'
		},
		{
			id: 'documents',
			group: 'books',
			label: (t) => t.nav.documents,
			href: resolve('/c/[company]/documents', { company }),
			icon: InboxIcon,
			permission: 'vouchers.read'
		},
		{
			id: 'bank',
			group: 'books',
			label: (t) => t.nav.bank,
			href: resolve('/c/[company]/bank', { company }),
			icon: ArrowLeftRightIcon,
			permission: 'bank.read'
		},
		{
			id: 'templates',
			group: 'books',
			label: (t) => t.nav.templates,
			href: resolve('/c/[company]/templates', { company }),
			icon: FileStackIcon,
			permission: 'vouchers.read'
		},
		{
			id: 'posting',
			group: 'books',
			label: (t) => t.nav.posting,
			href: resolve('/c/[company]/posting', { company }),
			icon: LockIcon,
			permission: 'posting.lock'
		},
		{
			id: 'invoices',
			group: 'sales',
			label: (t) => t.nav.invoices,
			href: resolve('/c/[company]/invoices', { company }),
			icon: ReceiptIcon,
			permission: 'invoices.read'
		},
		{
			id: 'payments',
			group: 'sales',
			label: (t) => t.nav.payments,
			href: resolve('/c/[company]/payments', { company }),
			icon: BanknoteIcon,
			permission: 'invoices.read'
		},
		{
			id: 'reminders',
			group: 'sales',
			label: (t) => t.nav.reminders,
			href: resolve('/c/[company]/reminders', { company }),
			icon: BellRingIcon,
			permission: 'invoices.read'
		},
		{
			id: 'house-work',
			group: 'sales',
			label: (t) => t.nav.houseWork,
			href: resolve('/c/[company]/house-work', { company }),
			icon: HammerIcon,
			permission: 'invoices.read'
		},
		{
			id: 'customers',
			group: 'sales',
			label: (t) => t.nav.customers,
			href: resolve('/c/[company]/customers', { company }),
			icon: ContactIcon,
			permission: 'invoices.read'
		},
		{
			id: 'articles',
			group: 'sales',
			label: (t) => t.nav.articles,
			href: resolve('/c/[company]/articles', { company }),
			icon: PackageIcon,
			permission: 'invoices.read'
		},
		{
			id: 'receivables',
			group: 'sales',
			label: (t) => t.nav.receivables,
			href: resolve('/c/[company]/reports/receivables', { company }),
			icon: ClockAlertIcon,
			permission: 'invoices.read'
		},
		{
			id: 'supplier-invoices',
			group: 'purchases',
			label: (t) => t.nav.supplierInvoices,
			href: resolve('/c/[company]/supplier-invoices', { company }),
			icon: FileDownIcon,
			permission: 'invoices.read'
		},
		{
			id: 'to-pay',
			group: 'purchases',
			label: (t) => t.nav.toPay,
			href: resolve('/c/[company]/to-pay', { company }),
			icon: HandCoinsIcon,
			permission: 'invoices.read'
		},
		{
			id: 'suppliers',
			group: 'purchases',
			label: (t) => t.nav.suppliers,
			href: resolve('/c/[company]/suppliers', { company }),
			icon: TruckIcon,
			permission: 'invoices.read'
		},
		{
			id: 'payables',
			group: 'purchases',
			label: (t) => t.nav.payables,
			href: resolve('/c/[company]/reports/payables', { company }),
			icon: ClockArrowUpIcon,
			permission: 'invoices.read'
		},
		{
			id: 'ledger',
			group: 'reports',
			label: (t) => t.nav.ledger,
			href: resolve('/c/[company]/reports/ledger', { company }),
			icon: BookTextIcon,
			permission: 'reports.read'
		},
		{
			id: 'trial-balance',
			group: 'reports',
			label: (t) => t.nav.trialBalance,
			href: resolve('/c/[company]/reports/trial-balance', { company }),
			icon: ScaleIcon,
			permission: 'reports.read'
		},
		{
			id: 'balance-report',
			group: 'reports',
			label: (t) => t.nav.balanceReport,
			href: resolve('/c/[company]/reports/balance', { company }),
			icon: LandmarkIcon,
			permission: 'reports.read'
		},
		{
			id: 'result-report',
			group: 'reports',
			label: (t) => t.nav.resultReport,
			href: resolve('/c/[company]/reports/result', { company }),
			icon: ChartColumnIcon,
			permission: 'reports.read'
		},
		{
			id: 'vat',
			group: 'reports',
			label: (t) => t.nav.vat,
			href: resolve('/c/[company]/vat', { company }),
			icon: ReceiptTextIcon,
			permission: 'reports.read'
		},
		{
			id: 'sru',
			group: 'reports',
			label: (t) => t.nav.sru,
			href: resolve('/c/[company]/sru', { company }),
			icon: FileCheckIcon,
			permission: 'reports.read'
		},
		{
			id: 'journal',
			group: 'reports',
			label: (t) => t.nav.journal,
			href: resolve('/c/[company]/reports/journal', { company }),
			icon: ScrollTextIcon,
			permission: 'vouchers.read'
		},
		{
			id: 'accounts',
			group: 'registers',
			label: (t) => t.nav.accounts,
			href: resolve('/c/[company]/accounts', { company }),
			icon: ListTreeIcon,
			permission: 'accounts.read'
		},
		{
			id: 'fiscal-years',
			group: 'registers',
			label: (t) => t.nav.fiscalYears,
			href: resolve('/c/[company]/fiscal-years', { company }),
			icon: CalendarRangeIcon,
			permission: 'fiscal-years.read'
		},
		{
			id: 'history',
			group: 'system',
			label: (t) => t.nav.history,
			href: resolve('/c/[company]/history', { company }),
			icon: HistoryIcon,
			permission: 'history.read'
		},
		{
			id: 'system-documentation',
			group: 'system',
			label: (t) => t.nav.systemDocumentation,
			href: resolve('/c/[company]/system-documentation', { company }),
			icon: BookOpenTextIcon,
			permission: 'reports.read'
		},
		{
			id: 'sie',
			group: 'system',
			label: (t) => t.nav.sie,
			href: resolve('/c/[company]/sie', { company }),
			icon: FileInputIcon,
			permission: 'posting.lock'
		},
		{
			id: 'sie-export',
			group: 'system',
			label: (t) => t.nav.sieExport,
			href: resolve('/c/[company]/sie/export', { company }),
			icon: FileOutputIcon,
			permission: 'reports.read'
		},
		{
			// Only behind the gateway is there a permission of this name.
			id: 'sent',
			group: 'system',
			label: (t) => t.nav.sent,
			href: resolve('/c/[company]/sent', { company }),
			icon: SendIcon,
			permission: 'mail.send'
		},
		{
			id: 'settings',
			group: 'system',
			label: (t) => t.nav.settings,
			href: resolve('/c/[company]/settings', { company }),
			icon: SettingsIcon,
			permission: 'company.read'
		},
		{
			// Only behind the gateway is there a permission of this name.
			id: 'members',
			group: 'system',
			label: (t) => t.desk.members,
			href: resolve('/c/[company]/members', { company }),
			icon: UsersIcon,
			permission: 'members.manage'
		}
	];
}
