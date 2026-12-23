<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

An article, written or changed: what an invoice line is filled in from.
-->
<script lang="ts">
	import { tick } from 'svelte';
	import { toast } from 'svelte-sonner';
	import type { Schemas } from '#lib/api/client.js';
	import { describeFailure } from '#lib/api/errors.js';
	import * as Alert from '#lib/components/ui/alert/index.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import * as Dialog from '#lib/components/ui/dialog/index.js';
	import { Label } from '#lib/components/ui/label/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import { choosable, type Invoicing } from '#lib/invoices/books.js';
	import { typedNumber } from '#lib/invoices/form.js';
	import { saveArticle, type Article } from '#lib/invoices/registers.js';
	import { parseAmount, toApi } from '#lib/money.js';
	import AccountCombobox from './account-combobox.svelte';
	import NativeSelect from './native-select.svelte';
	import TextField from './text-field.svelte';

	let {
		companyId,
		invoicing,
		onsaved,
		onconflict
	}: {
		companyId: string;
		invoicing: Invoicing;
		onsaved: (article: Article) => void | Promise<void>;
		onconflict?: () => void | Promise<void>;
	} = $props();

	const t = $derived(i18n.t);
	const a = $derived(t.articles);

	const empty = {
		number: '',
		name: '',
		text: '',
		kind: 'service' as 'goods' | 'service',
		unit: '',
		price: '',
		vat: '25',
		account: '',
		hidden: false
	};
	let open = $state(false);
	let editing = $state<Article | null>(null);
	let form = $state({ ...empty });
	let wrong = $state({ field: '', message: '' });
	let failure = $state('');
	let saving = $state(false);

	export function openWith(article: Article | null) {
		editing = article;
		form = article
			? {
					number: article.number,
					name: article.name,
					text: article.text ?? '',
					kind: article.kind,
					unit: article.unit ?? '',
					price: typedNumber(article.price, i18n.language),
					vat: article.vat,
					account: article.account ?? '',
					hidden: article.hidden
				}
			: { ...empty };
		wrong = { field: '', message: '' };
		failure = '';
		open = true;
	}

	const problem = (field: string) => (wrong.field === field ? wrong.message : undefined);
	const selectable = $derived(choosable(invoicing.accounts, [form.account]));
	const rates = $derived(invoicing.rules.sales.filter((sale) => sale.taxed === 'domestic'));

	async function show(field: string, message: string) {
		wrong = { field, message };
		await tick();
		const marked = document.querySelector<HTMLElement>('#article-form [aria-invalid="true"]');
		if (marked) marked.focus();
		else failure = message;
	}

	async function save() {
		if (saving) return;
		failure = '';
		if (form.name.trim() === '') return show('name', i18n.error('article.name-missing'));
		const price = form.price.trim() === '' ? undefined : parseAmount(form.price);
		if (price === null) return show('price', t.invoices.notANumber);
		const word = (text: string) => text.trim() || undefined;
		const body: Schemas['NewArticle'] = {
			number: word(form.number),
			name: form.name.trim(),
			text: word(form.text),
			kind: form.kind,
			unit: word(form.unit),
			price: price === undefined ? undefined : toApi(price),
			vat: form.vat,
			account: word(form.account),
			hidden: form.hidden || undefined
		};
		saving = true;
		try {
			const saved = await saveArticle(companyId, body, editing);
			toast.success(editing ? t.parties.saved(saved.name) : t.parties.added(saved.name));
			open = false;
			await onsaved(saved);
		} catch (error) {
			const said = describeFailure(error);
			if (said.conflict) {
				open = false;
				toast.error(said.message);
				await onconflict?.();
			} else if (said.field) await show(said.field, said.message);
			else failure = said.message;
		} finally {
			saving = false;
		}
	}

	function oninput(event: Event) {
		if (event.target instanceof HTMLElement && event.target.dataset.field === wrong.field)
			wrong = { field: '', message: '' };
	}
