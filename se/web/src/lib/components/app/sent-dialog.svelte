<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Says that an invoice, or a reminder of one, was sent in another way than
from here: by post, or from another mail program.
-->
<script lang="ts">
	import { toast } from 'svelte-sonner';
	import { api, idempotencyKey, unwrap, type Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { today } from '#lib/dates.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import DateField from './date-field.svelte';

	let { companyId, onmarked }: { companyId: string; onmarked: () => void | Promise<void> } =
		$props();

	const t = $derived(i18n.t);
	const s = $derived(t.invoices.sending);
	const ways = ['post', 'other'] as const;

	let open = $state(false);
	let invoice = $state('');
	let reminder = $state<string>();
	/** What was sent, as it is called here. */
	let what = $state('');
	let way = $state<(typeof ways)[number]>('post');
	let date = $state('');
	let failure = $state('');
	let field = $state('');
	let busy = $state(false);
	/** The same until it has been answered. */
	let key = '';

	export function ask(of: Schemas['Invoice'], one?: Schemas['Reminder']) {
		invoice = of.id;
		reminder = one?.id;
		const v = t.invoices;
		const number = of.number ?? '';
		what = one
			? v.reminders.one(one.ordinal, number)
			: of.credit
				? v.creditNumber(number)
				: v.invoiceNumber(number);
		way = 'post';
		date = '';
		failure = '';
		field = '';
		key = idempotencyKey();
		open = true;
	}

	async function mark() {
		if (busy) return;
		busy = true;
		failure = '';
		field = '';
		try {
			await unwrap(
				api.POST('/companies/{company}/invoices/{invoice}/deliveries', {
					params: {
						path: { company: companyId, invoice },
						header: { 'Idempotency-Key': key }
					},
					body: { way, date: date || undefined, reminder }
				})
			);
			open = false;
			toast.success(s.marked);
			await onmarked();
		} catch (error) {
			const said = describeFailure(error);
			failure = said.message;
			field = said.field;
		} finally {
			busy = false;
		}
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="sm:max-w-md">
		<Dialog.Header>
			<Dialog.Title>{s.markTitle}</Dialog.Title>
			<Dialog.Description>{what}. {s.markBody}</Dialog.Description>
		</Dialog.Header>
		<form
			id="sent-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void mark();
			}}
			onchange={() => (key = idempotencyKey())}
		>
			{#if failure && field !== 'date'}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			<fieldset class="flex flex-wrap gap-x-5 gap-y-2 text-sm">
				<legend class="mb-1.5 font-medium">{s.how}</legend>
				{#each ways as one (one)}
					<label class="flex items-center gap-2">
						<input type="radio" class="size-4" name="way" value={one} bind:group={way} />
						{s.ways[one]}
					</label>
				{/each}
			</fieldset>
			<DateField
				id="sent-date"
				label={t.common.date}
				placeholder={today()}
				problem={field === 'date' ? failure : undefined}
				bind:value={date}
			/>
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="sent-form" disabled={busy}>{s.markNow}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
