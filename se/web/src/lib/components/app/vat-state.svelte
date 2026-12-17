<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

How a VAT period stands: running, not reported, reported, or reported and
changed since.
-->
<script lang="ts">
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { VatPeriod } from '#lib/vat/periods.js';

	let { period }: { period: Pick<VatPeriod, 'state' | 'ended'> } = $props();

	const v = $derived(i18n.t.vat);
</script>

{#if period.state === 'open' && !period.ended}
	<Badge variant="outline">{v.running}</Badge>
{:else}
	<Badge
		variant={period.state === 'reported'
			? 'default'
			: period.state === 'changed'
				? 'destructive'
				: 'secondary'}
	>
		{v.states[period.state]}
	</Badge>
{/if}
