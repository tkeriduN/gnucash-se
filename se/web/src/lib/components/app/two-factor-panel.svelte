<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The user's own second factor on the page of their account: whether it is
on, turning it on, new recovery codes, and turning it off (which is not
offered where the organisation asks for one). What changes it asks for the
password again, and for a code once there is a factor.
Design: docs/design/22-sign-in.md, section 2.
-->
<script lang="ts">
	import { onMount, tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';
	import { tidyCode } from '#lib/two-factor.js';
	import CodeField from './code-field.svelte';
	import PasswordField from './password-field.svelte';
	import RecoveryCodes from './recovery-codes.svelte';
	import TwoFactorSetup from './two-factor-setup.svelte';

	let {
		onchanged
	}: {
		/** The factor was turned on or off: other sessions may have ended. */
		onchanged?: () => void;
	} = $props();

	const t = $derived(i18n.t);
	const f = $derived(t.twoFactor);

	let status = $state<Schemas['TwoFactor']>();
	let failure = $state('');
	let settingUp = $state(false);

	async function load() {
		try {
			status = await unwrap(api.GET('/account/two-factor'));
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}
	onMount(load);

	async function turnedOn() {
		settingUp = false;
		await load();
		onchanged?.();
		await tick();
		document.getElementById('account-two-factor')?.focus();
	}

	/* --- What asks for the password and a code --------------------------- */

	/** What the dialog is for: new recovery codes, or turning the factor off. */
	let asking = $state<'codes' | 'removal'>('codes');
	let open = $state(false);
	let password = $state('');
	let code = $state('');
	let asked = $state('');
	let askedField = $state('');
	let busy = $state(false);
	/** The new recovery codes: shown until the dialog is closed. */
	let fresh = $state<string[]>([]);

	function ask(what: 'codes' | 'removal') {
		asking = what;
		password = '';
		code = '';
		asked = '';
		askedField = '';
		fresh = [];
		open = true;
	}

	$effect(() => {
		// Nothing of what was typed or shown stays once the dialog is closed.
		if (!open) {
			password = '';
			code = '';
			fresh = [];
		}
	});

	async function answer(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		asked = '';
		askedField = '';
		const body = { password, code: tidyCode(code) };
		try {
			if (asking === 'codes') {
				const renewed = await unwrap(api.POST('/account/two-factor/recovery-codes', { body }));
				fresh = renewed.recovery_codes;
				password = '';
				code = '';
				await load();
			} else {
				await unwrap(api.POST('/account/two-factor/removal', { body }));
				open = false;
				toast.success(f.turnedOff);
				await load();
				onchanged?.();
			}
		} catch (error) {
			const problem = describeFailure(error);
			asked = problem.message;
			askedField = problem.field;
			// A code is good once: whatever was wrong, another is needed.
			code = '';
			if (askedField !== 'code') password = '';
		} finally {
			busy = false;
		}
	}
</script>

<section class="flex flex-col gap-3" aria-labelledby="account-two-factor">
	<h2 id="account-two-factor" class="text-base font-semibold" tabindex="-1">
		{f.title}
		{#if status}
			<Badge variant={status.enabled ? 'secondary' : 'outline'} class="ml-2 align-middle">
				{status.enabled ? f.on : f.off}
			</Badge>
		{/if}
	</h2>
	<p class="text-sm text-muted-foreground">{f.help}</p>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	{#if status?.enabled}
		<p class="text-sm">
			{#if status.since}{f.onSince(localMoment(status.since))}{/if}
			{f.codesLeft(status.recovery_codes_left ?? 0)}
		</p>
		{#if (status.recovery_codes_left ?? 0) <= 2}
			<Alert.Root role="status">
				<Alert.Description>{f.fewCodesLeft}</Alert.Description>
			</Alert.Root>
		{/if}
		{#if status.required}
			<p class="text-sm text-muted-foreground">{f.requiredHere}</p>
		{/if}
		<div class="flex flex-wrap gap-2">
			<Button type="button" variant="outline" onclick={() => ask('codes')}>
				{f.newCodes}
			</Button>
			{#if !status.required}
				<Button type="button" variant="outline" onclick={() => ask('removal')}>
					{f.turnOff}
				</Button>
			{/if}
		</div>
	{:else if status && settingUp}
		<div class="max-w-xl rounded-lg border p-4">
			<TwoFactorSetup ondone={turnedOn} oncancel={() => (settingUp = false)} />
		</div>
	{:else if status}
		{#if status.required}
			<p class="text-sm text-muted-foreground">{f.requiredHere}</p>
		{/if}
		<div>
			<Button type="button" onclick={() => (settingUp = true)}>{f.turnOnStart}</Button>
		</div>
	{/if}
</section>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-md">
		{#if fresh.length > 0}
			<Dialog.Header>
				<Dialog.Title>{f.newCodesDone}</Dialog.Title>
				<Dialog.Description>{f.newCodesDoneBody}</Dialog.Description>
			</Dialog.Header>
			<RecoveryCodes codes={fresh} />
			<Dialog.Footer>
				<Button type="button" onclick={() => (open = false)}>{f.codesSaved}</Button>
			</Dialog.Footer>
		{:else}
			<Dialog.Header>
				<Dialog.Title>{asking === 'codes' ? f.newCodes : f.turnOffTitle}</Dialog.Title>
				<Dialog.Description>
					{asking === 'codes' ? f.newCodesBody : f.turnOffBody}
				</Dialog.Description>
			</Dialog.Header>
			<form id="two-factor-ask" class="flex flex-col gap-4" novalidate onsubmit={answer}>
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
					<Label for="two-factor-ask-password">{f.passwordAgain}</Label>
					<PasswordField
						id="two-factor-ask-password"
						bind:value={password}
						kind="current-password"
						invalid={!!asked && askedField !== 'code'}
						describedby={asked ? 'two-factor-ask-failure' : undefined}
					/>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="two-factor-ask-code">{f.code}</Label>
					<CodeField
						id="two-factor-ask-code"
						bind:value={code}
						invalid={askedField === 'code'}
						describedby={asked
							? 'two-factor-ask-code-help two-factor-ask-failure'
							: 'two-factor-ask-code-help'}
					/>
					<p id="two-factor-ask-code-help" class="text-xs text-muted-foreground">
						{f.codeHelp}
					</p>
				</div>
				{#if asked}
					<Alert.Root variant="destructive" role="alert" id="two-factor-ask-failure">
						<Alert.Description>{asked}</Alert.Description>
					</Alert.Root>
				{/if}
			</form>
			<Dialog.Footer>
				<Button type="button" variant="outline" onclick={() => (open = false)}>
					{t.common.cancel}
				</Button>
				<Button
					type="submit"
					form="two-factor-ask"
					variant={asking === 'removal' ? 'destructive' : 'default'}
					disabled={busy || !password || !tidyCode(code)}
				>
					{asking === 'codes' ? f.makeCodes : f.turnOff}
				</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>
