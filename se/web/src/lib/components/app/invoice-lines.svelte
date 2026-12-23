<!--
SPDX-License-Identifier: AGPL-3.0-or-later
SPDX-FileCopyrightText: 2026 Isak Adamssvärd

The lines of an invoice while it is written. What a line comes to is what
the server reckoned. Enter goes to the same field of the next line, and
from the last one to a new line.

A credit note has the lines of the invoice that it credits: of each there
is a quantity or an amount to choose, and nothing else.
-->
<script lang="ts">
	import PlusIcon from '@lucide/svelte/icons/plus';
	import XIcon from '@lucide/svelte/icons/x';
	import { onMount, tick } from 'svelte';
	import type { Schemas } from '#lib/api/client.js';
	import { Button } from '#lib/components/ui/button/index.js';
	import { Input } from '#lib/components/ui/input/index.js';
	import { Textarea } from '#lib/components/ui/textarea/index.js';
	import { i18n } from '#lib/i18n/index.svelte.js';
	import type { Invoicing } from '#lib/invoices/books.js';
	import { emptyLine, isHours, usualVat, withArticle, type LineForm } from '#lib/invoices/form.js';
	import {
		articleChoice,
		listArticles,
		readArticle,
		type Article,
		type Choice
	} from '#lib/invoices/registers.js';
	import { formatApi } from '#lib/money.js';
	import type { DraftAccount } from '#lib/vouchers/draft.js';
	import AccountCombobox from './account-combobox.svelte';
	import NativeSelect from './native-select.svelte';
	import RegisterCombobox from './register-combobox.svelte';

	let {
		companyId,
		lines = $bindable(),
		invoicing,
		selectable,
		taxed,
		credited,
		houseWork = '',
		comesTo,
		wrong,
		onchanged
	}: {
		companyId: string;
		lines: LineForm[];
		invoicing: Invoicing;
		selectable: DraftAccount[];
		/** How sales to the customer are taxed: `domestic`. */
		taxed: string;
		/** The lines of the invoice that this credits; none if it is no
		 *  credit note of one. */
		credited?: readonly Schemas['InvoiceLine'][];
		/** ROT or RUT: then each line says what it is for. */
		houseWork?: '' | 'rot' | 'rut';
		/** What each line comes to, by its key. */
		comesTo: ReadonlyMap<number, string>;
		/** The number of the first problem with a field, for its text. */
		wrong: (field: string) => string | undefined;
		/** A line was added, removed or filled in. */
		onchanged: () => void;
	} = $props();

	const t = $derived(i18n.t);
	const v = $derived(t.invoices);
	const ways = $derived.by(() => {
		const groups = ['domestic', 'construction', 'eu', 'export'] as const;
		return groups.map((group) => ({
			group,
			sales: invoicing.rules.sales.filter((sale) => sale.taxed === group)
		}));
	});
	const h = $derived(t.houseWork);
	const works = $derived(invoicing.rules.house_works.filter((work) => work.kind === houseWork));
	let showAccounts = $state(lines.some((line) => line.account !== ''));
	const columns = $derived(showAccounts ? 10 : 9);

	/* The articles that were found, to fill a line in from. */
	// eslint-disable-next-line svelte/prefer-svelte-reactivity -- nothing is shown from it
	const found = new Map<string, Article>();
	let known = $state<Record<string, Choice>>({});
	function know(article: Article) {
		found.set(article.id, article);
		known[article.id] = articleChoice(article);
	}
	async function search(text: string) {
		const page = await listArticles(companyId, { text, limit: 30 });
		page.items.forEach(know);
		return page.items.map(articleChoice);
	}
	/* What the articles of a draft that is read again are called. One that
	 * has been taken away since has no name, and the line is as it was. */
	onMount(() => {
		for (const id of new Set(lines.map((line) => line.article).filter(Boolean)))
			void readArticle(companyId, id).then(know, () => {});
	});

	function choseArticle(index: number, id: string | undefined) {
		const article = id ? found.get(id) : undefined;
		if (!article) return;
		lines[index] = withArticle(lines[index], article, invoicing.rules.sales, taxed, i18n.language);
		if (houseWork) lines[index].cost = article.kind === 'goods' ? 'material' : 'labour';
		onchanged();
	}

	async function add() {
		const line = { ...emptyLine(), vat: usualVat(lines, invoicing.rules.sales, taxed) };
		const before = lines.at(-1);
		if (houseWork && before) Object.assign(line, { cost: before.cost, work: before.work });
		lines.push(line);
		onchanged();
		await tick();
		document.getElementById(`line-article-${line.key}`)?.focus();
	}

	async function remove(index: number) {
		lines.splice(index, 1);
		if (lines.length === 0 && !credited) lines.push(emptyLine());
		onchanged();
		await tick();
		const near = lines[Math.min(index, lines.length - 1)];
		const field =
			near && document.getElementById(`line-${credited ? 'quantity' : 'text'}-${near.key}`);
		(field ?? document.getElementById('line-add'))?.focus();
	}

	async function onkeydown(event: KeyboardEvent) {
		if (event.key !== 'Enter' || event.ctrlKey || event.metaKey || event.isComposing) return;
		const target = event.target;
		if (!(target instanceof HTMLInputElement) || event.defaultPrevented) return;
		const match = /^line-([a-z]+)-(\d+)$/.exec(target.id);
		if (!match) return;
		event.preventDefault();
		const index = lines.findIndex((line) => line.key === Number(match[2]));
		const after = lines[index + 1];
		if (after) document.getElementById(`line-${match[1]}-${after.key}`)?.focus();
		else if (!credited) await add();
	}

	const of = (line: LineForm) => credited?.[(line.credits ?? 0) - 1];
	const show = (text: string | undefined) =>
		text ? formatApi(text, { language: i18n.language }) : '';
