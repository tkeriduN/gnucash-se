<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A reminder of an invoice that was not paid in time: what is open, with
interest and a fee, or the compensation for late payment that the law gives of
a business. They are suggested by what the invoice and the settings said, and
what it comes to is asked of the server while it is written. Nothing is posted.
-->
<script lang="ts">
	import { onDestroy, tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import {
		beginReminder,
		emptyReminder,
		toNewReminder,
		type ReminderForm
	} from '#lib/invoices/reminder.js';
	import { formatApi } from '#lib/money.js';
	import DateField from './date-field.svelte';
	import TextField from './text-field.svelte';

	let {
		companyId,
		onmade
	}: {
		companyId: string;
		/** With @a send: it is to be mailed at once. */
		onmade: (reminder: Schemas['Reminder'], send: boolean) => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const r = $derived(t.invoices.reminders);
	const show = (text: string) => formatApi(text, { language: i18n.language });
	const percent = (text: string) =>
		`${formatApi(text, { language: i18n.language, decimals: 0 })} %`;
	const maySend = $derived(company.can('mail.send') && company.server?.pdf !== false);

	let open = $state(false);
	let about = $state({ id: '', number: '' });
	let form = $state<ReminderForm>(emptyReminder());
	let worked = $state.raw<Schemas['ReminderWorkedOut'] | null>(null);
	/** What the server said of what is written so far. */
	let told = $state('');
	let wrong = $state({ field: '', message: '' });
	let failure = $state('');
	let saving = $state(false);
	let key = '';

	export function openWith(invoice: { id: string; number?: string }) {
		about = { id: invoice.id, number: invoice.number ?? '' };
		form = emptyReminder();
		worked = null;
		told = '';
		wrong = { field: '', message: '' };
		failure = '';
		key = idempotencyKey();
		open = true;
	}

	let asked = 0;
	let timer: ReturnType<typeof setTimeout> | undefined;
	onDestroy(() => clearTimeout(timer));

	async function calculate(reminder: Schemas['NewReminder']) {
		const mine = ++asked;
		try {
			const read = await unwrap(
				api.POST('/companies/{company}/invoices/{invoice}/reminder-calculation', {
					params: { path: { company: companyId, invoice: about.id } },
					body: reminder
				})
			);
			if (mine !== asked) return;
			worked = read;
			told = '';
			beginReminder(form, read, i18n.language);
		} catch (error) {
			if (mine !== asked) return;
			worked = null;
			told = describeFailure(error).message;
		}
	}

	$effect(() => {
		if (!open) return;
		const { reminder, problem } = toNewReminder(form);
		clearTimeout(timer);
		if (problem) {
			worked = null;
			return;
		}
		timer = setTimeout(() => void calculate(reminder), 250);
	});

	async function mark(field: string, message: string) {
		wrong = { field, message };
		await tick();
		const marked = document.querySelector<HTMLElement>('#reminder-form [aria-invalid="true"]');
		if (marked) marked.focus();
		else failure = message;
	}

	async function make(send: boolean) {
		if (saving) return;
		failure = '';
		const { reminder, problem } = toNewReminder(form);
		if (problem) return mark(problem, t.invoices.notANumber);
		saving = true;
		try {
			const made = await unwrap(
				api.POST('/companies/{company}/invoices/{invoice}/reminders', {
					params: {
						path: { company: companyId, invoice: about.id },
						header: { 'Idempotency-Key': key }
					},
					body: reminder
				})
			);
			open = false;
			if (!send) toast.success(r.made);
			await onmade(made, send);
		} catch (error) {
			const said = describeFailure(error);
			if (said.field) await mark(said.field, said.message);
			else failure = said.message;
		} finally {
			saving = false;
		}
	}

	function changed() {
		key = idempotencyKey();
		wrong = { field: '', message: '' };
		failure = '';
	}
	const problem = (field: string) => (wrong.field === field ? wrong.message : undefined);
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="max-h-[92vh] overflow-y-auto sm:max-w-xl">
		<Dialog.Header>
			<Dialog.Title>{r.title(about.number)}</Dialog.Title>
			<Dialog.Description>{r.help}</Dialog.Description>
		</Dialog.Header>
		<form
			id="reminder-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void make(maySend);
			}}
			oninput={changed}
			onchange={changed}
		>
			{#if failure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div class="grid gap-4 sm:grid-cols-3">
				<DateField
					id="reminder-date"
					label={t.common.date}
					placeholder={worked?.date}
					problem={problem('date')}
					bind:value={form.date}
				/>
				<DateField
					id="reminder-due"
					label={r.due}
					placeholder={worked?.due}
					problem={problem('due')}
					bind:value={form.due}
				/>
				<TextField
					id="reminder-fee"
					label={r.fee}
					help={r.feeHelp}
					inputClass="amount"
					inputmode="decimal"
					problem={problem('fee')}
					bind:value={form.fee}
					oninput={() => (form.begun = true)}
				/>
			</div>
			<label class="flex items-center gap-2 text-sm">
				<input
					type="checkbox"
					class="size-4"
					bind:checked={form.interest}
					onchange={() => (form.begun = true)}
				/>
				{r.withInterest}
			</label>
			<label class="flex items-center gap-2 text-sm">
				<input
					type="checkbox"
					class="size-4"
					bind:checked={form.compensation}
					onchange={() => {
						form.begun = true;
						// A fee is not owed besides it.
						if (form.compensation) form.fee = '';
					}}
				/>
				{r.withCompensation}
			</label>
			<div class="flex flex-col gap-1.5">
				<Label for="reminder-text">{t.common.text}</Label>
				<Textarea
					id="reminder-text"
					rows={2}
					maxlength={1000}
					aria-describedby="reminder-text-help"
					bind:value={form.text}
				/>
				<p id="reminder-text-help" class="text-xs text-muted-foreground">{r.textHelp}</p>
			</div>
			<div aria-live="polite" class="min-h-6 text-sm">
				{#if worked}
					<table class="w-full">
						<caption class="pb-1 text-left text-xs font-medium text-muted-foreground">
							{r.comesTo(worked.ordinal)}
						</caption>
						<tbody>
							<tr>
								<th scope="row" class="py-0.5 text-left font-normal">{r.open}</th>
								<td class="amount py-0.5">{show(worked.open)}</td>
							</tr>
							{#each worked.periods as period (period.from)}
								<tr>
									<th scope="row" class="py-0.5 text-left font-normal">
										{r.period(period.from, period.to, percent(period.rate), show(period.amount))}
									</th>
									<td class="amount py-0.5">{show(period.interest)}</td>
								</tr>
							{/each}
							{#if worked.interest_paid}
								<tr>
									<th scope="row" class="py-0.5 text-left font-normal">{r.interestPaid}</th>
									<td class="amount py-0.5">−{show(worked.interest_paid)}</td>
								</tr>
							{/if}
							{#if worked.fee}
								<tr>
									<th scope="row" class="py-0.5 text-left font-normal">{r.fee}</th>
									<td class="amount py-0.5">{show(worked.fee)}</td>
								</tr>
							{/if}
							{#if worked.earlier_fees}
								<tr>
									<th scope="row" class="py-0.5 text-left font-normal">{r.earlierFees}</th>
									<td class="amount py-0.5">{show(worked.earlier_fees)}</td>
								</tr>
							{/if}
							{#if worked.compensation}
								<tr>
									<th scope="row" class="py-0.5 text-left font-normal">{r.compensation}</th>
									<td class="amount py-0.5">{show(worked.compensation)}</td>
								</tr>
							{/if}
							{#if worked.earlier_compensation}
								<tr>
									<th scope="row" class="py-0.5 text-left font-normal">
										{r.earlierCompensation}
									</th>
									<td class="amount py-0.5">{show(worked.earlier_compensation)}</td>
								</tr>
							{/if}
							{#if worked.fees_paid}
								<tr>
									<th scope="row" class="py-0.5 text-left font-normal">{r.feesPaid}</th>
									<td class="amount py-0.5">−{show(worked.fees_paid)}</td>
								</tr>
							{/if}
							<tr class="border-t font-medium">
								<th scope="row" class="py-1 text-left font-medium">{t.invoices.toPay}</th>
								<td class="amount py-1" data-testid="reminder-total">
									{show(worked.total)}
									{worked.currency}
								</td>
							</tr>
						</tbody>
					</table>
					{#each worked.remarks as remark (remark)}
						<p class="mt-1">{r.remarks[remark as keyof typeof r.remarks] ?? remark}</p>
					{/each}
				{:else if told}
					<p class="text-muted-foreground">{told}</p>
				{/if}
			</div>
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			{#if maySend}
				<Button type="button" variant="outline" disabled={saving} onclick={() => make(false)}>
					{r.make}
				</Button>
			{/if}
			<Button type="submit" form="reminder-form" disabled={saving}>
				{maySend ? r.makeAndSend : r.make}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
