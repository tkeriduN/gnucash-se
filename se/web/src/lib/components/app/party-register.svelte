<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The customers or the suppliers: searched, added, changed, hidden, and
removed as long as nothing goes with them.
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from './list-changed.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import { listParties, removeParty, type Party, type PartyKind } from '#lib/invoices/registers.js';
	import { loadBooks, type Books } from '#lib/vouchers/books.js';
	import ConfirmDialog from './confirm-dialog.svelte';
	import PartyDialog from './party-dialog.svelte';

	let { companyId, kind }: { companyId: string; kind: PartyKind } = $props();

	const t = $derived(i18n.t);
	const p = $derived(t.parties);
	const k = $derived(p[kind]);
	const mayWrite = $derived(company.can('invoices.write'));

	let books = $state<Books | null>(null);
	let parties = $state<Party[]>([]);
	let next = $state('');
	let loaded = $state(false);
	let loading = $state(false);
	let failure = $state('');
	let typing = $state('');
	let search = $state('');
	let hidden = $state(false);
	let dialog = $state<{ openWith: (party: Party | null) => void }>();
	let asked = 0;

	async function load(more: boolean) {
		paged.reading(more);
		if (more && loading) return;
		const mine = ++asked;
		loading = true;
		try {
			const page = await listParties(companyId, kind, {
				text: search,
				hidden,
				limit: 100,
				after: more ? next : ''
			});
			if (mine !== asked) return;
			parties = more ? [...parties, ...page.items] : page.items;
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
		void [search, hidden, kind];
		untrack(() => void load(false));
	});
	$effect(() => {
		const info = company.info;
		if (info && !untrack(() => books))
			void loadBooks(info).then(
				(read) => (books = read),
				() => {}
			);
	});

	let removing = $state<{ ask: (party: Party) => void }>();
	async function remove(party: Party) {
		await removeParty(companyId, kind, party);
		toast.success(p.removed(party.name));
		await load(false);
	}

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => [kind === 'customer' ? 'customers' : 'suppliers'],
		() => load(false)
	);
</script>

<svelte:head><title>{k.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<div class="flex flex-wrap items-center justify-between gap-2">
		<h1 class="text-xl font-semibold">{k.title}</h1>
		{#if mayWrite && books}
			<Button onclick={() => dialog?.openWith(null)}>
				<PlusIcon aria-hidden="true" />
				{k.add}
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
			<Label for="party-search">{p.search}</Label>
			<Input
				id="party-search"
				type="search"
				class="w-64"
				autocomplete="off"
				spellcheck="false"
				placeholder={p.searchPlaceholder}
				bind:value={typing}
				onchange={() => (search = typing.trim())}
			/>
		</form>
		<label class="flex h-8 items-center gap-2 text-sm">
			<input type="checkbox" class="size-4" bind:checked={hidden} />
			{p.showHidden}
		</label>
		<p class="ml-auto text-sm text-muted-foreground" aria-live="polite">
			{loaded ? p.shown(parties.length) : ''}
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
	{:else if parties.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">{search ? p.noMatch : k.empty}</p>
	{:else if parties.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="parties-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="parties-caption" class="sr-only">{k.title}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-24">{p.number}</Table.Head>
						<Table.Head scope="col">{p.name}</Table.Head>
						<Table.Head scope="col" class="w-40">{p.organisationNumber}</Table.Head>
						<Table.Head scope="col" class="w-40">{p.city}</Table.Head>
						<Table.Head scope="col">{p.email}</Table.Head>
						{#if mayWrite}
							<Table.Head scope="col" class="w-12">
								<span class="sr-only">{t.accounts.actions}</span>
							</Table.Head>
						{/if}
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each parties as party (party.id)}
						<Table.Row>
							<Table.Cell class="font-mono">{party.number}</Table.Cell>
							<Table.Cell>
								{#if mayWrite}
									<button
										type="button"
										class="text-left underline-offset-4 hover:text-primary hover:underline"
										disabled={!books}
										onclick={() => dialog?.openWith(party)}
									>
										{party.name}
									</button>
								{:else}
									{party.name}
								{/if}
								{#if party.hidden}
									<Badge variant="outline" class="ml-2">{t.accounts.hiddenBadge}</Badge>
								{/if}
								{#each party.remarks as remark (remark)}
									<span class="block text-xs text-muted-foreground">
										{p.remarks[remark as keyof typeof p.remarks] ?? ''}
									</span>
								{/each}
							</Table.Cell>
							<Table.Cell class="font-mono">
								<!-- The number of a person is for the dialog, and not for a list. -->
								{party.person ? p.privatePerson : (party.organisation_number ?? '')}
							</Table.Cell>
							<Table.Cell>{party.address.city ?? ''}</Table.Cell>
							<Table.Cell>{party.email ?? ''}</Table.Cell>
							{#if mayWrite}
								<Table.Cell class="py-0">
									{#if !party.in_use}
										<Button
											variant="ghost"
											size="icon-sm"
											aria-label={p.remove(party.name)}
											onclick={() => removing?.ask(party)}
										>
											<Trash2Icon aria-hidden="true" />
										</Button>
									{/if}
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

{#if books}
	<PartyDialog
		bind:this={dialog}
		{companyId}
		{kind}
		accounts={books.context.accounts}
		onsaved={() => load(false)}
		onconflict={() => load(false)}
	/>
{/if}

<ConfirmDialog
	bind:this={removing}
	title={(party: Party) => p.removeTitle(party.name)}
	body={k.removeBody}
	action={t.common.remove}
	destructive
	confirmed={remove}
	onconflict={() => load(false)}
/>
