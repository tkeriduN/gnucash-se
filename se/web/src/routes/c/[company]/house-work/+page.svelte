<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

ROT and RUT: what can be asked for of the tax agency, by kind and by the
year that the customers paid, and what has been asked for. Nothing is sent
from here: the file is handed in at the agency by somebody signed in there.
-->
<script lang="ts">
	import FileDownIcon from '@lucide/svelte/icons/file-down';
	import { SvelteSet } from 'svelte/reactivity';
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import AgencyPaymentDialog from '#lib/components/app/agency-payment-dialog.svelte';
	import ClaimDialog from '#lib/components/app/claim-dialog.svelte';
	import ConfirmDialog from '#lib/components/app/confirm-dialog.svelte';
	import TextField from '#lib/components/app/text-field.svelte';
	import UndoPaymentDialog from '#lib/components/app/undo-payment-dialog.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { loadInvoicing, type Invoicing } from '#lib/invoices/books.js';
	import { claimFile, claimGroups, lastDay, type ClaimGroup } from '#lib/invoices/house-work.js';
	import { formatAmount, formatApi, fromApi, sum } from '#lib/money.js';
	import type { PageProps } from './$types';

	type Claim = Schemas['HouseWorkClaimRow'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const h = $derived(t.houseWork);
	const v = $derived(t.invoices);
	const mayIssue = $derived(company.can('invoices.issue'));
	const kinds = { rot: 'ROT', rut: 'RUT' };
	const show = (text: string) => formatApi(text, { language: i18n.language });

	let groups = $state.raw<ClaimGroup[]>([]);
	let claims = $state.raw<Claim[]>([]);
	let invoicing = $state.raw<Invoicing | null>(null);
	let loaded = $state(false);
	let failure = $state('');
	/** Those that are not to be in the request, and what is told of the
	 *  others: by the group and the invoice. */
	const left = new SvelteSet<string>();
	const subcontracted = new SvelteSet<string>();
	const hired = new SvelteSet<string>();
	let names = $state<Record<string, string>>({});
	let wrong = $state({ group: '', message: '' });
	let making = $state(false);
	let deciding = $state<{ decide: (claim: Claim) => Promise<void> }>();
	let showing = $state<{ openWith: (claim: Claim) => Promise<void> }>();
	let removing = $state<{ ask: (claim: Claim) => void }>();
	let undoing = $state<{ ask: (id: string) => void }>();

	async function load() {
		const path = { params: { path: { company: params.company } } };
		try {
			const [claimable, made] = await Promise.all([
				unwrap(api.GET('/companies/{company}/house-work', path)),
				unwrap(api.GET('/companies/{company}/house-work/claims', path))
			]);
			groups = claimGroups(claimable);
			claims = made.claims;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
		loaded = true;
	}

	$effect(() => {
		const info = company.info;
		if (!info) return;
		untrack(() => {
			void load();
			if (company.can('invoices.issue'))
				void loadInvoicing(info).then(
					(context) => (invoicing = context),
					(error) => (failure = describeFailure(error).message)
				);
		});
	});

	const id = (group: ClaimGroup, invoice: string) => `${group.key} ${invoice}`;
	const picked = (group: ClaimGroup) =>
		group.rows.filter((row) => !left.has(id(group, row.invoice)));
	const amount = (rows: ClaimGroup['rows']) =>
		formatAmount(sum(rows.map((row) => fromApi(row.amount))), { language: i18n.language });
	function toggle(set: SvelteSet<string>, key: string, on: boolean) {
		if (on) set.add(key);
		else set.delete(key);
	}

	async function make(group: ClaimGroup) {
		if (making) return;
		making = true;
		wrong = { group: '', message: '' };
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/house-work/claims', {
					params: {
						path: { company: params.company },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: {
						kind: group.kind,
						year: group.year,
						name: names[group.key]?.trim() || undefined,
						invoices: picked(group).map((row) => ({
							invoice: row.invoice,
							subcontractor: subcontracted.has(id(group, row.invoice)) || undefined,
							staffing: hired.has(id(group, row.invoice)) || undefined
						}))
					}
				})
			);
			toast.success(h.made(made.name));
			names[group.key] = '';
			await load();
			await tick();
			document.getElementById(`claim-file-${made.id}`)?.focus();
		} catch (error) {
			wrong = { group: group.key, message: describeFailure(error).message };
		} finally {
			making = false;
		}
	}

	async function remove(claim: Claim) {
		const path = { company: params.company, claim: claim.id };
		const now = await unwrap(
			api.GET('/companies/{company}/house-work/claims/{claim}', { params: { path } })
		);
		await unwrap(
			api.DELETE('/companies/{company}/house-work/claims/{claim}', {
				params: { path, header: { 'If-Match': `"${now.etag}"` } }
			})
		);
		toast.success(h.removed);
		await load();
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['house-work', 'invoices', 'payments'],
		() => load()
	);
