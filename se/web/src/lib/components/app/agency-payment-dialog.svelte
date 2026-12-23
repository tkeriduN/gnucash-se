<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What the tax agency did with ROT and RUT: what it paid of a request, or
what it got back of an invoice. What it refuses the customer owes instead.
-->
<script lang="ts">
	import { onDestroy, tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { choosable, type Invoicing } from '#lib/invoices/books.js';
	import {
		agencyField,
		agencyRows,
		toAgencyPayment,
		type AgencyRow
	} from '#lib/invoices/house-work.js';
	import { formatApi } from '#lib/money.js';
	import AccountCombobox from './account-combobox.svelte';
	import DateField from './date-field.svelte';

	let {
		companyId,
		invoicing,
		onsaved
	}: {
		companyId: string;
		invoicing: Invoicing;
		onsaved: () => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const h = $derived(t.houseWork);
	const y = $derived(t.payments);
	const show = (text: string) => formatApi(text, { language: i18n.language });

	let open = $state(false);
	/** The request that is decided; none when something is paid back. */
	let claim = $state('');
	let name = $state('');
	let rows = $state<AgencyRow[]>([]);
	let date = $state('');
	let account = $state('');
	let worked = $state.raw<Schemas['PaymentWorkedOut'] | null>(null);
	let wrong = $state({ field: '', message: '' });
	let failure = $state('');
	let saving = $state(false);
	const w = $derived(claim ? h.decision : h.repaid);

	function start(what: string) {
		name = what;
		date = '';
		account = '';
		worked = null;
		wrong = { field: '', message: '' };
		failure = '';
		open = true;
	}

	/** What the agency decided on a request. */
	export async function decide(row: Schemas['HouseWorkClaimRow']) {
		claim = row.id;
		rows = [];
		start(row.name);
		try {
			rows = agencyRows(
				await unwrap(
					api.GET('/companies/{company}/house-work/claims/{claim}', {
						params: { path: { company: companyId, claim: row.id } }
					})
				)
			);
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	/** Something that it had paid of an invoice was paid back. */
	export function repay(invoice: Schemas['Invoice']) {
		claim = '';
		const status = invoice.house_work_status;
		rows = [
			{
				invoice: invoice.id,
				number: invoice.number ?? '',
				asked: status?.received ?? '0.00',
				// What was paid too much, once some of it has been credited.
				amount: status?.open.startsWith('-') ? show(status.open.slice(1)) : ''
			}
		];
		start(invoice.number ?? '');
	}

	const problem = (field: string) => (wrong.field === field ? wrong.message : undefined);
	const selectable = $derived(choosable(invoicing.accounts, [account]));
	const bank = $derived.by(() => {
		const rule = invoicing.rules.accounts.find((one) => one.key === 'bank');
		return (rule?.account && invoicing.accounts.get(rule.account)?.number) || rule?.number || '';
	});
	const wanted = $derived(toAgencyPayment(claim, date, account, rows));

	let asked = 0;
	let timer: ReturnType<typeof setTimeout> | undefined;
	onDestroy(() => clearTimeout(timer));
	async function calculate({ payment, problems }: typeof wanted) {
		const mine = ++asked;
		worked =
			problems.length > 0 || !(claim || payment.parts?.length)
				? null
				: await unwrap(
						api.POST('/companies/{company}/payment-calculation', {
							params: { path: { company: companyId } },
							body: payment
						})
					).then(
						(read) => (mine === asked ? read : worked),
						// Said at the field when it is saved.
						() => (mine === asked ? null : worked)
					);
	}
	$effect(() => {
		if (!open || rows.length === 0) return;
		const now = wanted;
		clearTimeout(timer);
		timer = setTimeout(() => void calculate(now), 250);
	});

	async function mark(field: string, message: string) {
		wrong = { field, message };
		await tick();
		const marked = document.querySelector<HTMLElement>('#agency-form [aria-invalid="true"]');
		if (marked) marked.focus();
		else failure = message;
	}

	async function save() {
		if (saving) return;
		failure = '';
		const { payment, problems, parts } = wanted;
		if (problems.length > 0) return mark(problems[0], t.invoices.notANumber);
		saving = true;
		try {
			await unwrap(
				api.POST('/companies/{company}/payments', {
					params: {
						path: { company: companyId },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: payment
				})
			);
			toast.success(w.saved);
			open = false;
			await onsaved();
		} catch (error) {
			const said = describeFailure(error);
			if (said.field) await mark(agencyField(said.field, parts), said.message);
			else failure = said.message;
		} finally {
			saving = false;
		}
	}

	function oninput() {
		wrong = { field: '', message: '' };
		failure = '';
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="max-h-[92vh] overflow-y-auto sm:max-w-2xl">
		<Dialog.Header>
			<Dialog.Title>{w.title(name)}</Dialog.Title>
			<Dialog.Description>{w.help}</Dialog.Description>
		</Dialog.Header>
		<form
			id="agency-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void save();
			}}
			{oninput}
		>
			{#if failure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div class="grid gap-4 sm:grid-cols-2">
				<DateField
					id="agency-date"
					label={t.common.date}
					placeholder={today()}
					problem={problem('date')}
					data-field="date"
					bind:value={date}
				/>
				<div class="flex flex-col gap-1.5">
					<Label id="agency-account-label" for="agency-account">{y.account}</Label>
					<AccountCombobox
						id="agency-account"
						accounts={selectable}
						emptyText={t.vouchers.noAccount}
						labelledby="agency-account-label"
						describedby="agency-account-help"
						invalid={problem('account') !== undefined}
						data-field="account"
						bind:value={account}
					/>
					<p id="agency-account-help" class="text-xs text-muted-foreground">
						{problem('account') ?? y.accountHelp(bank)}
					</p>
				</div>
			</div>
			<div class="relative overflow-x-auto rounded-lg border">
				<table class="w-full text-sm">
					<caption class="sr-only">{y.invoices}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-b">
							<th scope="col" class="px-2 py-2 font-medium">{t.invoices.number}</th>
							<th scope="col" class="amount w-36 px-2 py-2 font-medium">{w.before}</th>
							<th scope="col" id="agency-col-amount" class="amount w-40 px-2 py-2 font-medium">
								{w.amount}
							</th>
						</tr>
					</thead>
					<tbody>
						{#each rows as row, index (row.invoice)}
							{@const at = `parts[${index}].amount`}
							<tr class="border-b last:border-b-0">
								<th
									scope="row"
									id="agency-row-{index}"
									class="px-2 text-left font-mono font-normal"
								>
									{row.number}
								</th>
								<td class="amount px-2">{show(row.asked)}</td>
								<td class="p-1">
									<Input
										class="amount"
										inputmode="decimal"
										autocomplete="off"
										placeholder={claim ? y.allOfIt : ''}
										aria-labelledby="agency-col-amount agency-row-{index}"
										aria-invalid={problem(at) ? 'true' : undefined}
										aria-describedby={problem(at) ? 'agency-problem' : undefined}
										data-field={at}
										bind:value={row.amount}
									/>
								</td>
							</tr>
						{/each}
					</tbody>
				</table>
			</div>
			{#if wrong.field.startsWith('parts')}
				<p id="agency-problem" class="text-xs text-destructive">{wrong.message}</p>
			{/if}
			<div aria-live="polite" class="min-h-6 text-sm">
				{#if worked}
					<table class="w-full">
						<caption class="pb-1 text-left text-xs font-medium text-muted-foreground">
							{y.posted}
						</caption>
						<tbody>
							{#each worked.lines as line, index (index)}
								<tr>
									<td class="py-0.5">{line.number} {line.name}</td>
									<td class="amount w-32 py-0.5">
										{line.amount.startsWith('-') ? '' : show(line.amount)}
									</td>
									<td class="amount w-32 py-0.5">
										{line.amount.startsWith('-') ? show(line.amount.slice(1)) : ''}
									</td>
								</tr>
							{/each}
						</tbody>
					</table>
					{#if worked.remarks.includes('house-work.refused')}
						<p class="mt-1">{h.refusedRemark}</p>
					{/if}
				{/if}
			</div>
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="agency-form" disabled={saving || rows.length === 0}>
				{y.save.payment}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
