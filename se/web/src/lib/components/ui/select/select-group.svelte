<!--
SPDX-License-Identifier: MIT
SPDX-FileCopyrightText: 2023 Hunter Johnston, CokaKoala, shadcn (src/lib/components/ui/LICENSE)
From shadcn-svelte; adapted for GnuCash SE.
-->
<script lang="ts">
	import { Select as SelectPrimitive } from "bits-ui";
	import { cn } from "#lib/utils.js";

	let {
		ref = $bindable(null),
		class: className,
		...restProps
	}: SelectPrimitive.GroupProps = $props();
</script>

<SelectPrimitive.Group
	bind:ref
	data-slot="select-group"
	class={cn("scroll-my-1 p-1", className)}
	{...restProps}
/>
