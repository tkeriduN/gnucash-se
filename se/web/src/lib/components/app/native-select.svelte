<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The browser's own select, dressed as the other fields. For a choice
among a known few: it is typed in, arrowed through and read out the way
people already know.
-->
<script lang="ts">
	import type { HTMLSelectAttributes } from 'svelte/elements';
	import { cn } from '#lib/utils.js';

	let {
		value = $bindable(),
		class: className,
		children,
		...rest
	}: Omit<HTMLSelectAttributes, 'value'> & { value?: string } = $props();
</script>

<select
	bind:value
	class={cn(
		'h-8 w-full rounded-lg border border-input bg-background px-2 text-sm outline-none',
		'focus-visible:border-ring focus-visible:ring-3 focus-visible:ring-ring/50',
		'aria-invalid:border-destructive aria-invalid:ring-3 aria-invalid:ring-destructive/20',
		'disabled:cursor-not-allowed disabled:opacity-50 dark:bg-input/30',
		className
	)}
	{...rest}
>
	{@render children?.()}
</select>
