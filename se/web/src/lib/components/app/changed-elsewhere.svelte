<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Above a form: somebody else has saved what is being changed in it. What
is written here stays until the reader asks for what is saved now.
-->
<script lang="ts">
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	let { who, onread }: { who: string; onread: () => void } = $props();

	const l = $derived(i18n.t.live);
</script>

<Alert.Root role="alert" class="border-amber-600/50" data-changed-elsewhere>
	<Alert.Description class="flex flex-col items-start gap-2">
		<p>{l.changedElsewhere(who)}</p>
		<Button type="button" variant="outline" size="sm" onclick={onread}>{l.readAgain}</Button>
	</Alert.Description>
</Alert.Root>
