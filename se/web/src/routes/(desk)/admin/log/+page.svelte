<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The gateway's log, for an administrator of the organisation: sign-ins,
and every change to users, links, keys, members and companies.
-->
<script lang="ts">
	import { onMount, untrack } from 'svelte';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import LogTable from '#lib/components/app/log-table.svelte';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	const t = $derived(i18n.t);
	const d = $derived(t.desk);

	let entries = $state<Schemas['AuditEntry'][] | null>(null);
	let next = $state('');
	let companies = $state<Schemas['CompanyAccess'][]>([]);
	let company = $state('');
	let failure = $state('');
	let busy = $state(false);
	const names = $derived(Object.fromEntries(companies.map((one) => [one.id, one.name])));

	async function load(more = false) {
		if (busy) return;
		busy = true;
		try {
			const page = await unwrap(
				api.GET('/audit-log', {
					params: {
						query: {
							limit: 50,
							...(company ? { company } : {}),
							...(more && next ? { after: next } : {})
						}
					}
				})
			);
			entries = more && entries ? [...entries, ...page.items] : page.items;
			next = page.next ?? '';
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	onMount(async () => {
		try {
			companies = (await unwrap(api.GET('/companies', { params: { query: { all: true } } }))).items;
		} catch {
			// The log is shown without the names of the companies, then.
		}
	});

	$effect(() => {
		void company;
		untrack(() => void load());
	});
</script>

<svelte:head><title>{d.logTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<h1 class="text-2xl font-semibold tracking-tight">{d.logTitle}</h1>
	<p class="max-w-3xl text-sm text-muted-foreground">{d.logHelp}</p>

	<div class="flex flex-col gap-1.5">
		<Label for="log-company">{d.logCompany}</Label>
		<NativeSelect id="log-company" name="log-company" class="w-64" bind:value={company}>
			<option value="">{d.logAll}</option>
			{#each companies as one (one.id)}
				<option value={one.id}>{one.name}</option>
			{/each}
		</NativeSelect>
	</div>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{d.loadFailed}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if entries === null}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<LogTable {entries} caption={d.logTitle} companies={names} />
		{#if next}
			<div>
				<Button type="button" variant="outline" disabled={busy} onclick={() => load(true)}>
					{d.more}
				</Button>
			</div>
		{/if}
	{/if}
</div>
