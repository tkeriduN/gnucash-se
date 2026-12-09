<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What a browser that is not logged in is shown. Behind the gateway: a form
for the user's name and password. On a book host that runs on its own
there is no password to type: whoever runs the program lets the browser
in with "gcse open", and this says so.
-->
<script lang="ts">
	import { ApiError } from '#lib/api/client.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Card from '#lib/components/ui/card/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import EntryFrame from './entry-frame.svelte';
	import PasswordField from './password-field.svelte';

	const t = $derived(i18n.t);
	const withPassword = $derived(session.way === 'password' && session.state !== 'unreachable');
	const title = $derived(
		session.state === 'unreachable'
			? t.errors.network
			: session.state === 'code-invalid'
				? t.session.codeInvalidTitle
				: session.state === 'ended' && !withPassword
					? t.session.endedTitle
					: t.session.needsLoginTitle
	);
	const explanation = $derived(
		session.state === 'unreachable'
			? ''
			: session.state === 'code-invalid'
				? t.session.codeInvalid
				: session.state === 'ended'
					? t.session.ended
					: withPassword
						? ''
						: t.session.needsLogin
	);

	let username = $state('');
	let password = $state('');
	let busy = $state(false);
	let failure = $state('');

	async function onsubmit(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		failure = '';
		try {
			await session.signIn(username.trim(), password);
		} catch (error) {
			failure = i18n.error(error instanceof ApiError ? error.code : undefined);
			password = '';
		} finally {
			busy = false;
		}
	}
</script>

<EntryFrame {title}>
	<Card.Root class="w-full max-w-md">
		<Card.Header>
			<Card.Title><h1 class="text-lg">{title}</h1></Card.Title>
			{#if explanation}
				<Card.Description>{explanation}</Card.Description>
			{/if}
		</Card.Header>
		{#if withPassword}
			<form {onsubmit}>
				<Card.Content class="flex flex-col gap-4">
					{#if session.passwordChosen}
						<Alert.Root role="status">
							<Alert.Description>{t.session.passwordChosen}</Alert.Description>
						</Alert.Root>
					{/if}
					<div class="flex flex-col gap-1.5">
						<Label for="username">{t.session.username}</Label>
						<Input
							id="username"
							name="username"
							type="text"
							bind:value={username}
							autocomplete="username"
							autocapitalize="none"
							autocorrect="off"
							spellcheck="false"
							required
							maxlength={64}
							enterkeyhint="next"
						/>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="current-password">{t.session.password}</Label>
						<PasswordField
							id="current-password"
							bind:value={password}
							kind="current-password"
							invalid={!!failure}
							describedby={failure ? 'sign-in-failure' : undefined}
						/>
					</div>
					{#if failure}
						<Alert.Root variant="destructive" role="alert" id="sign-in-failure">
							<Alert.Description>{failure}</Alert.Description>
						</Alert.Root>
					{/if}
				</Card.Content>
				<Card.Footer class="mt-4 flex flex-col items-stretch gap-3">
					<Button type="submit" disabled={busy}>{t.session.signIn}</Button>
					<p class="text-sm text-muted-foreground">{t.session.forgotten}</p>
				</Card.Footer>
			</form>
		{:else}
			<Card.Content class="flex flex-col gap-3 text-sm">
				{#if session.state !== 'unreachable'}
					<p>{t.session.howTo}</p>
					<pre class="rounded-md bg-muted px-3 py-2 font-mono text-sm"><code>gcse open</code></pre>
					<p class="text-muted-foreground">{t.session.howToPrint}</p>
				{/if}
			</Card.Content>
			<Card.Footer>
				<Button variant="outline" onclick={() => session.start()}>{t.session.retry}</Button>
			</Card.Footer>
		{/if}
	</Card.Root>
</EntryFrame>
