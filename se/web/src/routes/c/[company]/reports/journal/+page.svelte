<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The journal ("grundbok"): the books in the order of entry. Each voucher
with its place in that order, when it was entered, its number and date,
and its lines.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import ReportControls from '#lib/components/app/report-controls.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import { formatAmount, fromApi, zero } from '#lib/money.js';
	import { fiscalYearOf, postedParameter, readQuery } from '#lib/reports/period.js';
	import { pdfAddress } from '#lib/reports/pdf.js';
	import type { PageProps } from './$types';

	type Voucher = Schemas['Voucher'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const r = $derived(t.reports);
	const j = $derived(r.journal);
	const fallback = $derived(fiscalYearOf(today(), company.info?.fiscal_year_start ?? '01-01'));
	const query = $derived(readQuery(page.url.searchParams, fallback));
	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });

	let vouchers = $state<Voucher[]>([]);
	let next = $state('');
	let loading = $state(false);
	let loaded = $state(false);
	let failure = $state('');
	let asked = 0;

	async function load(further: boolean) {
		paged.reading(further);
		const mine = ++asked;
		loading = true;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/vouchers', {
					params: {
						path: { company: params.company },
						query: {
							sort: 'entered',
							from: query.from,
							to: query.to,
							...postedParameter(query),
							limit: 100,
							...(further && next ? { after: next } : {})
						}
					}
				})
			);
			if (mine !== asked) return;
			vouchers = further ? [...vouchers, ...read.items] : read.items;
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

	async function loadAll() {
		for (let guard = 0; next && guard < 1000; ++guard) await load(true);
	}

	$effect(() => {
		void [query.from, query.to, query.drafts, params.company];
		untrack(() => void load(false));
	});

	/** The day of a point in time, in the time of the one who reads. */
	const day = (time: string) => {
		const at = new Date(time);
		const two = (value: number) => String(value).padStart(2, '0');
		return `${at.getFullYear()}-${two(at.getMonth() + 1)}-${two(at.getDate())}`;
	};

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['vouchers'],
		() => load(false)
	);
</script>

<svelte:head><title>{j.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">
		{j.title}
	</h1>
	<p class="text-sm text-muted-foreground">{j.intro}</p>

	<ReportControls
		companyId={params.company}
		{query}
		{fallback}
		output={{
			address: pdfAddress(
				'/vouchers',
				{ sort: 'entered', from: query.from, to: query.to, ...postedParameter(query) },
				i18n.language
			),
			title: j.title
		}}
	/>

	<ListChanged {paged} />
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	<p class="text-sm text-muted-foreground" role="status">
		{#if !loaded}
			{t.app.loading}
		{:else if vouchers.length === 0}
			{query.drafts ? r.noEntriesWithDrafts : r.noEntries}
		{:else}
			{j.shown(vouchers.length)}
		{/if}
	</p>

	{#if vouchers.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="journal-caption"
			tabindex="0"
		>
			<table class="w-full min-w-[50rem] text-sm">
				<caption id="journal-caption" class="sr-only">{j.caption}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="amount w-14 px-2 py-2 font-medium">{j.order}</th>
						<th scope="col" class="w-28 px-2 py-2 font-medium">{j.entered}</th>
						<th scope="col" class="w-24 px-2 py-2 font-medium">{r.voucher}</th>
						<th scope="col" class="w-28 px-2 py-2 font-medium">{t.common.date}</th>
						<th scope="col" class="w-20 px-2 py-2 font-medium">{t.common.account}</th>
						<th scope="col" class="px-2 py-2 font-medium">{t.common.text}</th>
						<th scope="col" class="amount w-28 px-2 py-2 font-medium">{t.common.debit}</th>
						<th scope="col" class="amount w-28 px-2 py-2 font-medium">{t.common.credit}</th>
					</tr>
				</thead>
				{#each vouchers as voucher (voucher.id)}
					{@const label = voucher.voucher ?? r.unposted}
					<tbody class={voucher.posted ? 'border-b' : 'border-b text-muted-foreground'}>
						<tr class="font-medium">
							<td class="amount px-2 pt-2 font-mono">{voucher.sequence}</td>
							<td class="px-2 pt-2 font-mono">{day(voucher.entered_at)}</td>
							<td class="px-2 pt-2">
								<a
									class="underline-offset-2 hover:underline"
									href={resolve('/c/[company]/vouchers/[voucher]', {
										company: params.company,
										voucher: voucher.id
									})}
									aria-label={r.openVoucher(label, voucher.date)}
								>
									{#if voucher.voucher}
										<span class="font-mono">{voucher.voucher}</span>
									{:else}
										<Badge variant="outline">{r.unposted}</Badge>
									{/if}
								</a>
							</td>
							<td class="px-2 pt-2 font-mono">{voucher.date}</td>
							<td></td>
							<td class="px-2 pt-2" colspan="3">
								{voucher.text}
								{#if voucher.voided}
									<Badge variant="outline" class="ml-2">
										{t.vouchers.voided(voucher.origin?.program)}
									</Badge>
								{/if}
							</td>
						</tr>
						{#each voucher.lines as line, index (index)}
							{@const amount = fromApi(line.amount)}
							<tr>
								<td colspan="4"></td>
								<td class="px-2 py-0.5 font-mono">{line.account_number}</td>
								<td class="px-2 py-0.5">
									{line.account_name}{line.text ? ` – ${line.text}` : ''}
								</td>
								<td class="amount px-2 py-0.5">{amount > zero ? show(amount) : ''}</td>
								<td class="amount px-2 py-0.5">{amount < zero ? show(-amount) : ''}</td>
							</tr>
						{/each}
						<tr aria-hidden="true"><td colspan="8" class="h-1.5"></td></tr>
					</tbody>
				{/each}
			</table>
		</div>
	{/if}

	{#if next}
		<div class="flex gap-2">
			<Button variant="outline" disabled={loading} onclick={() => load(true)}>{r.more}</Button>
			<Button variant="ghost" disabled={loading} onclick={loadAll}>{r.all}</Button>
		</div>
	{/if}
</div>
