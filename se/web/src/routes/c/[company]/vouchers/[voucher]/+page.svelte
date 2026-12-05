<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

One voucher. One that is not posted is changed or removed here; a posted
one is shown as it stands, since it can only be corrected.
-->
<script lang="ts">
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { toast } from 'svelte-sonner';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import VoucherEditor from '#lib/components/app/voucher-editor.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatAmount, fromApi, zero } from '#lib/money.js';
	import { session } from '#lib/session.svelte.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import { emptyDraft, fromVoucher, type Draft } from '#lib/vouchers/draft.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.vouchers);
	const list = $derived(resolve('/c/[company]/vouchers', { company: params.company }));
	const mayWrite = $derived(session.can('vouchers.write'));

	let voucher = $state<Schemas['Voucher'] | null>(null);
	let books = $state<Books | null>(null);
	let draft = $state<Draft>(emptyDraft('', ''));
	let failure = $state('');
	let loadedFor = '';

	const show = (amount: bigint) => formatAmount(amount, { language: i18n.language });
	const title = $derived(
		voucher?.posted ? v.viewTitle(voucher.voucher ?? '') : mayWrite ? v.editTitle : v.viewTitle('')
	);

	async function load(id: string) {
		if (!company.info) return;
		try {
			const [read, loaded] = await Promise.all([
				unwrap(
					api.GET('/companies/{company}/vouchers/{voucher}', {
						params: { path: { company: params.company, voucher: id } }
					})
				),
				loadBooks(company.info)
			]);
			draft = fromVoucher(read);
			books = loaded;
			voucher = read;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	$effect(() => {
		if (company.info && loadedFor !== params.voucher) {
			loadedFor = params.voucher;
			void load(params.voucher);
		}
	});

	async function saved() {
		toast.success(v.changed);
		await goto(list);
	}

	let removeOpen = $state(false);
	let removeFailure = $state('');
	let removing = $state(false);

	async function remove() {
		if (!voucher || removing) return;
		removing = true;
		try {
			await unwrap(
				api.DELETE('/companies/{company}/vouchers/{voucher}', {
					params: {
						path: { company: params.company, voucher: voucher.id },
						header: { 'If-Match': `"${voucher.etag}"` }
					}
				})
			);
			toast.success(v.removed);
			await goto(list);
		} catch (error) {
			const problem = describeFailure(error);
			removeFailure = problem.message;
			// Someone else changed it first: show what is there now.
			if (problem.conflict) await load(voucher.id);
		} finally {
			removing = false;
		}
	}
</script>

<svelte:head><title>{title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<div class="flex flex-wrap items-center gap-3">
		<h1 class="text-xl font-semibold">{title}</h1>
		{#if voucher}
			<Badge variant={voucher.posted ? 'default' : 'secondary'}>
				{voucher.posted ? v.posted : v.draft}
			</Badge>
		{/if}
	</div>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved above -->
		<p>
			<a class="text-sm text-primary underline underline-offset-4" href={list}>{v.backToList}</a>
		</p>
	{:else if !voucher || !books}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if voucher.posted || !mayWrite}
		{#if voucher.posted}
			<p class="text-sm text-muted-foreground">{v.postedNote}</p>
		{/if}
		<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-1 text-sm">
			<dt class="text-muted-foreground">{v.date}</dt>
			<dd class="font-mono">{voucher.date}</dd>
			<dt class="text-muted-foreground">{v.series}</dt>
			<dd>{voucher.series}</dd>
			{#if voucher.text}
				<dt class="text-muted-foreground">{v.text}</dt>
				<dd>{voucher.text}</dd>
			{/if}
			{#if voucher.reason}
				<dt class="text-muted-foreground">{v.corrects}</dt>
				<dd>{voucher.reason}{voucher.signature ? ` (${voucher.signature})` : ''}</dd>
			{/if}
		</dl>
		<div class="overflow-x-auto rounded-lg border">
			<Table.Root>
				<Table.Caption class="sr-only">{v.linesCaption}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-24">{v.account}</Table.Head>
						<Table.Head scope="col">{v.accountName}</Table.Head>
						<Table.Head scope="col" class="amount w-36">{t.common.debit}</Table.Head>
						<Table.Head scope="col" class="amount w-36">{t.common.credit}</Table.Head>
						<Table.Head scope="col">{v.lineText}</Table.Head>
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each voucher.lines as line, index (index)}
						{@const amount = fromApi(line.amount)}
						<Table.Row>
							<Table.Cell class="font-mono">{line.account_number}</Table.Cell>
							<Table.Cell>{line.account_name}</Table.Cell>
							<Table.Cell class="amount">{amount > zero ? show(amount) : ''}</Table.Cell>
							<Table.Cell class="amount">{amount < zero ? show(-amount) : ''}</Table.Cell>
							<Table.Cell>{line.text ?? ''}</Table.Cell>
						</Table.Row>
					{/each}
				</Table.Body>
			</Table.Root>
		</div>
		<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- resolved above -->
		<p>
			<a class="text-sm text-primary underline underline-offset-4" href={list}>{v.backToList}</a>
		</p>
	{:else}
		<VoucherEditor
			companyId={params.company}
			bind:draft
			context={books.context}
			series={books.series}
			onsaved={saved}
		>
			{#snippet actions()}
				<Button
					type="button"
					variant="destructive"
					onclick={() => {
						removeFailure = '';
						removeOpen = true;
					}}
				>
					<Trash2Icon aria-hidden="true" />
					{v.remove}
				</Button>
			{/snippet}
		</VoucherEditor>
	{/if}
</div>

<Dialog.Root bind:open={removeOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{v.removeTitle}</Dialog.Title>
			<Dialog.Description>{v.removeBody}</Dialog.Description>
		</Dialog.Header>
		{#if removeFailure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{removeFailure}</Alert.Description>
			</Alert.Root>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (removeOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={removing} onclick={remove}>
				{t.common.remove}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
