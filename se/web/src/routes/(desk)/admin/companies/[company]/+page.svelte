<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The members of a company, as an administrator of the organisation sees to
them: also of a company that they have no role in themselves.
-->
<script lang="ts">
	import ArrowLeftIcon from '@lucide/svelte/icons/arrow-left';
	import { untrack } from 'svelte';
	import { resolve } from '$app/paths';
	import { api, unwrap } from '#lib/api/client.js';
	import MembersPanel from '#lib/components/app/members-panel.svelte';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const d = $derived(t.desk);
	let name = $state('');

	$effect(() => {
		const id = params.company;
		void untrack(async () => {
			try {
				const all = await unwrap(api.GET('/companies', { params: { query: { all: true } } }));
				name = all.items.find((one) => one.id === id)?.name ?? '';
			} catch {
				// The panel says what is wrong.
			}
		});
	});
</script>

<svelte:head><title>{name ? d.membersOf(name) : d.membersTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<a
		href={resolve('/(desk)/admin/companies')}
		class="flex items-center gap-1.5 text-sm text-muted-foreground underline-offset-2 hover:text-foreground hover:underline"
	>
		<ArrowLeftIcon class="size-4" aria-hidden="true" />
		{d.companiesTitle}
	</a>
	<h1 class="text-2xl font-semibold tracking-tight">
		{name ? d.membersOf(name) : d.membersTitle}
	</h1>
	<MembersPanel companyId={params.company} />
</div>
