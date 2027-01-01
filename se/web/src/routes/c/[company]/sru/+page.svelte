<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The income tax return, as far as the books go: the fiscal years, which
form each has rows of and how the files of it stand. A year is opened to
see its rows and to make the files.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import SruState from '#lib/components/app/sru-state.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { blockName } from '#lib/sru/statement.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.sru);
	const to = $derived({ company: params.company });

	let years = $state<Schemas['SruYears'] | null>(null);
	let failure = $state('');
	/** How many accounts have other codes than are suggested for them. */
	let suggested = $state(0);

	const now = today();

	async function load() {
		const path = { params: { path: { company: params.company } } };
		try {
			years = await unwrap(api.GET('/companies/{company}/sru/years', path));
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
			return;
		}
		suggested = 0;
		if (!years.legal_form || !company.can('accounts.write')) return;
		try {
			const read = await unwrap(api.GET('/companies/{company}/sru/suggestions', path));
			suggested = read.items.length;
		} catch {
			// The page is whole without knowing it.
		}
	}

	/* For the company shown, when it has been read, and again if what it
	 * is said to be is changed. */
	$effect(() => {
		void [params.company, company.info?.etag];
		if (company.info) untrack(() => void load());
	});

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['sru', 'accounts', 'vouchers', 'fiscal-years'],
		() => load()
	);
</script>

<svelte:head><title>{s.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{s.title}</h1>
	<p class="text-sm text-muted-foreground">{s.intro}</p>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if years && !years.legal_form}
		<Alert.Root role="note">
			<Alert.Title>{s.noFormTitle}</Alert.Title>
			<Alert.Description>
				{company.can('company.write') ? s.noForm : s.noFormAsk}
				{#if years.suggested_legal_form}
					{s.suggestedForm(t.settings.legalForms[years.suggested_legal_form])}
				{/if}
				{#if company.can('company.write')}
					<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved, with a place in the page -->
					<a
						class="font-medium text-primary underline underline-offset-4"
						href={resolve('/c/[company]/settings', to) + '#settings-legal-form'}
					>
						{s.toSettings}
					</a>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
				{/if}
			</Alert.Description>
		</Alert.Root>
	{/if}

	{#if suggested > 0}
		<Alert.Root role="note">
			<Alert.Title>{s.suggestions.title}</Alert.Title>
			<Alert.Description>
				{s.suggestionsWaiting(suggested)}
				<a
					class="font-medium text-primary underline underline-offset-4"
					href={resolve('/c/[company]/accounts/sru-codes', to)}
				>
					{s.seeSuggestions}
				</a>
			</Alert.Description>
		</Alert.Root>
	{/if}

	{#if years === null}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else if years.items.length > 0}
		<!-- A wide table scrolls inside its own frame, and the keyboard has to
		     be able to reach that frame to scroll it. -->
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="sru-caption"
			tabindex="0"
		>
			<table class="w-full min-w-[36rem] text-sm">
				<caption id="sru-caption" class="sr-only">{s.caption}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{s.year}</th>
						<th scope="col" class="px-3 py-2 font-medium">{s.form}</th>
						<th scope="col" class="px-3 py-2 font-medium">{s.state}</th>
						<th scope="col" class="px-3 py-2 font-medium">{s.filedAt}</th>
					</tr>
				</thead>
				<tbody>
					{#each years.items as year (year.year)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium whitespace-nowrap">
								<a
									class="font-mono text-primary underline underline-offset-4"
									href={resolve('/c/[company]/sru/[year]', { ...to, year: year.year })}
								>
									{year.start} – {year.end}
								</a>
							</th>
							<td class="px-3 py-2 font-mono">
								{year.form ? blockName(year.form, year.period) : ''}
							</td>
							<td class="px-3 py-2"><SruState state={year.state} ended={year.end < now} /></td>
							<td class="px-3 py-2 font-mono whitespace-nowrap">
								{year.filed_at ? localMoment(year.filed_at) : ''}
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
		<p class="text-xs text-muted-foreground">{s.listHelp}</p>
	{:else}
		<p class="text-sm" role="status">
			{s.empty}
			{#if company.can('fiscal-years.read')}
				<a
					class="text-primary underline underline-offset-4"
					href={resolve('/c/[company]/fiscal-years', to)}
				>
					{t.nav.fiscalYears}
				</a>
			{/if}
		</p>
	{/if}
</div>
