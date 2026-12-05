<!--
SPDX-License-Identifier: MIT
SPDX-FileCopyrightText: 2023 Hunter Johnston, CokaKoala, shadcn (src/lib/components/ui/LICENSE)
From shadcn-svelte; adapted for GnuCash SE.
-->
<script lang="ts">
	import { Popover as PopoverPrimitive } from "bits-ui";

	let { open = $bindable(false), ...restProps }: PopoverPrimitive.RootProps = $props();
</script>

<PopoverPrimitive.Root bind:open {...restProps} />
