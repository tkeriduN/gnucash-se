<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The members of the company, for its administrator.
-->
<script lang="ts">
	import MembersPanel from '#lib/components/app/members-panel.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
</script>

<svelte:head><title>{t.desk.membersTitle} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-4xl flex-col gap-6">
	<h1 class="text-2xl font-semibold tracking-tight">{t.desk.membersTitle}</h1>
	{#if company.can('members.manage')}
		<MembersPanel companyId={params.company} />
	{:else}
		<Alert.Root variant="destructive">
			<Alert.Description>{i18n.error('auth.forbidden')}</Alert.Description>
		</Alert.Root>
	{/if}
</div>
