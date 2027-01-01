<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

What a browser that is not logged in is shown. Behind the gateway: a form
for the user's name and password, and for one who has a second factor a
second step for the code, and a way to each sign-in service that the
organisation has. On a book host that runs on its own
there is no password to type: whoever runs the program lets the browser
in with "gcse open", and this says so. On a person's own machine the
program that they start opens the browser, and this says to start it.
-->
<script lang="ts">
	import { resolve } from '$app/paths';
	import { tick } from 'svelte';
	import { ApiError } from '#lib/api/client.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Card from '#lib/components/ui/card/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import { tidyCode } from '#lib/two-factor.js';
	import CodeField from './code-field.svelte';
	import EntryFrame from './entry-frame.svelte';
	import PasswordField from './password-field.svelte';

	const t = $derived(i18n.t);
	const withPassword = $derived(session.way === 'password' && session.state !== 'unreachable');
	/** The password was right and the user has a second factor: what is
	 *  asked for now is a code. The password is kept until then, in this
	 *  component and nowhere else, since the server takes all three at once. */
	let codeStep = $state(false);
	const title = $derived(
		codeStep
			? i18n.t.twoFactor.signInTitle
			: session.state === 'unreachable'
				? t.errors.network
				: session.local
					? t.local.entryTitle
					: session.state === 'code-invalid'
						? t.session.codeInvalidTitle
						: session.state === 'ended' && !withPassword
							? t.session.endedTitle
							: t.session.needsLoginTitle
	);
	const explanation = $derived(
		codeStep || session.state === 'unreachable'
			? ''
			: session.local
				? t.local.entry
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
	let code = $state('');
	let busy = $state(false);
	let failure = $state('');

	async function focus(id: string) {
		await tick();
		document.getElementById(id)?.focus();
	}

	function startOver() {
		codeStep = false;
		password = '';
		code = '';
		failure = '';
		void focus('username');
	}

	async function onsubmit(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		failure = '';
		try {
			await session.signIn(username.trim(), password, codeStep ? tidyCode(code) : undefined);
			password = '';
			code = '';
		} catch (error) {
			const said = error instanceof ApiError ? error.code : undefined;
			code = '';
			if (said === 'auth.second-factor-required') {
				// Nothing went wrong: the next step.
				codeStep = true;
				void focus('sign-in-code');
			} else if (codeStep && (said === 'auth.second-factor-invalid' || said === 'auth.throttled')) {
				failure = i18n.error(said);
				void focus('sign-in-code');
			} else {
				// The name or the password: from the start.
				failure = i18n.error(said);
				codeStep = false;
				password = '';
			}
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
		{#if withPassword && codeStep}
			<form {onsubmit}>
				<Card.Content class="flex flex-col gap-4">
					<p class="text-sm text-muted-foreground">{t.twoFactor.signInAs(username.trim())}</p>
					<div class="flex flex-col gap-1.5">
						<Label for="sign-in-code">{t.twoFactor.code}</Label>
						<CodeField
							id="sign-in-code"
							bind:value={code}
							invalid={!!failure}
							describedby={failure ? 'sign-in-code-help sign-in-failure' : 'sign-in-code-help'}
						/>
						<p id="sign-in-code-help" class="text-xs text-muted-foreground">
							{t.twoFactor.codeHelp}
						</p>
					</div>
					{#if failure}
						<Alert.Root variant="destructive" role="alert" id="sign-in-failure">
							<Alert.Description>{failure}</Alert.Description>
						</Alert.Root>
					{/if}
				</Card.Content>
				<Card.Footer class="mt-4 flex flex-col items-stretch gap-3">
					<Button type="submit" disabled={busy || !tidyCode(code)}>{t.session.signIn}</Button>
					<Button type="button" variant="outline" onclick={startOver}>
						{t.twoFactor.back}
					</Button>
					<p class="text-sm text-muted-foreground">{t.twoFactor.lost}</p>
				</Card.Footer>
			</form>
		{:else if withPassword}
			<form {onsubmit}>
				<Card.Content class="flex flex-col gap-4">
					{#if session.passwordChosen}
						<Alert.Root role="status">
							<Alert.Description>{t.session.passwordChosen}</Alert.Description>
						</Alert.Root>
					{/if}
					{#if session.page}
						<p class="text-sm" data-testid="sign-in-organisation">
							{t.organisations.signInAt(session.page.name)}
						</p>
					{:else if session.pageUnknown}
						<Alert.Root role="status">
							<Alert.Description>{t.organisations.pageUnknown}</Alert.Description>
						</Alert.Root>
					{/if}
					{#if session.signInError && !failure}
						<Alert.Root variant="destructive" role="alert" id="sign-in-service-failure">
							<Alert.Description>{t.session.signInErrors[session.signInError]}</Alert.Description>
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
					{#if session.registration !== 'closed'}
						<p class="text-sm text-muted-foreground">
							{t.registration.noAccount}
							<a class="underline underline-offset-2" href={resolve('/register')}>
								{t.registration.link}
							</a>
						</p>
					{/if}
				</Card.Footer>
			</form>
			{#if session.services.length > 0}
				<!-- A whole navigation, out of this program: the server sends the
				     browser on to the service, and the service sends it back. -->
				<!-- The card has no padding of its own below a footer, and this comes after one. -->
				<Card.Content class="mt-4 flex flex-col gap-3 border-t pt-4 pb-4">
					<p id="sign-in-services" class="text-sm text-muted-foreground">
						{t.session.orThrough}
					</p>
					<ul class="flex flex-col gap-2" aria-labelledby="sign-in-services">
						{#each session.services as service (service.id)}
							<li>
								<Button
									href={session.page
										? `/sign-in/${service.id}?organisation=${session.page.short_name}`
										: `/sign-in/${service.id}`}
									rel="external"
									variant="outline"
									class="w-full"
								>
									{t.session.signInThrough(service.name)}
								</Button>
							</li>
						{/each}
					</ul>
				</Card.Content>
			{/if}
		{:else}
			<Card.Content class="flex flex-col gap-3 text-sm">
				{#if session.state !== 'unreachable' && !session.local}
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