</script>

{#snippet number(line: LineForm, name: 'quantity' | 'price' | 'discount' | 'amount')}
	{@const at = `lines[${line.key}].${name}`}
	<Input
		id="line-{name}-{line.key}"
		class="amount"
		inputmode="decimal"
		autocomplete="off"
		aria-labelledby="line-col-{name} line-row-{line.key}"
		aria-invalid={wrong(at) ? 'true' : undefined}
		aria-describedby={wrong(at)}
		data-field={at}
		bind:value={line[name]}
	/>
{/snippet}

<!-- A wide table scrolls inside its own frame. The keys are handled here for
     the fields inside, which are what has the focus. -->
<!-- svelte-ignore a11y_no_static_element_interactions -->
<div class="relative overflow-x-auto rounded-lg border" {onkeydown}>
	<table class="w-full table-fixed text-sm {credited ? 'min-w-[44rem]' : 'min-w-[60rem]'}">
		<caption class="sr-only">{v.lines}</caption>
		<thead class="bg-muted/50 text-left text-xs text-muted-foreground">
			<tr class="border-b">
				<th scope="col" class="w-9 px-2 py-2 font-medium">{t.templates.row}</th>
				{#if !credited}
					<th scope="col" id="line-col-article" class="w-28 px-2 py-2 font-medium">{v.article}</th>
				{/if}
				<th scope="col" id="line-col-text" class="px-2 py-2 font-medium">{t.common.text}</th>
				<th scope="col" id="line-col-quantity" class="amount w-20 px-2 py-2 font-medium">
					{v.quantity}
				</th>
				<th scope="col" id="line-col-unit" class="w-16 px-2 py-2 font-medium">{v.unit}</th>
				<th scope="col" id="line-col-price" class="amount w-24 px-2 py-2 font-medium">{v.price}</th>
				{#if credited}
					<th scope="col" id="line-col-amount" class="amount w-32 px-2 py-2 font-medium">
						{v.orAmount}
					</th>
				{:else}
					<th scope="col" id="line-col-discount" class="amount w-20 px-2 py-2 font-medium">
						{v.discount}
					</th>
					<th scope="col" id="line-col-vat" class="w-28 px-2 py-2 font-medium">{v.vat}</th>
					{#if showAccounts}
						<th scope="col" id="line-col-account" class="w-24 px-2 py-2 font-medium">
							{t.common.account}
						</th>
					{/if}
				{/if}
				<th scope="col" class="amount w-28 px-2 py-2 font-medium">{v.sum}</th>
				<th scope="col" class="w-10 px-2 py-2">
					<span class="sr-only">{t.accounts.actions}</span>
				</th>
			</tr>
		</thead>
		<tbody>
			{#each lines as line, row (line.key)}
				{@const at = `lines[${line.key}]`}
				{@const original = of(line)}
				<tr class="align-top {houseWork ? '' : 'border-b last:border-b-0'}">
					<th
						scope="row"
						id="line-row-{line.key}"
						class="px-2 pt-2.5 font-normal text-muted-foreground"
					>
						<span class="sr-only">{t.templates.row}</span>
						{row + 1}
					</th>
					{#if !credited}
						<td class="p-1">
							<RegisterCombobox
								id="line-article-{line.key}"
								labelledby="line-col-article line-row-{line.key}"
								emptyText={v.noArticle}
								invalid={wrong(`${at}.article`) !== undefined}
								describedby={wrong(`${at}.article`)}
								data-field="{at}.article"
								chosen={known[line.article] ?? null}
								bind:value={line.article}
								{search}
								onchosen={(choice: Choice | null) => choseArticle(row, choice?.id)}
							/>
						</td>
						<td class="p-1">
							<Textarea
								id="line-text-{line.key}"
								class="min-h-8 py-1.5"
								rows={1}
								maxlength={1000}
								aria-labelledby="line-col-text line-row-{line.key}"
								aria-invalid={wrong(`${at}.text`) ? 'true' : undefined}
								aria-describedby={wrong(`${at}.text`)}
								data-field="{at}.text"
								bind:value={line.text}
							/>
						</td>
						<td class="p-1">{@render number(line, 'quantity')}</td>
						<td class="p-1">
							<Input
								id="line-unit-{line.key}"
								maxlength={20}
								autocomplete="off"
								aria-labelledby="line-col-unit line-row-{line.key}"
								data-field="{at}.unit"
								bind:value={line.unit}
							/>
						</td>
						<td class="p-1">{@render number(line, 'price')}</td>
						<td class="p-1">{@render number(line, 'discount')}</td>
						<td class="p-1">
							<NativeSelect
								id="line-vat-{line.key}"
								aria-labelledby="line-col-vat line-row-{line.key}"
								aria-invalid={wrong(`${at}.vat`) ? 'true' : undefined}
								aria-describedby={wrong(`${at}.vat`)}
								data-field="{at}.vat"
								bind:value={line.vat}
							>
								<option value="">–</option>
								{#each ways as way (way.group)}
									<optgroup label={t.parties.vatWays[way.group]}>
										{#each way.sales as sale (sale.code)}
											<option value={sale.code}>{sale.title}</option>
										{/each}
									</optgroup>
								{/each}
							</NativeSelect>
						</td>
						{#if showAccounts}
							<td class="p-1">
								<AccountCombobox
									id="line-account-{line.key}"
									accounts={selectable}
									emptyText={t.vouchers.noAccount}
									labelledby="line-col-account line-row-{line.key}"
									describedby={wrong(`${at}.account`)}
									invalid={wrong(`${at}.account`) !== undefined}
									data-field="{at}.account"
									bind:value={line.account}
								/>
							</td>
						{/if}
					{:else}
						<td class="px-2 pt-2.5 whitespace-pre-line">{original?.text ?? line.text}</td>
						<td class="p-1">{@render number(line, 'quantity')}</td>
						<td class="px-2 pt-2.5">{original?.unit ?? ''}</td>
						<td class="amount px-2 pt-2.5">{show(original?.price)}</td>
						<td class="p-1">{@render number(line, 'amount')}</td>
					{/if}
					<td class="amount px-2 pt-2.5" data-testid="line-sum">{show(comesTo.get(line.key))}</td>
					<td class="p-1">
						<Button
							type="button"
							variant="ghost"
							size="icon-sm"
							aria-label={t.templates.removeLine(row + 1)}
							onclick={() => remove(row)}
						>
							<XIcon aria-hidden="true" />
						</Button>
					</td>
				</tr>
				{#if houseWork}
					<tr class="border-b align-top last:border-b-0">
						<td></td>
						<td colspan={columns} class="px-1 pb-2">
							<div
								class="flex flex-wrap items-center gap-x-4 gap-y-1 text-xs text-muted-foreground"
							>
								<label class="flex items-center gap-2">
									<span>{h.cost}<span class="sr-only">, {t.templates.row} {row + 1}</span></span>
									<NativeSelect
										id="line-cost-{line.key}"
										class="w-28"
										data-field="{at}.cost"
										value={line.cost}
										onchange={(event: Event & { currentTarget: HTMLSelectElement }) => {
											line.cost = event.currentTarget.value as LineForm['cost'];
										}}
									>
										<option value="labour">{h.costs.labour}</option>
										<option value="material">{h.costs.material}</option>
										<option value="">{h.costs.other}</option>
									</NativeSelect>
								</label>
								{#if line.cost}
									<label class="flex items-center gap-2">
										<span>{h.work}<span class="sr-only">, {t.templates.row} {row + 1}</span></span>
										<NativeSelect
											id="line-work-{line.key}"
											class="w-52"
											aria-invalid={wrong(`${at}.work`) ? 'true' : undefined}
											aria-describedby={wrong(`${at}.work`)}
											data-field="{at}.work"
											bind:value={line.work}
										>
											<option value="">–</option>
											{#each works as work (work.code)}
												<option value={work.code}>{work.title}</option>
											{/each}
										</NativeSelect>
									</label>
								{/if}
								{#if line.cost === 'labour' && !works.find((work) => work.code === line.work)?.flat}
									<label class="flex items-center gap-2">
										<span>{h.hours}<span class="sr-only">, {t.templates.row} {row + 1}</span></span>
										<Input
											id="line-hours-{line.key}"
											class="amount w-20"
											inputmode="decimal"
											autocomplete="off"
											placeholder={isHours(line.unit) ? line.quantity : ''}
											aria-invalid={wrong(`${at}.hours`) ? 'true' : undefined}
											aria-describedby={wrong(`${at}.hours`)}
											data-field="{at}.hours"
											bind:value={line.hours}
										/>
									</label>
								{/if}
							</div>
						</td>
					</tr>
				{/if}
			{/each}
		</tbody>
	</table>
</div>
{#if !credited}
	<div class="flex flex-wrap items-center gap-4">
		<Button id="line-add" type="button" variant="outline" onclick={add}>
			<PlusIcon aria-hidden="true" />
			{t.templates.addLine}
		</Button>
		<label class="flex items-center gap-2 text-sm">
			<input type="checkbox" class="size-4" bind:checked={showAccounts} />
			{v.showAccounts}
		</label>
	</div>
{/if}
