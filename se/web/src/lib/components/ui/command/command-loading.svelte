<!--
SPDX-License-Identifier: MIT
SPDX-FileCopyrightText: 2023 Hunter Johnston, CokaKoala, shadcn (src/lib/components/ui/LICENSE)
From shadcn-svelte; adapted for GnuCash SE.
-->
<script lang="ts">
	import { Command as CommandPrimitive } from "bits-ui";

	let { ref = $bindable(null), ...restProps }: CommandPrimitive.LoadingProps = $props();
</script>

<CommandPrimitive.Loading bind:ref {...restProps} />
