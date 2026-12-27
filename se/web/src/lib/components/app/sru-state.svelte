<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

How the tax form rows of a fiscal year stand: the year is not over, no
files have been made, the files say what the books say, or they do not.
-->
<script lang="ts">
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { SruYear } from '#lib/sru/statement.js';

	let { state, ended }: { state: SruYear['state']; ended: boolean } = $props();

	const s = $derived(i18n.t.sru);
</script>

{#if state === 'open' && !ended}
	<Badge variant="outline">{s.running}</Badge>
{:else}
	<Badge
		variant={state === 'filed'
			? 'default'
			: state === 'changed'
				? 'destructive'
				: state === 'none'
					? 'outline'
					: 'secondary'}
	>
		{s.states[state]}
	</Badge>
{/if}
