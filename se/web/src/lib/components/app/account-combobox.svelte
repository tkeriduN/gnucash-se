<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The field where an account is chosen: type a number or a part of a name,
and pick from what matches. The ARIA combobox pattern with a list: the
focus stays in the field, and the list is pointed into from there.

Keys, while the list is open: arrow down and up move in it, Enter and Tab
take the pointed-at account, Escape closes it. While it is closed the
keys are the form's to use (the next field, the row above or below).

A hidden account is not offered until something is typed that matches it;
it then comes after the others, and is marked.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { DraftAccount } from '#lib/vouchers/draft.js';
	import { cn } from '#lib/utils.js';

	let {
		accounts,
		value = $bindable(''),
		id,
		labelledby,
		describedby,
		invalid = false,
		emptyText,
		class: className,
		...rest
	}: {
		/** The accounts to choose among, in the order to show them. */
		accounts: readonly DraftAccount[];
		/** The id of the chosen account; "" for none. */
		value?: string;
		id: string;
		labelledby?: string;
		describedby?: string;
		invalid?: boolean;
		/** What the list says when nothing matches. */
		emptyText: string;
		class?: string;
		[key: `data-${string}`]: string | number | undefined;
	} = $props();

	const most = 50;

	let text = $state('');
	let open = $state(false);
	let active = $state(0);
	let input = $state<HTMLInputElement>();
	let list = $state<HTMLUListElement>();
	/* What the field showed for the value it was last given, to tell a
	 * value set from outside from one that was chosen here. */
	let shownFor: string | undefined;

	function shownText(account: DraftAccount | undefined): string {
		return account ? account.number || account.name : '';
	}

	$effect(() => {
		if (value === shownFor) return;
		const account = accounts.find((one) => one.id === value);
		// The accounts may come after the value (a page opened by its
		// address): the field waits for them rather than stay empty.
		if (value && !account) return;
		shownFor = value;
		text = shownText(account);
	});

	/* A number matches from its start, a name anywhere in it; numbers first,
	 * and accounts that are hidden last. */
	const matches = $derived.by(() => {
		const wanted = text.trim().toLocaleLowerCase('sv');
		if (wanted === '') return accounts.filter((account) => !account.hidden).slice(0, most);
		const byNumber = accounts.filter((account) =>
			account.number.toLocaleLowerCase('sv').startsWith(wanted)
		);
		const byName = accounts.filter(
			(account) =>
				!account.number.toLocaleLowerCase('sv').startsWith(wanted) &&
				account.name.toLocaleLowerCase('sv').includes(wanted)
		);
		const found = [...byNumber, ...byName];
		return [
			...found.filter((account) => !account.hidden),
			...found.filter((account) => account.hidden)
		].slice(0, most);
	});

	function choose(account: DraftAccount | undefined) {
		value = account?.id ?? '';
		shownFor = value;
		if (account) text = shownText(account);
		open = false;
	}

	/** What was typed, as an account: the one with that number, or the
	 *  only one that matches. Anything else is no account. */
	function settle() {
		const wanted = text.trim();
		if (wanted === '') return choose(undefined);
		const exact = accounts.find((account) => account.number === wanted);
		if (exact) return choose(exact);
		if (matches.length === 1) return choose(matches[0]);
		value = '';
		shownFor = value;
		open = false;
	}

	function oninput() {
		open = true;
		active = 0;
		// Not an account until it is chosen or the field is left.
		if (value !== '') {
			value = '';
			shownFor = value;
		}
	}

	function onkeydown(event: KeyboardEvent) {
		if (!open) {
			// Closed, the arrows are the form's: only Alt+arrow down opens the list.
			if (event.key === 'ArrowDown' && event.altKey) {
				open = true;
				active = 0;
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
			// The account is taken; the form then goes on to the next field.
			if (matches[active]) choose(matches[active]);
			else settle();
		} else if (event.key === 'Tab') {
			if (matches[active] && text.trim() !== '') choose(matches[active]);
			else settle();
		} else if (event.key === 'Escape') {
			open = false;
			event.preventDefault();
			event.stopPropagation();
		}
	}

	/* The list is drawn above everything else, so that the frame of a
	 * table that scrolls does not cut it off; it is put under the field. */
	$effect(() => {
		if (!list || !input) return;
		if (open && matches.length >= 0) {
			const box = input.getBoundingClientRect();
			list.style.top = `${box.bottom + 4}px`;
			list.style.left = `${box.left}px`;
			list.style.minWidth = `${Math.max(box.width, 320)}px`;
			if (!list.matches(':popover-open')) list.showPopover();
		} else if (list.matches(':popover-open')) list.hidePopover();
	});

	$effect(() => {
		if (!open || !list) return;
		void tick().then(() =>
			list?.querySelector(`[data-index="${active}"]`)?.scrollIntoView({ block: 'nearest' })
		);
	});
</script>

<svelte:window onscroll={() => (open = false)} onresize={() => (open = false)} />

<input
	bind:this={input}
	bind:value={text}
	{id}
	type="text"
	role="combobox"
	autocomplete="off"
	autocapitalize="none"
	spellcheck="false"
	aria-autocomplete="list"
	aria-expanded={open}
	aria-controls="{id}-list"
	aria-activedescendant={open && matches[active] ? `${id}-option-${active}` : undefined}
	aria-labelledby={labelledby}
	aria-describedby={describedby}
	aria-invalid={invalid ? 'true' : undefined}
	class={cn(
		'h-8 w-full rounded-lg border border-input bg-background px-2 font-mono text-sm outline-none',
		'focus-visible:border-ring focus-visible:ring-3 focus-visible:ring-ring/50',
		'aria-invalid:border-destructive aria-invalid:ring-3 aria-invalid:ring-destructive/20',
		'dark:bg-input/30',
		className
	)}
	{oninput}
	{onkeydown}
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
	{#each matches as account, index (account.id)}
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
				choose(account);
				input?.focus();
			}}
		>
			<span class="w-14 shrink-0 font-mono">{account.number}</span>
			<span class="truncate">{account.name}</span>
			{#if account.hidden}
				<Badge variant="outline">{i18n.t.accounts.hiddenBadge}</Badge>
			{/if}
			{#if account.currency}
				<span class="ml-auto pl-3 text-xs text-muted-foreground">{account.currency}</span>
			{/if}
		</li>
	{:else}
		<li
			role="option"
			aria-selected="false"
			aria-disabled="true"
			class="px-2 py-1 text-muted-foreground"
		>
			{emptyText}
		</li>
	{/each}
</ul>
