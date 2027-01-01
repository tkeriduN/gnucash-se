<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2027 Isak Adamssvärd

Where somebody asks for an organisation of their own, on a server that
takes registrations, and where the link that was sent to their address
brings them back: the address is theirs then. Where anyone may register,
the organisation is made at once and the page goes on to the choosing of a
password; where the server's owner decides, the page says that the answer
comes by mail.
Design: docs/design/24-organisations-and-operation.md, section 3.2.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { resolve } from '$app/paths';
	import { ApiError, api, unwrap } from '#lib/api/client.js';
	import EntryFrame from '#lib/components/app/entry-frame.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Card from '#lib/components/ui/card/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { confirmToken, passwordAddress } from '#lib/organisations/registration.js';
	import { session } from '#lib/session.svelte.js';

	const t = $derived(i18n.t);
	const r = $derived(t.registration);

	/** What the page shows: the form, that the link is on its way, that the
	 *  link is being used, and how that went. */
	type Step = 'form' | 'sent' | 'confirming' | 'waiting' | 'link-invalid';
	let step = $state<Step>('form');
	let organisation = $state('');
	let displayName = $state('');
	let username = $state('');
	let email = $state('');
	let busy = $state(false);
	let failure = $state('');
	/** Which field the server found fault with, to point at it. */
	let field = $state('');
	let goodUntil = $state('');
	let confirmFailure = $state('');

	const title = $derived(
		step === 'sent'
			? r.sentTitle
			: step === 'waiting'
				? r.waitingTitle
				: step === 'link-invalid'
					? r.linkInvalidTitle
					: r.title
	);

	onMount(() => {
		// The token is in the part of the address that is sent to no server;
		// it is taken out of the address, so that it is not left in the
		// history of the browser.
		const token = confirmToken(location.hash);
		if (!token) return;
		history.replaceState(history.state, '', location.pathname);
		step = 'confirming';
		void confirm(token);
	});

	async function confirm(token: string) {
		try {
			const done = await unwrap(api.POST('/registrations/confirmation', { body: { token } }));
			const next = done.link?.url ? passwordAddress(done.link.url) : '';
			if (next) {
				// A whole navigation: the page to choose a password at reads the
				// link out of the address when it starts.
				location.assign(next);
				return;
			}
			step = 'waiting';
		} catch (error) {
			confirmFailure =
				error instanceof ApiError && error.code !== 'registration.invalid'
					? i18n.error(error.code)
					: '';
			step = 'link-invalid';
		}
	}

	async function onsubmit(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		failure = '';
		field = '';
		try {
			const kept = await unwrap(
				api.POST('/registrations', {
					body: {
						organisation: organisation.trim(),
						username: username.trim().toLowerCase(),
						email: email.trim(),
						...(displayName.trim() ? { display_name: displayName.trim() } : {})
					}
				})
			);
			goodUntil = localMoment(kept.expires_at);
			step = 'sent';
		} catch (error) {
			failure = i18n.error(error instanceof ApiError ? error.code : undefined);
			field = error instanceof ApiError ? (error.field ?? '') : '';
		} finally {
			busy = false;
		}
	}

	const complete = $derived(!!organisation.trim() && !!username.trim() && !!email.trim());
</script>

<EntryFrame {title}>
	<Card.Root class="w-full max-w-md">
		<Card.Header>
			<Card.Title><h1 class="text-lg">{title}</h1></Card.Title>
			{#if step === 'form' && session.registration !== 'closed'}
				<Card.Description>
					{session.registration === 'approval' ? r.introApproval : r.introOpen}
				</Card.Description>
			{/if}
		</Card.Header>
		{#if step === 'confirming' || session.state === 'starting'}
			<Card.Content>
				<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
			</Card.Content>
		{:else if step === 'sent'}
			<Card.Content class="flex flex-col gap-3">
				<p class="text-sm" role="status">{r.sent(email.trim())}</p>
				<p class="text-sm text-muted-foreground">{r.sentUntil(goodUntil)}</p>
			</Card.Content>
		{:else if step === 'waiting'}
			<Card.Content>
				<p class="text-sm" role="status">{r.waiting}</p>
			</Card.Content>
			<Card.Footer class="mt-4">
				<a class="text-sm underline underline-offset-2" href={resolve('/(desk)')}>
					{r.toSignIn}
				</a>
			</Card.Footer>
		{:else if step === 'link-invalid'}
			<Card.Content>
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{confirmFailure || r.linkInvalid}</Alert.Description>
				</Alert.Root>
			</Card.Content>
			<Card.Footer class="mt-4 flex flex-col items-stretch gap-3">
				{#if session.registration !== 'closed'}
					<Button type="button" variant="outline" onclick={() => (step = 'form')}>
						{r.again}
					</Button>
				{/if}
				<a class="text-sm underline underline-offset-2" href={resolve('/(desk)')}>
					{r.toSignIn}
				</a>
			</Card.Footer>
		{:else if session.registration === 'closed'}
			<Card.Content>
				<p class="text-sm">{r.closed}</p>
			</Card.Content>
			<Card.Footer class="mt-4">
				<a class="text-sm underline underline-offset-2" href={resolve('/(desk)')}>
					{r.toSignIn}
				</a>
			</Card.Footer>
		{:else}
			<form {onsubmit}>
				<Card.Content class="flex flex-col gap-4">
					<div class="flex flex-col gap-1.5">
						<Label for="register-organisation">{r.organisation}</Label>
						<Input
							id="register-organisation"
							name="organization"
							required
							maxlength={200}
							autocomplete="organization"
							aria-invalid={field === 'organisation' ? true : undefined}
							aria-describedby="register-organisation-help"
							bind:value={organisation}
						/>
						<p id="register-organisation-help" class="text-xs text-muted-foreground">
							{r.organisationHelp}
						</p>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="register-name">{r.name}</Label>
						<Input
							id="register-name"
							name="name"
							maxlength={200}
							autocomplete="name"
							aria-invalid={field === 'display_name' ? true : undefined}
							bind:value={displayName}
						/>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="register-username">{r.username}</Label>
						<Input
							id="register-username"
							name="username"
							required
							minlength={3}
							maxlength={64}
							autocomplete="username"
							autocapitalize="none"
							autocorrect="off"
							spellcheck="false"
							aria-invalid={field === 'username' ? true : undefined}
							aria-describedby="register-username-help"
							bind:value={username}
						/>
						<p id="register-username-help" class="text-xs text-muted-foreground">
							{t.desk.usernameHelp}
						</p>
					</div>
					<div class="flex flex-col gap-1.5">
						<Label for="register-email">{r.email}</Label>
						<Input
							id="register-email"
							name="email"
							type="email"
							required
							maxlength={254}
							autocomplete="email"
							spellcheck="false"
							enterkeyhint="done"
							aria-invalid={field === 'email' ? true : undefined}
							aria-describedby="register-email-help"
							bind:value={email}
						/>
						<p id="register-email-help" class="text-xs text-muted-foreground">{r.emailHelp}</p>
					</div>
					{#if failure}
						<Alert.Root variant="destructive" role="alert">
							<Alert.Description>{failure}</Alert.Description>
						</Alert.Root>
					{/if}
				</Card.Content>
				<Card.Footer class="mt-4 flex flex-col items-stretch gap-3">
					<Button type="submit" disabled={busy || !complete}>{r.submit}</Button>
					<a class="text-sm underline underline-offset-2" href={resolve('/(desk)')}>
						{r.toSignIn}
					</a>
				</Card.Footer>
			</form>
		{/if}
	</Card.Root>
</EntryFrame>
