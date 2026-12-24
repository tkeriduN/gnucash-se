<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What settles invoices of a customer or of a supplier: money that came in
or went out, a voucher that is in the books already, a credit note against
an invoice, or a loss on a customer. What would be posted is asked of the
server while it is written.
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
		emptyPayment,
		paymentField,
		toNewPayment,
		ways,
		type PaymentForm,
		type Way
	} from '#lib/invoices/payment.js';
	import type { Choice, PartyKind } from '#lib/invoices/registers.js';
	import { formatAmount, formatApi, fromApi, sum, zero } from '#lib/money.js';
	import { parseSearch } from '#lib/vouchers/search.js';
	import AccountCombobox from './account-combobox.svelte';
	import DateField from './date-field.svelte';
	import RegisterCombobox from './register-combobox.svelte';
	import TextField from './text-field.svelte';

	let {
		companyId,
		invoicing,
		series,
		kind = 'customer',
		onsaved
	}: {
		companyId: string;
		kind?: PartyKind;
		invoicing: Invoicing;
		/** The codes of the voucher series, to know a voucher number by. */
		series: readonly string[];
		onsaved: (payment: Schemas['Payment']) => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const y = $derived(t.payments);
	/** What is said in another way of a supplier. */
	const k = $derived(y[kind]);
	const show = (text: string) => formatApi(text, { language: i18n.language });

	let open = $state(false);
	let party = $state({ id: '', name: '' });
	type Row = Schemas['InvoiceRow'] | Schemas['SupplierInvoiceRow'];
	let rows = $state<Row[]>([]);
	let form = $state<PaymentForm>(emptyPayment('payment', []));
	let voucher = $state<Choice | null>(null);
	let worked = $state.raw<Schemas['PaymentWorkedOut'] | null>(null);
	let wrong = $state({ field: '', message: '' });
	let failure = $state('');
	let saving = $state(false);

	/** Open the dialog for what is open of the party, with @a chosen
	 *  invoices chosen; with none, nothing is. */
	export async function openWith(
		of: { id: string; name: string },
		chosen: readonly string[],
		type: Way = 'payment'
	) {
		party = of;
		rows = [];
		form = emptyPayment(type, []);
		voucher = null;
		worked = null;
		wrong = { field: '', message: '' };
		failure = '';
		claimed = null;
		moreOpen = false;
		open = true;
		try {
			const path = { company: companyId };
			const query = { open: true, limit: 200 };
			const read: { items: Row[] } =
				kind === 'customer'
					? await unwrap(
							api.GET('/companies/{company}/invoices', {
								params: { path, query: { ...query, customer: of.id } }
							})
						)
					: await unwrap(
							api.GET('/companies/{company}/supplier-invoices', {
								params: { path, query: { ...query, supplier: of.id } }
							})
						);
			// The oldest first: it is the one that is usually paid.
			rows = read.items.toSorted((a, b) =>
				(a.due ?? a.date ?? '').localeCompare(b.due ?? b.date ?? '')
			);
			form.parts = rows.map((row) => ({
				invoice: row.id,
				chosen: chosen.includes(row.id),
				amount: ''
			}));
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}

	const problem = (field: string) => (wrong.field === field ? wrong.message : undefined);
	const chosenRows = $derived(rows.filter((_, index) => form.parts[index]?.chosen));
	const foreign = $derived(chosenRows.some((row) => row.currency !== invoicing.currency));
	/** What is open of those that are chosen, when they are in the
	 *  company's own currency: what a payment of all of it is. */
	const all = $derived(
		foreign
			? ''
			: formatAmount(
					sum(chosenRows.map((row) => (row.credit ? -1n : 1n) * fromApi(row.open ?? '0'))),
					{ language: i18n.language }
				)
	);
	const selectable = $derived(choosable(invoicing.accounts, [form.account]));
	const bank = $derived.by(() => {
		const rule = invoicing.rules.accounts.find((one) => one.key === 'bank');
		return (rule?.account && invoicing.accounts.get(rule.account)?.number) || rule?.number || '';
	});
	/** What the reminders have asked for besides the invoice, when it is one
	 *  invoice that is paid: it is offered, and not taken for granted. */
	let claimed = $state.raw<{
		of: string;
		interest: string;
		fee: string;
		compensation: string;
	} | null>(null);
	let moreOpen = $state(false);
	const remindedOf = $derived.by(() => {
		if (kind !== 'customer' || form.type !== 'payment' || chosenRows.length !== 1) return '';
		const [row] = chosenRows;
		return 'reminders' in row && row.reminders > 0 && row.currency === invoicing.currency
			? row.id
			: '';
	});
	$effect(() => {
		const id = remindedOf;
		if (!id) {
			claimed = null;
			return;
		}
		void unwrap(
			api.GET('/companies/{company}/invoices/{invoice}', {
				params: { path: { company: companyId, invoice: id } }
			})
		).then(
			({ claimed: left }) => {
				if (id !== remindedOf) return;
				claimed =
					left?.interest || left?.fee || left?.compensation
						? {
								of: id,
								interest: left.interest ?? '',
								fee: left.fee ?? '',
								compensation: left.compensation ?? ''
							}
						: null;
			},
			() => {}
		);
	});
	function takeClaimed() {
		if (!claimed) return;
		form.interest = claimed.interest ? show(claimed.interest) : '';
		// A payment says the fee and the compensation as one amount; only one of
		// them is asked for of an invoice.
		const reminded = claimed.compensation || claimed.fee;
		form.fee = reminded ? show(reminded) : '';
		moreOpen = true;
	}

	const accountOf = (line: Schemas['PaymentLine']) => `${line.number} ${line.name}`.trim();

	/* --- What would be posted ------------------------------------------- */

	let asked = 0;
	let timer: ReturnType<typeof setTimeout> | undefined;
	onDestroy(() => clearTimeout(timer));
	let told = $state('');

	async function calculate({ payment, problems }: ReturnType<typeof toNewPayment>) {
		const mine = ++asked;
		if (payment.parts.length === 0 || problems.length > 0) {
			worked = null;
			told = '';
			return;
		}
		try {
			const read = await unwrap(
				api.POST('/companies/{company}/payment-calculation', {
					params: { path: { company: companyId } },
					body: payment
				})
			);
			if (mine !== asked) return;
			worked = read;
			told = '';
		} catch (error) {
			if (mine !== asked) return;
			worked = null;
			// Said quietly while it is written, and at the field when it is saved.
			told = describeFailure(error).message;
		}
	}

	$effect(() => {
		if (!open) return;
		const wanted = toNewPayment(form);
		clearTimeout(timer);
		timer = setTimeout(() => void calculate(wanted), 250);
	});

	/* --- Saving ----------------------------------------------------------- */

	async function mark(field: string, message: string) {
		wrong = { field, message };
		await tick();
		const marked = document.querySelector<HTMLElement>('#payment-form [aria-invalid="true"]');
		if (marked) marked.focus();
		else failure = message;
	}

	async function save() {
		if (saving) return;
		failure = '';
		const { payment, parts, problems } = toNewPayment(form);
		if (problems.length > 0) return mark(problems[0], t.invoices.notANumber);
		if (payment.parts.length === 0) return mark('parts', i18n.error('payment.no-parts'));
		if (form.type === 'linked' && !payment.voucher) return mark('voucher', y.voucherMissing);
		saving = true;
		try {
			const saved = await unwrap(
				api.POST('/companies/{company}/payments', {
					params: {
						path: { company: companyId },
						header: { 'Idempotency-Key': idempotencyKey() }
					},
					body: payment
				})
			);
			toast.success(y.saved[form.type]);
			open = false;
			await onsaved(saved);
		} catch (error) {
			const said = describeFailure(error);
			if (said.field) await mark(paymentField(said.field, parts), said.message);
			else failure = said.message;
		} finally {
			saving = false;
		}
	}

	async function searchVouchers(text: string): Promise<Choice[]> {
		const read = await unwrap(
			api.GET('/companies/{company}/vouchers', {
				params: {
					path: { company: companyId },
					query: { order: 'desc', limit: 20, ...parseSearch(text, series) }
				}
			})
		);
		return read.items
			.filter((one) => !one.voided)
			.map((one) => ({
				id: one.id,
				number: one.voucher ?? '',
				name: `${one.date} ${one.text}`.trim(),
				detail: formatAmount(
					sum(one.lines.map((line) => fromApi(line.amount)).filter((amount) => amount > zero)),
					{ language: i18n.language }
				)
			}));
	}

	function oninput(event: Event) {
		if (event.target instanceof HTMLElement && event.target.dataset.field === wrong.field)
			wrong = { field: '', message: '' };
		failure = '';
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="max-h-[92vh] overflow-y-auto sm:max-w-3xl">
		<Dialog.Header>
			<Dialog.Title>{y.titles[form.type]}</Dialog.Title>
			<Dialog.Description>{party.name}. {y.help[form.type]}</Dialog.Description>
		</Dialog.Header>
		<form
			id="payment-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void save();
			}}
			{oninput}
			onchange={oninput}
		>
			{#if failure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			<fieldset class="flex flex-wrap gap-x-5 gap-y-2 text-sm">
				<legend class="sr-only">{y.what}</legend>
				{#each ways.filter((way) => kind === 'customer' || way !== 'loss') as way (way)}
					<label class="flex items-center gap-2">
						<input type="radio" class="size-4" name="type" value={way} bind:group={form.type} />
						{way === 'payment' ? k.happened : y.ways[way]}
					</label>
				{/each}
			</fieldset>

			{#if form.type === 'linked'}
				<div class="flex flex-col gap-1.5">
					<Label id="payment-voucher-label" for="payment-voucher">{y.voucher} *</Label>
					<RegisterCombobox
						id="payment-voucher"
						labelledby="payment-voucher-label"
						describedby="payment-voucher-help"
						emptyText={t.parties.noMatch}
						invalid={problem('voucher') !== undefined}
						data-field="voucher"
						chosen={voucher}
						bind:value={form.voucher}
						search={searchVouchers}
						onchosen={(choice: Choice | null) => (voucher = choice)}
					/>
					<p id="payment-voucher-help" class="text-xs text-muted-foreground">
						{problem('voucher') ?? y.voucherHelp}
					</p>
				</div>
			{:else}
				<div class="grid gap-4 sm:grid-cols-3">
					<DateField
						id="payment-date"
						label={t.common.date}
						placeholder={today()}
						problem={problem('date')}
						data-field="date"
						bind:value={form.date}
					/>
					{#if form.type === 'payment'}
						<TextField
							id="payment-amount"
							label={y.amount(invoicing.currency)}
							placeholder={all}
							help={foreign ? k.amountForeignHelp : y.amountHelp}
							inputClass="amount"
							inputmode="decimal"
							problem={problem('amount')}
							data-field="amount"
							bind:value={form.amount}
						/>
						<div class="flex flex-col gap-1.5">
							<Label id="payment-account-label" for="payment-account">{y.account}</Label>
							<AccountCombobox
								id="payment-account"
								accounts={selectable}
								emptyText={t.vouchers.noAccount}
								labelledby="payment-account-label"
								describedby="payment-account-help"
								invalid={problem('account') !== undefined}
								data-field="account"
								bind:value={form.account}
							/>
							<p id="payment-account-help" class="text-xs text-muted-foreground">
								{problem('account') ?? y.accountHelp(bank)}
							</p>
						</div>
					{/if}
				</div>
			{/if}

			<div class="flex flex-col gap-1.5">
				<div class="overflow-x-auto rounded-lg border">
					<table class="w-full min-w-[36rem] text-sm">
						<caption class="sr-only">{y.invoices}</caption>
						<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
							<tr class="border-b">
								<th scope="col" class="w-9 px-2 py-2"><span class="sr-only">{y.choose}</span></th>
								<th scope="col" class="px-2 py-2 font-medium">{t.invoices.number}</th>
								<th scope="col" class="w-28 px-2 py-2 font-medium">{t.invoices.due}</th>
								<th scope="col" class="amount w-36 px-2 py-2 font-medium">
									{t.invoices.list.open}
								</th>
								<th scope="col" id="payment-col-part" class="amount w-36 px-2 py-2 font-medium">
									{y.part}
								</th>
							</tr>
						</thead>
						<tbody>
							{#each rows as row, index (row.id)}
								{@const at = `parts[${index}].amount`}
								{@const part = form.parts[index]}
								{#if part}
									<tr class="border-b last:border-b-0">
										<td class="px-2">
											<input
												type="checkbox"
												id="payment-choose-{index}"
												class="size-4 align-middle"
												aria-label={y.chooseOne(row.number ?? '')}
												data-field="parts"
												aria-invalid={problem('parts') ? 'true' : undefined}
												bind:checked={part.chosen}
											/>
										</td>
										<th scope="row" id="payment-row-{index}" class="px-2 text-left font-normal">
											<label for="payment-choose-{index}">
												<span class="font-mono">{row.number}</span>
												{#if row.credit}{t.invoices.creditShort}{/if}
											</label>
										</th>
										<td class="px-2 font-mono">{row.due ?? ''}</td>
										<td class="amount px-2">
											{row.credit ? '−' : ''}{show(row.open ?? '0')}
											{row.currency !== invoicing.currency ? row.currency : ''}
										</td>
										<td class="p-1">
											<Input
												class="amount"
												inputmode="decimal"
												autocomplete="off"
												disabled={!part.chosen}
												placeholder={part.chosen ? y.allOfIt : ''}
												aria-labelledby="payment-col-part payment-row-{index}"
												aria-invalid={problem(at) ? 'true' : undefined}
												aria-describedby={problem(at) ? 'payment-part-problem' : undefined}
												data-field={at}
												bind:value={part.amount}
											/>
										</td>
									</tr>
								{/if}
							{:else}
								<tr>
									<td colspan="5" class="px-2 py-3 text-muted-foreground">{k.nothingOpen}</td>
								</tr>
							{/each}
						</tbody>
					</table>
				</div>
				{#if wrong.field.startsWith('parts')}
					<p id="payment-part-problem" class="text-xs text-destructive">{wrong.message}</p>
				{/if}
			</div>

			{#if form.type === 'payment'}
				{#if claimed}
					<div class="flex flex-wrap items-center gap-3 rounded-lg border px-3 py-2 text-sm">
						<p class="mr-auto">
							{y.claimed(
								claimed.interest ? show(claimed.interest) : '',
								claimed.fee ? show(claimed.fee) : '',
								claimed.compensation ? show(claimed.compensation) : ''
							)}
						</p>
						<Button type="button" variant="outline" size="sm" onclick={takeClaimed}>
							{y.takeClaimed}
						</Button>
					</div>
				{/if}
				<details class="rounded-lg border px-3 py-2" bind:open={moreOpen}>
					<summary class="cursor-pointer text-sm font-medium">{y.more}</summary>
					<div class="grid gap-4 py-3 sm:grid-cols-2">
						<TextField
							id="payment-charge"
							label={y.charge}
							help={k.chargeHelp}
							inputClass="amount"
							inputmode="decimal"
							problem={problem('charge')}
							data-field="charge"
							bind:value={form.charge}
						/>
						<TextField
							id="payment-interest"
							label={y.interest}
							help={k.interestHelp}
							inputClass="amount"
							inputmode="decimal"
							problem={problem('interest')}
							data-field="interest"
							bind:value={form.interest}
						/>
						<TextField
							id="payment-fee"
							label={y.fee}
							help={k.feeHelp}
							inputClass="amount"
							inputmode="decimal"
							problem={problem('fee')}
							data-field="fee"
							bind:value={form.fee}
						/>
					</div>
				</details>
			{/if}
			<TextField
				id="payment-note"
				label={y.note}
				maxlength={500}
				problem={problem('note')}
				data-field="note"
				bind:value={form.note}
			/>

			<div aria-live="polite" class="min-h-6 text-sm">
				{#if worked}
					{#if worked.lines.length > 0}
						<table class="w-full">
							<caption class="pb-1 text-left text-xs font-medium text-muted-foreground">
								{y.posted}
							</caption>
							<tbody>
								{#each worked.lines as line, index (index)}
									<tr>
										<td class="py-0.5">{accountOf(line)}</td>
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
					{:else}
						<p class="text-muted-foreground">{y.notPosted}</p>
					{/if}
					{#each worked.remarks as remark (remark)}
						<p class="mt-1">{y.remarks[remark as keyof typeof y.remarks] ?? remark}</p>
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
			<Button type="submit" form="payment-form" disabled={saving}>{y.save[form.type]}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
