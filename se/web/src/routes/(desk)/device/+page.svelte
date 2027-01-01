<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Where a program that asks to be let in with a code (`gcse login`) is let
in, or not: the user types the short code that the program shows, sees
what is asking, and answers. Design: docs/design/22-sign-in.md, section 5.
-->
<script lang="ts">
	import { resolve } from '$app/paths';
	import { api, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { localMoment } from '#lib/dates.js';
	import { isCode, tidyCode } from '#lib/device/code.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { session } from '#lib/session.svelte.js';

	const t = $derived(i18n.t);
	const d = $derived(t.device);

	let typed = $state('');
	let asking = $state<Schemas['DeviceRequest']>();
	let answered = $state<'approved' | 'denied'>();
	let failure = $state('');
	let busy = $state(false);
	let heading = $state<HTMLElement>();

	/* What is new on the page is said to one who does not see it: the
	 * heading of each step takes the focus. */
	function step() {
		requestAnimationFrame(() => heading?.focus());
	}

	async function look(event: SubmitEvent) {
		event.preventDefault();
		if (busy) return;
		failure = '';
		const code = tidyCode(typed);
		typed = code;
		if (!isCode(code)) {
			failure = d.codeInvalid;
			return;
		}
		busy = true;
		try {
			asking = await unwrap(
				api.GET('/device-codes/{user_code}', { params: { path: { user_code: code } } })
			);
			step();
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	async function settle(approved: boolean) {
		if (busy || !asking) return;
		failure = '';
		busy = true;
		try {
			await unwrap(
				api.POST('/device-codes/{user_code}/approval', {
					params: { path: { user_code: asking.user_code } },
					body: { approved }
				})
			);
			answered = approved ? 'approved' : 'denied';
			step();
		} catch (error) {
			failure = describeFailure(error).message;
		} finally {
			busy = false;
		}
	}

	function again() {
		typed = '';
		asking = undefined;
		answered = undefined;
		failure = '';
		step();
	}
</script>

<svelte:head><title>{d.title} – {t.app.name}</title></svelte:head>

<div class="flex max-w-xl flex-col gap-6">
	{#if answered}
		<div class="flex flex-col gap-2">
			<h1
				bind:this={heading}
				tabindex="-1"
				class="text-2xl font-semibold tracking-tight outline-none"
			>
				{answered === 'approved' ? d.approved : d.denied}
			</h1>
			{#if answered === 'approved'}
				<p class="text-sm text-muted-foreground">{d.approvedLead}</p>
			{/if}
		</div>
		<div class="flex flex-wrap gap-2">
			<Button href={resolve('/(desk)/account')} variant="outline">{d.toAccount}</Button>
			<Button type="button" variant="ghost" onclick={again}>{d.another}</Button>
		</div>
	{:else if asking}
		<div class="flex flex-col gap-2">
			<h1
				bind:this={heading}
				tabindex="-1"
				class="text-2xl font-semibold tracking-tight outline-none"
			>
				{d.asks(asking.name)}
			</h1>
			<p class="text-sm text-muted-foreground">{d.asksLead(session.user)}</p>
		</div>
		<dl class="grid grid-cols-[auto_1fr] gap-x-4 gap-y-1 rounded-lg border p-4 text-sm">
			<dt class="text-muted-foreground">{d.program}</dt>
			<dd class="font-medium break-words">{asking.name}</dd>
			<dt class="text-muted-foreground">{d.code}</dt>
			<dd class="font-mono">{asking.user_code}</dd>
			{#if asking.address}
				<dt class="text-muted-foreground">{d.address}</dt>
				<dd class="font-mono break-all">{asking.address}</dd>
			{/if}
			<dt class="text-muted-foreground">{d.askedAt}</dt>
			<dd class="font-mono">{localMoment(asking.created_at)}</dd>
		</dl>
		<Alert.Root>
			<Alert.Description>{d.warning}</Alert.Description>
		</Alert.Root>
		{#if failure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{failure}</Alert.Description>
			</Alert.Root>
		{/if}
		<div class="flex flex-wrap gap-2">
			<Button type="button" disabled={busy} onclick={() => settle(true)}>{d.approve}</Button>
			<Button type="button" variant="outline" disabled={busy} onclick={() => settle(false)}>
				{d.deny}
			</Button>
		</div>
	{:else}
		<div class="flex flex-col gap-2">
			<h1
				bind:this={heading}
				tabindex="-1"
				class="text-2xl font-semibold tracking-tight outline-none"
			>
				{d.title}
			</h1>
			<p class="text-sm text-muted-foreground">{d.lead}</p>
		</div>
		<form class="flex max-w-sm flex-col gap-4" novalidate onsubmit={look}>
			<div class="flex flex-col gap-1.5">
				<Label for="device-code">{d.code}</Label>
				<Input
					id="device-code"
					name="code"
					class="font-mono tracking-widest uppercase"
					bind:value={typed}
					autocomplete="off"
					autocapitalize="characters"
					autocorrect="off"
					spellcheck={false}
					maxlength={32}
					required
					aria-invalid={failure ? true : undefined}
					aria-describedby={failure ? 'device-code-help device-failure' : 'device-code-help'}
				/>
				<p id="device-code-help" class="text-sm text-muted-foreground">{d.codeHelp}</p>
			</div>
			{#if failure}
				<Alert.Root variant="destructive" role="alert" id="device-failure">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div>
				<Button type="submit" disabled={busy}>{d.look}</Button>
			</div>
		</form>
	{/if}
</div>
