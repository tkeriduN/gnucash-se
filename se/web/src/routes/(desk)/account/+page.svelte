<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The user's own account: their password, their second factor, the browsers
they are signed in with, and their keys to the API.
-->
<script lang="ts">
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import OwnOrganisations from '#lib/components/app/own-organisations.svelte';
	import PasswordField from '#lib/components/app/password-field.svelte';
	import SecretOnce from '#lib/components/app/secret-once.svelte';
	import TwoFactorPanel from '#lib/components/app/two-factor-panel.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { company } from '#lib/company.svelte.js';
	import { isDate, localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';

	type Role = Schemas['Member']['role'];
	const roles: Role[] = ['administrator', 'accountant', 'clerk', 'reader'];

	const t = $derived(i18n.t);
	const d = $derived(t.desk);

	let sessions = $state<Schemas['BrowserSession'][]>([]);
	let keys = $state<Schemas['ApiKey'][]>([]);
	let companies = $state<Schemas['CompanyAccess'][]>([]);
	let failure = $state('');
	const companyNames = $derived(Object.fromEntries(companies.map((one) => [one.id, one.name])));

	async function load() {
		try {
			const [readSessions, readKeys, readCompanies] = await Promise.all([
				unwrap(api.GET('/account/sessions')),
				unwrap(api.GET('/account/api-keys')),
				company.list()
			]);
			sessions = readSessions.items;
			keys = readKeys.items;
			companies = readCompanies;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}
	onMount(load);

	/* --- The password ---------------------------------------------------- */

	let currentPassword = $state('');
	let newPassword = $state('');
	let passwordFailure = $state('');
	let passwordField = $state('');
	let changing = $state(false);

	async function changePassword(event: SubmitEvent) {
		event.preventDefault();
		if (changing) return;
		passwordFailure = '';
		passwordField = '';
		if ([...newPassword].length < 12) {
			passwordFailure = i18n.error('password.unacceptable');
			passwordField = 'new_password';
			return;
		}
		changing = true;
		try {
			// The session goes on under a new cookie, with a new value to send.
			session.renew(
				await unwrap(
					api.PUT('/account/password', {
						body: { current_password: currentPassword, new_password: newPassword }
					})
				)
			);
			currentPassword = '';
			newPassword = '';
			toast.success(d.passwordChanged);
			await load();
		} catch (error) {
			const problem = describeFailure(error);
			passwordFailure = problem.message;
			passwordField = problem.field;
		} finally {
			changing = false;
		}
	}

	/* --- The browsers ---------------------------------------------------- */

	/* What a browser calls itself is long; its name and its system say enough. */
	function browserName(agent: string | undefined): string {
		if (!agent) return d.unknownBrowser;
		const browser =
			/(Firefox|Edg|OPR|Chrome|Safari)\/[\d.]+/.exec(
				agent.replace(/Chrome\/[\d.]+ (?=.*(Edg|OPR)\/)/, '')
			)?.[1] ?? '';
		const system = /(Windows|Android|iPhone|iPad|Mac OS X|Linux)/.exec(agent)?.[1] ?? '';
		const names: Record<string, string> = { Edg: 'Edge', OPR: 'Opera', 'Mac OS X': 'macOS' };
		const parts = [names[browser] ?? browser, names[system] ?? system].filter(Boolean);
		return parts.length > 0 ? parts.join(', ') : agent.slice(0, 40);
	}

	async function endSession(id: string) {
		try {
			await unwrap(
				api.DELETE('/account/sessions/{session}', { params: { path: { session: id } } })
			);
			toast.success(d.sessionEnded);
		} catch (error) {
			toast.error(describeFailure(error).message);
		}
		await load();
	}

	/* --- The keys -------------------------------------------------------- */

	let keyOpen = $state(false);
	let keyName = $state('');
	let keyCompany = $state('');
	let keyRole = $state('');
	let keyExpires = $state('');
	let keyFailure = $state('');
	let keyBusy = $state(false);
	/** The key that was just made: shown until the dialog is closed. */
	let made = $state('');

	function openKey() {
		keyName = '';
		keyCompany = '';
		keyRole = '';
		keyExpires = '';
		keyFailure = '';
		made = '';
		keyOpen = true;
	}

	async function createKey(event: SubmitEvent) {
		event.preventDefault();
		if (keyBusy) return;
		keyFailure = '';
		if (!keyName.trim()) {
			keyFailure = i18n.error('key.name-invalid');
			return;
		}
		if (keyExpires && !isDate(keyExpires)) {
			keyFailure = i18n.error('key.expiry-invalid');
			return;
		}
		keyBusy = true;
		try {
			const key = await unwrap(
				api.POST('/account/api-keys', {
					body: {
						name: keyName.trim(),
						...(keyCompany ? { company: keyCompany } : {}),
						...(keyRole ? { role: keyRole as Role } : {}),
						// Through the day that was asked for, wherever it is read.
						...(keyExpires ? { expires_at: `${keyExpires}T23:59:59Z` } : {})
					}
				})
			);
			made = key.token;
			await load();
		} catch (error) {
			keyFailure = describeFailure(error).message;
		} finally {
			keyBusy = false;
		}
	}

	async function revoke(id: string) {
		try {
			await unwrap(api.DELETE('/account/api-keys/{key}', { params: { path: { key: id } } }));
			toast.success(d.keyRevokedNow);
		} catch (error) {
			toast.error(describeFailure(error).message);
		}
		await load();
	}

	function keyState(key: Schemas['ApiKey']): string {
		if (key.revoked) return d.keyRevoked;
		if (key.expires_at && new Date(key.expires_at).getTime() <= Date.now()) return d.keyExpired;
		return d.keyGood;
	}
</script>

<svelte:head><title>{d.account} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-8">
	<div class="flex flex-col gap-1">
		<h1 class="text-2xl font-semibold tracking-tight">{d.account}</h1>
		<p class="text-sm text-muted-foreground">
			{session.displayName}
			{#if session.displayName !== session.user}· {session.user}{/if}
		</p>
	</div>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{d.loadFailed}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{/if}

	<section class="flex flex-col gap-3" aria-labelledby="account-password">
		<h2 id="account-password" class="text-base font-semibold">{d.passwordTitle}</h2>
		<p class="text-sm text-muted-foreground">{d.passwordHelp}</p>
		<form class="flex max-w-md flex-col gap-4" novalidate onsubmit={changePassword}>
			<!-- For a password manager: whose passwords these are. -->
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
				<Label for="current-password">{d.currentPassword}</Label>
				<PasswordField
					id="current-password"
					bind:value={currentPassword}
					kind="current-password"
					invalid={passwordField === 'current_password'}
					describedby={passwordFailure ? 'password-failure' : undefined}
				/>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="new-password">{t.session.newPassword}</Label>
				<PasswordField
					id="new-password"
					bind:value={newPassword}
					kind="new-password"
					minlength={12}
					invalid={passwordField === 'new_password'}
					describedby={passwordFailure ? 'new-password-help password-failure' : 'new-password-help'}
				/>
				<p id="new-password-help" class="text-sm text-muted-foreground">
					{t.session.passwordRule}
				</p>
			</div>
			{#if passwordFailure}
				<Alert.Root variant="destructive" role="alert" id="password-failure">
					<Alert.Description>{passwordFailure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div>
				<Button type="submit" disabled={changing}>{d.changePassword}</Button>
			</div>
		</form>
	</section>

	<TwoFactorPanel onchanged={load} />

	<OwnOrganisations />

	<section class="flex flex-col gap-3" aria-labelledby="account-sessions">
		<h2 id="account-sessions" class="text-base font-semibold">{d.sessionsTitle}</h2>
		<p class="text-sm text-muted-foreground">{d.sessionsHelp}</p>
		<div class="overflow-x-auto rounded-lg border">
			<table class="w-full text-sm">
				<caption class="sr-only">{d.sessionsTitle}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{d.browser}</th>
						<th scope="col" class="px-3 py-2 font-medium">{d.signedInAt}</th>
						<th scope="col" class="px-3 py-2 font-medium">{d.lastSeen}</th>
						<th scope="col" class="w-32 px-3 py-2"><span class="sr-only">{d.actions}</span></th>
					</tr>
				</thead>
				<tbody>
					{#each sessions as one (one.id)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium">
								{one.via === 'device' ? (one.user_agent ?? '') : browserName(one.user_agent)}
								{#if one.current}
									<Badge variant="secondary" class="ml-2">{d.thisBrowser}</Badge>
								{/if}
								{#if one.via === 'oidc' || one.via === 'proxy'}
									<span class="block text-xs font-normal text-muted-foreground">
										{one.via === 'oidc' ? t.signInServices.viaService : t.signInServices.viaProxy}
									</span>
								{:else if one.via === 'device'}
									<span class="block text-xs font-normal text-muted-foreground">
										{t.device.viaDevice}
									</span>
								{/if}
							</th>
							<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">
								{localMoment(one.created_at)}
							</td>
							<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">
								{localMoment(one.last_seen_at)}
							</td>
							<td class="px-3 py-1.5 text-right">
								{#if !one.current}
									<Button
										type="button"
										variant="outline"
										size="sm"
										aria-label={d.signOutSessionOf(
											one.via === 'device' ? (one.user_agent ?? '') : browserName(one.user_agent)
										)}
										onclick={() => endSession(one.id)}
									>
										{d.signOutSession}
									</Button>
								{/if}
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
		<div>
			<Button href={resolve('/(desk)/device')} variant="outline" size="sm">
				{t.device.signIn}
			</Button>
		</div>
	</section>

	<section class="flex flex-col gap-3" aria-labelledby="account-keys">
		<div class="flex flex-wrap items-center justify-between gap-3">
			<h2 id="account-keys" class="text-base font-semibold">{d.keysTitle}</h2>
			<Button type="button" variant="outline" onclick={openKey}>{d.newKey}</Button>
		</div>
		<p class="text-sm text-muted-foreground">{d.keysHelp}</p>
		{#if keys.length === 0}
			<p class="text-sm text-muted-foreground">{d.noKeys}</p>
		{:else}
			<div class="overflow-x-auto rounded-lg border">
				<table class="w-full text-sm">
					<caption class="sr-only">{d.keysTitle}</caption>
					<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
						<tr class="border-b">
							<th scope="col" class="px-3 py-2 font-medium">{d.keyName}</th>
							<th scope="col" class="px-3 py-2 font-medium">{d.keyCompany}</th>
							<th scope="col" class="px-3 py-2 font-medium">{d.keyRole}</th>
							<th scope="col" class="px-3 py-2 font-medium">{d.keyCreated}</th>
							<th scope="col" class="px-3 py-2 font-medium">{d.keyLastUsed}</th>
							<th scope="col" class="px-3 py-2 font-medium">{d.keyState}</th>
							<th scope="col" class="w-28 px-3 py-2"><span class="sr-only">{d.actions}</span></th>
						</tr>
					</thead>
					<tbody>
						{#each keys as key (key.id)}
							<tr class="border-b last:border-b-0">
								<th scope="row" class="px-3 py-2 text-left font-medium">{key.name}</th>
								<td class="px-3 py-2">
									{key.company
										? (companyNames[key.company] ?? key.company.slice(0, 8))
										: d.keyAllCompanies}
								</td>
								<td class="px-3 py-2">{key.role ? t.session.roles[key.role] : d.keyOwnRole}</td>
								<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">
									{localMoment(key.created_at)}
								</td>
								<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">
									{key.last_used_at ? localMoment(key.last_used_at) : d.never}
								</td>
								<td class="px-3 py-2">{keyState(key)}</td>
								<td class="px-3 py-1.5 text-right">
									{#if !key.revoked}
										<Button
											type="button"
											variant="outline"
											size="sm"
											aria-label={d.revokeKey(key.name)}
											onclick={() => revoke(key.id)}
										>
											{d.revoke}
										</Button>
									{/if}
								</td>
							</tr>
						{/each}
					</tbody>
				</table>
			</div>
		{/if}
	</section>
</div>

<Dialog.Root bind:open={keyOpen}>
	<Dialog.Content class="sm:max-w-md">
		{#if made}
			<Dialog.Header>
				<Dialog.Title>{d.keyMadeTitle}</Dialog.Title>
				<Dialog.Description>{d.keyMadeBody}</Dialog.Description>
			</Dialog.Header>
			<SecretOnce id="made-key" label={d.theKey} value={made} />
			<Dialog.Footer>
				<Button type="button" onclick={() => (keyOpen = false)}>{d.done}</Button>
			</Dialog.Footer>
		{:else}
			<Dialog.Header>
				<Dialog.Title>{d.newKey}</Dialog.Title>
				<Dialog.Description>{d.newKeyBody}</Dialog.Description>
			</Dialog.Header>
			<form id="key-form" class="flex flex-col gap-4" novalidate onsubmit={createKey}>
				<div class="flex flex-col gap-1.5">
					<Label for="key-name">{d.keyName} *</Label>
					<Input
						id="key-name"
						name="key-name"
						required
						maxlength={100}
						autocomplete="off"
						aria-describedby="key-name-help"
						bind:value={keyName}
					/>
					<p id="key-name-help" class="text-xs text-muted-foreground">{d.keyNameHelp}</p>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="key-company">{d.keyCompany}</Label>
					<NativeSelect id="key-company" name="key-company" bind:value={keyCompany}>
						<option value="">{d.keyAllCompanies}</option>
						{#each companies as one (one.id)}
							<option value={one.id}>{one.name}</option>
						{/each}
					</NativeSelect>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="key-role">{d.keyRole}</Label>
					<NativeSelect id="key-role" name="key-role" bind:value={keyRole}>
						<option value="">{d.keyOwnRole}</option>
						{#each roles as one (one)}
							<option value={one}>{t.session.roles[one]}</option>
						{/each}
					</NativeSelect>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="key-expires">{d.keyExpires}</Label>
					<Input
						id="key-expires"
						name="key-expires"
						type="date"
						class="w-44"
						aria-describedby="key-expires-help"
						bind:value={keyExpires}
					/>
					<p id="key-expires-help" class="text-xs text-muted-foreground">{d.keyExpiresHelp}</p>
				</div>
				{#if keyFailure}
					<Alert.Root variant="destructive" role="alert">
						<Alert.Description>{keyFailure}</Alert.Description>
					</Alert.Root>
				{/if}
			</form>
			<Dialog.Footer>
				<Button type="button" variant="outline" onclick={() => (keyOpen = false)}>
					{t.common.cancel}
				</Button>
				<Button type="submit" form="key-form" disabled={keyBusy}>{d.create}</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>
