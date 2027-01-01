<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The invoices that have not been paid in time, those that are the latest
first, and what the customers have been told. A reminder is made from here,
and sent.
-->
<script lang="ts">
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import LetterSender from '#lib/components/app/letter-sender.svelte';
	import ReminderDialog from '#lib/components/app/reminder-dialog.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Table from '#lib/components/ui/table/index.js';
	import { company } from '#lib/company.svelte.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow } from '#lib/live/live.svelte.js';
	import { daysLate } from '#lib/invoices/reminder.js';
	import { formatApi } from '#lib/money.js';
	import type { PageProps } from './$types';

	type Row = Schemas['InvoiceRow'];
	type Invoice = Schemas['Invoice'];
	type Reminder = Schemas['Reminder'];

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const r = $derived(v.reminders);
	const mayIssue = $derived(company.can('invoices.issue'));
	const own = $derived(company.info?.currency ?? '');
	const now = today();

	let rows = $state.raw<Row[]>([]);
	let loaded = $state(false);
	let failure = $state('');

	async function load() {
		try {
			// All of them: one that is not shown is not reminded of.
			const all: Row[] = [];
			let after = '';
			do {
				const page = await unwrap(
					api.GET('/companies/{company}/invoices', {
						params: {
							path: { company: params.company },
							query: { overdue: true, limit: 200, ...(after ? { after } : {}) }
						}
					})
				);
				all.push(...page.items.filter((row) => !row.credit));
				after = page.next ?? '';
			} while (after);
			rows = all.sort((a, b) => (a.due ?? '').localeCompare(b.due ?? ''));
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
		loaded = true;
	}
	$effect(() => {
		void params.company;
		untrack(() => void load());
	});

	let dialog = $state<{ openWith: (invoice: { id: string; number?: string }) => void }>();
	let sender = $state<{ send: (invoice: Invoice, reminder?: Reminder) => Promise<void> }>();

	async function made(reminder: Reminder, send: boolean) {
		await load();
		if (!send) return;
		try {
			const invoice = await unwrap(
				api.GET('/companies/{company}/invoices/{invoice}', {
					params: { path: { company: params.company, invoice: reminder.invoice } }
				})
			);
			await sender?.send(invoice, reminder);
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	/* Read again when somebody else has changed what it shows. */
	follow(
		() => ['invoices', 'payments'],
		() => load()
	);
</script>

<svelte:head><title>{r.many} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{r.many}</h1>
	<p class="max-w-prose text-sm text-muted-foreground">{r.listHelp}</p>

	{#if failure}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if !loaded}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else if rows.length === 0 && !failure}
		<p class="text-sm text-muted-foreground">{r.none}</p>
	{:else if rows.length > 0}
		<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
		<div
			class="relative overflow-x-auto rounded-lg border"
			role="region"
			aria-labelledby="reminders-caption"
			tabindex="0"
		>
			<Table.Root>
				<Table.Caption id="reminders-caption" class="sr-only">{r.caption}</Table.Caption>
				<Table.Header>
					<Table.Row>
						<Table.Head scope="col" class="w-32">{v.number}</Table.Head>
						<Table.Head scope="col">{v.customer}</Table.Head>
						<Table.Head scope="col" class="w-28">{v.due}</Table.Head>
						<Table.Head scope="col" class="amount w-24">{r.daysLate}</Table.Head>
						<Table.Head scope="col" class="amount w-36">{v.list.open}</Table.Head>
						<Table.Head scope="col" class="w-44">{r.last}</Table.Head>
						{#if mayIssue}
							<Table.Head scope="col" class="w-32">
								<span class="sr-only">{t.accounts.actions}</span>
							</Table.Head>
						{/if}
					</Table.Row>
				</Table.Header>
				<Table.Body>
					{#each rows as row (row.id)}
						<Table.Row>
							<Table.Cell class="font-mono">
								<a
									class="underline-offset-4 hover:text-primary hover:underline"
									href={resolve('/c/[company]/invoices/[invoice]', {
										company: params.company,
										invoice: row.id
									})}
								>
									{row.number}
								</a>
							</Table.Cell>
							<Table.Cell class="whitespace-normal">{row.name ?? '–'}</Table.Cell>
							<Table.Cell class="font-mono">{row.due ?? ''}</Table.Cell>
							<Table.Cell class="amount">{row.due ? daysLate(row.due, now) : ''}</Table.Cell>
							<Table.Cell class="amount">
								{formatApi(row.open ?? '0', { language: i18n.language })}
								{row.currency !== own ? row.currency : ''}
							</Table.Cell>
							<Table.Cell>
								{#if row.reminders > 0}
									<span class="font-mono">{row.reminded ?? ''}</span>
									({r.count(row.reminders)})
								{:else}
									<span class="text-muted-foreground">{r.never}</span>
								{/if}
							</Table.Cell>
							{#if mayIssue}
								<Table.Cell class="py-0">
									<Button
										variant="ghost"
										size="sm"
										onclick={() => dialog?.openWith({ id: row.id, number: row.number })}
									>
										{r.remind}
										<span class="sr-only">{row.number}</span>
									</Button>
								</Table.Cell>
							{/if}
						</Table.Row>
					{/each}
				</Table.Body>
			</Table.Root>
		</div>
	{/if}
</div>

{#if mayIssue}
	<ReminderDialog bind:this={dialog} companyId={params.company} onmade={made} />
	<LetterSender bind:this={sender} companyId={params.company} onsent={load} />
{/if}
