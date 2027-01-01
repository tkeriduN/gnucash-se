<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Above a list of which more than the first page is shown: it has changed
since it was read. Reading it again is the reader's choice, since it takes
them back to the top.
-->
<script lang="ts">
	import { Button } from '#lib/components/ui/button/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { Paged } from '#lib/live/live.svelte.js';

	let { paged }: { paged: Paged } = $props();

	const l = $derived(i18n.t.live);
</script>

{#if paged.stale}
	<div
		class="sticky top-14 z-[5] flex flex-wrap items-center gap-3 rounded-md border bg-muted px-3 py-2 text-sm shadow-sm"
		role="status"
		data-list-changed
	>
		<span>{l.changedList}</span>
		<Button type="button" size="sm" variant="outline" onclick={() => paged.again()}>
			{l.readAgain}
		</Button>
	</div>
{/if}
