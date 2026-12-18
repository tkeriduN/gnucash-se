<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The log of what was sent from a mail account, latest first: when, by whom,
to whom, the subject, the attachments with their checksums, and whether the
mail server took it. A company's, or the server's with the invitations.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { localMoment } from '#lib/dates.js';
	import { formatSize } from '#lib/documents/files.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	type Sent = Schemas['SentMail'];

	let { companyId, caption }: { companyId?: string; caption: string } = $props();

	const t = $derived(i18n.t);
	const m = $derived(t.mail);

	let items = $state<Sent[] | null>(null);
	let next = $state('');
	let failure = $state('');
	let busy = $state(false);

	async function read(after: string) {
		const query = { limit: 50, ...(after ? { after } : {}) };
		return companyId
			? unwrap(
					api.GET('/companies/{company}/mail', {
						params: { path: { company: companyId }, query }
					})
				)
			: unwrap(api.GET('/mail', { params: { query } }));
	}

	async function load(more = false) {
		if (busy) return;
		busy = true;
		try {
			const page = await read(more ? next : '');
			items = more && items ? [...items, ...page.items] : page.items;
			next = page.next ?? '';
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}
	onMount(() => void load());

	/** Read again: after something was sent from the page. */
	export function refresh() {
		void load();
	}
</script>

{#if failure}
	<Alert.Root variant="destructive" role="alert">
		<Alert.Title>{t.desk.loadFailed}</Alert.Title>
		<Alert.Description>{failure}</Alert.Description>
	</Alert.Root>
{:else if items === null}
	<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
{:else if items.length === 0}
	<p class="text-sm text-muted-foreground" role="status">{m.nothingSent}</p>
{:else}
	<div class="overflow-x-auto rounded-lg border">
		<table class="w-full text-sm">
			<caption class="sr-only">{caption}</caption>
			<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
				<tr class="border-b">
					<th scope="col" class="px-3 py-2 font-medium">{m.at}</th>
					<th scope="col" class="px-3 py-2 font-medium">{m.sender}</th>
					<th scope="col" class="px-3 py-2 font-medium">{m.recipients}</th>
					<th scope="col" class="px-3 py-2 font-medium">{m.subject}</th>
					<th scope="col" class="px-3 py-2 font-medium">{m.attachments}</th>
					<th scope="col" class="px-3 py-2 font-medium">{m.outcome}</th>
				</tr>
			</thead>
			<tbody>
				{#each items as item (item.id)}
					<tr class="border-b align-top last:border-b-0">
						<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">{localMoment(item.at)}</td>
						<td class="px-3 py-2">{item.sender}</td>
						<td class="px-3 py-2 break-all">{item.to.join(', ')}</td>
						<td class="min-w-48 px-3 py-2">
							{item.subject}
							{#if item.kind !== 'message'}
								<Badge variant="secondary" class="ml-1">{m.kinds[item.kind]}</Badge>
							{/if}
						</td>
						<td class="px-3 py-2">
							{#each item.attachments as attachment (attachment.sha256 + attachment.name)}
								<p>{attachment.name} ({formatSize(attachment.size, i18n.language)})</p>
								<p class="font-mono text-xs break-all text-muted-foreground">
									{m.checksum(attachment.sha256)}
								</p>
							{/each}
						</td>
						<td class="min-w-40 px-3 py-2">
							{#if item.sent}
								<Badge variant="secondary">{m.delivered}</Badge>
							{:else}
								<Badge variant="destructive">{m.notDelivered}</Badge>
								{#if item.code}
									<p class="mt-1 text-xs">{i18n.error(item.code)}</p>
								{/if}
							{/if}
							{#if item.reply}
								<p class="mt-1 font-mono text-xs break-all text-muted-foreground">{item.reply}</p>
							{/if}
						</td>
					</tr>
				{/each}
			</tbody>
		</table>
	</div>
	{#if next}
		<div>
			<Button type="button" variant="outline" disabled={busy} onclick={() => load(true)}>
				{m.more}
			</Button>
		</div>
	{/if}
{/if}
