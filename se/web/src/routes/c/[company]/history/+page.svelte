<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The processing history ("behandlingshistorik"): what has been done to the
books, the latest first, and the check that nothing posted has been
changed and that the numbering is unbroken.
-->
<script lang="ts">
	import ShieldCheckIcon from '@lucide/svelte/icons/shield-check';
	import { tick, untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const h = $derived(t.history);
	const pageSize = 50;

	let events = $state<Schemas['Event'][]>([]);
	let next = $state('');
	let failure = $state('');
	let loading = $state(false);
	let loaded = $state(false);
	let asked = 0;

	async function load(further: boolean) {
		paged.reading(further);
		const mine = ++asked;
		loading = true;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/history', {
					params: {
						path: { company: params.company },
						query: { order: 'desc', limit: pageSize, ...(further && next ? { after: next } : {}) }
					}
				})
			);
			if (mine !== asked) return;
			events = further ? [...events, ...read.items] : read.items;
			next = read.next ?? '';
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		} finally {
			if (mine === asked) {
				loading = false;
				loaded = true;
			}
		}
	}

	$effect(() => {
		void params.company;
		untrack(() => void load(false));
	});

	async function more() {
		const shown = events.length;
		await load(true);
		// The reader goes on from the first of the new rows.
		await tick();
		document.getElementById(`event-${events[shown]?.number}`)?.focus();
	}

	type Kind = keyof typeof h.kinds;
	const kind = (type: string) => (type in h.kinds ? h.kinds[type as Kind] : type);

	let issues = $state<Schemas['Issue'][] | null>(null);
	let checkFailure = $state('');
	let checking = $state(false);

	type IssueCode = keyof typeof h.issues;
	const issueText = (issue: Schemas['Issue']) =>
		(issue.code in h.issues ? h.issues[issue.code as IssueCode] : h.issues.unknown) +
		(issue.series ? ` ${h.where(issue.series, issue.period ?? '', issue.number ?? 0)}` : '');

	async function check() {
		if (checking) return;
		checking = true;
		checkFailure = '';
		try {
			const found = await unwrap(
				api.POST('/companies/{company}/verify', { params: { path: { company: params.company } } })
			);
			issues = found.issues;
			// What was found is written in the history too.
			await load(false);
			await tick();
			document.getElementById('check-result')?.focus();
		} catch (error) {
			issues = null;
			checkFailure = describeFailure(error).message;
		} finally {
			checking = false;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['history'],
		() => load(false)
	);
</script>

<svelte:head><title>{h.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{h.title}</h1>
	<p class="text-sm text-muted-foreground">{h.intro}</p>

	{#if company.can('books.verify')}
		<section class="flex flex-col gap-3" aria-labelledby="check-heading">
			<h2 id="check-heading" class="text-base font-semibold">{h.checkTitle}</h2>
			<p class="text-sm text-muted-foreground">{h.checkIntro}</p>
			<div>
				<Button type="button" variant="outline" disabled={checking} onclick={check}>
					<ShieldCheckIcon aria-hidden="true" />
					{h.check}
				</Button>
			</div>
			{#if checkFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{checkFailure}</Alert.Description>
				</Alert.Root>
			{/if}
			{#if issues}
				<div id="check-result" tabindex="-1" class="outline-none" role="status">
					{#if issues.length === 0}
						<Alert.Root>
							<Alert.Title>{h.nothingFound}</Alert.Title>
							<Alert.Description>{h.nothingFoundBody}</Alert.Description>
						</Alert.Root>
					{:else}
						<Alert.Root variant="destructive">
							<Alert.Title>{h.found(issues.length)}</Alert.Title>
							<Alert.Description>
								<ul class="list-disc pl-5">
									{#each issues as issue, index (index)}
										<li>
											{issueText(issue)}
											{#if issue.voucher}
												<a
													class="underline underline-offset-4"
													href={resolve('/c/[company]/vouchers/[voucher]', {
														company: params.company,
														voucher: issue.voucher
													})}
												>
													{h.showVoucher}
												</a>
											{/if}
										</li>
									{/each}
								</ul>
							</Alert.Description>
						</Alert.Root>
					{/if}
				</div>
			{/if}
		</section>
	{/if}

	<ListChanged {paged} />
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<div class="overflow-x-auto rounded-lg border">
			<table class="w-full text-sm">
				<caption class="sr-only">{h.caption}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="amount w-16 px-3 py-2 font-medium">{h.number}</th>
						<th scope="col" class="w-40 px-3 py-2 font-medium">{h.time}</th>
						<th scope="col" class="w-32 px-3 py-2 font-medium">{h.signature}</th>
						<th scope="col" class="w-40 px-3 py-2 font-medium">{h.kind}</th>
						<th scope="col" class="px-3 py-2 font-medium">{h.text}</th>
					</tr>
				</thead>
				<tbody>
					{#each events as event (event.number)}
						<tr
							id="event-{event.number}"
							tabindex="-1"
							class="border-b align-top outline-none last:border-b-0 focus-visible:bg-muted/50"
						>
							<td class="amount px-3 py-1.5 font-mono">{event.number}</td>
							<td class="px-3 py-1.5 font-mono whitespace-nowrap">{localMoment(event.at)}</td>
							<td class="px-3 py-1.5">{event.signature ?? ''}</td>
							<td class="px-3 py-1.5">{kind(event.type)}</td>
							<td class="px-3 py-1.5 break-words">{event.text}</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
		<div class="flex flex-wrap items-center gap-3 text-sm text-muted-foreground">
			<p role="status">{next ? h.shownSome(events.length) : h.shownAll(events.length)}</p>
			{#if next}
				<Button type="button" variant="outline" size="sm" disabled={loading} onclick={more}>
					{h.more}
				</Button>
			{/if}
		</div>
	{/if}
</div>
