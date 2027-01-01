<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What has settled the invoices, the latest first. Each can be taken back.
-->
<script lang="ts">
	import Undo2Icon from '@lucide/svelte/icons/undo-2';
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import ListChanged from '#lib/components/app/list-changed.svelte';
	import DateField from '#lib/components/app/date-field.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import RegisterCombobox from '#lib/components/app/register-combobox.svelte';
	import UndoPaymentDialog from '#lib/components/app/undo-payment-dialog.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { followPaged } from '#lib/live/live.svelte.js';
	import {
		listParties,
		partyChoice,
		type Choice,
		type PartyKind
	} from '#lib/invoices/registers.js';
	import { agencyPaid } from '#lib/invoices/house-work.js';
	import { formatApi } from '#lib/money.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const y = $derived(t.payments);
	const mayIssue = $derived(company.can('invoices.issue'));
	const own = $derived(company.info?.currency ?? '');

	let payments = $state<Schemas['Payment'][]>([]);
	let next = $state('');
	let loaded = $state(false);
	let loading = $state(false);
	let failure = $state('');
	let from = $state('');
	let to = $state('');
	/* What was typed until it is a date is not asked for. */
	let asking = $state({ from: '', to: '' });
	let of = $state<'' | PartyKind>('');
	/** Whose are searched for when one party is asked for. */
	const kind = $derived<PartyKind>(of || 'customer');
	let party = $state('');
	let chosen = $state<Choice | null>(null);
	let undoing = $state<{ ask: (id: string) => void }>();
	let asked = 0;

	async function load(more: boolean) {
		paged.reading(more);
		if (more && loading) return;
		const mine = ++asked;
		loading = true;
		try {
			const read = await unwrap(
				api.GET('/companies/{company}/payments', {
					params: {
						path: { company: params.company },
						query: {
							limit: 50,
							...(asking.from ? { from: asking.from } : {}),
							...(asking.to ? { to: asking.to } : {}),
							...(of ? { of: `${of}s` as const } : {}),
							...(party ? { [kind]: party } : {}),
							...(more && next ? { after: next } : {})
						}
					}
				})
			);
			if (mine !== asked) return;
			payments = more ? [...payments, ...read.items] : read.items;
			next = read.next ?? '';
			failure = '';
		} catch (error) {
			if (mine !== asked) return;
			failure = describeFailure(error).message;
		}
		loaded = true;
		loading = false;
	}

	$effect(() => {
		void [asking.from, asking.to, of, party, params.company];
		untrack(() => void load(false));
	});

	const show = (text: string, currency: string) =>
		formatApi(text, { language: i18n.language }) + (currency !== own ? `\u00a0${currency}` : '');

	/* Read again when somebody else has changed what it shows. */
	const paged = followPaged(
		() => ['payments'],
		() => load(false)
	);
</script>

