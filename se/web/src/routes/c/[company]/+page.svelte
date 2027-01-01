<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The overview of a company: what it is, how far it is posted, what is
waiting past its time limit or in the inbox, and the ways to what is done most.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Card from '#lib/components/ui/card/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { nextPeriod, periodName, type VatPeriod } from '#lib/vat/periods.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const info = $derived(company.info);
	const to = $derived({ company: params.company });

	let status = $state<Schemas['LockStatus'] | null>(null);
	/** How many documents are not on a voucher: "3", or "100+". */
	let waiting = $state('');
	/** Nothing has been entered yet. */
	let empty = $state(false);
	/** The VAT period to take care of next. */
	let vatPeriod = $state<VatPeriod | undefined>();
	/** What customers have not paid in time, and what has not been paid to
	 *  suppliers: "3", or "100+". */
	let late = $state('');
	let toPay = $state('');
	const overdue = $derived(status ? status.overdue.cash + status.overdue.other : 0);

	/* Read for the company shown, and again when somebody else has changed
	 * what it counts; without it the page is still whole. */
	function read(id: string) {
		const info = company.info;
		if (!info) return;
		const still = () => params.company === id;
		unwrap(api.GET('/companies/{company}/lock', { params: { path: { company: id } } })).then(
			(read) => still() && (status = read),
			() => still() && (status = null)
		);
		if (company.can('reports.read') && info.vat_period && info.vat_period !== 'none')
			unwrap(
				api.GET('/companies/{company}/vat/periods', { params: { path: { company: id } } })
			).then(
				(read) => still() && (vatPeriod = nextPeriod(read.items)),
				() => {}
			);
		if (company.can('invoices.read')) {
			const asked = { params: { path: { company: id }, query: { overdue: true, limit: 100 } } };
			const count = (read: { items: { credit: boolean }[]; next?: string }) => {
				const many = read.items.filter((one) => !one.credit).length;
				return many > 0 ? `${many}${read.next ? '+' : ''}` : '';
			};
			unwrap(api.GET('/companies/{company}/invoices', asked)).then(
				(read) => still() && (late = count(read)),
				() => {}
			);
			unwrap(api.GET('/companies/{company}/supplier-invoices', asked)).then(
				(read) => still() && (toPay = count(read)),
				() => {}
			);
		}
		if (company.can('posting.lock') && company.can('accounts.write'))
			unwrap(
				api.GET('/companies/{company}/vouchers', {
					params: { path: { company: id }, query: { limit: 1 } }
				})
			).then(
				(read) => still() && (empty = read.items.length === 0),
				() => {}
			);
		if (company.can('vouchers.read'))
			unwrap(
				api.GET('/companies/{company}/documents', {
					params: { path: { company: id }, query: { inbox: true, limit: 100 } }
				})
			).then(
				(read) =>
					still() &&
					(waiting = read.items.length > 0 ? `${read.items.length}${read.next ? '+' : ''}` : ''),
				() => {}
			);
	}

	let readFor = '';
	$effect(() => {
		const id = params.company;
		if (!company.info || readFor === id) return;
		readFor = id;
		vatPeriod = undefined;
		late = '';
		toPay = '';
		waiting = '';
		empty = false;
		untrack(() => read(id));
	});

	follow(
		() => ['vouchers', 'lock', 'vat', 'invoices', 'supplier-invoices', 'payments', 'documents'],
		() => read(params.company)
	);
</script>

