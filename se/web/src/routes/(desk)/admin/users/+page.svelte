<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The users, for an administrator of the organisation: add one (they choose
their own password with a link, which can go to them by mail), change their
name and address, disable and let in again, make a new link for one who
has forgotten their password, take away the second factor of one who
has lost their phone and their recovery codes, and take away the link
between a user and a sign-in service. One who has an account in another
organisation on the server is asked in as a guest: what is said of a guest
here is whether they are an administrator, and that they are one no more.
-->
<script lang="ts">
	import EllipsisIcon from '@lucide/svelte/icons/ellipsis';
	import { onMount } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, ApiError, unwrap, type Schemas } from '#lib/api/client.js';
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
	const o = $derived(t.organisations);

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
	/** Whether the server has a mail account to send links with. */
	let serverMail = $state(false);
	/** What the sign-in services are called, by their ids. */
	let serviceNames = $state<Record<string, string>>({});
	const anyLinked = $derived((users ?? []).some((user) => user.sign_in_services.length > 0));

	function serviceName(id: string): string {
		return serviceNames[id] ?? id;
	}

	onMount(() => {
		void load();
		void unwrap(api.GET('/sign-in-services'))
			.then((read) => {
				serviceNames = Object.fromEntries(read.items.map((one) => [one.id, one.name]));
			})
			.catch(() => {
				// The ids are shown where the names are not known.
			});
		void unwrap(api.GET('/mail-account'))
			.then(() => (serverMail = true))
			.catch((error: unknown) => {
				if (!(error instanceof ApiError) || error.code !== 'mail.no-account') serverMail = true;
			});
	});

	/** Whether the user is an administrator here, or is asked in as one:
	 *  a guest who has not answered is none yet. */
	function asAdministrator(user: User): boolean {
		return user.pending ? (user.asked_as_administrator ?? false) : user.administrator;
	}

	/* --- A new user, and the link that is handed over ------------------- */

	let addOpen = $state(false);
	let username = $state('');
	let displayName = $state('');
	let administrator = $state(false);
	let email = $state('');
	let sendLink = $state(true);
	let addFailure = $state('');
	let busy = $state(false);
	/** The link that was just made, and whose it is: shown once, unless it
	 *  went to them by mail. */
	let link = $state<{
		username: string;
		url: string;
		expires: string;
		invitation?: Schemas['Invitation'];
	} | null>(null);

	function openAdd() {
		username = '';
		displayName = '';
		administrator = false;
		email = '';
		sendLink = true;
		addFailure = '';
		addOpen = true;
	}

	const sending = $derived(serverMail && sendLink && email.trim() !== '');

	function made(user: string, made: Schemas['PasswordLink']) {
		link = {
			username: user,
			url: made.url ?? '',
			expires: made.expires_at,
			...(made.invitation ? { invitation: made.invitation } : {})
		};
	}

	async function add(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		addFailure = '';
		try {
			const created = await unwrap(
				api.POST('/users', {
					body: {
						username: username.trim().toLowerCase(),
						...(displayName.trim() ? { display_name: displayName.trim() } : {}),
						...(email.trim() ? { email: email.trim() } : {}),
						...(sending ? { send_link: true } : {}),
						administrator
					}
				})
			);
			addOpen = false;
			if (created.link) made(created.user.username, created.link);
			await load();
		} catch (error) {
			addFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	async function newLink(user: User, send = false) {
		try {
			made(
				user.username,
				await unwrap(
					api.POST('/users/{username}/password-link', {
						params: { path: { username: user.username } },
						...(send ? { body: { send: true } } : {})
					})
				)
			);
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

	/* --- A guest: asked in, and a member no more ---------------------------- */

	let guestOpen = $state(false);
	let guestName = $state('');
	let guestAdministrator = $state(false);
	let guestFailure = $state('');

	function openGuest() {
		guestName = '';
		guestAdministrator = false;
		guestFailure = '';
		guestOpen = true;
	}

	async function invite(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		busy = true;
		guestFailure = '';
		const name = guestName.trim().toLowerCase();
		try {
			await unwrap(
				api.POST('/users', {
					body: { username: name, guest: true, administrator: guestAdministrator }
				})
			);
			guestOpen = false;
			toast.success(o.guestInvited(name));
			await load();
		} catch (error) {
			guestFailure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	/** The guest who is about to be taken away, while that is asked. */
	let removing = $state<User | null>(null);
	let removeBusy = $state(false);

	async function removeGuest() {
		if (!removing || removeBusy) return;
		const user = removing;
		removeBusy = true;
		try {
			await unwrap(
				api.DELETE('/users/{username}', { params: { path: { username: user.username } } })
			);
			toast.success(o.guestRemoved(user.username));
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			removeBusy = false;
			removing = null;
		}
		await load();
	}

	/* --- Another name or address ------------------------------------------ */

	let renamed = $state<User | null>(null);
	let newName = $state('');
	let newEmail = $state('');

	function openRename(user: User) {
		renamed = user;
		newName = user.display_name;
		newEmail = user.email ?? '';
	}

	async function rename(event: SubmitEvent) {
		event.preventDefault();
		if (!renamed) return;
		const user = renamed;
		renamed = null;
		await change(user, { display_name: newName.trim(), email: newEmail.trim() });
	}

	/* --- A lost second factor --------------------------------------------- */

	/** Whose second factor is about to be taken away, while that is asked. */
	let resetting = $state<User | null>(null);
	let resetBusy = $state(false);

	async function resetFactor() {
		if (!resetting || resetBusy) return;
		const user = resetting;
		resetBusy = true;
		try {
			await unwrap(
				api.DELETE('/users/{username}/two-factor', {
					params: { path: { username: user.username } }
				})
			);
			toast.success(t.twoFactor.resetDone(user.username));
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			resetBusy = false;
			resetting = null;
		}
		await load();
	}

	/* --- The link to a sign-in service ------------------------------------- */

	/** The link that is about to be taken away, while that is asked. */
	let unlinking = $state<{ user: User; service: string } | null>(null);
	let unlinkBusy = $state(false);

	async function unlink() {
		if (!unlinking || unlinkBusy) return;
		const { user, service } = unlinking;
		unlinkBusy = true;
		try {
			await unwrap(
				api.DELETE('/users/{username}/identities/{service}', {
					params: { path: { username: user.username, service } }
				})
			);
			toast.success(t.signInServices.unlinked(user.username, serviceName(service)));
		} catch (error) {
			toast.error(describeFailure(error).message);
		} finally {
			unlinkBusy = false;
			unlinking = null;
		}
		await load();
	}
</script>

<svelte:head><title>{d.usersTitle} – {t.app.name}</title></svelte:head>

<div class="flex flex-col gap-6">
	<div class="flex flex-wrap items-center justify-between gap-3">
		<h1 class="text-2xl font-semibold tracking-tight">{d.usersTitle}</h1>
		<div class="flex flex-wrap gap-2">
			<Button type="button" variant="outline" onclick={openGuest}>{o.inviteGuest}</Button>
			<Button type="button" onclick={openAdd}>{d.addUser}</Button>
		</div>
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
						<th scope="col" class="px-3 py-2 font-medium">{d.emailColumn}</th>
						<th scope="col" class="px-3 py-2 font-medium">{d.state}</th>
						<th scope="col" class="px-3 py-2 font-medium">{t.twoFactor.column}</th>
						{#if anyLinked}
							<th scope="col" class="px-3 py-2 font-medium">{t.signInServices.column}</th>
						{/if}
						<th scope="col" class="px-3 py-2 font-medium">{d.lastLogin}</th>
						<th scope="col" class="w-12 px-3 py-2"><span class="sr-only">{d.actions}</span></th>
					</tr>
				</thead>
				<tbody>
					{#each users as user (user.username)}
						<tr class="border-b last:border-b-0">
							<th scope="row" class="px-3 py-2 text-left font-medium whitespace-nowrap">
								{user.username}
								{#if asAdministrator(user)}
									<Badge variant="secondary" class="ml-2">{d.administratorBadge}</Badge>
								{/if}
								{#if user.guest}
									<Badge variant="outline" class="ml-2">{o.guestBadge}</Badge>
								{/if}
							</th>
							<td class="px-3 py-2">{user.display_name}</td>
							<td class="px-3 py-2 break-all">{user.email ?? ''}</td>
							<td class="px-3 py-2">{user.pending ? o.pendingBadge : d.states[user.state]}</td>
							<td class="px-3 py-2">{user.two_factor ? t.twoFactor.on : t.twoFactor.off}</td>
							{#if anyLinked}
								<td class="px-3 py-2">
									{user.sign_in_services.map(serviceName).join(', ')}
								</td>
							{/if}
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
										{#if user.guest}
											<!-- The account is their home's to look after. -->
											<DropdownMenu.Item
												onSelect={() => change(user, { administrator: !asAdministrator(user) })}
											>
												{asAdministrator(user) ? d.removeAdministrator : d.makeAdministrator}
											</DropdownMenu.Item>
											<DropdownMenu.Separator />
											<DropdownMenu.Item onSelect={() => (removing = user)}>
												{user.pending ? o.withdrawInvitation : o.removeGuest}
											</DropdownMenu.Item>
										{:else}
											<DropdownMenu.Item onSelect={() => openRename(user)}>
												{d.editUser}
											</DropdownMenu.Item>
											{#if user.state !== 'disabled'}
												<DropdownMenu.Item onSelect={() => newLink(user)}>
													{d.newLink}
												</DropdownMenu.Item>
												{#if user.email && serverMail}
													<DropdownMenu.Item onSelect={() => newLink(user, true)}>
														{d.sendNewLink}
													</DropdownMenu.Item>
												{/if}
											{/if}
											<DropdownMenu.Item
												onSelect={() => change(user, { administrator: !user.administrator })}
											>
												{user.administrator ? d.removeAdministrator : d.makeAdministrator}
											</DropdownMenu.Item>
											{#if user.two_factor}
												<DropdownMenu.Item onSelect={() => (resetting = user)}>
													{t.twoFactor.reset}
												</DropdownMenu.Item>
											{/if}
											{#each user.sign_in_services as service (service)}
												<DropdownMenu.Item onSelect={() => (unlinking = { user, service })}>
													{t.signInServices.unlink(serviceName(service))}
												</DropdownMenu.Item>
											{/each}
											<DropdownMenu.Separator />
											<DropdownMenu.Item
												onSelect={() => change(user, { disabled: user.state !== 'disabled' })}
											>
												{user.state === 'disabled' ? d.enable : d.disable}
											</DropdownMenu.Item>
										{/if}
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

<Dialog.Root
	open={resetting !== null}
	onOpenChange={(open: boolean) => {
		if (!open) resetting = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{t.twoFactor.resetTitle(resetting?.username ?? '')}</Dialog.Title>
			<Dialog.Description>{t.twoFactor.resetBody}</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (resetting = null)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={resetBusy} onclick={resetFactor}>
				{t.twoFactor.resetConfirm}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={unlinking !== null}
	onOpenChange={(open: boolean) => {
		if (!open) unlinking = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>
				{t.signInServices.unlinkTitle(
					unlinking?.user.username ?? '',
					serviceName(unlinking?.service ?? '')
				)}
			</Dialog.Title>
			<Dialog.Description>{t.signInServices.unlinkBody}</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (unlinking = null)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={unlinkBusy} onclick={unlink}>
				{t.signInServices.unlinkConfirm}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root
	open={removing !== null}
	onOpenChange={(open: boolean) => {
		if (!open) removing = null;
	}}
>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{o.removeGuestTitle(removing?.username ?? '')}</Dialog.Title>
			<Dialog.Description>{o.removeGuestBody}</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (removing = null)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" disabled={removeBusy} onclick={removeGuest}>
				{o.removeGuestConfirm}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

<Dialog.Root bind:open={guestOpen}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{o.inviteGuest}</Dialog.Title>
			<Dialog.Description>{o.inviteGuestBody}</Dialog.Description>
		</Dialog.Header>
		<form id="guest-form" class="flex flex-col gap-4" novalidate onsubmit={invite}>
			<div class="flex flex-col gap-1.5">
				<Label for="guest-username">{d.username} *</Label>
				<Input
					id="guest-username"
					name="guest-username"
					required
					maxlength={64}
					autocomplete="off"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					aria-describedby="guest-username-help"
					bind:value={guestName}
				/>
				<p id="guest-username-help" class="text-xs text-muted-foreground">
					{o.guestUsernameHelp}
				</p>
			</div>
			<div class="flex items-center gap-2">
				<Checkbox id="guest-administrator" bind:checked={guestAdministrator} />
				<Label for="guest-administrator">{d.organisationAdministrator}</Label>
			</div>
			{#if guestFailure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{guestFailure}</Alert.Description>
				</Alert.Root>
			{/if}
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (guestOpen = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="guest-form" disabled={busy || !guestName.trim()}>
				{o.inviteGuest}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>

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
			<div class="flex flex-col gap-1.5">
				<Label for="user-email">{d.email}</Label>
				<Input
					id="user-email"
					name="user-email"
					type="email"
					maxlength={254}
					autocomplete="off"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					aria-describedby="user-email-help"
					bind:value={email}
				/>
				<p id="user-email-help" class="text-xs text-muted-foreground">{d.emailHelp}</p>
			</div>
			<div class="flex flex-col gap-1">
				<div class="flex items-center gap-2">
					<Checkbox
						id="user-send-link"
						bind:checked={sendLink}
						disabled={!serverMail || !email.trim()}
						aria-describedby="user-send-link-help"
					/>
					<Label for="user-send-link">{d.sendLink}</Label>
				</div>
				<p id="user-send-link-help" class="text-xs text-muted-foreground">
					{!serverMail ? d.sendLinkNoAccount : !email.trim() ? d.sendLinkNeedsAddress : ''}
				</p>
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
		{#if link?.invitation?.sent}
			<Dialog.Header>
				<Dialog.Title>{d.linkSentTitle(link.username)}</Dialog.Title>
				<Dialog.Description>{d.linkSentBody(link.invitation.to)}</Dialog.Description>
			</Dialog.Header>
			<p class="text-sm text-muted-foreground">{d.linkExpires(localMoment(link.expires))}</p>
			<Dialog.Footer>
				<Button type="button" onclick={() => (link = null)}>{d.done}</Button>
			</Dialog.Footer>
		{:else if link}
			<Dialog.Header>
				<Dialog.Title>{d.linkTitle(link.username)}</Dialog.Title>
				<Dialog.Description>{d.linkBody}</Dialog.Description>
			</Dialog.Header>
			{#if link.invitation}
				<Alert.Root variant="destructive">
					<Alert.Title>{d.linkNotSent(link.invitation.to)}</Alert.Title>
					{#if link.invitation.code}
						<Alert.Description>
							{i18n.error(link.invitation.code)}
							{#if link.invitation.reply}{t.mail.serverSaid(link.invitation.reply)}{/if}
						</Alert.Description>
					{/if}
				</Alert.Root>
			{/if}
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
				<Dialog.Title>{d.editUser}</Dialog.Title>
				<Dialog.Description>{renamed.username}</Dialog.Description>
			</Dialog.Header>
			<form id="rename-form" class="flex flex-col gap-4" novalidate onsubmit={rename}>
				<div class="flex flex-col gap-1.5">
					<Label for="rename-name">{d.displayName}</Label>
					<Input
						id="rename-name"
						name="rename-name"
						maxlength={200}
						autocomplete="off"
						bind:value={newName}
					/>
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="rename-email">{d.email}</Label>
					<Input
						id="rename-email"
						name="rename-email"
						type="email"
						maxlength={254}
						autocomplete="off"
						autocapitalize="none"
						autocorrect="off"
						spellcheck="false"
						bind:value={newEmail}
					/>
				</div>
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
