<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

ROT or RUT on an invoice: which of them, where the work is done, and who
gets the tax reduction. What each line is for is said at the lines.
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import XIcon from '@lucide/svelte/icons/x';
	import { tick } from 'svelte';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { emptyBuyer, type InvoiceForm } from '#lib/invoices/form.js';
	import type { Party } from '#lib/invoices/registers.js';
	import NativeSelect from './native-select.svelte';
	import TextField from './text-field.svelte';

	let {
		form = $bindable(),
		party,
		problem
	}: {
		form: InvoiceForm;
		party: Party | null;
		/** What is wrong with a field, if anything. */
		problem: (field: string) => string | undefined;
	} = $props();

	const t = $derived(i18n.t);
	const h = $derived(t.houseWork);
	const most = 10;

	function chose(event: Event & { currentTarget: HTMLSelectElement }) {
		const before = form.house_work;
		form.house_work = event.currentTarget.value as InvoiceForm['house_work'];
		for (const line of form.lines) {
			// Most of such an invoice is work; its hours have to be written, so
			// that material cannot pass for it unseen.
			if (!before && line.cost === '') line.cost = 'labour';
			line.work = '';
		}
	}

	async function add() {
		// The first one is usually the customer, who shares it with another.
		const first = form.buyers.length === 0 && party?.person;
		if (first) form.buyers.push(emptyBuyer(party?.name, party?.organisation_number));
		const buyer = emptyBuyer();
		form.buyers.push(buyer);
		await tick();
		document.getElementById(`buyer-name-${buyer.key}`)?.focus();
	}

	async function remove(index: number) {
		form.buyers.splice(index, 1);
		await tick();
		document.getElementById('buyer-add')?.focus();
	}
</script>

<section
	class="flex flex-col gap-4 rounded-lg border p-4"
	aria-labelledby={form.house_work ? 'house-work-title' : undefined}
	aria-label={form.house_work ? undefined : h.deduction}
>
	<div class="flex flex-wrap items-end gap-x-6 gap-y-2">
		<div class="flex w-44 flex-col gap-1.5">
			<Label id="house-work-title" for="house-work-kind">{h.deduction}</Label>
			<NativeSelect
				id="house-work-kind"
				data-field="house_work.kind"
				aria-describedby={form.house_work ? 'house-work-help' : undefined}
				value={form.house_work}
				onchange={chose}
			>
				<option value="">{h.none}</option>
				<option value="rot">ROT</option>
				<option value="rut">RUT</option>
			</NativeSelect>
		</div>
		{#if form.house_work}
			<p id="house-work-help" class="max-w-prose flex-1 basis-72 text-xs text-muted-foreground">
				{h.help}
			</p>
		{/if}
	</div>

	{#if form.house_work === 'rot'}
		<div class="grid gap-4 sm:grid-cols-3">
			<TextField
				id="house-work-property"
				label={h.property}
				help={h.propertyHelp}
				maxlength={80}
				problem={problem('house_work.property')}
				data-field="house_work.property"
				bind:value={form.property}
			/>
			<TextField
				id="house-work-association"
				label={h.association}
				help={h.associationHelp}
				maxlength={20}
				problem={problem('house_work.association')}
				data-field="house_work.association"
				bind:value={form.association}
			/>
			<TextField
				id="house-work-apartment"
				label={h.apartment}
				maxlength={25}
				problem={problem('house_work.apartment')}
				data-field="house_work.apartment"
				bind:value={form.apartment}
			/>
		</div>
	{/if}

	{#if form.house_work}
		<div class="flex flex-col gap-2">
			<h2 class="text-sm font-medium">{h.buyers}</h2>
			{#if problem('house_work.buyers')}
				<p class="text-xs text-destructive">{problem('house_work.buyers')}</p>
			{/if}
			{#if form.buyers.length === 0}
				<p class="text-sm text-muted-foreground">{h.onlyCustomer}</p>
			{:else}
				<ul class="flex flex-col gap-3">
					{#each form.buyers as buyer, index (buyer.key)}
						{@const at = `house_work.buyers[${index}]`}
						<li class="flex flex-wrap items-start gap-3">
							<TextField
								id="buyer-name-{buyer.key}"
								class="min-w-48 flex-1"
								label={h.buyerName(index + 1)}
								maxlength={200}
								problem={problem(`${at}.name`)}
								data-field="{at}.name"
								bind:value={buyer.name}
							/>
							<TextField
								id="buyer-number-{buyer.key}"
								class="w-44"
								label={h.buyerNumber(index + 1)}
								maxlength={20}
								inputmode="numeric"
								inputClass="font-mono"
								problem={problem(`${at}.personal_number`)}
								data-field="{at}.personal_number"
								bind:value={buyer.personal_number}
							/>
							<TextField
								id="buyer-amount-{buyer.key}"
								class="w-40"
								label={h.buyerAmount(index + 1)}
								inputmode="numeric"
								inputClass="amount"
								placeholder={h.equalShare}
								problem={problem(`${at}.amount`)}
								data-field="{at}.amount"
								bind:value={buyer.amount}
							/>
							<Button
								type="button"
								variant="ghost"
								size="icon-sm"
								class="mt-6"
								aria-label={h.removeBuyer(index + 1)}
								onclick={() => remove(index)}
							>
								<XIcon aria-hidden="true" />
							</Button>
						</li>
					{/each}
				</ul>
			{/if}
			<div>
				<Button
					id="buyer-add"
					type="button"
					variant="outline"
					size="sm"
					disabled={form.buyers.length >= most}
					onclick={add}
				>
					<PlusIcon aria-hidden="true" />
					{h.addBuyer}
				</Button>
			</div>
		</div>
	{/if}
</section>
