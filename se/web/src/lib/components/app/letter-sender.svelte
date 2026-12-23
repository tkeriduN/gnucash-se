<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

Mails an invoice, or a reminder of one, to its customer: at the address that
the customer has now, and with a message in the language of the invoice. The
gateway notes that it was sent.
-->
<script lang="ts">
	import type { Schemas } from '#lib/api/client.js';
	import { company } from '#lib/company.svelte.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { invoiceLetter, reminderLetter, type Letter } from '#lib/invoices/letter.js';
	import { readParty } from '#lib/invoices/registers.js';
	import SendDialog from './send-dialog.svelte';

	let { companyId, onsent }: { companyId: string; onsent?: () => void | Promise<void> } = $props();

	const v = $derived(i18n.t.invoices);
	let dialog = $state<{ openWith: (letter: Letter) => void }>();

	/** Open the dialog for the invoice, or for @a reminder of it. */
	export async function send(invoice: Schemas['Invoice'], reminder?: Schemas['Reminder']) {
		const from = company.info?.name ?? '';
		const number = invoice.number ?? '';
		const letter = reminder
			? reminderLetter(
					reminder,
					invoice.due ?? invoice.worked_out.due ?? '',
					from,
					v.reminders.one(reminder.ordinal, number)
				)
			: invoiceLetter(
					invoice,
					from,
					invoice.credit ? v.creditNumber(number) : v.invoiceNumber(number)
				);
		let to = '';
		if (invoice.customer)
			try {
				to = (await readParty(companyId, 'customer', invoice.customer)).email ?? '';
			} catch {
				// The address is written instead.
			}
		dialog?.openWith({ ...letter, to });
	}
</script>

<SendDialog bind:this={dialog} {companyId} {onsent} />
