<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The server's mail account, for an administrator of the organisation: the
one that sends the links of new users, and what it has sent. The companies
send from accounts of their own, under their settings.
-->
<script lang="ts">
	import MailAccount from '#lib/components/app/mail-account.svelte';
	import SentMail from '#lib/components/app/sent-mail.svelte';
	import { i18n } from '#lib/i18n/index.svelte.js';

	const t = $derived(i18n.t);
	const m = $derived(t.mail);

	// What of the log is used: typed here, as the linter does not see into .svelte files.
	let log = $state<{ refresh: () => void }>();
</script>

<svelte:head><title>{m.serverAccountTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<h1 class="text-2xl font-semibold tracking-tight">{m.serverAccountTitle}</h1>
	<p class="max-w-3xl text-sm text-muted-foreground">{m.serverAccountHelp}</p>
	<MailAccount mayChange onchanged={() => log?.refresh()} />
	<section class="flex flex-col gap-3" aria-labelledby="server-mail-sent">
		<h2 id="server-mail-sent" class="text-base font-semibold">{m.sentTitle}</h2>
		<p class="text-sm text-muted-foreground">{m.serverSentHelp}</p>
		<SentMail bind:this={log} caption={m.sentTitle} />
	</section>
</div>
