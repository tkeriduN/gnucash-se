<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->
<script lang="ts">
	import * as Card from '#lib/components/ui/card/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	const t = $derived(i18n.t);
	const info = $derived(company.info);
</script>

{#if info}
	<div class="mx-auto flex max-w-3xl flex-col gap-4">
		<h1 class="text-xl font-semibold">{info.name}</h1>
		<Card.Root>
			<Card.Content>
				<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-2 text-sm">
					{#if info.organisation_number}
						<dt class="text-muted-foreground">{t.company.organisationNumber}</dt>
						<dd>{info.organisation_number}</dd>
					{/if}
					<dt class="text-muted-foreground">{t.company.currency}</dt>
					<dd>{info.currency}</dd>
					<dt class="text-muted-foreground">{t.company.fiscalYearStart}</dt>
					<dd>{info.fiscal_year_start}</dd>
					<dt class="text-muted-foreground">{t.company.defaultSeries}</dt>
					<dd>{info.default_series}</dd>
					<dt class="text-muted-foreground">{t.company.postedThrough}</dt>
					<dd>{info.lock_date ?? t.company.nothingPosted}</dd>
				</dl>
			</Card.Content>
		</Card.Root>
	</div>
{/if}
