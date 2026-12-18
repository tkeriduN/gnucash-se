<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A mail account: a company's, which its reports are sent from, or the
server's, which sends the links of new users. It is shown, set, tried with
a test message and taken away. The password is written and never read: the
server says only whether there is one.
-->
<script lang="ts">
	import { tick, untrack } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { api, ApiError, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import NativeSelect from '#lib/components/app/native-select.svelte';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { localMoment } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	type Account = Schemas['MailAccount'];
	type Change = Schemas['MailAccountChange'];

	let {
		companyId,
		mayChange,
		onchanged
	}: {
		/** The company's account; without it, the server's. */
		companyId?: string;
		mayChange: boolean;
		/** Called when something was sent or changed, for a log beside it. */
		onchanged?: () => void;
	} = $props();

	const t = $derived(i18n.t);
	const m = $derived(t.mail);

	/** undefined while it is read; null when there is none. */
	let account = $state<Account | null | undefined>(undefined);
	let failure = $state('');

	const ask = {
		get: () =>
			companyId
				? unwrap(
						api.GET('/companies/{company}/mail-account', {
							params: { path: { company: companyId } }
						})
					)
				: unwrap(api.GET('/mail-account')),
		put: (body: Change) =>
			companyId
				? unwrap(
						api.PUT('/companies/{company}/mail-account', {
							params: { path: { company: companyId } },
							body
						})
					)
				: unwrap(api.PUT('/mail-account', { body })),
		remove: () =>
			companyId
				? unwrap(
						api.DELETE('/companies/{company}/mail-account', {
							params: { path: { company: companyId } }
						})
					)
				: unwrap(api.DELETE('/mail-account')),
		test: (to: string) =>
			companyId
				? unwrap(
						api.POST('/companies/{company}/mail-account/test', {
							params: { path: { company: companyId } },
							body: { to }
						})
					)
				: unwrap(api.POST('/mail-account/test', { body: { to } }))
	};

	async function load() {
		try {
			account = await ask.get();
			failure = '';
		} catch (error) {
			if (error instanceof ApiError && error.code === 'mail.no-account') account = null;
			else failure = describeFailure(error).message;
		}
	}
	$effect(() => {
		void companyId;
		untrack(() => void load());
	});

	/* --- Setting it ------------------------------------------------------ */

	type Field =
		| 'host'
		| 'port'
		| 'security'
		| 'username'
		| 'password'
		| 'from_name'
		| 'from_address'
		| 'reply_to'
		| 'signature';

	let editing = $state(false);
	type Form = Record<Exclude<Field, 'security'>, string> & { security: 'starttls' | 'tls' };
	let form = $state<Form>({
		host: '',
		port: '587',
		security: 'starttls',
		username: '',
		password: '',
		from_name: '',
		from_address: '',
		reply_to: '',
		signature: ''
	});
	let forgetPassword = $state(false);
	let problems = $state<Partial<Record<Field, string>>>({});
	let formFailure = $state('');
	let saving = $state(false);

	function edit() {
		form = {
			host: account?.host ?? '',
			port: String(account?.port ?? 587),
			security: account?.security ?? 'starttls',
			username: account?.username ?? '',
			password: '',
			from_name: account?.from_name ?? '',
			from_address: account?.from_address ?? '',
			reply_to: account?.reply_to ?? '',
			signature: account?.signature ?? ''
		};
		forgetPassword = false;
		problems = {};
		formFailure = '';
		editing = true;
	}

	/* The usual port goes with the encryption, unless another was typed. */
	function secured(security: 'starttls' | 'tls') {
		if (form.port === (security === 'tls' ? '587' : '465'))
			form.port = security === 'tls' ? '465' : '587';
	}

	async function refuse(field: Field, problem: string) {
		problems = { ...problems, [field]: problem };
		await tick();
		document.getElementById(`mail-${field}`)?.focus();
	}

	async function save(event: SubmitEvent) {
		event.preventDefault();
		if (saving) return;
		formFailure = '';
		if (!form.host.trim()) return refuse('host', t.errors['mail.host-invalid']);
		const port = Number(form.port);
		if (!Number.isInteger(port) || port < 1 || port > 65535)
			return refuse('port', t.errors['mail.port-invalid']);
		if (!form.from_address.trim()) return refuse('from_address', t.errors['mail.address-invalid']);
		const body: Change = {
			host: form.host.trim(),
			port,
			security: form.security,
			from_address: form.from_address.trim(),
			...(form.username.trim() ? { username: form.username.trim() } : {}),
			...(form.from_name.trim() ? { from_name: form.from_name.trim() } : {}),
			...(form.reply_to.trim() ? { reply_to: form.reply_to.trim() } : {}),
			...(form.signature.trim() ? { signature: form.signature.trimEnd() } : {}),
			// Nothing typed keeps the password; empty takes it away.
			...(form.password ? { password: form.password } : forgetPassword ? { password: '' } : {})
		};
		saving = true;
		try {
			account = await ask.put(body);
			form.password = '';
			editing = false;
			toast.success(m.saved);
			onchanged?.();
		} catch (error) {
			const problem = describeFailure(error);
			if (problem.field && problem.field in form)
				await refuse(problem.field as Field, problem.message);
			else formFailure = problem.message;
		} finally {
			saving = false;
		}
	}

	/* --- Taking it away -------------------------------------------------- */

	let removing = $state(false);

	async function remove() {
		try {
			await ask.remove();
			removing = false;
			account = null;
			toast.success(m.removed);
			onchanged?.();
		} catch (error) {
			removing = false;
			toast.error(describeFailure(error).message);
		}
	}

	/* --- Trying it ------------------------------------------------------- */

	let testTo = $state('');
	let testProblem = $state('');
	let testing = $state(false);
	let tested = $state('');

	async function test(event: SubmitEvent) {
		event.preventDefault();
		if (testing) return;
		testProblem = '';
		tested = '';
		const to = testTo.trim();
		if (!to) {
			testProblem = t.errors['mail.recipients-missing'];
			document.getElementById('mail-test-to')?.focus();
			return;
		}
		testing = true;
		try {
			await ask.test(to);
			tested = m.testSent(to);
			onchanged?.();
		} catch (error) {
			testProblem = describeFailure(error).message;
			onchanged?.();
		} finally {
			testing = false;
		}
	}
</script>

{#if failure}
	<Alert.Root variant="destructive">
		<Alert.Description>{failure}</Alert.Description>
	</Alert.Root>
{:else if account === undefined}
	<p class="text-sm text-muted-foreground" role="status">{t.app.loading}</p>
{:else if editing}
	<form class="flex max-w-xl flex-col gap-4" novalidate onsubmit={save}>
		<div class="flex flex-wrap gap-4">
			<div class="flex min-w-0 flex-1 flex-col gap-1.5">
				<Label for="mail-host">{m.host} *</Label>
				<Input
					id="mail-host"
					name="host"
					required
					maxlength={253}
					autocomplete="off"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					aria-invalid={problems.host ? 'true' : undefined}
					aria-describedby={problems.host ? 'mail-host-help mail-host-error' : 'mail-host-help'}
					bind:value={form.host}
					oninput={() => (problems = { ...problems, host: undefined })}
				/>
				<p id="mail-host-help" class="text-xs text-muted-foreground">{m.hostHelp}</p>
				{@render problem('host')}
			</div>
			<div class="flex w-28 flex-col gap-1.5">
				<Label for="mail-port">{m.port}</Label>
				<Input
					id="mail-port"
					name="port"
					inputmode="numeric"
					autocomplete="off"
					class="font-mono"
					aria-invalid={problems.port ? 'true' : undefined}
					aria-describedby={problems.port ? 'mail-port-error' : undefined}
					bind:value={form.port}
					oninput={() => (problems = { ...problems, port: undefined })}
				/>
				{@render problem('port')}
			</div>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="mail-security">{m.security}</Label>
			<NativeSelect
				id="mail-security"
				name="security"
				class="w-80"
				bind:value={form.security}
				onchange={() => secured(form.security)}
			>
				<option value="starttls">{m.securities.starttls}</option>
				<option value="tls">{m.securities.tls}</option>
			</NativeSelect>
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="mail-username">{m.username}</Label>
			<Input
				id="mail-username"
				name="username"
				maxlength={256}
				autocomplete="off"
				autocapitalize="none"
				autocorrect="off"
				spellcheck="false"
				aria-describedby={problems.username
					? 'mail-username-help mail-username-error'
					: 'mail-username-help'}
				aria-invalid={problems.username ? 'true' : undefined}
				bind:value={form.username}
			/>
			<p id="mail-username-help" class="text-xs text-muted-foreground">{m.usernameHelp}</p>
			{@render problem('username')}
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="mail-password">{m.password}</Label>
			<!-- The password of another service: never the user's own. -->
			<Input
				id="mail-password"
				name="password"
				type="password"
				maxlength={1024}
				autocomplete="new-password"
				disabled={forgetPassword}
				aria-describedby={account?.password_set ? 'mail-password-help' : undefined}
				aria-invalid={problems.password ? 'true' : undefined}
				bind:value={form.password}
			/>
			{#if account?.password_set}
				<p id="mail-password-help" class="text-xs text-muted-foreground">{m.passwordKept}</p>
				<label class="flex items-center gap-2 text-sm">
					<input type="checkbox" class="size-4" bind:checked={forgetPassword} />
					{m.removePassword}
				</label>
			{/if}
			{@render problem('password')}
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="mail-from_name">{m.fromName}</Label>
			<Input
				id="mail-from_name"
				name="from_name"
				maxlength={200}
				autocomplete="off"
				aria-invalid={problems.from_name ? 'true' : undefined}
				aria-describedby={problems.from_name ? 'mail-from_name-error' : undefined}
				bind:value={form.from_name}
			/>
			{@render problem('from_name')}
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="mail-from_address">{m.fromAddress} *</Label>
			<Input
				id="mail-from_address"
				name="from_address"
				type="email"
				required
				maxlength={254}
				autocomplete="off"
				autocapitalize="none"
				autocorrect="off"
				spellcheck="false"
				aria-invalid={problems.from_address ? 'true' : undefined}
				aria-describedby={problems.from_address ? 'mail-from_address-error' : undefined}
				bind:value={form.from_address}
				oninput={() => (problems = { ...problems, from_address: undefined })}
			/>
			{@render problem('from_address')}
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="mail-reply_to">{m.replyTo}</Label>
			<Input
				id="mail-reply_to"
				name="reply_to"
				type="email"
				maxlength={254}
				autocomplete="off"
				autocapitalize="none"
				autocorrect="off"
				spellcheck="false"
				aria-invalid={problems.reply_to ? 'true' : undefined}
				aria-describedby={problems.reply_to ? 'mail-reply_to-error' : undefined}
				bind:value={form.reply_to}
			/>
			{@render problem('reply_to')}
		</div>
		<div class="flex flex-col gap-1.5">
			<Label for="mail-signature">{m.signature}</Label>
			<Textarea
				id="mail-signature"
				name="signature"
				rows={3}
				maxlength={2000}
				aria-describedby={problems.signature
					? 'mail-signature-help mail-signature-error'
					: 'mail-signature-help'}
				aria-invalid={problems.signature ? 'true' : undefined}
				bind:value={form.signature}
			/>
			<p id="mail-signature-help" class="text-xs text-muted-foreground">{m.signatureHelp}</p>
			{@render problem('signature')}
		</div>
		{#if formFailure}
			<Alert.Root variant="destructive">
				<Alert.Description>{formFailure}</Alert.Description>
			</Alert.Root>
		{/if}
		<div class="flex flex-wrap gap-3">
			<Button type="submit" disabled={saving}>{t.common.save}</Button>
			<Button type="button" variant="outline" onclick={() => (editing = false)}>
				{t.common.cancel}
			</Button>
		</div>
	</form>
{:else if account === null}
	<p class="text-sm text-muted-foreground">{m.noAccountYet}</p>
	{#if mayChange}
		<div><Button type="button" onclick={edit}>{m.setUp}</Button></div>
	{/if}
{:else}
	<dl class="grid grid-cols-[auto_1fr] gap-x-6 gap-y-2 text-sm">
		<dt class="text-muted-foreground">{m.host}</dt>
		<dd class="font-mono break-all">
			{account.host}:{account.port}
			<span class="font-sans text-muted-foreground">({m.securities[account.security]})</span>
		</dd>
		<dt class="text-muted-foreground">{m.username}</dt>
		<dd class="break-all">{account.username ?? m.noLogin}</dd>
		<dt class="text-muted-foreground">{m.password}</dt>
		<dd>{account.password_set ? m.passwordSet : m.passwordNotSet}</dd>
		<dt class="text-muted-foreground">{m.fromAddress}</dt>
		<dd class="break-all">
			{account.from_name ? `${account.from_name} <${account.from_address}>` : account.from_address}
		</dd>
		{#if account.reply_to}
			<dt class="text-muted-foreground">{m.replyTo}</dt>
			<dd class="break-all">{account.reply_to}</dd>
		{/if}
		{#if account.signature}
			<dt class="text-muted-foreground">{m.signature}</dt>
			<dd class="whitespace-pre-wrap">{account.signature}</dd>
		{/if}
	</dl>
	<p class="text-xs text-muted-foreground">
		{m.updated(localMoment(account.updated_at), account.updated_by)}
	</p>
	{#if mayChange}
		<div class="flex flex-wrap gap-3">
			<Button type="button" variant="outline" onclick={edit}>{t.common.edit}</Button>
			<Button type="button" variant="outline" onclick={() => (removing = true)}>
				{m.removeAccount}
			</Button>
		</div>
		<form class="flex max-w-xl flex-col gap-1.5" novalidate onsubmit={test}>
			<h3 class="text-sm font-semibold">{m.testTitle}</h3>
			<p id="mail-test-help" class="text-xs text-muted-foreground">{m.testHelp}</p>
			<Label for="mail-test-to">{m.testTo}</Label>
			<div class="flex flex-wrap gap-2">
				<Input
					id="mail-test-to"
					name="test-to"
					type="email"
					class="max-w-80"
					maxlength={254}
					autocomplete="email"
					autocapitalize="none"
					autocorrect="off"
					spellcheck="false"
					aria-invalid={testProblem ? 'true' : undefined}
					aria-describedby={testProblem ? 'mail-test-help mail-test-error' : 'mail-test-help'}
					bind:value={testTo}
					oninput={() => (testProblem = '')}
				/>
				<Button type="submit" variant="outline" disabled={testing}>{m.testNow}</Button>
			</div>
			{#if testProblem}
				<p id="mail-test-error" class="text-sm text-destructive" role="alert">{testProblem}</p>
			{:else if tested}
				<p class="text-sm" role="status">{tested}</p>
			{/if}
		</form>
	{:else}
		<p class="text-sm text-muted-foreground">{m.readOnly}</p>
	{/if}
{/if}

{#snippet problem(field: Field)}
	{#if problems[field]}
		<p id="mail-{field}-error" class="text-xs text-destructive">{problems[field]}</p>
	{/if}
{/snippet}

<Dialog.Root bind:open={removing}>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{m.removeTitle}</Dialog.Title>
			<Dialog.Description>{m.removeBody}</Dialog.Description>
		</Dialog.Header>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (removing = false)}>
				{t.common.cancel}
			</Button>
			<Button type="button" variant="destructive" onclick={remove}>{m.removeAccount}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
