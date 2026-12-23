<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Takes a payment back. As long as its voucher is preliminary both go; once
it is posted a correcting voucher is entered, with a date and a reason.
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

	let { companyId, onundone }: { companyId: string; onundone: () => void | Promise<void> } =
		$props();

	const t = $derived(i18n.t);
	const y = $derived(t.payments);

	let open = $state(false);
	let payment = $state.raw<Schemas['Payment'] | null>(null);
	let date = $state('');
	let reason = $state('');
	let failure = $state('');
	let field = $state('');
	let busy = $state(false);
	/** Its voucher is posted: then there is one that corrects it. */
	const posted = $derived(payment?.voucher_label !== undefined);

	/** Ask for the payment with this id: what it is now is read first. */
	export async function ask(id: string) {
		payment = null;
		date = '';
		reason = '';
		failure = '';
		field = '';
		open = true;
		try {
			payment = await unwrap(
				api.GET('/companies/{company}/payments/{payment}', {
					params: { path: { company: companyId, payment: id } }
				})
			);
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	async function undo() {
		if (busy || !payment) return;
		busy = true;
		failure = '';
		field = '';
		try {
			await unwrap(
				api.POST('/companies/{company}/payments/{payment}/undo', {
					params: {
						path: { company: companyId, payment: payment.id },
						header: { 'If-Match': `"${payment.etag}"` }
					},
					body: posted ? { date: date || undefined, reason: reason.trim() || undefined } : {}
				})
			);
			toast.success(y.undone);
			open = false;
			await onundone();
		} catch (error) {
			const said = describeFailure(error);
			failure = said.message;
			field = said.field;
			if (said.conflict) await onundone();
		} finally {
			busy = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{y.undoTitle}</Dialog.Title>
			<Dialog.Description>
				{#if payment}
					{payment.type === 'linked'
						? y.undoLinked
						: payment.type === 'claim' || payment.type === 'repaid'
							? y.undoAgency
							: posted
								? y.undoPosted(payment.voucher_label ?? '')
								: y.undoPreliminary}
				{:else}
					{failure ? '' : t.app.loading}
				{/if}
			</Dialog.Description>
		</Dialog.Header>
		<form
			id="undo-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void undo();
			}}
		>
			{#if failure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			{#if posted && payment?.type !== 'linked'}
				<DateField
					id="undo-date"
					label={t.common.date}
					placeholder={today()}
					problem={field === 'date' ? failure : undefined}
					bind:value={date}
				/>
				<TextField id="undo-reason" label={y.reason} maxlength={500} bind:value={reason} />
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="undo-form" variant="destructive" disabled={busy || !payment}>
				{y.undo}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
