<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

When an issued invoice was sent and to whom, and its reminders, each with
what can be done with it.
-->
<script lang="ts">
	import FileTextIcon from '@lucide/svelte/icons/file-text';
	import Trash2Icon from '@lucide/svelte/icons/trash-2';
	import { onDestroy } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { formatApi } from '#lib/money.js';
	import { PdfOpener } from '#lib/reports/opener.svelte.js';
	import { pdfUrl } from '#lib/reports/pdf.js';
	import ConfirmDialog from './confirm-dialog.svelte';

	type Invoice = Schemas['Invoice'];
	type Reminder = Schemas['Reminder'];

	let {
		companyId,
		invoice,
		onsend,
		onmark,
		onchanged
	}: {
		companyId: string;
		invoice: Invoice;
		onsend: (reminder: Reminder) => void;
		onmark: (reminder: Reminder) => void;
		onchanged: () => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.invoices.sending);
	const r = $derived(t.invoices.reminders);
	const mayIssue = $derived(company.can('invoices.issue'));
	const noPdf = $derived(company.server?.pdf === false);
	const last = $derived(invoice.reminders.at(-1)?.id);
	const ordinalOf = (id: string) => invoice.reminders.find((one) => one.id === id)?.ordinal;

	const pdf = new PdfOpener();
	onDestroy(() => pdf.dispose());

	let removing = $state<{ ask: (reminder: Reminder) => void }>();
	async function remove(reminder: Reminder) {
		await unwrap(
			api.DELETE('/companies/{company}/reminders/{reminder}', {
				params: {
					path: { company: companyId, reminder: reminder.id },
					header: { 'If-Match': `"${reminder.etag}"` }
				}
			})
		);
		toast.success(r.removed);
		await onchanged();
	}
</script>

<section aria-labelledby="sent-title">
	<h2 id="sent-title" class="mb-2 font-medium">{s.title}</h2>
	{#if invoice.deliveries.length === 0}
		<p class="text-muted-foreground">{invoice.existing ? s.elsewhere : s.notSent}</p>
	{:else}
		<ul class="flex flex-col divide-y rounded-lg border">
			{#each invoice.deliveries as one (one.id)}
				{@const ordinal = one.reminder ? ordinalOf(one.reminder) : undefined}
				<li class="flex flex-wrap items-center gap-x-3 px-3 py-1.5">
					<span class="font-mono">{one.date}</span>
					<span>{ordinal ? r.short(ordinal) : s.theInvoice}</span>
					<span class="min-w-0 break-words text-muted-foreground">
						{one.to && one.to.length > 0 ? one.to.join(', ') : s.ways[one.way]}
					</span>
				</li>
			{/each}
		</ul>
	{/if}
</section>

{#if invoice.reminders.length > 0}
	<section aria-labelledby="reminders-title">
		<h2 id="reminders-title" class="mb-2 font-medium">{r.many}</h2>
		<ul class="flex flex-col divide-y rounded-lg border">
			{#each invoice.reminders as one (one.id)}
				{@const name = r.short(one.ordinal)}
				<li class="flex flex-wrap items-center gap-x-3 gap-y-1 px-3 py-1.5">
					<span class="font-mono">{one.date}</span>
					<span>{name}</span>
					<span class="mr-auto text-muted-foreground">{r.payBy(one.due)}</span>
					<span class="amount">
						{formatApi(one.total, { language: i18n.language })}
						{one.currency}
					</span>
					<span class="flex w-full flex-wrap justify-end gap-1">
						<Button
							variant="ghost"
							size="sm"
							disabled={pdf.making || noPdf}
							onclick={() => pdf.open(pdfUrl(companyId, `/reminders/${one.id}/pdf`))}
						>
							<FileTextIcon aria-hidden="true" />
							{t.mail.pdf}
							<span class="sr-only">{name}</span>
						</Button>
						{#if mayIssue && company.can('mail.send')}
							<Button variant="ghost" size="sm" disabled={noPdf} onclick={() => onsend(one)}>
								{t.mail.send}
								<span class="sr-only">{name}</span>
							</Button>
						{/if}
						{#if mayIssue}
							<Button variant="ghost" size="sm" onclick={() => onmark(one)}>
								{s.mark}
								<span class="sr-only">{name}</span>
							</Button>
							{#if one.id === last && !one.sent}
								<Button
									variant="ghost"
									size="icon-sm"
									aria-label="{t.common.remove} {name}"
									onclick={() => removing?.ask(one)}
								>
									<Trash2Icon aria-hidden="true" />
								</Button>
							{/if}
						{/if}
					</span>
				</li>
			{/each}
		</ul>
		{#if pdf.failure}
			<Alert.Root variant="destructive" role="alert" class="mt-2">
				<Alert.Description>{pdf.failure}</Alert.Description>
			</Alert.Root>
		{/if}
		{#if pdf.blocked}
			<p class="mt-2" role="status">
				{t.mail.pdfBlocked}
				<!-- eslint-disable-next-line svelte/no-navigation-without-resolve -- a file of the browser's own -->
				<a href={pdf.blocked} target="_blank" rel="noopener" class="font-medium underline">
					{t.mail.pdfOpen}
				</a>
			</p>
		{/if}
	</section>
{/if}

<ConfirmDialog
	bind:this={removing}
	title={(one: Reminder) => t.parties.removeTitle(r.one(one.ordinal, one.number))}
	body={r.removeBody}
	action={t.common.remove}
	destructive
	confirmed={remove}
	onconflict={onchanged}
/>
