<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->
<script lang="ts">
	import { onDestroy, untrack } from 'svelte';
	import AppShell from '#lib/components/app/app-shell.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { follow, live } from '#lib/live/live.svelte.js';
	import type { LayoutProps } from './$types';

	let { children, params }: LayoutProps = $props();

	const t = $derived(i18n.t);

	/* When the company of the address changes, and only then: opening the
	 * company reads what is known of it and writes it anew, and an effect
	 * that followed that would open it again without end. */
	$effect(() => {
		const id = params.company;
		untrack(() => {
			void company.open(id);
			void company.aboutServer();
		});
	});
	/* What others do in the company is listened for once it is open. */
	$effect(() => {
		const id = params.company;
		const ready = company.state === 'ready';
		untrack(() => {
			if (ready) live.open(id);
			else if (company.state !== 'loading') live.close();
		});
	});
	/* The lock date, the fiscal years and the settings are part of what the
	 * company says of itself, and many pages show them. */
	follow(
		() => ['company'],
		() => company.refresh(),
		true
	);
	onDestroy(() => {
		live.close();
		company.close();
	});
</script>

<svelte:head>
	<title>{company.info ? `${company.info.name} – ${t.app.name}` : t.app.name}</title>
</svelte:head>

<AppShell companyId={params.company}>
	{#if company.state === 'ready'}
		{@render children()}
	{:else if company.state === 'loading'}
		<!-- The server answers at once, also while it reads the books: the
		     user is told, instead of being left with an empty page. -->
		<Alert.Root role="status">
			<Alert.Title>{t.company.loadingTitle}</Alert.Title>
			<Alert.Description>
				{company.error?.code === 'company.too-many-open'
					? i18n.error(company.error.code)
					: t.company.loading}
			</Alert.Description>
		</Alert.Root>
	{:else if company.state === 'reload-required'}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.company.reloadTitle}</Alert.Title>
			<Alert.Description>{t.company.reload}</Alert.Description>
		</Alert.Root>
	{:else if company.state === 'missing' || company.state === 'failed'}
		<Alert.Root variant="destructive">
			<Alert.Title>{t.showcase.errorTitle}</Alert.Title>
			<Alert.Description>{i18n.error(company.error?.code)}</Alert.Description>
		</Alert.Root>
	{:else}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{/if}
</AppShell>
