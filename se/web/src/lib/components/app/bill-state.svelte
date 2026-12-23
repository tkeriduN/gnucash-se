<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

How an invoice from a supplier stands, in a word.
-->
<script lang="ts">
	import type { Schemas } from '#lib/api/client.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import InvoiceState from './invoice-state.svelte';

	let {
		row
	}: {
		row: Pick<Schemas['SupplierInvoiceRow'], 'voided' | 'credit' | 'open' | 'due'> & {
			total?: string;
		};
	} = $props();
</script>

{#if row.voided}
	<Badge variant="secondary">{i18n.t.supplierInvoices.voidBadge}</Badge>
{:else}
	<InvoiceState row={{ ...row, state: 'issued' }} />
{/if}
