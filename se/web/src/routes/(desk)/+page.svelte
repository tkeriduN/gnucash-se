<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The start: on to the company. A book host has one, and so has many a
user behind the gateway: they are taken straight to it. One who has
several chooses here; the companies of one who is in several
organisations are listed under the organisation that each belongs to. On
a person's own machine this is the list of the companies on it, each of
which is opened in a window of its own.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { ApiError, type Schemas } from '#lib/api/client.js';
	import LocalStart from '#lib/components/app/local-start.svelte';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';

	const t = $derived(i18n.t);
	let companies = $state<Schemas['CompanyAccess'][] | null>(null);
	let failure = $state('');

	type Group = { id: string; name: string; companies: Schemas['CompanyAccess'][] };
	/** The companies by the organisation that they belong to, in the
	 *  order that the server gave them. */
	const groups = $derived.by(() => {
		const found: Group[] = [];
		for (const one of companies ?? []) {
			const id = one.organisation?.id ?? '';
			let group = found.find((each) => each.id === id);
			if (!group) {
				group = { id, name: one.organisation?.name ?? '', companies: [] };
				found.push(group);
			}
			group.companies.push(one);
		}
		return found;
	});

	onMount(async () => {
		// On one's own machine the list has a page of its own, and nobody
		// is taken into a company without having asked for it.
		if (session.local) return;
		try {
			const [found] = await Promise.all([company.list(), session.readOrganisations()]);
			// The only company there is needs no choosing, unless the user
			// came here to see the list (from the menu of a company), or an
			// organisation has asked them in: that is said here, and is
			// never seen by one who is taken past.
			if (
				found.length === 1 &&
				!page.url.searchParams.has('list') &&
				session.invitations.length === 0
			)
				await goto(resolve('/c/[company]', { company: found[0].id }), { replaceState: true });
			else companies = found;
		} catch (error) {
			failure = i18n.error(error instanceof ApiError ? error.code : undefined);
		}
	});
</script>

<svelte:head>
	<title>{session.local ? t.app.name : `${t.session.chooseCompany} – ${t.app.name}`}</title>
</svelte:head>

{#snippet list(listed: Schemas['CompanyAccess'][], label: string)}
	<ul class="flex flex-col gap-2" aria-label={label}>
		{#each listed as one (one.id)}
			<li>
				<a
					href={resolve('/c/[company]', { company: one.id })}
					class="flex items-center gap-3 rounded-lg border bg-background px-4 py-3 outline-none hover:bg-accent focus-visible:ring-3 focus-visible:ring-ring/50"
				>
					<span class="flex min-w-0 flex-1 flex-col">
						<span class="truncate font-medium">{one.name}</span>
						{#if one.organisation_number}
							<span class="text-sm text-muted-foreground">{one.organisation_number}</span>
						{/if}
					</span>
					{#if one.state !== 'ready'}
						<Badge variant="outline">{t.session.companyStates[one.state]}</Badge>
					{/if}
					{#if one.role}
						<Badge variant="secondary">{t.session.roles[one.role]}</Badge>
					{/if}
				</a>
			</li>
		{/each}
	</ul>
{/snippet}

{#if session.local}
	<LocalStart />
{:else if companies}
	<div class="mx-auto flex max-w-xl flex-col gap-4">
		<div class="flex flex-col gap-1">
			<h1 class="text-2xl font-semibold tracking-tight">{t.session.chooseCompany}</h1>
			<p class="text-sm text-muted-foreground">
				{t.session.signedInAs}
				{session.displayName || session.user}
			</p>
		</div>
		{#if companies.length === 0}
			<p class="text-sm text-muted-foreground">{t.session.noCompanies}</p>
		{:else}
			{#if groups.length > 1}
				{#each groups as group (group.id)}
					<section class="flex flex-col gap-2">
						<h2 class="text-sm font-medium text-muted-foreground">
							{t.organisations.companiesOf(group.name)}
						</h2>
						{@render list(group.companies, t.organisations.companiesOf(group.name))}
					</section>
				{/each}
			{:else}
				{@render list(companies, t.session.companies)}
			{/if}
		{/if}
	</div>
{:else}
	<p class="text-sm text-muted-foreground" role="status">{failure || t.app.loading}</p>
{/if}
