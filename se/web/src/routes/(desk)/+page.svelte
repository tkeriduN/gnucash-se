<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The start: on to the company. A book host has one, and so has many a
user behind the gateway: they are taken straight to it. One who has
several chooses here.
-->
<script lang="ts">
	import LogOutIcon from '@lucide/svelte/icons/log-out';
	import { onMount } from 'svelte';
	import { goto } from '$app/navigation';
	import { resolve } from '$app/paths';
	import { page } from '$app/state';
	import { ApiError, type Schemas } from '#lib/api/client.js';
	import EntryFrame from '#lib/components/app/entry-frame.svelte';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Card from '#lib/components/ui/card/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';

	const t = $derived(i18n.t);
	let companies = $state<Schemas['CompanyAccess'][] | null>(null);
	let failure = $state('');

	onMount(async () => {
		try {
			const found = await company.list();
			// The only company there is needs no choosing, unless the user
			// came here to see the list (from the menu of a company).
			if (found.length === 1 && !page.url.searchParams.has('list'))
				await goto(resolve('/c/[company]', { company: found[0].id }), { replaceState: true });
			else companies = found;
		} catch (error) {
			failure = i18n.error(error instanceof ApiError ? error.code : undefined);
		}
	});
</script>

{#if companies}
	<EntryFrame title={t.session.chooseCompany}>
		{#snippet actions()}
			<Button variant="ghost" size="sm" class="gap-2" onclick={() => session.signOut()}>
				<LogOutIcon aria-hidden="true" />
				{t.session.signOut}
			</Button>
		{/snippet}
		<Card.Root class="w-full max-w-xl">
			<Card.Header>
				<Card.Title><h1 class="text-lg">{t.session.chooseCompany}</h1></Card.Title>
				<Card.Description>
					{t.session.signedInAs}
					{session.displayName || session.user}
				</Card.Description>
			</Card.Header>
			<Card.Content>
				{#if companies.length === 0}
					<p class="text-sm text-muted-foreground">{t.session.noCompanies}</p>
				{:else}
					<ul class="flex flex-col gap-2" aria-label={t.session.companies}>
						{#each companies as one (one.id)}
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
				{/if}
			</Card.Content>
		</Card.Root>
	</EntryFrame>
{:else}
	<main id="main" class="flex min-h-svh items-center justify-center p-4" role="status">
		<p class="text-sm text-muted-foreground">{failure || t.app.loading}</p>
	</main>
{/if}
