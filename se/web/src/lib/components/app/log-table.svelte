<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Entries of the gateway's log: who did what to users, keys, members and
companies, and when.
-->
<script lang="ts">
	import type { Schemas } from '#lib/api/client.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	let {
		entries,
		caption,
		companies = {}
	}: {
		entries: Schemas['AuditEntry'][];
		caption: string;
		/** The names of the companies, by id; without it the column is left out. */
		companies?: Record<string, string> | null;
	} = $props();

	const t = $derived(i18n.t);
	const d = $derived(t.desk);

	/* What the entry is about, in a few words: the user, the key's name,
	 * the role that was given. */
	function about(entry: Schemas['AuditEntry']): string {
		const detail = (entry.detail ?? {}) as Record<string, unknown>;
		const parts: string[] = [];
		if (entry.target_type === 'user' && entry.target && entry.target !== entry.actor)
			parts.push(entry.target);
		// An organisation, for whoever looks after the server: which one, and
		// what it is called or is from here on.
		if (typeof detail.organisation === 'string') parts.push(detail.organisation);
		if (typeof detail.name === 'string' && detail.name !== detail.organisation)
			parts.push(detail.name);
		if (typeof detail.slug === 'string') parts.push(detail.slug);
		if (typeof detail.suspended === 'boolean')
			parts.push(detail.suspended ? t.organisations.suspended : t.organisations.active);
		if (typeof detail.role === 'string' && detail.role in t.session.roles)
			parts.push(t.session.roles[detail.role as keyof typeof t.session.roles]);
		return parts.join(' · ');
	}
</script>

{#if entries.length === 0}
	<p class="text-sm text-muted-foreground">{d.noEntries}</p>
{:else}
	<!-- On a narrow screen the table scrolls sideways, and has to be
	     reached with the keyboard to be scrolled. -->
	<!-- svelte-ignore a11y_no_noninteractive_tabindex -->
	<div class="overflow-x-auto rounded-lg border" role="region" aria-label={caption} tabindex="0">
		<table class="w-full text-sm">
			<caption class="sr-only">{caption}</caption>
			<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
				<tr class="border-b">
					<th scope="col" class="w-40 px-3 py-2 font-medium">{d.when}</th>
					<th scope="col" class="px-3 py-2 font-medium">{d.who}</th>
					<th scope="col" class="px-3 py-2 font-medium">{d.what}</th>
					<th scope="col" class="px-3 py-2 font-medium">{d.about}</th>
					{#if companies}
						<th scope="col" class="px-3 py-2 font-medium">{d.logCompany}</th>
					{/if}
				</tr>
			</thead>
			<tbody>
				{#each entries as entry (entry.id)}
					<tr class="border-b last:border-b-0">
						<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">{localMoment(entry.at)}</td>
						<td class="px-3 py-2">{entry.actor || d.unknownUser}</td>
						<td class="px-3 py-2">{d.logActions[entry.action] ?? entry.action}</td>
						<td class="px-3 py-2">{about(entry)}</td>
						{#if companies}
							<td class="px-3 py-2">
								{entry.company ? (companies[entry.company] ?? entry.company.slice(0, 8)) : ''}
							</td>
						{/if}
					</tr>
				{/each}
			</tbody>
		</table>
	</div>
{/if}
