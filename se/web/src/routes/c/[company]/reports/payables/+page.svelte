<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What is owed to the suppliers on a day ("leverantörsreskontra"): by age, each invoice,
and held against the accounts in the books.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import DateField from '#lib/components/app/date-field.svelte';
	import OpenItems from '#lib/components/app/open-items.svelte';
	import ReportOutput from '#lib/components/app/report-output.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { isDate, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const o = $derived(t.openItems);
	const date = $derived.by(() => {
		const said = page.url.searchParams.get('date') ?? '';
		return isDate(said) ? said : today();
	});
	let typed = $derived(date);

	let report = $state.raw<Schemas['OpenItemsReport'] | null>(null);
	let failure = $state('');
	let asked = 0;

	async function load() {
		const mine = ++asked;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/reports/payables', {
					params: { path: { company: params.company }, query: { date } }
				})
			);
			if (mine !== asked) return;
			report = read;
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
	}
	$effect(() => {
		void [date, params.company];
		untrack(() => void load());
	});

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['supplier-invoices', 'payments', 'vouchers'],
		() => load()
	);
</script>

<svelte:head><title>{o.payables} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{o.payables}</h1>
	<search class="flex flex-wrap items-end gap-4" aria-label={t.reports.controls}>
		<DateField
			id="open-date"
			class="w-36"
			label={o.date}
			bind:value={typed}
			onsettled={(value) => {
				// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
				if (value) void goto(`${page.url.pathname}?date=${value}`, { replace: true, reset: false });
			}}
		/>
		<ReportOutput
			companyId={params.company}
			address={pdfAddress('/reports/payables', { date }, i18n.language)}
			title={o.payables}
			period={date}
		/>
	</search>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}
	{#if report}
		<OpenItems
			{report}
			party={t.supplierInvoices.supplier}
			invoiceHref={(id: string) =>
				resolve('/c/[company]/supplier-invoices/[invoice]', {
					company: params.company,
					invoice: id
				})}
		/>
	{:else}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{/if}
</div>
