<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The correction of a posted voucher: a correcting entry that takes it back,
with the reason, and if wanted a copy of the voucher to put right.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { isDate, parseDateInput, today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { VatPeriod } from '#lib/vat/periods.js';
	import VatPeriodSelect from './vat-period-select.svelte';

	type Props = {
		open: boolean;
		companyId: string;
		voucher: Schemas['Voucher'];
		/** The VAT periods that have been reported, the latest first. */
		vatPeriods?: readonly VatPeriod[];
		/** The one of them that the correction is suggested to belong to. */
		suggestedVatPeriod?: string;
		oncorrected: (made: Schemas['Correction']) => void;
	};
	let {
		open = $bindable(),
		companyId,
		voucher,
		vatPeriods = [],
		suggestedVatPeriod = '',
		oncorrected
	}: Props = $props();

	const t = $derived(i18n.t);
	const p = $derived(t.posting);

	let date = $state('');
	let reason = $state('');
	let withReplacement = $state(false);
	let vatPeriod = $state('');
	let vatPeriodProblem = $state('');
	let dateProblem = $state('');
	let reasonProblem = $state('');
	let failure = $state('');
	let saving = $state(false);
	let wasOpen = false;

	// Every time it is opened it starts over.
	$effect(() => {
		if (open && !wasOpen) {
			date = today();
			reason = '';
			withReplacement = false;
			vatPeriod = suggestedVatPeriod;
			vatPeriodProblem = '';
			dateProblem = '';
			reasonProblem = '';
			failure = '';
		}
		wasOpen = open;
	});

	async function focus(id: string) {
		await tick();
		document.getElementById(id)?.focus();
	}

	async function submit(event: SubmitEvent) {
		event.preventDefault();
		if (saving) return;
		failure = '';
		vatPeriodProblem = '';
		date = parseDateInput(date, today()) ?? date;
		dateProblem = isDate(date) ? '' : p.dateInvalid;
		reasonProblem = reason.trim() ? '' : p.reasonMissing;
		if (dateProblem) return focus('correction-date');
		if (reasonProblem) return focus('correction-reason');

		saving = true;
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/vouchers/{voucher}/correction', {
					params: {
						path: { company: companyId, voucher: voucher.id },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: {
						date,
						reason: reason.trim(),
						with_replacement: withReplacement,
						...(vatPeriods.length > 0 ? { vat_period: vatPeriod } : {})
					}
				})
			);
			open = false;
			oncorrected(made);
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.field === 'date') {
				dateProblem = problem.message;
				await focus('correction-date');
			} else if (problem.field === 'reason') {
				reasonProblem = problem.message;
				await focus('correction-reason');
			} else if (problem.field === 'vat_period') {
				vatPeriodProblem = problem.message;
				await focus('correction-vat-period');
			} else failure = problem.message;
		} finally {
			saving = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{p.correctTitle(voucher.voucher ?? '')}</Dialog.Title>
			<Dialog.Description>{p.correctBody}</Dialog.Description>
		</Dialog.Header>
		<form id="correction-form" class="flex flex-col gap-4" novalidate onsubmit={submit}>
			<div class="flex flex-col gap-1.5">
				<Label for="correction-date">{p.correctDate} *</Label>
				<Input
					id="correction-date"
					name="date"
					class="w-36 font-mono"
					required
					autocomplete="off"
					spellcheck="false"
					aria-invalid={dateProblem ? 'true' : undefined}
					aria-describedby={dateProblem ? 'correction-date-error' : 'correction-date-help'}
					bind:value={date}
					oninput={() => (dateProblem = '')}
				/>
				{#if dateProblem}
					<p id="correction-date-error" class="text-xs text-destructive">{dateProblem}</p>
				{:else}
					<p id="correction-date-help" class="text-xs text-muted-foreground">
						{t.vouchers.dateHelp}
					</p>
				{/if}
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="correction-reason">{p.reason} *</Label>
				<Textarea
					id="correction-reason"
					name="reason"
					required
					maxlength={1000}
					rows={3}
					aria-invalid={reasonProblem ? 'true' : undefined}
					aria-describedby={reasonProblem ? 'correction-reason-error' : undefined}
					bind:value={reason}
					oninput={() => (reasonProblem = '')}
				/>
				{#if reasonProblem}
					<p id="correction-reason-error" class="text-xs text-destructive">{reasonProblem}</p>
				{/if}
			</div>
			{#if vatPeriods.length > 0}
				<VatPeriodSelect
					id="correction-vat-period"
					periods={vatPeriods}
					problem={vatPeriodProblem}
					bind:value={vatPeriod}
				/>
			{/if}
			<div class="flex items-center gap-2">
				<Checkbox id="correction-replacement" bind:checked={withReplacement} />
				<Label for="correction-replacement" class="font-normal">{p.withReplacement}</Label>
			</div>
			{#if failure}
				<Alert.Root variant="destructive">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="correction-form" disabled={saving}>{p.makeCorrection}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
