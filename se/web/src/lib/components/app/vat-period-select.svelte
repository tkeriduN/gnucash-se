<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The VAT period that a voucher belongs to, for one that puts right a period
that has been reported already. Other vouchers go by their date.
-->
<script lang="ts">
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { periodName, type VatPeriod } from '#lib/vat/periods.js';
	import NativeSelect from './native-select.svelte';

	type Props = {
		id: string;
		/** Those that have been reported, the latest first. */
		periods: readonly VatPeriod[];
		/** The key of the period; "" for the one of the date. */
		value: string;
		/** What is wrong with it, if anything is. */
		problem?: string;
		[key: `data-${string}`]: string | undefined;
	};
	let { id, periods, value = $bindable(), problem = '', ...rest }: Props = $props();

	const v = $derived(i18n.t.vat);
</script>

<div class="flex flex-col gap-1.5">
	<Label for={id}>{v.belongsTo}</Label>
	<NativeSelect
		{id}
		name="vat_period"
		class="w-72 max-w-full"
		aria-invalid={problem ? 'true' : undefined}
		aria-describedby={problem ? `${id}-error` : `${id}-help`}
		bind:value
		{...rest}
	>
		<option value="">{v.belongsToDate}</option>
		{#each periods as period (period.key)}
			<option value={period.key}>{periodName(period, i18n.language)}</option>
		{/each}
		{#if value && !periods.some((period) => period.key === value)}
			<option {value}>{value.slice(0, 4)}-{value.slice(4)}</option>
		{/if}
	</NativeSelect>
	{#if problem}
		<p id="{id}-error" class="text-xs text-destructive">{problem}</p>
	{:else}
		<p id="{id}-help" class="max-w-prose text-xs text-muted-foreground">{v.belongsToHelp}</p>
	{/if}
</div>
