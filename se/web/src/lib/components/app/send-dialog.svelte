<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Sends a PDF, of a report or an invoice, from the company's own mail account:
to whom, the subject and the message, filled in to begin with. The gateway fetches the
PDF itself, as the user, and answers when the mail server has taken the
message or refused it. A message that got no answer is sent again with the
same key, and is not sent twice.
-->
<script lang="ts">
	import FileTextIcon from '@lucide/svelte/icons/file-text';
	import { tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { resolve } from '$app/paths';
	import { api, ApiError, idempotencyKey, unwrap } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { Letter } from '#lib/invoices/letter.js';
	import { splitRecipients } from '#lib/mail/recipients.js';

	let {
		companyId,
		onsent
	}: {
		companyId: string;
		/** The mail server has taken it. */
		onsent?: () => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const m = $derived(t.mail);

	type Field = 'to' | 'subject' | 'text';

	let open = $state(false);
	let address = $state('');
	/** What is attached, as it is called here. */
	let title = $state('');
	let to = $state('');
	let subject = $state('');
	let text = $state('');
	let problems = $state<Partial<Record<Field, string>>>({});
	let failure = $state('');
	/** Whether the company has an account to send with: null until known. */
	let account = $state<boolean | null>(null);
	let sending = $state(false);
	/** One key for what is in the form, so that sending again after a lost
	 *  answer does not send it twice; a changed message has a new one. */
	let key = '';

	export function openWith(letter: Letter) {
		({ address, title, to, subject, text } = letter);
		problems = {};
		failure = '';
		key = idempotencyKey();
		account = null;
		open = true;
		void unwrap(
			api.GET('/companies/{company}/mail-account', { params: { path: { company: companyId } } })
		)
			.then(() => (account = true))
			.catch((error: unknown) => {
				if (error instanceof ApiError && error.code === 'mail.no-account') account = false;
				else {
					account = true;
					failure = describeFailure(error).message;
				}
			});
	}

	function changed(field: Field) {
		key = idempotencyKey();
		if (problems[field]) problems = { ...problems, [field]: undefined };
	}

	async function refuse(field: Field, problem: string) {
		problems = { ...problems, [field]: problem };
		await tick();
		document.getElementById(`send-${field}`)?.focus();
	}

	async function submit(event: SubmitEvent) {
		event.preventDefault();
		if (sending) return;
		failure = '';
		const recipients = splitRecipients(to);
		if (recipients.length === 0) return refuse('to', t.errors['mail.recipients-missing']);
		if (!subject.trim()) return refuse('subject', t.errors['mail.subject-invalid']);
		sending = true;
		try {
			await unwrap(
				api.POST('/companies/{company}/mail', {
					params: {
						path: { company: companyId },
						header: { 'Idempotency-Key': key }
					},
					body: { to: recipients, subject: subject.trim(), text, attachments: [address] }
				})
			);
			open = false;
			toast.success(m.sent(recipients.join(', ')));
			await onsent?.();
		} catch (error) {
			const problem = describeFailure(error);
			const field = problem.field.replace(/\[\d+\]$/, '');
			if (field === 'to' || field === 'subject' || field === 'text')
				await refuse(field, problem.message);
			else failure = problem.message;
		} finally {
			sending = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-lg">
		<Dialog.Header>
			<Dialog.Title>{m.sendTitle}</Dialog.Title>
			<Dialog.Description>{m.sendBody(title)}</Dialog.Description>
		</Dialog.Header>
		{#if account === false}
			<Alert.Root>
				<Alert.Description>
					{m.noAccount}
					{#if company.can('mail.manage')}
						<!-- eslint-disable svelte/no-navigation-without-resolve -- resolved, with a fragment -->
						<a
							class="font-medium underline"
							href={resolve('/c/[company]/settings', { company: companyId }) + '#settings-mail'}
							onclick={() => (open = false)}
						>
							{m.toSettings}
						</a>
						<!-- eslint-enable svelte/no-navigation-without-resolve -->
					{/if}
				</Alert.Description>
			</Alert.Root>
		{:else}
			<form id="send-form" class="flex flex-col gap-4" novalidate onsubmit={submit}>
				<div class="flex flex-col gap-1.5">
					<Label for="send-to">{m.to} *</Label>
					<Input
						id="send-to"
						name="to"
						type="email"
						multiple
						required
						autocomplete="email"
						autocapitalize="none"
						autocorrect="off"
						spellcheck="false"
						aria-invalid={problems.to ? 'true' : undefined}
						aria-describedby={problems.to ? 'send-to-help send-to-error' : 'send-to-help'}
						bind:value={to}
						oninput={() => changed('to')}
					/>
					<p id="send-to-help" class="text-xs text-muted-foreground">{m.toHelp}</p>
					{#if problems.to}
						<p id="send-to-error" class="text-xs text-destructive">{problems.to}</p>
					{/if}
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="send-subject">{m.subject} *</Label>
					<Input
						id="send-subject"
						name="subject"
						required
						maxlength={200}
						autocomplete="off"
						aria-invalid={problems.subject ? 'true' : undefined}
						aria-describedby={problems.subject ? 'send-subject-error' : undefined}
						bind:value={subject}
						oninput={() => changed('subject')}
					/>
					{#if problems.subject}
						<p id="send-subject-error" class="text-xs text-destructive">{problems.subject}</p>
					{/if}
				</div>
				<div class="flex flex-col gap-1.5">
					<Label for="send-text">{m.text}</Label>
					<Textarea
						id="send-text"
						name="text"
						rows={6}
						maxlength={100000}
						aria-invalid={problems.text ? 'true' : undefined}
						aria-describedby={problems.text ? 'send-text-error' : undefined}
						bind:value={text}
						oninput={() => changed('text')}
					/>
					{#if problems.text}
						<p id="send-text-error" class="text-xs text-destructive">{problems.text}</p>
					{/if}
				</div>
				<p class="flex items-center gap-2 text-sm">
					<span class="text-muted-foreground">{m.attachment}:</span>
					<FileTextIcon class="size-4" aria-hidden="true" />
					<span>{title} (PDF)</span>
				</p>
				{#if failure}
					<Alert.Root variant="destructive">
						<Alert.Description>{failure}</Alert.Description>
					</Alert.Root>
				{/if}
			</form>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{account === false ? t.common.close : t.common.cancel}
			</Button>
			{#if account !== false}
				<Button type="submit" form="send-form" disabled={sending || account === null}>
					{m.sendNow}
				</Button>
			{/if}
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
