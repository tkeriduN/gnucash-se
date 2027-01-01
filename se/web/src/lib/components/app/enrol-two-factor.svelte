<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What a user is shown who has signed in where the organisation asks for a
second factor and has none: the way to turn one on, and nothing else. The
server lets the session reach nothing more until then.
Design: docs/design/22-sign-in.md, section 2.
-->
<script lang="ts">
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Card from '#lib/components/ui/card/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import EntryFrame from './entry-frame.svelte';
	import TwoFactorSetup from './two-factor-setup.svelte';

	const t = $derived(i18n.t);
	const f = $derived(t.twoFactor);
</script>

<EntryFrame title={f.enrolTitle}>
	{#snippet actions()}
		<Button variant="ghost" size="sm" onclick={() => session.signOut()}>
			{t.session.signOut}
		</Button>
	{/snippet}
	<Card.Root class="w-full max-w-xl">
		<Card.Header>
			<Card.Title><h1 class="text-lg">{f.enrolTitle}</h1></Card.Title>
			<Card.Description>{f.enrol}</Card.Description>
		</Card.Header>
		<Card.Content>
			<!-- When it is on, the session says so itself, and the program is shown. -->
			<TwoFactorSetup ondone={() => undefined} />
		</Card.Content>
	</Card.Root>
</EntryFrame>