</script>

<Dialog.Root bind:open>
	<Dialog.Content class="max-h-[92vh] overflow-y-auto sm:max-w-2xl">
		<Dialog.Header>
			<Dialog.Title>{editing ? t.parties.editTitle(editing.name) : a.add}</Dialog.Title>
			<Dialog.Description>{a.formHelp}</Dialog.Description>
		</Dialog.Header>
		<form
			id="article-form"
			class="flex flex-col gap-4"
			novalidate
			onsubmit={(event) => {
				event.preventDefault();
				void save();
			}}
			{oninput}
			onchange={oninput}
		>
			{#if failure}
				<Alert.Root variant="destructive" role="alert">
					<Alert.Description>{failure}</Alert.Description>
				</Alert.Root>
			{/if}
			<div class="grid gap-4 sm:grid-cols-[3fr_1fr]">
				<TextField
					id="article-name"
					label={t.common.name}
					required
					maxlength={200}
					problem={problem('name')}
					data-field="name"
					bind:value={form.name}
				/>
				<TextField
					id="article-number"
					label={t.parties.number}
					maxlength={40}
					inputClass="font-mono"
					placeholder={editing ? undefined : t.parties.numberNext}
					problem={problem('number')}
					data-field="number"
					bind:value={form.number}
				/>
			</div>
			<div class="flex flex-col gap-1.5">
				<Label for="article-text">{a.text}</Label>
				<Textarea
					id="article-text"
					rows={2}
					maxlength={1000}
					aria-describedby="article-text-help"
					bind:value={form.text}
				/>
				<p id="article-text-help" class="text-xs text-muted-foreground">{a.textHelp}</p>
			</div>
			<fieldset class="flex flex-wrap gap-4 text-sm">
				<legend class="mb-1.5 text-sm font-medium">{a.kind}</legend>
				{#each ['service', 'goods'] as const as kind (kind)}
					<label class="flex items-center gap-2">
						<input type="radio" class="size-4" name="kind" value={kind} bind:group={form.kind} />
						{a.kinds[kind]}
					</label>
				{/each}
			</fieldset>
			<div class="grid gap-4 sm:grid-cols-3">
				<TextField
					id="article-price"
					label={a.price}
					inputClass="amount"
					inputmode="decimal"
					problem={problem('price')}
					data-field="price"
					bind:value={form.price}
				/>
				<TextField
					id="article-unit"
					label={a.unit}
					maxlength={20}
					placeholder={a.unitExample}
					problem={problem('unit')}
					data-field="unit"
					bind:value={form.unit}
				/>
				<div class="flex flex-col gap-1.5">
					<Label for="article-vat">{a.vat}</Label>
					<NativeSelect id="article-vat" data-field="vat" bind:value={form.vat}>
						{#each rates as rate (rate.code)}
							<option value={rate.code}>{rate.title}</option>
						{/each}
					</NativeSelect>
				</div>
			</div>
			<div class="flex max-w-xs flex-col gap-1.5">
				<Label id="article-account-label" for="article-account">{a.account}</Label>
				<AccountCombobox
					id="article-account"
					accounts={selectable}
					emptyText={t.vouchers.noAccount}
					labelledby="article-account-label"
					describedby="article-account-help"
					invalid={problem('account') !== undefined}
					data-field="account"
					bind:value={form.account}
				/>
				<p id="article-account-help" class="text-xs text-muted-foreground">{a.accountHelp}</p>
			</div>
			<label class="flex items-center gap-2 text-sm">
				<input type="checkbox" class="size-4" bind:checked={form.hidden} />
				{t.parties.hidden}
			</label>
		</form>
		<Dialog.Footer>
			<Button type="button" variant="outline" onclick={() => (open = false)}>
				{t.common.cancel}
			</Button>
			<Button type="submit" form="article-form" disabled={saving}>{t.common.save}</Button>
		</Dialog.Footer>
	</Dialog.Content>
</Dialog.Root>
