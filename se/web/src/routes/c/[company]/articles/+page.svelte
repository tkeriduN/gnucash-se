<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The articles: what is sold again and again, with its price and its VAT.
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import ArticleDialog from '#lib/components/app/article-dialog.svelte';
	import ConfirmDialog from '#lib/components/app/confirm-dialog.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import { loadInvoicing, type Invoicing } from '#lib/invoices/books.js';
	import { listArticles, removeArticle, type Article } from '#lib/invoices/registers.js';
	import { formatApi } from '#lib/money.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const p = $derived(t.parties);
	const a = $derived(t.articles);
	const mayWrite = $derived(company.can('invoices.write'));

	let invoicing = $state.raw<Invoicing | null>(null);
	let articles = $state<Article[]>([]);
	let next = $state('');
	let loaded = $state(false);
	let loading = $state(false);
	let failure = $state('');
	let typing = $state('');
	let search = $state('');
	let hidden = $state(false);
	let dialog = $state<{ openWith: (article: Article | null) => void }>();
	let removing = $state<{ ask: (article: Article) => void }>();
	let asked = 0;

	async function load(more: boolean) {
		paged.reading(more);
		if (more && loading) return;
		const mine = ++asked;
		loading = true;
		try {
			const page = await listArticles(params.company, {
				text: search,
				hidden,
				limit: 100,
				after: more ? next : ''
			});
			if (mine !== asked) return;
			articles = more ? [...articles, ...page.items] : page.items;
			next = page.next ?? '';
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
		loaded = true;
		loading = false;
	}

	$effect(() => {
		void [search, hidden];
		untrack(() => void load(false));
	});
	$effect(() => {
		const info = company.info;
		if (info && !untrack(() => invoicing))
			void loadInvoicing(info).then(
				(read) => (invoicing = read),
				(error) => (failure = describeFailure(error).message)
			);
	});

	const vatTitle = (code: string) =>
		invoicing?.rules.sales.find((sale) => sale.code === code)?.title ?? code;

	async function remove(article: Article) {
		await removeArticle(params.company, article);
		toast.success(p.removed(article.name));
		await load(false);
	}

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['articles'],
		() => load(false)
	);
</script>

<svelte:head><title>{a.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<div class="flex flex-wrap items-center justify-between gap-2">
		<h1 class="text-xl font-semibold">{a.title}</h1>
		{#if mayWrite && invoicing}
			<Button onclick={() => dialog?.openWith(null)}>
				<PlusIcon aria-hidden="true" />
				{a.add}
			</Button>
		{/if}
	</div>

	<search class="flex flex-wrap items-end gap-4">
		<form
			class="flex flex-col gap-1.5"
			onsubmit={(event) => {
				event.preventDefault();
				search = typing.trim();
			}}
		>
			<Label for="article-search">{p.search}</Label>
			<Input
				id="article-search"
				type="search"
				class="w-64"
				autocomplete="off"
				spellcheck="false"
				placeholder={a.searchPlaceholder}
				bind:value={typing}
				onchange={() => (search = typing.trim())}
			/>
		</form>
		<label class="flex h-8 items-center gap-2 text-sm">
			<input type="checkbox" class="size-4" bind:checked={hidden} />
			{p.showHidden}
		</label>
		<p class="ml-auto text-sm text-muted-foreground" aria-live="polite">
			{loaded ? p.shown(articles.length) : ''}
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
	{:else if articles.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">{search ? p.noMatch : a.empty}</p>
	{:else if articles.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="articles-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="articles-caption" class="sr-only">{a.title}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-24">{p.number}</Table.Head>
						<Table.Head scope="col">{t.common.name}</Table.Head>
						<Table.Head scope="col" class="w-24">{a.kind}</Table.Head>
						<Table.Head scope="col" class="amount w-32">{a.price}</Table.Head>
						<Table.Head scope="col" class="w-20">{a.unit}</Table.Head>
						<Table.Head scope="col" class="w-24">{a.vat}</Table.Head>
						{#if mayWrite}
							<Table.Head scope="col" class="w-12">
								<span class="sr-only">{t.accounts.actions}</span>
							</Table.Head>
						{/if}
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each articles as article (article.id)}
						<Table.Row>
							<Table.Cell class="font-mono">{article.number}</Table.Cell>
							<Table.Cell>
								{#if mayWrite}
									<button
										type="button"
										class="text-left underline-offset-4 hover:text-primary hover:underline"
										disabled={!invoicing}
										onclick={() => dialog?.openWith(article)}
									>
										{article.name}
									</button>
								{:else}
									{article.name}
								{/if}
								{#if article.hidden}
									<Badge variant="outline" class="ml-2">{t.accounts.hiddenBadge}</Badge>
								{/if}
							</Table.Cell>
							<Table.Cell>{a.kinds[article.kind]}</Table.Cell>
							<Table.Cell class="amount">
								{article.price ? formatApi(article.price, { language: i18n.language }) : ''}
							</Table.Cell>
							<Table.Cell>{article.unit ?? ''}</Table.Cell>
							<Table.Cell>{vatTitle(article.vat)}</Table.Cell>
							{#if mayWrite}
								<Table.Cell class="py-0">
									<Button
										variant="ghost"
										size="icon-sm"
										aria-label={p.remove(article.name)}
										onclick={() => removing?.ask(article)}
									>
										<Trash2Icon aria-hidden="true" />
									</Button>
								</Table.Cell>
							{/if}
						</Table.Row>
					{/each}
				</Table.Body>
			</Table.Root>
		</div>
		{#if next}
			<div>
				<Button variant="outline" disabled={loading} onclick={() => load(true)}>
					{p.fetchMore}
				</Button>
			</div>
		{/if}
	{/if}
</div>

{#if invoicing}
	<ArticleDialog
		bind:this={dialog}
		companyId={params.company}
		{invoicing}
		onsaved={() => load(false)}
		onconflict={() => load(false)}
	/>
{/if}

<ConfirmDialog
	bind:this={removing}
	title={(article: Article) => p.removeTitle(article.name)}
	body={a.removeBody}
	action={t.common.remove}
	destructive
	confirmed={remove}
	onconflict={() => load(false)}
/>
