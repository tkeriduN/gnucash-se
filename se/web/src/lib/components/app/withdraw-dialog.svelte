<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Takes an invoice from a supplier back. As long as its voucher is
preliminary both go; once it is posted a correcting voucher is entered,
with a date and a reason, and the invoice stays as one that is void.
-->
<script lang="ts">
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import DateField from './date-field.svelte';
	import TextField from './text-field.svelte';

	type Bill = Schemas['SupplierInvoice'];

	let {
		companyId,
		onwithdrawn
	}: {
		companyId: string;
		/** With the invoice as it is now, or null if it is gone. */
		onwithdrawn: (left: Bill | null) => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const s = $derived(t.supplierInvoices);

	let open = $state(false);
	let bill = $state.raw<Bill | null>(null);
	let date = $state('');
	let reason = $state('');
	let failure = $state('');
	let field = $state('');
	let busy = $state(false);
	const posted = $derived(bill?.voucher_label !== undefined);

	export function ask(about: Bill) {
		bill = about;
		date = '';
		reason = '';
		failure = '';
		field = '';
		open = true;
	}

	async function withdraw() {
		if (busy || !bill) return;
		busy = true;
		failure = '';
		field = '';
		try {
			const { supplier_invoice: left } = await unwrap(
				api.POST('/companies/{company}/supplier-invoices/{invoice}/withdrawal', {
					params: {
						path: { company: companyId, invoice: bill.id },
						header: { 'If-Match': `"${bill.etag}"` }
					},
					body: posted ? { date: date || undefined, reason: reason.trim() || undefined } : {}
				})
			);
			toast.success(left ? s.voided : s.withdrawn);
			open = false;
			await onwithdrawn(left ?? null);
		} catch (error) {
			const said = describeFailure(error);
			failure = said.message;
			field = said.field;
		} finally {
			busy = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{t.parties.removeTitle(bill?.number ?? '')}</Dialog.Title>
			<Dialog.Description>
				{bill?.existing
					? t.invoices.existing.removeBody
					: posted
						? s.withdrawPosted(bill?.voucher_label ?? '')
						: s.withdrawPreliminary}
			</Dialog.Description>
		</Dialog.Header>
		<form
			id="withdraw-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void withdraw();
			}}
		>
			{#if failure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			{#if posted}
				<DateField
					id="withdraw-date"
					label={t.common.date}
					placeholder={today()}
					problem={field === 'date' ? failure : undefined}
					bind:value={date}
				/>
				<TextField
					id="withdraw-reason"
					label={t.payments.reason}
					maxlength={500}
					bind:value={reason}
				/>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="withdraw-form" variant="destructive" disabled={busy}>
				{t.common.remove}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
