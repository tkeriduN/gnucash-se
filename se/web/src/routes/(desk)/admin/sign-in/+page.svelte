<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

How the organisation's users sign in, for an administrator of the
organisation: whether everyone who signs in with a password needs a second
factor, and the sign-in services that they can sign in through.
Design: docs/design/22-sign-in.md, sections 2 and 3.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import SignInServices from '#lib/components/app/sign-in-services.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';

	const t = $derived(i18n.t);
	const f = $derived(t.twoFactor);

	let settings = $state<Schemas['SignInSettings'] | null>(null);
	let required = $state(false);
	let users = $state<Schemas['User'][]>([]);
	let failure = $state('');
	let saveFailure = $state('');
	let busy = $state(false);

	/** Those who can sign in at all, and how many of them have a factor. */
	const able = $derived(users.filter((user) => user.state === 'active'));
	const withFactor = $derived(able.filter((user) => user.two_factor).length);
	const changed = $derived(settings !== null && required !== settings.two_factor_required);

	onMount(async () => {
		try {
			const [readSettings, readUsers] = await Promise.all([
				unwrap(api.GET('/sign-in-settings')),
				unwrap(api.GET('/users'))
			]);
			settings = readSettings;
			required = readSettings.two_factor_required;
			users = readUsers.items;
		} catch (error) {
			failure = describeFailure(error).message;
		}
	});

	async function save(event: SubmitEvent) {
		event.preventDefault();
		if (busy || !changed) return;
		busy = true;
		saveFailure = '';
		try {
			settings = await unwrap(
				api.PUT('/sign-in-settings', { body: { two_factor_required: required } })
			);
			required = settings.two_factor_required;
			toast.success(f.settingsSaved);
			// It holds for this session too: an administrator without a factor
			// is asked to turn one on now.
			await session.refresh();
		} catch (error) {
			saveFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}
</script>

<svelte:head><title>{f.settingsTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<h1 class="text-2xl font-semibold tracking-tight">{f.settingsTitle}</h1>
	<p class="max-w-3xl text-sm text-muted-foreground">{f.settingsHelp}</p>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{t.desk.loadFailed}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if settings === null}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<form class="flex max-w-2xl flex-col gap-4" novalidate onsubmit={save}>
			<div class="flex flex-col gap-1">
				<div class="flex items-center gap-2">
					<Checkbox
						id="two-factor-required"
						bind:checked={required}
						aria-describedby="two-factor-required-help"
					/>
					<Label for="two-factor-required">{f.require}</Label>
				</div>
				<p id="two-factor-required-help" class="text-sm text-muted-foreground">
					{f.requireHelp}
				</p>
			</div>
			<p class="text-sm">{f.usersWithFactor(withFactor, able.length)}</p>
			{#if saveFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{saveFailure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div>
				<Button type="submit" disabled={busy || !changed}>{t.common.save}</Button>
			</div>
		</form>
		<SignInServices />
	{/if}
</div>
