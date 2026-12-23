<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

How a series of numbers is written: a text with variables in braces, with
examples to start from, and how the first ones would look.
-->
<script lang="ts">
	import { onDestroy } from 'svelte';
	import { api, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import TextField from './text-field.svelte';

	let {
		companyId,
		id,
		label,
		use,
		presets,
		format = $bindable(),
		first = $bindable(),
		firstFixed = false,
		problem,
		firstProblem,
		disabled = false
	}: {
		companyId: string;
		id: string;
		label: string;
		use: 'invoice' | 'register';
		/** Formats to choose instead of writing one. */
		presets: readonly string[];
		format: string;
		first: string;
		/** The series has begun: the first number can no longer be chosen. */
		firstFixed?: boolean;
		problem?: string;
		firstProblem?: string;
		disabled?: boolean;
	} = $props();

	const s = $derived(i18n.t.invoiceSettings);
	let example = $state('');
	let wrong = $state('');
	let asked = 0;
	let timer: ReturnType<typeof setTimeout> | undefined;
	onDestroy(() => clearTimeout(timer));

	async function look(wanted: string, from: number) {
		const mine = ++asked;
		try {
			const written = await Promise.all(
				[from, from + 1].map((number) =>
					unwrap(
						api.GET('/companies/{company}/number-example', {
							params: { path: { company: companyId }, query: { format: wanted, number, use } }
						})
					)
				)
			);
			if (mine !== asked) return;
			example = written.map((one) => one.example).join(', ');
			wrong = '';
		} catch (error) {
			if (mine !== asked) return;
			example = '';
			wrong = describeFailure(error).message;
		}
	}
	$effect(() => {
		const wanted = format;
		const from = Number(first) || 1;
		clearTimeout(timer);
		timer = setTimeout(() => void look(wanted, from), 250);
	});
</script>

<fieldset class="flex flex-col gap-2" {disabled}>
	<legend class="mb-1 text-sm font-medium">{label}</legend>
	<div class="grid gap-3 sm:grid-cols-[2fr_1fr]">
		<TextField
			{id}
			label={s.format}
			list="{id}-presets"
			maxlength={60}
			spellcheck="false"
			inputClass="font-mono"
			problem={problem ?? (wrong || undefined)}
			bind:value={format}
		/>
		<datalist id="{id}-presets">
			{#each presets as preset (preset)}<option value={preset}></option>{/each}
		</datalist>
		<TextField
			id="{id}-first"
			label={s.first}
			inputmode="numeric"
			inputClass="font-mono"
			disabled={firstFixed}
			problem={firstProblem}
			bind:value={first}
		/>
	</div>
	<p class="text-xs text-muted-foreground" aria-live="polite">
		{example ? s.example(example) : ''}
	</p>
</fieldset>
