<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Where a code of the second factor is typed: six digits from the
authenticator app, or a recovery code, which has letters in it. Marked as
a one-time code, so that a phone or a password manager that has the secret
can fill it in.
-->
<script lang="ts">
	import { Input } from '#lib/components/ui/input/index.js';

	let {
		id,
		value = $bindable(''),
		invalid = false,
		describedby
	}: {
		id: string;
		value?: string;
		invalid?: boolean;
		describedby?: string;
	} = $props();
</script>

<Input
	{id}
	name="one-time-code"
	type="text"
	class="max-w-56 font-mono tracking-wider"
	bind:value
	autocomplete="one-time-code"
	autocapitalize="none"
	autocorrect="off"
	spellcheck="false"
	required
	maxlength={64}
	enterkeyhint="done"
	aria-invalid={invalid ? 'true' : undefined}
	aria-describedby={describedby}
/>
