<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The VAT periods of a company: when each is due, how it stands and what it
comes to. A period is opened to see its report and to report it.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import VatState from '#lib/components/app/vat-state.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { formatApi } from '#lib/money.js';
	import { periodName, type VatPeriod } from '#lib/vat/periods.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vat);
	const to = $derived({ company: params.company });
	/* Absent when nothing has been chosen; "none" when it was chosen not to. */
	const chosen = $derived(company.info?.vat_period);

	let periods = $state<VatPeriod[] | null>(null);
	let failure = $state('');
	/** How many accounts have another box than is suggested for them. */
	let suggested = $state(0);

	async function load() {
		const path = { params: { path: { company: params.company } } };
		try {
			periods = (await unwrap(api.GET('/companies/{company}/vat/periods', path))).items.reverse();
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
		if (!company.can('accounts.write')) return;
		try {
			const read = await unwrap(api.GET('/companies/{company}/vat/suggestions', path));
			suggested = read.items.length;
		} catch {
			// The page is whole without knowing it.
			suggested = 0;
		}
	}

	/* For the company shown, when it has been read, and again if how it
	 * reports VAT is changed. */
	$effect(() => {
		void [params.company, company.info?.etag];
		if (company.info) untrack(() => void load());
	});

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['vat', 'vouchers', 'accounts'],
		() => load()
	);
</script>

<svelte:head><title>{v.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{v.title}</h1>
	<p class="text-sm text-muted-foreground">{v.intro}</p>
	{#if company.can('invoices.read')}
		<p>
			<a
				class="text-sm text-primary underline underline-offset-4"
				href={resolve('/c/[company]/reports/eu-sales', to)}
			>
				{t.euSales.title}
			</a>
		</p>
	{/if}

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if company.info && (!chosen || chosen === 'none')}
		<Alert.Root role="note">
			<Alert.Title>{chosen ? v.noVatTitle : v.notChosenTitle}</Alert.Title>
			<Alert.Description>
				{#if company.can('company.write')}
					{chosen ? v.noVat : v.notChosen}
					<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved, with a place in the page -->
					<a
						class="font-medium text-primary underline underline-offset-4"
						href={resolve('/c/[company]/settings', to) + '#settings-vat'}
					>
						{v.toSettings}
					</a>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
				{:else}
					{chosen ? v.noVat : v.notChosenAsk}
				{/if}
			</Alert.Description>
		</Alert.Root>
	{/if}

	{#if suggested > 0}
		<Alert.Root role="note">
			<Alert.Title>{v.suggestions.title}</Alert.Title>
			<Alert.Description>
				{v.suggestionsWaiting(suggested)}
				<a
					class="font-medium text-primary underline underline-offset-4"
					href={resolve('/c/[company]/accounts/vat-boxes', to)}
				>
					{v.seeSuggestions}
				</a>
			</Alert.Description>
		</Alert.Root>
	{/if}

	{#if periods === null}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else if periods.length > 0}
		<!-- A wide table scrolls inside its own frame, and the keyboard has to
		     be able to reach that frame to scroll it. -->
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="vat-caption"
			tabindex="0"
		>
			<table class="w-full min-w-[36rem] text-sm">
				<caption id="vat-caption" class="sr-only">{v.caption}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{v.period}</th>
						<th scope="col" class="px-3 py-2 font-medium">{v.due}</th>
						<th scope="col" class="px-3 py-2 font-medium">{v.state}</th>
						<th scope="col" class="amount px-3 py-2 font-medium">{v.toPay}</th>
					</tr>
				</thead>
				<tbody>
					{#each periods as period (period.key)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium">
								<a
									class="text-primary underline underline-offset-4"
									href={resolve('/c/[company]/vat/[period]', { ...to, period: period.key })}
								>
									{periodName(period, i18n.language)}
								</a>
							</th>
							<td class="px-3 py-2">
								{#if period.due}
									<span class="font-mono">{period.due}</span>
								{:else}
									<span class="text-muted-foreground">{v.dueWithTaxReturn}</span>
								{/if}
							</td>
							<td class="px-3 py-2"><VatState {period} /></td>
							<td class="amount px-3 py-2">
								{formatApi(period.to_pay, { language: i18n.language, decimals: 0 })}
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
		<p class="text-xs text-muted-foreground">{v.toPayHelp} {v.dueHelp}</p>
	{:else if chosen && chosen !== 'none'}
		<p class="text-sm text-muted-foreground" role="status">{v.empty}</p>
	{/if}
</div>
