<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What the company has sent by mail: the log that the gateway keeps of every
message, with the checksums of its attachments. The files themselves are
not kept; a report can be made again from the books.
-->
<script lang="ts">
	import SentMail from '#lib/components/app/sent-mail.svelte';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { PageProps } from './$types';

	let { params }: PageProps = $props();

	const t = $derived(i18n.t);
	const m = $derived(t.mail);
</script>

<svelte:head><title>{m.sentTitle} – {company.info?.name ?? t.app.name}</title></svelte:head>

<div class="mx-auto flex max-w-6xl flex-col gap-4">
	<h1 class="text-xl font-semibold">{m.sentTitle}</h1>
	<p class="max-w-3xl text-sm text-muted-foreground">{m.sentHelp}</p>
	{#key params.company}
		<SentMail companyId={params.company} caption={m.sentTitle} />
	{/key}
</div>
