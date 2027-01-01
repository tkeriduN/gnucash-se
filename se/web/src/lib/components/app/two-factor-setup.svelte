<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Turning a second factor on, in three steps: the password again, the secret
for the authenticator app (as a QR code and as text) with the first code
from it as the proof, and the recovery codes, which are shown this once.
The secret and the codes are kept here while they are shown and nowhere
else. Design: docs/design/22-sign-in.md, section 2.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { api, ApiError, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import { pictureOf, tidyCode } from '#lib/two-factor.js';
	import PasswordField from './password-field.svelte';
	import RecoveryCodes from './recovery-codes.svelte';
	import SecretOnce from './secret-once.svelte';

	let {
		ondone,
		oncancel
	}: {
		/** The factor is on and the codes have been seen. */
		ondone: () => void;
		/** Shown as a way out of the first two steps when there is one. */
		oncancel?: () => void;
	} = $props();

	const t = $derived(i18n.t);
	const f = $derived(t.twoFactor);

	let step = $state<'password' | 'prove' | 'codes'>('password');
	let password = $state('');
	let setup = $state<Schemas['TwoFactorSetup']>();
	let code = $state('');
	let codes = $state<string[]>([]);
	let busy = $state(false);
	let failure = $state('');

	async function focus(id: string) {
		await tick();
		document.getElementById(id)?.focus();
	}

	async function begin(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		failure = '';
		try {
			setup = await unwrap(api.POST('/account/two-factor/setup', { body: { password } }));
			password = '';
			step = 'prove';
			void focus('two-factor-code');
		} catch (error) {
			failure = describeFailure(error).message;
			password = '';
		} finally {
			busy = false;
		}
	}

	async function prove(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		failure = '';
		try {
			const on = await unwrap(api.POST('/account/two-factor', { body: { code: tidyCode(code) } }));
			codes = on.recovery_codes;
			setup = undefined;
			code = '';
			step = 'codes';
			void focus('recovery-codes-title');
		} catch (error) {
			failure = describeFailure(error).message;
			code = '';
			if (error instanceof ApiError && error.code === 'two-factor.setup-expired') {
				// The secret is good no more: from the start, with another.
				setup = undefined;
				step = 'password';
				void focus('two-factor-password');
			} else {
				void focus('two-factor-code');
			}
		} finally {
			busy = false;
		}
	}

	async function finish() {
		codes = [];
		// A session that was let in only to do this may do the rest now.
		try {
			await session.refresh();
		} catch {
			// Whatever the server says now, the factor is on.
		}
		ondone();
	}
</script>

{#if step === 'password'}
	<form class="flex flex-col gap-4" novalidate onsubmit={begin}>
		<p class="text-sm text-muted-foreground">{f.setupIntro}</p>
		<!-- For a password manager: whose password this is. -->
		<input
			class="sr-only"
			type="text"
			name="username"
			autocomplete="username"
			value={session.user}
			readonly
			tabindex="-1"
			aria-hidden="true"
		/>
		<div class="flex flex-col gap-1.5">
			<Label for="two-factor-password">{f.passwordAgain}</Label>
			<PasswordField
				id="two-factor-password"
				bind:value={password}
				kind="current-password"
				invalid={!!failure}
				describedby={failure ? 'two-factor-failure' : undefined}
			/>
		</div>
		{#if failure}
			<Alert.Root variant="destructive" role="alert" id="two-factor-failure">
				<Alert.Description>{failure}</Alert.Description>
			</Alert.Root>
		{/if}
		<div class="flex flex-wrap gap-2">
			<Button type="submit" disabled={busy || !password}>{f.continue}</Button>
			{#if oncancel}
				<Button type="button" variant="outline" onclick={oncancel}>{t.common.cancel}</Button>
			{/if}
		</div>
	</form>
{:else if step === 'prove' && setup}
	<form class="flex flex-col gap-4" novalidate onsubmit={prove}>
		<ol class="flex list-decimal flex-col gap-4 pl-5 text-sm">
			<li>
				<p>{f.scan}</p>
				<img
					class="mt-2 size-48 rounded-md border bg-white p-2"
					src={pictureOf(setup.qr_svg)}
					alt={f.qrAlt}
				/>
				<div class="mt-3 max-w-md">
					<SecretOnce id="two-factor-secret" label={f.secret} value={setup.secret} />
				</div>
			</li>
			<li>
				<div class="flex max-w-xs flex-col gap-1.5">
					<Label for="two-factor-code">{f.firstCode}</Label>
					<Input
						id="two-factor-code"
						name="one-time-code"
						type="text"
						inputmode="numeric"
						autocomplete="one-time-code"
						autocorrect="off"
						spellcheck="false"
						maxlength={16}
						required
						class="font-mono tracking-widest"
						bind:value={code}
						aria-invalid={failure ? 'true' : undefined}
						aria-describedby={failure ? 'two-factor-failure' : undefined}
					/>
				</div>
			</li>
		</ol>
		{#if failure}
			<Alert.Root variant="destructive" role="alert" id="two-factor-failure">
				<Alert.Description>{failure}</Alert.Description>
			</Alert.Root>
		{/if}
		<div class="flex flex-wrap gap-2">
			<Button type="submit" disabled={busy || !tidyCode(code)}>{f.turnOn}</Button>
			{#if oncancel}
				<Button type="button" variant="outline" onclick={oncancel}>{t.common.cancel}</Button>
			{/if}
		</div>
	</form>
{:else if step === 'codes'}
	<div class="flex flex-col gap-4">
		<Alert.Root role="status">
			<Alert.Title>{f.isOn}</Alert.Title>
			<Alert.Description>{f.othersSignedOut}</Alert.Description>
		</Alert.Root>
		<RecoveryCodes {codes} />
		<div>
			<Button type="button" onclick={finish}>{f.codesSaved}</Button>
		</div>
	</div>
{/if}