<svelte:head><title>{y.title} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{y.title}</h1>

	<search class="flex flex-wrap items-end gap-3">
		<DateField
			id="payments-from"
			class="w-32"
			label={t.vouchers.list.from}
			bind:value={from}
			onsettled={(value: string) => (asking.from = value)}
		/>
		<DateField
			id="payments-to"
			class="w-32"
			label={t.vouchers.list.to}
			bind:value={to}
			onsettled={(value: string) => (asking.to = value)}
		/>
		<div class="flex flex-col gap-1.5">
			<Label for="payments-of">{t.invoices.list.show}</Label>
			<NativeSelect
				id="payments-of"
				class="w-44"
				value={of}
				onchange={(event: Event & { currentTarget: HTMLSelectElement }) => {
					of = event.currentTarget.value as '' | PartyKind;
					party = '';
					chosen = null;
				}}
			>
				<option value="">{y.ofAll}</option>
				<option value="customer">{y.customer.of}</option>
				<option value="supplier">{y.supplier.of}</option>
			</NativeSelect>
		</div>
		{#if of}
			<div class="flex w-64 flex-col gap-1.5">
				<Label id="payments-party-label" for="payments-party">{y[of].party}</Label>
				<RegisterCombobox
					id="payments-party"
					labelledby="payments-party-label"
					emptyText={t.parties.noMatch}
					{chosen}
					bind:value={party}
					search={async (text: string) =>
						(await listParties(params.company, kind, { text, hidden: true, limit: 30 })).items.map(
							partyChoice
						)}
					onchosen={(choice: Choice | null) => (chosen = choice)}
				/>
			</div>
		{/if}
		<p class="ml-auto text-sm text-muted-foreground" aria-live="polite">
			{loaded ? t.parties.shown(payments.length) : ''}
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
	{:else if payments.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">
			{of || asking.from || asking.to ? t.parties.noMatch : y.empty}
		</p>
	{:else if payments.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="payments-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="payments-caption" class="sr-only">{y.title}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-28">{t.common.date}</Table.Head>
						<Table.Head scope="col" class="w-44">{y.type}</Table.Head>
						<Table.Head scope="col">{y.party}</Table.Head>
						<Table.Head scope="col">{y.invoices}</Table.Head>
						<Table.Head scope="col" class="w-28">{t.invoices.voucher}</Table.Head>
						<Table.Head scope="col" class="amount w-36">{t.common.amount}</Table.Head>
						{#if mayIssue}
							<Table.Head scope="col" class="w-12">
								<span class="sr-only">{t.accounts.actions}</span>
							</Table.Head>
						{/if}
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each payments as payment (payment.id)}
						<Table.Row>
							<Table.Cell class="align-top font-mono">{payment.date}</Table.Cell>
							<Table.Cell class="align-top">
								{payment.type === 'payment'
									? y[payment.supplier ? 'supplier' : 'customer'].payment
									: y.types[payment.type]}
								{#if payment.undone_by}
									<Badge variant="outline" class="ml-1">{y.undoneBadge}</Badge>
								{/if}
								{#if payment.note}
									<span class="block text-xs whitespace-normal text-muted-foreground">
										{payment.note}
									</span>
								{/if}
							</Table.Cell>
							<Table.Cell class="align-top">{payment.name ?? ''}</Table.Cell>
							<Table.Cell class="align-top">
								<ul>
									{#each payment.parts as part (part.invoice)}
										<li>
											<a
												class="font-mono underline-offset-4 hover:underline"
												href={resolve(
													payment.supplier
														? '/c/[company]/supplier-invoices/[invoice]'
														: '/c/[company]/invoices/[invoice]',
													{ company: params.company, invoice: part.invoice }
												)}
											>
												{part.number}
											</a>
											<span class="text-muted-foreground">
												{show(
													part.state === undefined ? part.amount : agencyPaid(part),
													part.currency
												)}
											</span>
										</li>
									{/each}
								</ul>
							</Table.Cell>
							<Table.Cell class="align-top">
								{#if payment.voucher}
									<a
										class="underline-offset-4 hover:underline"
										href={resolve('/c/[company]/vouchers/[voucher]', {
											company: params.company,
											voucher: payment.voucher
										})}
										aria-label={t.vouchers.list.open(
											payment.voucher_label ?? `${t.vouchers.draft} ${payment.date}`
										)}
									>
										{payment.voucher_label ?? t.vouchers.draft}
									</a>
								{/if}
							</Table.Cell>
							<Table.Cell class="amount align-top">
								{payment.amount ? show(payment.amount, own) : ''}
							</Table.Cell>
							{#if mayIssue}
								<Table.Cell class="py-0 align-top">
									{#if payment.type !== 'undone' && !payment.undone_by}
										<Button
											variant="ghost"
											size="icon-sm"
											aria-label={y.undoOne(
												payment.date,
												payment.parts.map((part) => part.number).join(', ')
											)}
											onclick={() => undoing?.ask(payment.id)}
										>
											<Undo2Icon aria-hidden="true" />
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
					{t.parties.fetchMore}
				</Button>
			</div>
		{/if}
	{/if}
</div>

<UndoPaymentDialog bind:this={undoing} companyId={params.company} onundone={() => load(false)} />
