<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A field for a password: hidden as it is typed, shown if its user asks.
What kind of password it is (the one there is, or a new one) is said to
the browser, so that a password manager fills in or suggests the right
thing.
-->
<script lang="ts">
	import EyeIcon from '@lucide/svelte/icons/eye';
	import EyeOffIcon from '@lucide/svelte/icons/eye-off';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	let {
		id,
		value = $bindable(''),
		kind,
		minlength,
		invalid = false,
		describedby
	}: {
		id: string;
		value?: string;
		kind: 'current-password' | 'new-password';
		minlength?: number;
		invalid?: boolean;
		describedby?: string;
	} = $props();

	let shown = $state(false);
	const t = $derived(i18n.t);
</script>

<div class="flex gap-1">
	<Input
		{id}
		name={id}
		type={shown ? 'text' : 'password'}
		bind:value
		autocomplete={kind}
		autocapitalize="none"
		autocorrect="off"
		spellcheck="false"
		required
		{minlength}
		maxlength={1024}
		enterkeyhint="done"
		aria-invalid={invalid ? 'true' : undefined}
		aria-describedby={describedby}
	/>
	<Button
		type="button"
		variant="outline"
		size="icon"
		aria-pressed={shown}
		aria-label={t.session.showPassword}
		title={t.session.showPassword}
		onclick={() => (shown = !shown)}
	>
		{#if shown}
			<EyeOffIcon aria-hidden="true" />
		{:else}
			<EyeIcon aria-hidden="true" />
		{/if}
	</Button>
</div>
