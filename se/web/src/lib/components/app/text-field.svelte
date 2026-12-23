<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A field with its label, what helps to fill it in, and what is wrong with
it: the three belong together, for the eye and for a screen reader.
-->
<script lang="ts">
	import type { HTMLInputAttributes } from 'svelte/elements';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { cn } from '#lib/utils.js';

	let {
		id,
		label,
		value = $bindable(''),
		help,
		problem,
		class: className,
		inputClass,
		required = false,
		...rest
	}: Omit<HTMLInputAttributes, 'value' | 'type' | 'files' | 'id' | 'class'> & {
		id: string;
		label: string;
		value?: string;
		help?: string;
		/** What is wrong with it; it is marked while this is not empty. */
		problem?: string;
		class?: string;
		inputClass?: string;
		type?: 'text' | 'email' | 'tel' | 'url' | 'search';
	} = $props();
</script>

<div class={cn('flex min-w-0 flex-col gap-1.5', className)}>
	<Label for={id}>{label}{required ? ' *' : ''}</Label>
	<Input
		{id}
		class={inputClass}
		autocomplete="off"
		{required}
		aria-invalid={problem ? 'true' : undefined}
		aria-describedby={[help ? `${id}-help` : '', problem ? `${id}-problem` : '']
			.filter(Boolean)
			.join(' ') || undefined}
		bind:value
		{...rest}
	/>
	{#if problem}
		<p id="{id}-problem" class="text-xs text-destructive">{problem}</p>
	{/if}
	{#if help}
		<p id="{id}-help" class="text-xs text-muted-foreground">{help}</p>
	{/if}
</div>
