<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The vouchers, the latest first, a page at a time.
-->
<script lang="ts">
	import PaperclipIcon from '@lucide/svelte/icons/paperclip';
	import PlusIcon from '@lucide/svelte/icons/plus';
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import AccountCombobox from '#lib/components/app/account-combobox.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { parseDateInput, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import { formatAmount, formatApi, fromApi, sum, zero } from '#lib/money.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import { parseSearch } from '#lib/vouchers/search.js';
	import type { PageProps } from './$types';

	type Voucher = Schemas['Voucher'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vouchers);
	const l = $derived(v.list);
	const d = $derived(t.documents);
	const pageSize = 50;

	let books = $state<Books | null>(null);
	let vouchers = $state<Voucher[]>([]);
	let next = $state('');
	let loaded = $state(false);
	let loading = $state(false);
	let failure = $state('');

	/* The selection, as it is typed and as it is asked for. */
	let from = $state('');
	let to = $state('');
	let series = $state('');
	let status = $state<'' | 'draft' | 'posted'>('');
	let account = $state('');
	let documents = $state<'' | 'with' | 'without'>('');
	/* The search is asked for when it has been typed, not at every key. */
	let search = $state('');
	let typing = $state('');
	const filtered = $derived(
		[from, to, series, status, account, documents, search].some((one) => one !== '')
	);
	const searched = $derived(
		parseSearch(
			search,
			(books?.series ?? []).map((one) => one.code)
		)
	);
	const searchedAs = $derived(
		searched.voucher
			? l.searchedVoucher(searched.voucher)
			: searched.amount
				? l.searchedAmount(formatApi(searched.amount, { language: i18n.language }))
				: searched.text
					? l.searchedText(searched.text)
					: ''
	);

	const accounts = $derived(
		books
			? [...books.context.accounts.values()]
					.filter((one) => !one.placeholder)
					.sort((x, y) => x.number.localeCompare(y.number, 'sv', { numeric: true }))
			: []
	);

	function amountOf(voucher: Voucher): bigint {
		return sum(voucher.lines.map((line) => fromApi(line.amount)).filter((amount) => amount > zero));
	}

	/** How many documents it has, without those that were the wrong ones. */
	const documentsOn = (voucher: Voucher) =>
		(voucher.documents ?? []).filter((one) => !one.struck).length;

	function settleDate(value: string): string {
		return value.trim() === '' ? '' : (parseDateInput(value, today()) ?? value);
	}

	/* The selection may change while an answer is on its way: only the
	 * answer to what was asked last is shown. */
	let asked = 0;

	/** One more page; from the start when the selection has changed. */
	async function load(more: boolean) {
		paged.reading(more);
		if (more && loading) return;
		const mine = ++asked;
		loading = true;
		try {
			const page = await unwrap(
				api.GET('/companies/{company}/vouchers', {
					params: {
						path: { company: params.company },
						query: {
							order: 'desc',
							limit: pageSize,
							...(from ? { from } : {}),
							...(to ? { to } : {}),
							...(series ? { series } : {}),
							...(status ? { posted: status === 'posted' } : {}),
							...(account ? { account } : {}),
							...(documents ? { documents: documents === 'with' } : {}),
							...searched,
							...(more && next ? { after: next } : {})
						}
					}
				})
			);
			if (mine !== asked) return;
			vouchers = more ? [...vouchers, ...page.items] : page.items;
			next = page.next ?? '';
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
			if (!more) vouchers = [];
		}
		loaded = true;
		loading = false;
	}

	$effect(() => {
		if (company.info && !books)
			void loadBooks(company.info).then(
				(read) => (books = read),
				() => {}
			);
	});

	/* Asked again whenever the selection changes (and for nothing else
	 * that the asking itself reads or writes). */
	$effect(() => {
		void [from, to, series, status, account, documents, search];
		untrack(() => void load(false));
	});

	const href = (voucher: Voucher) =>
		resolve('/c/[company]/vouchers/[voucher]', { company: params.company, voucher: voucher.id });
	/* What the link to a voucher is called: its number or its date, and the
	 * text that the link shows, so that the two say the same. */
	const label = (voucher: Voucher) =>
		`${voucher.voucher ?? voucher.date} ${voucher.text || '–'}`.trim();

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['vouchers'],
		() => load(false)
	);
</script>

