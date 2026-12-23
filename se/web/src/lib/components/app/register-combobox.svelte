<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The field where a customer, a supplier or an article is chosen. As the
field for accounts (account-combobox.svelte), but the server searches: a
register can be long, and what is not shown is not fetched.

Keys, while the list is open: arrow down and up move in it, Enter and Tab
take the one that is pointed at, Escape closes it.
-->
<script lang="ts">
	import { onDestroy, tick } from 'svelte';
	import type { Choice } from '#lib/invoices/registers.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { cn } from '#lib/utils.js';

	let {
		id,
		value = $bindable(''),
		chosen,
		search,
		onchosen,
		labelledby,
		describedby,
		invalid = false,
		emptyText,
		placeholder,
		disabled = false,
		class: className,
		...rest
	}: {
		id: string;
		/** The id of the one that is chosen; "" for none. */
		value?: string;
		/** The one that is chosen, to show it before anything is searched. */
		chosen?: Choice | null;
		/** What matches a text; of an empty text the first ones. */
		search: (text: string) => Promise<Choice[]>;
		onchosen?: (choice: Choice | null) => void;
		labelledby?: string;
		describedby?: string;
		invalid?: boolean;
		emptyText: string;
		placeholder?: string;
		disabled?: boolean;
		class?: string;
		[key: `data-${string}`]: string | number | undefined;
	} = $props();

	let text = $state('');
	let open = $state(false);
	let active = $state(0);
	let matches = $state<Choice[]>([]);
	let searching = $state(false);
	let input = $state<HTMLInputElement>();
	let list = $state<HTMLUListElement>();
	let shownFor: string | undefined;
	let shownAs = '';
	let asked = 0;
	let timer: ReturnType<typeof setTimeout> | undefined;
	onDestroy(() => clearTimeout(timer));

	const shownText = (choice: Choice) => `${choice.number} ${choice.name}`.trim();

	/* A value that is set from outside is shown as soon as it is known what
	 * it is called, and again if it is renamed. What is being typed is not
	 * looked at: this can run between the letter and oninput() below. */
	$effect(() => {
		const now = value && chosen?.id === value ? shownText(chosen) : '';
		if (value && !now) return;
		if (value === shownFor && now === shownAs) return;
		shownFor = value;
		shownAs = now;
		text = now;
	});

	async function look(wanted: string) {
		const mine = ++asked;
		searching = true;
		try {
			const found = await search(wanted);
			if (mine !== asked) return;
			matches = found;
			active = 0;
		} catch {
			if (mine === asked) matches = [];
		} finally {
			if (mine === asked) searching = false;
		}
	}

	function choose(choice: Choice | null) {
		value = choice?.id ?? '';
		shownFor = value;
		text = choice ? shownText(choice) : '';
		shownAs = text;
		open = false;
		clearTimeout(timer);
		asked++;
		searching = false;
		onchosen?.(choice);
	}

	/** Leaving the field: what was typed is nothing until it is chosen. */
	function settle() {
		if (!open && value !== '') return;
		if (text.trim() === '') {
			if (open || shownFor !== '') choose(null);
			return;
		}
		if (value !== '') {
			open = false;
			return;
		}
		const wanted = text.trim().toLocaleLowerCase('sv');
		const exact = matches.find((one) => one.number.toLocaleLowerCase('sv') === wanted);
		if (exact) choose(exact);
		else open = false;
	}

	function show() {
		open = true;
		void look(value === '' ? text.trim() : '');
	}

	function oninput() {
		open = true;
		if (value !== '') {
			value = '';
			shownFor = value;
			shownAs = '';
			onchosen?.(null);
		}
		clearTimeout(timer);
		searching = true;
		timer = setTimeout(() => void look(text.trim()), 150);
	}

	function onkeydown(event: KeyboardEvent) {
		if (!open) {
			if (event.key === 'ArrowDown') {
				show();
				event.preventDefault();
				event.stopPropagation();
			}
			return;
		}
		if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
			const step = event.key === 'ArrowDown' ? 1 : -1;
			if (matches.length > 0) active = (active + step + matches.length) % matches.length;
			event.preventDefault();
			event.stopPropagation();
		} else if (event.key === 'Enter' && !event.ctrlKey && !event.metaKey) {
			// Enter takes the one that is pointed at, and does not send the form.
			if (!searching && matches[active]) choose(matches[active]);
			event.preventDefault();
		} else if (event.key === 'Tab') {
			if (!searching && matches[active] && text.trim() !== '' && value === '')
				choose(matches[active]);
		} else if (event.key === 'Escape') {
			open = false;
			event.preventDefault();
			event.stopPropagation();
		}
	}

	$effect(() => {
		if (!list || !input) return;
		if (open && matches.length >= 0) {
			const box = input.getBoundingClientRect();
			list.style.top = `${box.bottom + 4}px`;
			list.style.left = `${box.left}px`;
			list.style.minWidth = `${Math.max(box.width, 300)}px`;
			if (!list.matches(':popover-open')) list.showPopover();
		} else if (list.matches(':popover-open')) list.hidePopover();
	});

	$effect(() => {
		if (!open || !list) return;
		void active;
		void tick().then(() =>
			list?.querySelector(`[data-index="${active}"]`)?.scrollIntoView({ block: 'nearest' })
		);
	});