{#if info}
	<div class="mx-auto flex max-w-3xl flex-col gap-4">
		<h1 class="text-xl font-semibold">{info.name}</h1>
		{#if overdue > 0 && status}
			<Alert.Root>
				<Alert.Title>{t.posting.overdue}</Alert.Title>
				<Alert.Description>
					{t.posting.overdueCount(status.overdue.cash, status.overdue.other)}
					{#if status.overdue.oldest}{t.posting.overdueOldest(status.overdue.oldest)}{/if}
				</Alert.Description>
			</Alert.Root>
		{/if}
		<Card.Root>
			<Card.Content>
				<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-2 text-sm">
					{#if info.organisation_number}
						<dt class="text-muted-foreground">{t.company.organisationNumber}</dt>
						<dd>{info.organisation_number}</dd>
					{/if}
					<dt class="text-muted-foreground">{t.company.currency}</dt>
					<dd>{info.currency}</dd>
					<dt class="text-muted-foreground">{t.company.fiscalYearStart}</dt>
					<dd>{info.fiscal_year_start}</dd>
					<dt class="text-muted-foreground">{t.company.defaultSeries}</dt>
					<dd>{info.default_series}</dd>
					<dt class="text-muted-foreground">{t.company.postedThrough}</dt>
					<dd>{info.lock_date ?? t.company.nothingPosted}</dd>
					{#if vatPeriod}
						<dt class="text-muted-foreground">{t.vat.next}</dt>
						<dd>
							<a
								class="text-primary underline underline-offset-4"
								href={resolve('/c/[company]/vat/[period]', { ...to, period: vatPeriod.key })}
							>
								{t.vat.nextOpen(periodName(vatPeriod, i18n.language), vatPeriod.due ?? '')}
							</a>
						</dd>
					{/if}
					{#if late}
						<dt class="text-muted-foreground">{t.invoices.reminders.overview}</dt>
						<dd>
							<a
								class="text-primary underline underline-offset-4"
								href={resolve('/c/[company]/reminders', to)}
								aria-label="{t.invoices.reminders.overview}: {late}"
							>
								{late}
							</a>
						</dd>
					{/if}
					{#if toPay}
						<dt class="text-muted-foreground">{t.supplierInvoices.overview}</dt>
						<dd>
							<a
								class="text-primary underline underline-offset-4"
								href={resolve('/c/[company]/to-pay', to)}
								aria-label="{t.supplierInvoices.overview}: {toPay}"
							>
								{toPay}
							</a>
						</dd>
					{/if}
					{#if waiting}
						<dt class="text-muted-foreground">{t.documents.waiting}</dt>
						<dd>
							<a
								class="text-primary underline underline-offset-4"
								href={resolve('/c/[company]/documents', to)}
								aria-label="{t.documents.waiting}: {waiting}"
							>
								{waiting}
							</a>
						</dd>
					{/if}
				</dl>
			</Card.Content>
		</Card.Root>
		{#if empty}
			<section class="flex flex-col gap-3 rounded-lg border p-4" aria-labelledby="overview-start">
				<h2 id="overview-start" class="text-base font-semibold">{t.sie.startTitle}</h2>
				<p class="text-sm text-muted-foreground">{t.sie.start}</p>
				<div class="flex flex-wrap gap-2">
					<Button variant="outline" href={resolve('/c/[company]/accounts', to)}>
						{t.sie.startChart}
					</Button>
					<Button variant="outline" href={resolve('/c/[company]/sie', to)}>
						{t.sie.startImport}
					</Button>
				</div>
			</section>
		{/if}
		<nav class="flex flex-wrap gap-2" aria-label={t.company.shortcuts}>
			{#if company.can('vouchers.write')}
				<Button href={resolve('/c/[company]/vouchers/new', to)}>{t.nav.newVoucher}</Button>
			{/if}
			{#if company.can('posting.lock')}
				<Button variant="outline" href={resolve('/c/[company]/posting', to)}>
					{t.nav.posting}
				</Button>
			{/if}
			{#if company.can('reports.read')}
				<Button variant="outline" href={resolve('/c/[company]/reports/ledger', to)}>
					{t.nav.ledger}
				</Button>
				<Button variant="outline" href={resolve('/c/[company]/reports/balance', to)}>
					{t.nav.balanceReport}
				</Button>
				<Button variant="outline" href={resolve('/c/[company]/reports/result', to)}>
					{t.nav.resultReport}
				</Button>
			{/if}
		</nav>
	</div>
{/if}
