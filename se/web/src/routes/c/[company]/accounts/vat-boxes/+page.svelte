<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The boxes of the VAT return that the account numbers suggest, where they
are not what the accounts have. They are looked at here and accepted, all
or some of them; nothing is changed without that.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { SvelteSet } from 'svelte/reactivity';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.vat.suggestions);
	const path = $derived({ params: { path: { company: params.company } } });
	const mayWrite = $derived(company.can('accounts.write'));

	let suggestions = $state<Schemas['VatSuggestions'] | null>(null);
	let titles = $state<Record<string, string>>({});
	const chosen = new SvelteSet<string>();
	let failure = $state('');
	let accepting = $state(false);

	const items = $derived(suggestions?.items ?? []);
	const everyOne = $derived(items.length > 0 && chosen.size === items.length);

	async function load() {
		try {
			const [read, boxes] = await Promise.all([
				unwrap(api.GET('/companies/{company}/vat/suggestions', path)),
				unwrap(api.GET('/companies/{company}/vat/boxes', path))
			]);
			suggestions = read;
			titles = Object.fromEntries(boxes.items.map((box) => [box.number, box.title]));
			// An account that has no box gets the one suggested unless it is
			// taken away; one that was given another is left as it is.
			chosen.clear();
			for (const one of read.items) if (!one.current) chosen.add(one.account);
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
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
				api.POST('/companies/{company}/vat/suggestions', {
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
		() => ['accounts', 'vat'],
		() => load()
	);
</script>

<svelte:head><title>{s.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-4">
	<p>
		<a
			class="text-sm text-primary underline underline-offset-4"
			href={resolve('/c/[company]/accounts', { company: params.company })}
		>
			{s.backToAccounts}
		</a>
	</p>
	<h1 class="text-xl font-semibold">{s.title}</h1>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !suggestions}
		<p class="text-sm text-muted-foreground" role="status">{failure ? '' : t.app.loading}</p>
	{:else}
		<p class="text-sm text-muted-foreground">{s.intro(suggestions.title)}</p>
		{#if items.length === 0}
			<p class="text-sm" role="status">{s.nothing}</p>
		{:else}
			<form class="flex flex-col gap-4" onsubmit={accept}>
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="overflow-x-auto rounded-lg border"
					role="region"
					aria-labelledby="vat-suggestions-caption"
					tabindex="0"
				>
					<table class="w-full min-w-[36rem] text-sm">
						<caption id="vat-suggestions-caption" class="sr-only">{s.caption}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								{#if mayWrite}
									<th scope="col" class="w-10 px-3 py-2">
										<span class="sr-only">{s.choose}</span>
										<input
											type="checkbox"
											class="size-4 align-middle"
											aria-label={s.chooseAll}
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
								<th scope="col" class="w-24 px-3 py-2 font-medium">{s.current}</th>
								<th scope="col" class="px-3 py-2 font-medium">{s.suggested}</th>
							</tr>
						</thead>
						<tbody>
							{#each items as one (one.account)}
								{@const account = `${one.number} ${one.name}`.trim()}
								<tr class="border-b last:border-b-0">
									{#if mayWrite}
										<td class="px-3 py-1.5">
											<input
												type="checkbox"
												class="size-4 align-middle"
												aria-label={s.chooseOne(account)}
												checked={chosen.has(one.account)}
												onchange={(event) => choose(one.account, event.currentTarget.checked)}
											/>
										</td>
									{/if}
									<th scope="row" class="px-3 py-1.5 text-left font-normal">
										<span class="font-mono">{one.number}</span>
										{one.name}
									</th>
									<td class="px-3 py-1.5">
										{#if one.current}
											<span class="font-mono" title={titles[one.current]}>{one.current}</span>
										{:else}
											<span class="text-muted-foreground">{s.none}</span>
										{/if}
									</td>
									<td class="px-3 py-1.5">
										<span class="font-mono">{one.suggested}</span>
										{titles[one.suggested] ?? ''}
									</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
				{#if mayWrite}
					<div>
						<Button type="submit" disabled={accepting || chosen.size === 0}>
							{s.accept(chosen.size)}
						</Button>
					</div>
				{/if}
			</form>
		{/if}

		{#if suggestions.left_out.length > 0}
			<section class="flex flex-col gap-2" aria-labelledby="vat-left-out">
				<h2 id="vat-left-out" class="text-base font-semibold">{s.leftOutTitle}</h2>
				<p class="text-sm text-muted-foreground">{s.leftOutHelp}</p>
				<dl class="grid gap-x-6 gap-y-2 text-sm sm:grid-cols-[12rem_1fr]">
					{#each suggestions.left_out as one, index (index)}
						<dt class="font-mono">{one.accounts.join(', ')}</dt>
						<dd>{one.why}</dd>
					{/each}
				</dl>
			</section>
		{/if}
	{/if}
</div>