</script>

<svelte:window onresize={() => (open = false)} />

<input
	bind:this={input}
	bind:value={text}
	{id}
	type="text"
	role="combobox"
	autocomplete="off"
	autocapitalize="none"
	spellcheck="false"
	{placeholder}
	{disabled}
	aria-autocomplete="list"
	aria-expanded={open}
	aria-controls="{id}-list"
	aria-activedescendant={open && matches[active] ? `${id}-option-${active}` : undefined}
	aria-labelledby={labelledby}
	aria-describedby={describedby}
	aria-invalid={invalid ? 'true' : undefined}
	class={cn(
		'h-8 w-full rounded-lg border border-input bg-background px-2 text-sm outline-none',
		'focus-visible:border-ring focus-visible:ring-3 focus-visible:ring-ring/50',
		'aria-invalid:border-destructive aria-invalid:ring-3 aria-invalid:ring-destructive/20',
		'disabled:cursor-not-allowed disabled:opacity-50 dark:bg-input/30',
		className
	)}
	{oninput}
	{onkeydown}
	onclick={() => {
		if (!open) show();
	}}
	onblur={settle}
	{...rest}
/>
<ul
	bind:this={list}
	id="{id}-list"
	role="listbox"
	popover="manual"
	aria-labelledby={labelledby}
	class="fixed m-0 max-h-72 overflow-y-auto rounded-lg border bg-popover p-1 text-sm text-popover-foreground shadow-md"
>
	{#each matches as choice, index (choice.id)}
		<!-- Chosen with the keyboard from the field; the pointer may click too. -->
		<!-- svelte-ignore a11y_click_events_have_key_events -->
		<li
			id="{id}-option-{index}"
			role="option"
			data-index={index}
			aria-selected={index === active}
			class="flex cursor-default gap-3 rounded-md px-2 py-1 aria-selected:bg-accent aria-selected:text-accent-foreground"
			onmousedown={(event) => event.preventDefault()}
			onclick={() => {
				choose(choice);
				input?.focus();
			}}
		>
			<span class="w-16 shrink-0 font-mono">{choice.number}</span>
			<span class="truncate">{choice.name}</span>
			{#if choice.detail}
				<span class="ml-auto pl-3 text-xs text-muted-foreground">{choice.detail}</span>
			{/if}
		</li>
	{:else}
		<li
			role="option"
			aria-selected="false"
			aria-disabled="true"
			class="px-2 py-1 text-muted-foreground"
		>
			{searching ? i18n.t.app.loading : emptyText}
		</li>
	{/each}
</ul>
