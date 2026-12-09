<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What the link from an administrator opens: the user chooses a password,
which nobody else gets to see. The same for a new user and for one who
has forgotten theirs. It is asked for once, with a way to look at what was
typed: a password manager fills in or suggests it anyway.
-->
<script lang="ts">
	import { ApiError } from '#lib/api/client.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Card from '#lib/components/ui/card/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import EntryFrame from './entry-frame.svelte';
	import PasswordField from './password-field.svelte';

	const shortest = 12;

	const t = $derived(i18n.t);
	const gone = $derived(session.state === 'link-invalid');
	const title = $derived(gone ? t.session.linkInvalidTitle : t.session.choosePasswordTitle);

	let password = $state('');
	let busy = $state(false);
	let failure = $state('');

	async function onsubmit(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		// Counted as the server counts: by character, not by key pressed.
		if ([...password].length < shortest) {
			failure = i18n.error('password.unacceptable');
			return;
		}
		busy = true;
		failure = '';
		try {
			await session.choosePassword(password);
		} catch (error) {
			failure = i18n.error(error instanceof ApiError ? error.code : undefined);
		} finally {
			busy = false;
		}
	}
</script>

<EntryFrame {title}>
	<Card.Root class="w-full max-w-md">
		<Card.Header>
			<Card.Title><h1 class="text-lg">{title}</h1></Card.Title>
			<Card.Description>
				{gone ? t.session.linkInvalid : t.session.choosePassword}
			</Card.Description>
		</Card.Header>
		{#if gone}
			<Card.Footer>
				<Button variant="outline" onclick={() => session.forgetLink()}>
					{t.session.toSignIn}
				</Button>
			</Card.Footer>
		{:else}
			<form {onsubmit} novalidate>
				<Card.Content class="flex flex-col gap-4">
					<div class="flex flex-col gap-1.5">
						<Label for="new-password">{t.session.newPassword}</Label>
						<PasswordField
							id="new-password"
							bind:value={password}
							kind="new-password"
							minlength={shortest}
							invalid={!!failure}
							describedby={failure ? 'new-password-help new-password-failure' : 'new-password-help'}
						/>
						<p id="new-password-help" class="text-sm text-muted-foreground">
							{t.session.passwordRule}
						</p>
					</div>
					{#if failure}
						<Alert.Root variant="destructive" role="alert" id="new-password-failure">
							<Alert.Description>{failure}</Alert.Description>
						</Alert.Root>
					{/if}
				</Card.Content>
				<Card.Footer class="mt-4 flex flex-col items-stretch gap-3">
					<Button type="submit" disabled={busy}>{t.session.savePassword}</Button>
				</Card.Footer>
			</form>
		{/if}
	</Card.Root>
</EntryFrame>