</script>

<svelte:head><title>{h.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-6">
	<div class="flex flex-col gap-2">
		<h1 class="text-xl font-semibold">{h.title}</h1>
		<p class="max-w-prose text-sm text-muted-foreground">{h.pageHelp}</p>
	</div>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<section class="flex flex-col gap-4" aria-labelledby="claimable-title">
			<h2 id="claimable-title" class="text-lg font-medium">{h.claimable}</h2>
			{#each groups as group (group.key)}
				{@const of = `${kinds[group.kind]} ${group.year}`}
				<form
					class="flex flex-col gap-3"
					novalidate
					aria-label={of}
					onsubmit={(event) => {
						event.preventDefault();
						void make(group);
					}}
				>
					<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
					<div
						class="relative overflow-x-auto rounded-lg border"
						role="region"
						aria-labelledby="claimable-{group.key}"
						tabindex="0"
					>
						<Table.Root>
							<Table.Caption
								id="claimable-{group.key}"
								class="mt-0 caption-top px-2 py-2 text-left text-sm"
							>
								<span class="font-medium text-foreground">
									{h.paidIn(kinds[group.kind], group.year)}
								</span>
								<span class={today() > lastDay(group.year) ? 'text-destructive' : ''}>
									{today() > lastDay(group.year)
										? h.tooLate(lastDay(group.year))
										: h.noLater(lastDay(group.year))}
								</span>
							</Table.Caption>
							<Table.Header>
								<Table.Row>
									{#if mayIssue}
										<Table.Head scope="col" class="w-9">
											<span class="sr-only">{t.payments.choose}</span>
										</Table.Head>
									{/if}
									<Table.Head scope="col">{v.number}</Table.Head>
									<Table.Head scope="col">{v.customer}</Table.Head>
									<Table.Head scope="col" class="w-28">{h.paidOn}</Table.Head>
									{#if mayIssue}
										<Table.Head scope="col" class="w-36">{h.othersWorked}</Table.Head>
									{/if}
									<Table.Head scope="col" class="amount w-36">{h.toAskFor}</Table.Head>
								</Table.Row>
							</Table.Header>
							<Table.Body>
								{#each group.rows as row (row.invoice)}
									{@const key = id(group, row.invoice)}
									<Table.Row>
										{#if mayIssue}
											<Table.Cell class="align-top">
												<input
													type="checkbox"
													class="size-4 align-middle"
													aria-label={t.payments.chooseOne(row.number)}
													checked={!left.has(key)}
													onchange={(event) => toggle(left, key, !event.currentTarget.checked)}
												/>
											</Table.Cell>
										{/if}
										<Table.Cell class="align-top">
											<a
												class="font-mono underline-offset-4 hover:underline"
												href={resolve('/c/[company]/invoices/[invoice]', {
													company: params.company,
													invoice: row.invoice
												})}
											>
												{row.number}
											</a>
										</Table.Cell>
										<Table.Cell class="align-top whitespace-normal">
											{row.name}
											{#if row.buyers > 1}
												<span class="text-muted-foreground">{h.buyerCount(row.buyers)}</span>
											{/if}
										</Table.Cell>
										<Table.Cell class="align-top font-mono">{row.paid_on}</Table.Cell>
										{#if mayIssue}
											<Table.Cell class="align-top text-xs">
												<label class="flex items-center gap-2">
													<input
														type="checkbox"
														class="size-4"
														checked={subcontracted.has(key)}
														onchange={(event) =>
															toggle(subcontracted, key, event.currentTarget.checked)}
													/>
													{h.subcontractor}<span class="sr-only">, {row.number}</span>
												</label>
												<label class="mt-2 flex items-center gap-2">
													<input
														type="checkbox"
														class="size-4"
														checked={hired.has(key)}
														onchange={(event) => toggle(hired, key, event.currentTarget.checked)}
													/>
													{h.staffing}<span class="sr-only">, {row.number}</span>
												</label>
											</Table.Cell>
										{/if}
										<Table.Cell class="amount align-top">{show(row.amount)}</Table.Cell>
									</Table.Row>
								{/each}
							</Table.Body>
						</Table.Root>
					</div>
					{#if wrong.group === group.key}
						<Alert.Root variant="destructive" role="alert">
							<Alert.Description>{wrong.message}</Alert.Description>
						</Alert.Root>
					{/if}
					{#if mayIssue}
						<div class="flex flex-wrap items-end justify-end gap-4">
							<TextField
								id="claim-name-{group.key}"
								class="w-52"
								label={h.claimName}
								maxlength={16}
								placeholder="{kinds[group.kind]} {today()}"
								bind:value={
									() => names[group.key] ?? '',
									(value) => {
										names[group.key] = value;
									}
								}
							/>
							<Button type="submit" disabled={making || picked(group).length === 0}>
								{h.makeClaim(amount(picked(group)))}
							</Button>
						</div>
					{/if}
				</form>
			{:else}
				<p class="text-sm text-muted-foreground">{h.nothingClaimable}</p>
			{/each}
		</section>

		<section class="flex flex-col gap-3" aria-labelledby="claims-title">
			<h2 id="claims-title" class="text-lg font-medium">{h.claims}</h2>
			{#if claims.length === 0}
				<p class="text-sm text-muted-foreground">{h.noClaims}</p>
			{:else}
				<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
				<div
					class="relative overflow-x-auto rounded-lg border"
					role="region"
					aria-labelledby="claims-title"
					tabindex="0"
				>
					<Table.Root>
						<Table.Header>
							<Table.Row>
								<Table.Head scope="col">{h.claimName}</Table.Head>
								<Table.Head scope="col" class="w-24">{h.paidYear}</Table.Head>
								<Table.Head scope="col" class="amount w-24">{h.buyersShort}</Table.Head>
								<Table.Head scope="col" class="amount w-32">{h.claimed}</Table.Head>
								<Table.Head scope="col" class="amount w-32">{h.received}</Table.Head>
								<Table.Head scope="col">{v.list.state}</Table.Head>
								{#if mayIssue}
									<Table.Head scope="col">
										<span class="sr-only">{t.accounts.actions}</span>
									</Table.Head>
								{/if}
							</Table.Row>
						</Table.Header>
						<Table.Body>
							{#each claims as claim (claim.id)}
								<Table.Row>
									<Table.Cell>
										<button
											type="button"
											class="underline underline-offset-4"
											onclick={() => showing?.openWith(claim)}
										>
											{claim.name}
										</button>
									</Table.Cell>
									<Table.Cell class="font-mono">{claim.year}</Table.Cell>
									<Table.Cell class="amount">{claim.buyers}</Table.Cell>
									<Table.Cell class="amount">{show(claim.amount)}</Table.Cell>
									<Table.Cell class="amount">
										{claim.received === undefined ? '' : show(claim.received)}
									</Table.Cell>
									<Table.Cell>
										<Badge variant={claim.state === 'decided' ? 'secondary' : 'outline'}>
											{h.states[claim.state]}
										</Badge>
									</Table.Cell>
									{#if mayIssue}
										<Table.Cell class="py-1">
											<div class="flex flex-wrap justify-end gap-1">
												<Button
													id="claim-file-{claim.id}"
													variant="ghost"
													size="sm"
													href={claimFile(params.company, claim.id)}
													download
												>
													<FileDownIcon aria-hidden="true" />
													{h.file}<span class="sr-only"> {claim.name}</span>
												</Button>
												{#if claim.state === 'made'}
													<Button
														variant="ghost"
														size="sm"
														disabled={!invoicing}
														onclick={() => deciding?.decide(claim)}
													>
														{h.enterDecision}<span class="sr-only"> {claim.name}</span>
													</Button>
													<Button variant="ghost" size="sm" onclick={() => removing?.ask(claim)}>
														{t.common.remove}<span class="sr-only"> {claim.name}</span>
													</Button>
												{:else if claim.payment}
													{@const payment = claim.payment}
													<Button variant="ghost" size="sm" onclick={() => undoing?.ask(payment)}>
														{h.undoDecision}<span class="sr-only"> {claim.name}</span>
													</Button>
												{/if}
											</div>
										</Table.Cell>
									{/if}
								</Table.Row>
							{/each}
						</Table.Body>
					</Table.Root>
				</div>
			{/if}
		</section>
	{/if}
</div>

<ClaimDialog bind:this={showing} companyId={params.company} />
{#if invoicing}
	<AgencyPaymentDialog bind:this={deciding} companyId={params.company} {invoicing} onsaved={load} />
{/if}
<UndoPaymentDialog bind:this={undoing} companyId={params.company} onundone={load} />
<ConfirmDialog
	bind:this={removing}
	title={(claim: Claim) => t.parties.removeTitle(claim.name)}
	body={h.removeBody}
	action={t.common.remove}
	destructive
	confirmed={remove}
	onconflict={load}
/>
