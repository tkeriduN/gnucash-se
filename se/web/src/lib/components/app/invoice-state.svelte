<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

How an invoice stands, in a word: a draft, to be paid, overdue, settled.
-->
<script lang="ts">
	import type { Schemas } from '#lib/api/client.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { standing } from '#lib/invoices/form.js';

	let {
		row
	}: {
		row: Pick<Schemas['InvoiceRow'], 'state' | 'credit' | 'open' | 'total' | 'to_pay' | 'due'>;
	} = $props();

	const now = $derived(standing(row, today()));
	const variant = $derived(
		now === 'overdue'
			? 'destructive'
			: now === 'settled' || now === 'draft'
				? 'secondary'
				: 'outline'
	);
</script>

<Badge {variant}>{i18n.t.invoices.states[now]}</Badge>
