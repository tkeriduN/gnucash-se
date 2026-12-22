<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What of a SIE file does not come into the books: rows that were changed in
the other program, and what the books here have no place for. When there is
nothing of the kind, that is said.
-->
<script lang="ts">
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { SieCheck } from '#lib/sie/import.js';

	let { check }: { check: SieCheck } = $props();

	const l = $derived(i18n.t.sie.left);
	const changed = $derived(check.changed_rows.added + check.changed_rows.removed > 0);
	const textOf = (one: SieCheck['not_read'][number]) =>
		one.what === 'record' ? l.record(one.record ?? '', one.count) : l.what[one.what](one.count);
</script>

<section class="flex flex-col gap-2 text-sm" aria-labelledby="sie-left" data-testid="sie-left">
	<h3 id="sie-left" class="font-semibold">{l.title}</h3>
	{#if changed}
		<p>{l.changed(check.changed_rows.added, check.changed_rows.removed, check.program ?? '')}</p>
	{/if}
	{#if check.not_read.length > 0}
		<ul class="flex list-outside list-disc flex-col gap-1 pl-5">
			{#each check.not_read as one (one.what + (one.record ?? ''))}<li>{textOf(one)}</li>{/each}
		</ul>
	{:else}
		<p>{changed ? l.allElse : l.all}</p>
	{/if}
</section>
