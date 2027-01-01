<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The fields of the tax form that the account numbers suggest, where they
are not what the accounts have. They are looked at here and accepted, all
or some of them; nothing is changed without that. An account whose number
does not settle where it belongs says why, and is not chosen beforehand.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { SvelteSet } from 'svelte/reactivity';
	import { resolve } from '$app/paths';
	import { api, ApiError, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { reportingCodeText } from '#lib/sie/import.js';
	import { plainSuggestions } from '#lib/sru/statement.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.sru.suggestions);
	const path = $derived({ params: { path: { company: params.company } } });
	const to = $derived({ company: params.company });
	const mayWrite = $derived(company.can('accounts.write'));

	let suggestions = $state<Schemas['SruSuggestions'] | null>(null);
	const chosen = new SvelteSet<string>();
	let failure = $state('');
	/** The company has no form: there is nothing to suggest codes of. */
	let noForm = $state(false);
	let accepting = $state(false);

	const items = $derived(suggestions?.items ?? []);
	const everyOne = $derived(items.length > 0 && chosen.size === items.length);
	const toReview = $derived(items.filter((one) => one.review).length);

	async function load() {
		try {
			const read = await unwrap(api.GET('/companies/{company}/sru/suggestions', path));
			suggestions = read;
			chosen.clear();
			for (const account of plainSuggestions(read.items)) chosen.add(account);
			failure = '';
			noForm = false;
		} catch (error) {
			noForm = error instanceof ApiError && error.code === 'sru.no-form';
			failure = noForm ? '' : describeFailure(error).message;
		}
	}

	$effect(() => {
		void params.company;
		untrack(() => void load());
	});

	function choose(account: string, on: boolean) {
		if (on) chosen.add(account);
		else chosen.delete(account);
	}

	async function accept(event: SubmitEvent) {
		event.preventDefault();
		if (!suggestions || chosen.size === 0 || accepting) return;
		accepting = true;
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/sru/suggestions', {
					...path,
					body: { accounts: [...chosen], etag: suggestions.etag }
				})
			);
			toast.success(s.accepted(made.changed));
			await load();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.conflict) {
				toast.error(s.changed);
				await load();
			} else failure = problem.message;
		} finally {
			accepting = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['accounts', 'sru'],
		() => load()
	);
</script>

<svelte:head><title>{s.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-4">
	<p class="flex flex-wrap gap-x-6 gap-y-1">
		<a
			class="text-sm text-primary underline underline-offset-4"
			href={resolve('/c/[company]/accounts', to)}
		>
			{t.vat.suggestions.backToAccounts}
		</a>
		<a
			class="text-sm text-primary underline underline-offset-4"
			href={resolve('/c/[company]/sru', to)}
		>
			{t.sru.backToList}
		</a>
	</p>
	<h1 class="text-xl font-semibold">{s.title}</h1>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if noForm}
		<Alert.Root role="note">
			<Alert.Title>{t.sru.noFormTitle}</Alert.Title>
			<Alert.Description>
				{company.can('company.write') ? t.sru.noForm : t.sru.noFormAsk}
				{#if company.can('company.write')}
					<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved, with a place in the page -->
					<a
						class="font-medium text-primary underline underline-offset-4"
						href={resolve('/c/[company]/settings', to) + '#settings-legal-form'}
					>
						{t.sru.toSettings}
					</a>
					<!-- eslint-enable svelte/no-navigation-without-resolve -->
				{/if}
			</Alert.Description>
		</Alert.Root>
	{:else if !suggestions}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else}
		<p class="text-sm text-muted-foreground">{s.intro(t.sru.forms[suggestions.form])}</p>
		{#if items.length === 0}
			<p class="text-sm" role="status">{s.nothing}</p>
		{:else}
			{#if toReview > 0}
				<p class="text-sm">{s.reviewHelp(toReview)}</p>
			{/if}
			<form class="flex flex-col gap-4" onsubmit={accept}>
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="overflow-x-auto rounded-lg border"
					role="region"
					aria-labelledby="sru-suggestions-caption"
					tabindex="0"
				>
					<table class="w-full min-w-[36rem] text-sm">
						<caption id="sru-suggestions-caption" class="sr-only">{s.caption}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								{#if mayWrite}
									<th scope="col" class="w-10 px-3 py-2">
										<span class="sr-only">{t.vat.suggestions.choose}</span>
										<input
											type="checkbox"
											class="size-4 align-middle"
											aria-label={t.vat.suggestions.chooseAll}
											checked={everyOne}
											indeterminate={chosen.size > 0 && !everyOne}
											onchange={(event) => {
												const on = event.currentTarget.checked;
												for (const one of items) choose(one.account, on);
											}}
										/>
									</th>
								{/if}
								<th scope="col" class="px-3 py-2 font-medium">{t.vouchers.account}</th>
								<th scope="col" class="w-32 px-3 py-2 font-medium">
									{t.vat.suggestions.current}
								</th>
								<th scope="col" class="px-3 py-2 font-medium">{t.vat.suggestions.suggested}</th>
							</tr>
						</thead>
						<tbody>
							{#each items as one (one.account)}
								{@const account = `${one.number} ${one.name}`.trim()}
								<tr class="border-b last:border-b-0" data-account={one.number}>
									{#if mayWrite}
										<td class="px-3 py-1.5 align-top">
											<input
												type="checkbox"
												class="size-4 align-middle"
												aria-label={t.vat.suggestions.chooseOne(account)}
												checked={chosen.has(one.account)}
												onchange={(event) => choose(one.account, event.currentTarget.checked)}
											/>
										</td>
									{/if}
									<th scope="row" class="px-3 py-1.5 text-left align-top font-normal">
										<span class="font-mono">{one.number}</span>
										{one.name}
									</th>
									<td class="px-3 py-1.5 align-top">
										{#if one.current}
											<span class="font-mono">{reportingCodeText(one.current)}</span>
										{:else}
											<span class="text-muted-foreground">{s.none}</span>
										{/if}
									</td>
									<td class="px-3 py-1.5 align-top">
										<span class="font-mono">{reportingCodeText(one.suggested)}</span>
										{#if one.review}
											<Badge variant="secondary" class="ml-2">{s.review}</Badge>
											<span class="block text-xs text-muted-foreground">{one.review}</span>
										{/if}
									</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
				{#if mayWrite}
					<div>
						<Button type="submit" disabled={accepting || chosen.size === 0}>
							{t.vat.suggestions.accept(chosen.size)}
						</Button>
					</div>
				{/if}
			</form>
		{/if}
	{/if}
</div>
