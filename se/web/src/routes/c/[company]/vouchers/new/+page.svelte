<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd
-->
<script lang="ts">
	import { i18n } from '#lib/i18n/index.svelte.js';

	const t = $derived(i18n.t);
</script>

<div class="mx-auto flex max-w-3xl flex-col gap-2">
	<h1 class="text-xl font-semibold">{t.nav.newVoucher}</h1>
	<p class="text-sm text-muted-foreground">{t.common.comingSoon}</p>
</div>
