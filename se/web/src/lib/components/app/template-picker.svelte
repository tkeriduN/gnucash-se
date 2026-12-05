<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Choosing a voucher template and the amount to use it with. The template
is put in the voucher's table when it is asked for, not when it is
chosen: what was written there is replaced.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { parseAmount, zero } from '#lib/money.js';
	import type { Draft } from '#lib/vouchers/draft.js';
	import { applyTemplate, currencyDecimals, type Template } from '#lib/vouchers/templates.js';
	import NativeSelect from './native-select.svelte';

	let {
		templates,
		draft = $bindable(),
		currency,
		onapplied
	}: {
		templates: readonly Template[];
		draft: Draft;
		/** The company's currency: it says how many decimals an amount has. */
		currency: string;
		/** The template is in the table: the voucher is there to look at. */
		onapplied: (template: Template) => void | Promise<void>;
	} = $props();

	const m = $derived(i18n.t.templates);

	let chosen = $state('');
	let amount = $state('');
	let wrong = $state<'' | 'template' | 'amount'>('');

	async function apply(event: SubmitEvent) {
		event.preventDefault();
		const template = templates.find((one) => one.id === chosen);
		const parsed = amount.trim() === '' ? zero : parseAmount(amount);
		wrong = !template ? 'template' : parsed === null || parsed < zero ? 'amount' : '';
		if (!template || parsed === null || parsed < zero) {
			await tick();
			document
				.getElementById(wrong === 'template' ? 'template-choice' : 'template-amount')
				?.focus();
			return;
		}
		applyTemplate(draft, template, parsed, currencyDecimals(currency));
		amount = '';
		await onapplied(template);
	}
</script>

<form
	class="flex flex-wrap items-start gap-3"
	aria-labelledby="template-picker-title"
	novalidate
	onsubmit={apply}
>
	<h2 id="template-picker-title" class="sr-only">{m.use}</h2>
	<div class="flex w-64 flex-col gap-1.5">
		<Label for="template-choice">{m.template}</Label>
		<NativeSelect
			id="template-choice"
			name="template"
			required
			aria-invalid={wrong === 'template' ? 'true' : undefined}
			aria-describedby={wrong === 'template' ? 'template-choice-error' : undefined}
			bind:value={chosen}
			onchange={() => (wrong = '')}
		>
			<option value="">{m.choose}</option>
			{#each templates as template (template.id)}
				<option value={template.id}>{template.name}</option>
			{/each}
		</NativeSelect>
		{#if wrong === 'template'}
			<p id="template-choice-error" class="text-xs text-destructive">{m.chooseFirst}</p>
		{/if}
	</div>
	<div class="flex w-44 flex-col gap-1.5">
		<Label for="template-amount">{m.amount}</Label>
		<Input
			id="template-amount"
			name="amount"
			class="amount"
			inputmode="decimal"
			autocomplete="off"
			aria-invalid={wrong === 'amount' ? 'true' : undefined}
			aria-describedby={wrong === 'amount' ? 'template-amount-error' : 'template-amount-help'}
			bind:value={amount}
			oninput={() => (wrong = '')}
		/>
		{#if wrong === 'amount'}
			<p id="template-amount-error" class="text-xs text-destructive">{m.amountInvalid}</p>
		{:else}
			<p id="template-amount-help" class="text-xs text-muted-foreground">{m.amountHelp}</p>
		{/if}
	</div>
	<!-- In line with the fields, which have a label above them. -->
	<Button type="submit" variant="outline" class="mt-[1.375rem]">{m.apply}</Button>
</form>
