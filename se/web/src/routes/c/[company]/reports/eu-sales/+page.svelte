<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What was sold to businesses in other EU countries, by VAT number: what
the recapitulative statement to Skatteverket is filled in from.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { page } from '$app/state';
	import { goto } from '$app/navigation';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import DateField from '#lib/components/app/date-field.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { isDate, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatApi } from '#lib/money.js';
	import { monthBefore } from '#lib/reports/period.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const e = $derived(t.euSales);
	const usual = monthBefore(today());
	const said = (name: 'from' | 'to') => {
		const text = page.url.searchParams.get(name) ?? '';
		return isDate(text) ? text : usual[name];
	};
	const from = $derived(said('from'));
	const to = $derived(said('to'));
	let typedFrom = $derived(from);
	let typedTo = $derived(to);

	let report = $state.raw<Schemas['EuSalesReport'] | null>(null);
	let failure = $state('');
	let asked = 0;

	function go() {
		if (!isDate(typedFrom) || !isDate(typedTo) || typedFrom > typedTo) return;
		// eslint-disable-next-line svelte/no-navigation-without-resolve -- the same page, another query
		void goto(`${page.url.pathname}?from=${typedFrom}&to=${typedTo}`, {
			replace: true,
			reset: false
		});
	}

	async function load() {
		const mine = ++asked;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/reports/eu-sales', {
					params: { path: { company: params.company }, query: { from, to } }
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
		void [from, to, params.company];
		untrack(() => void load());
	});

	const show = (text: string) => formatApi(text, { language: i18n.language });

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['invoices', 'vouchers'],
		() => load()
	);
</script>

<svelte:head><title>{e.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{e.title}</h1>
	<p class="max-w-3xl text-sm text-muted-foreground">{e.intro}</p>
	<search class="flex flex-wrap items-end gap-4" aria-label={t.reports.controls}>
		<DateField
			id="eu-from"
			class="w-36"
			label={t.reports.from}
			bind:value={typedFrom}
			onsettled={go}
		/>
		<DateField id="eu-to" class="w-36" label={t.reports.to} bind:value={typedTo} onsettled={go} />
	</search>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}
	{#if !report}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else if report.buyers.length === 0}
		<p class="text-sm text-muted-foreground" role="status">{e.nothing}</p>
	{:else}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="eu-caption"
			tabindex="0"
		>
			<table class="w-full min-w-[36rem] text-sm">
				<caption id="eu-caption" class="sr-only">{e.title}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="w-44 px-2 py-2 font-medium">{t.parties.vatNumber}</th>
						<th scope="col" class="px-2 py-2 font-medium">{t.invoices.customer}</th>
						<th scope="col" class="amount w-36 px-2 py-2 font-medium">{e.goods}</th>
						<th scope="col" class="amount w-36 px-2 py-2 font-medium">{e.services}</th>
					</tr>
				</thead>
				<tbody>
					{#each report.buyers as buyer, index (index)}
						<tr class="border-b">
							<td class="px-2 py-1 font-mono">{buyer.vat_number ?? e.noNumber}</td>
							<td class="px-2 py-1">{buyer.name}</td>
							<td class="amount px-2 py-1">{show(buyer.goods)}</td>
							<td class="amount px-2 py-1">{show(buyer.services)}</td>
						</tr>
					{/each}
				</tbody>
				<tfoot class="bg-muted/50 font-medium">
					<tr>
						<th scope="row" colspan="2" class="px-2 py-2 text-left font-medium">
							{t.openItems.sum}
						</th>
						<td class="amount px-2 py-2">{show(report.goods)}</td>
						<td class="amount px-2 py-2">{show(report.services)}</td>
					</tr>
				</tfoot>
			</table>
		</div>
	{/if}
</div>