<svelte:head><title>{v.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<div class="flex flex-wrap items-center justify-between gap-2">
		<h1 class="text-xl font-semibold">{v.title}</h1>
		{#if company.can('vouchers.write')}
			<Button href={resolve('/c/[company]/vouchers/new', { company: params.company })}>
				<PlusIcon aria-hidden="true" />
				{v.newTitle}
			</Button>
		{/if}
	</div>

	<search class="flex flex-wrap items-start gap-3">
		<form
			class="flex flex-col gap-1.5"
			onsubmit={(event) => {
				event.preventDefault();
				search = typing.trim();
			}}
		>
			<Label for="list-search">{l.search}</Label>
			<Input
				id="list-search"
				type="search"
				class="w-64"
				autocomplete="off"
				spellcheck="false"
				placeholder={l.searchPlaceholder}
				aria-describedby="list-search-help"
				bind:value={typing}
				onchange={() => (search = typing.trim())}
			/>
			<p id="list-search-help" class="max-w-64 text-xs text-muted-foreground">
				{searchedAs || l.searchHelp}
			</p>
		</form>
		<div class="flex flex-col gap-1.5">
			<Label for="list-from">{l.from}</Label>
			<Input
				id="list-from"
				class="w-32 font-mono"
				autocomplete="off"
				placeholder="2026-01-01"
				value={from}
				onchange={(event: Event) =>
					(from = settleDate((event.currentTarget as HTMLInputElement).value))}
			/>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="list-to">{l.to}</Label>
			<Input
				id="list-to"
				class="w-32 font-mono"
				autocomplete="off"
				placeholder="2026-12-31"
				value={to}
				onchange={(event: Event) =>
					(to = settleDate((event.currentTarget as HTMLInputElement).value))}
			/>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="list-series">{v.series}</Label>
			<NativeSelect id="list-series" class="w-40" bind:value={series}>
				<option value="">{l.allSeries}</option>
				{#each books?.series ?? [] as one (one.code)}
					<option value={one.code}>{one.code}</option>
				{/each}
			</NativeSelect>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="list-status">{l.status}</Label>
			<NativeSelect id="list-status" class="w-40" bind:value={status}>
				<option value="">{l.all}</option>
				<option value="draft">{l.onlyDrafts}</option>
				<option value="posted">{l.onlyPosted}</option>
			</NativeSelect>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label id="list-account-label" for="list-account">{l.account}</Label>
			<AccountCombobox
				id="list-account"
				class="w-32"
				{accounts}
				emptyText={v.noAccount}
				labelledby="list-account-label"
				bind:value={account}
			/>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="list-documents">{d.filter}</Label>
			<NativeSelect id="list-documents" class="w-40" bind:value={documents}>
				<option value="">{d.filterAll}</option>
				<option value="with">{d.filterWith}</option>
				<option value="without">{d.filterWithout}</option>
			</NativeSelect>
		</div>
		<p class="ml-auto text-sm text-muted-foreground" aria-live="polite">
			{loaded ? l.shown(vouchers.length) : ''}
		</p>
	</search>

	<ListChanged {paged} />
	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if vouchers.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">{filtered ? l.noMatch : l.empty}</p>
	{:else if vouchers.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="vouchers-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="vouchers-caption" class="sr-only">{l.caption}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-28">{v.date}</Table.Head>
						<Table.Head scope="col" class="w-32">{l.number}</Table.Head>
						<Table.Head scope="col">{v.text}</Table.Head>
						<Table.Head scope="col" class="w-14"><span class="sr-only">{d.title}</span></Table.Head>
						<Table.Head scope="col" class="amount w-40">{l.amount}</Table.Head>
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each vouchers as voucher (voucher.id)}
						<Table.Row>
							<Table.Cell class="font-mono">{voucher.date}</Table.Cell>
							<Table.Cell>
								{#if voucher.posted}
									<span class="font-mono">{voucher.voucher}</span>
								{:else}
									<Badge variant="secondary">{v.draft}</Badge>
								{/if}
							</Table.Cell>
							<Table.Cell>
								<a
									class="underline-offset-4 hover:text-primary hover:underline"
									href={href(voucher)}
									aria-label={l.open(label(voucher))}
								>
									{voucher.text || '–'}
								</a>
								{#if voucher.voided}
									<Badge variant="outline" class="ml-2">{v.voided(voucher.origin?.program)}</Badge>
								{/if}
							</Table.Cell>
							<Table.Cell>
								{@const count = documentsOn(voucher)}
								{#if count > 0}
									<span
										class="inline-flex items-center gap-1 text-xs text-muted-foreground"
										title={d.count(count)}
									>
										<PaperclipIcon class="size-3.5" aria-hidden="true" />
										<span aria-hidden="true">{count}</span>
										<span class="sr-only">{d.count(count)}</span>
									</span>
								{/if}
							</Table.Cell>
							<Table.Cell class="amount">
								{voucher.voided ? '' : formatAmount(amountOf(voucher), { language: i18n.language })}
							</Table.Cell>
						</Table.Row>
					{/each}
				</Table.Body>
			</Table.Root>
		</div>
		{#if next}
			<div>
				<Button variant="outline" disabled={loading} onclick={() => load(true)}>{l.more}</Button>
			</div>
		{/if}
	{/if}
</div>
