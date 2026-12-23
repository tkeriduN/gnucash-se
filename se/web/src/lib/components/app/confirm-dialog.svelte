<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

A question before something is done that is not easily undone, and what
the server said if it would not. Opened with ask(what it is about).
-->
<script lang="ts" generics="T extends object | string">
	import type { Snippet } from 'svelte';
	import { toast } from 'svelte-sonner';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';

	let {
		title,
		body,
		action,
		destructive = false,
		confirmed,
		onconflict,
		children
	}: {
		title: (about: T) => string;
		body: string;
		/** What the button that does it is called. */
		action: string;
		destructive?: boolean;
		/** Does it; what it throws is shown, and the dialog stays. */
		confirmed: (about: T) => Promise<void>;
		/** Someone else changed it first: what is shown is out of date. */
		onconflict?: () => void | Promise<void>;
		children?: Snippet<[T]>;
	} = $props();

	let open = $state(false);
	let about = $state.raw<T>();
	let failure = $state('');
	let busy = $state(false);

	export function ask(what: T) {
		about = what;
		failure = '';
		open = true;
	}

	async function go() {
		if (busy || about === undefined) return;
		busy = true;
		failure = '';
		try {
			await confirmed(about);
			open = false;
		} catch (error) {
			const said = describeFailure(error);
			if (said.conflict) {
				open = false;
				toast.error(said.message);
				await onconflict?.();
			} else failure = said.message;
		} finally {
			busy = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{about === undefined ? '' : title(about)}</Dialog.Title>
			<Dialog.Description>{body}</Dialog.Description>
		</Dialog.Header>
		{#if about !== undefined}{@render children?.(about)}{/if}
		{#if failure}
			<Alert.Root variant="destructive" role="alert">
				<Alert.Description>{failure}</Alert.Description>
			</Alert.Root>
		{/if}
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{i18n.t.common.cancel}
			</Button>
			<Button
				type="button"
				variant={destructive ? 'destructive' : 'default'}
				disabled={busy}
				onclick={go}
			>
				{action}
			</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
