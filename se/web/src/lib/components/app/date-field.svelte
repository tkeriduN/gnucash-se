<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A date, typed in full or short ("15", "+", "0115"): it is written out when
the field is left. See parseDateInput in src/lib/dates.ts.
-->
<script lang="ts">
	import { isDate, parseDateInput, today } from '#lib/dates.js';
	import TextField from './text-field.svelte';

	let {
		id,
		label,
		value = $bindable(''),
		base,
		help,
		problem,
		placeholder,
		onsettled,
		class: className,
		...rest
	}: {
		id: string;
		label: string;
		value?: string;
		/** The date that a short form is read against; today if none. */
		base?: string;
		help?: string;
		problem?: string;
		placeholder?: string;
		/** Called when the field is left with a date, or empty. */
		onsettled?: (value: string) => void;
		class?: string;
		required?: boolean;
		disabled?: boolean;
		name?: string;
		[key: `data-${string}`]: string | undefined;
	} = $props();

	function settle() {
		const typed = value.trim();
		if (typed !== '') value = parseDateInput(typed, isDate(base ?? '') ? base! : today()) ?? typed;
		else value = '';
		if (value === '' || isDate(value)) onsettled?.(value);
	}
</script>

<TextField
	{id}
	{label}
	{help}
	{problem}
	{placeholder}
	class={className}
	inputClass="font-mono"
	inputmode="numeric"
	spellcheck="false"
	bind:value
	onchange={settle}
	{...rest}
/>
