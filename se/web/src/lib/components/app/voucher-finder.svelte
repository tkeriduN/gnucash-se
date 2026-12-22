<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Finds a voucher that exists, to put a document on. Until something is
searched for, the latest vouchers without a document are there to choose
among: that is where it most often belongs.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatAmount, fromApi, sum, zero } from '#lib/money.js';
	import { parseSearch } from '#lib/vouchers/search.js';

	type Voucher = Schemas['Voucher'];
	type Props = {
		companyId: string;
		/** The codes of the series, to read a voucher's number. */
		series: readonly string[];
		/** Changed when the list is to be read again. */
		version?: number;
		onchosen: (voucher: Voucher) => void | Promise<void>;
	};
	let { companyId, series, version = 0, onchosen }: Props = $props();

	const t = $derived(i18n.t);
	const d = $derived(t.documents);

	let typing = $state('');
	let search = $state('');
	let found = $state<Voucher[]>([]);
	let loaded = $state(false);
	let failure = $state('');
	let choosing = $state(false);

	const amountOf = (voucher: Voucher) =>
		sum(voucher.lines.map((line) => fromApi(line.amount)).filter((amount) => amount > zero));
	const labelOf = (voucher: Voucher) =>
		[voucher.voucher, voucher.date, voucher.text].filter(Boolean).join(' ');

	let asked = 0;
	async function load() {
		const mine = ++asked;
		try {
			const page = await unwrap(
				api.GET('/companies/{company}/vouchers', {
					params: {
						path: { company: companyId },
						query: {
							order: 'desc',
							limit: 10,
							...(search ? parseSearch(search, series) : { documents: false })
						}
					}
				})
			);
			if (mine !== asked) return;
			// A voided one can have no documents.
			found = page.items.filter((one) => !one.voided);
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			found = [];
			failure = describeFailure(error).message;
		}
		loaded = true;
	}

	$effect(() => {
		void [search, version, companyId];
		untrack(() => void load());
	});

	async function choose(voucher: Voucher) {
		if (choosing) return;
		choosing = true;
		try {
			await onchosen(voucher);
			// The button that was pressed is gone from the list.
			document.getElementById('finder-search')?.focus();
		} finally {
			choosing = false;
		}
	}
</script>

<div class="flex min-w-0 flex-col gap-3">
	<search>
		<form
			class="flex flex-col gap-1.5"
			onsubmit={(event) => {
				event.preventDefault();
				search = typing.trim();
			}}
		>
			<Label for="finder-search">{d.find}</Label>
			<Input
				id="finder-search"
				type="search"
				class="max-w-80"
				autocomplete="off"
				spellcheck="false"
				placeholder={t.vouchers.list.searchPlaceholder}
				bind:value={typing}
				onchange={() => (search = typing.trim())}
			/>
		</form>
	</search>
	<p class="text-sm text-muted-foreground" role="status">
		{#if failure}
			{failure}
		{:else if loaded && found.length === 0}
			{t.vouchers.list.noMatch}
		{:else if loaded}
			{search ? d.foundVouchers : d.withoutDocuments}
		{/if}
	</p>
	{#if found.length > 0}
		<ul class="flex flex-col divide-y rounded-lg border" aria-label={t.vouchers.title}>
			{#each found as voucher (voucher.id)}
				<li class="flex flex-wrap items-center gap-x-3 gap-y-1 px-3 py-1.5 text-sm">
					<span class="font-mono">{voucher.date}</span>
					<span class="w-16 font-mono">{voucher.voucher ?? ''}</span>
					<span class="min-w-32 flex-1 break-words">{voucher.text || '–'}</span>
					<span class="amount">
						{formatAmount(amountOf(voucher), { language: i18n.language })}
					</span>
					<Button
						type="button"
						variant="outline"
						size="sm"
						disabled={choosing}
						aria-label={d.linkTo(labelOf(voucher))}
						onclick={() => choose(voucher)}
					>
						{d.link}
					</Button>
				</li>
			{/each}
		</ul>
	{/if}
</div>
