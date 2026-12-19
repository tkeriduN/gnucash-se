<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The users, for an administrator of the organisation: add one (they choose
their own password with a link), rename, disable and let in again, and
make a new link for one who has forgotten their password.
-->
<script lang="ts">
	import EllipsisIcon from '@lucide/svelte/icons/ellipsis';
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import SecretOnce from '#lib/components/app/secret-once.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Badge } from '#lib/components/ui/badge/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Checkbox } from '#lib/components/ui/checkbox/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import * as DropdownMenu from '#lib/components/ui/dropdown-menu/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	type User = Schemas['User'];

	const t = $derived(i18n.t);
	const d = $derived(t.desk);

	let users = $state<User[] | null>(null);
	let failure = $state('');

	async function load() {
		try {
			users = (await unwrap(api.GET('/users'))).items;
			failure = '';
		} catch (error) {
			failure = describeFailure(error).message;
		}
	}
	onMount(load);

	/* --- A new user, and the link that is handed over ------------------- */

	let addOpen = $state(false);
	let username = $state('');
	let displayName = $state('');
	let administrator = $state(false);
	let addFailure = $state('');
	let busy = $state(false);
	/** The link that was just made, and whose it is: shown once. */
	let link = $state<{ username: string; url: string; expires: string } | null>(null);

	function openAdd() {
		username = '';
		displayName = '';
		administrator = false;
		addFailure = '';
		addOpen = true;
	}

	async function add(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		addFailure = '';
		try {
			const made = await unwrap(
				api.POST('/users', {
					body: {
						username: username.trim().toLowerCase(),
						...(displayName.trim() ? { display_name: displayName.trim() } : {}),
						administrator
					}
				})
			);
			addOpen = false;
			link = {
				username: made.user.username,
				url: made.link.url ?? '',
				expires: made.link.expires_at
			};
			await load();
		} catch (error) {
			addFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	async function newLink(user: User) {
		try {
			const made = await unwrap(
				api.POST('/users/{username}/password-link', {
					params: { path: { username: user.username } }
				})
			);
			link = { username: user.username, url: made.url ?? '', expires: made.expires_at };
		} catch (error) {
			toast.error(describeFailure(error).message);
		}
	}

	async function change(user: User, body: Schemas['UserChange']) {
		try {
			await unwrap(
				api.PATCH('/users/{username}', { params: { path: { username: user.username } }, body })
			);
			toast.success(d.userChanged);
		} catch (error) {
			toast.error(describeFailure(error).message);
		}
		await load();
	}

	/* --- Another name ---------------------------------------------------- */

	let renamed = $state<User | null>(null);
	let newName = $state('');

	function openRename(user: User) {
		renamed = user;
		newName = user.display_name;
	}

	async function rename(event: SubmitEvent) {
		event.preventDefault();
		if (!renamed) return;
		const user = renamed;
		renamed = null;
		await change(user, { display_name: newName.trim() });
	}
</script>

<svelte:head><title>{d.usersTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<div class="flex flex-wrap items-center justify-between gap-3">
		<h1 class="text-2xl font-semibold tracking-tight">{d.usersTitle}</h1>
		<Button type="button" onclick={openAdd}>{d.addUser}</Button>
	</div>
	<p class="max-w-3xl text-sm text-muted-foreground">{d.usersHelp}</p>

	{#if failure}
		<Alert.Root variant="destructive" role="alert">
			<Alert.Title>{d.loadFailed}</Alert.Title>
			<Alert.Description>{failure}</Alert.Description>
		</Alert.Root>
	{:else if users === null}
		<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
	{:else}
		<div class="overflow-x-auto rounded-lg border">
			<table class="w-full text-sm">
				<caption class="sr-only">{d.usersTitle}</caption>
				<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
					<tr class="border-b">
						<th scope="col" class="px-3 py-2 font-medium">{d.username}</th>
						<th scope="col" class="px-3 py-2 font-medium">{d.displayName}</th>
						<th scope="col" class="px-3 py-2 font-medium">{d.state}</th>
						<th scope="col" class="px-3 py-2 font-medium">{d.lastLogin}</th>
						<th scope="col" class="w-12 px-3 py-2"><span class="sr-only">{d.actions}</span></th>
					</tr>
				</thead>
				<tbody>
					{#each users as user (user.username)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium whitespace-nowrap">
								{user.username}
								{#if user.administrator}
									<Badge variant="secondary" class="ml-2">{d.administratorBadge}</Badge>
								{/if}
							</th>
							<td class="px-3 py-2">{user.display_name}</td>
							<td class="px-3 py-2">{d.states[user.state]}</td>
							<td class="px-3 py-2 font-mono text-xs whitespace-nowrap">
								{user.last_login_at ? localMoment(user.last_login_at) : d.never}
							</td>
							<td class="px-3 py-1.5">
								<DropdownMenu.Root>
									<DropdownMenu.Trigger>
										{#snippet child({ props })}
											<Button
												{...props}
												variant="ghost"
												size="icon"
												aria-label={d.actionsFor(user.username)}
												title={d.actionsFor(user.username)}
											>
												<EllipsisIcon aria-hidden="true" />
											</Button>
										{/snippet}
									</DropdownMenu.Trigger>
									<DropdownMenu.Content align="end" class="w-64">
										<DropdownMenu.Item onSelect={() => openRename(user)}>
											{d.rename}
										</DropdownMenu.Item>
										{#if user.state !== 'disabled'}
											<DropdownMenu.Item onSelect={() => newLink(user)}>
												{d.newLink}
											</DropdownMenu.Item>
										{/if}
										<DropdownMenu.Item
											onSelect={() => change(user, { administrator: !user.administrator })}
										>
											{user.administrator ? d.removeAdministrator : d.makeAdministrator}
										</DropdownMenu.Item>
										<DropdownMenu.Separator />
										<DropdownMenu.Item
											onSelect={() => change(user, { disabled: user.state !== 'disabled' })}
										>
											{user.state === 'disabled' ? d.enable : d.disable}
										</DropdownMenu.Item>
									</DropdownMenu.Content>
								</DropdownMenu.Root>
							</td>
						</tr>
					{/each}
				</tbody>
			</table>
		</div>
	{/if}
</div>

<Dialog.Root bind:open={addOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{d.addUser}</Dialog.Title>
			<Dialog.Description>{d.addUserBody}</Dialog.Description>
		</Dialog.Header>
		<form id="user-form" class="flex flex-col gap-4" novalidate onsubmit={add}>
			<div class="flex flex-col gap-1.5">
				<Label for="user-username">{d.username} *</Label>
				<Input
					id="user-username"
					name="user-username"
					required
					maxlength={64}
					autocomplete="off"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					aria-describedby="user-username-help"
					bind:value={username}
				/>
				<p id="user-username-help" class="text-xs text-muted-foreground">{d.usernameHelp}</p>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="user-display-name">{d.displayName}</Label>
				<Input
					id="user-display-name"
					name="user-display-name"
					maxlength={200}
					autocomplete="off"
					bind:value={displayName}
				/>
			</div>
			<div class="flex items-center gap-2">
				<Checkbox id="user-administrator" bind:checked={administrator} />
				<Label for="user-administrator">{d.organisationAdministrator}</Label>
			</div>
			{#if addFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{addFailure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (addOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="user-form" disabled={busy}>{t.common.add}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={link !== null}
	onOpenChange={(open) => {
		if (!open) link = null;
	}}
>
	<Dialog.Content class="sm:max-w-lg">
		{#if link}
			<Dialog.Header>
				<Dialog.Title>{d.linkTitle(link.username)}</Dialog.Title>
				<Dialog.Description>{d.linkBody}</Dialog.Description>
			</Dialog.Header>
			<SecretOnce id="password-link" label={d.theLink} value={link.url} />
			<p class="text-sm text-muted-foreground">{d.linkExpires(localMoment(link.expires))}</p>
			<Dialog.Footer>
				<Button type="button" onclick={() => (link = null)}>{d.done}</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={renamed !== null}
	onOpenChange={(open) => {
		if (!open) renamed = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		{#if renamed}
			<Dialog.Header>
				<Dialog.Title>{d.rename}</Dialog.Title>
				<Dialog.Description>{renamed.username}</Dialog.Description>
			</Dialog.Header>
			<form id="rename-form" class="flex flex-col gap-1.5" novalidate onsubmit={rename}>
				<Label for="rename-name">{d.displayName}</Label>
				<Input
					id="rename-name"
					name="rename-name"
					maxlength={200}
					autocomplete="off"
					bind:value={newName}
				/>
			</form>
			<Dialog.Footer>
				<Button type="button" variant="outline" onclick={() => (renamed = null)}>
					{t.common.cancel}
				</Button>
				<Button type="submit" form="rename-form">{t.common.save}</Button>
			</Dialog.Footer>
		{/if}
	</Dialog.Content>
</Dialog.Root>
