<!--
SPDX-License-Identifier: MIT
SPDX-FileCopyrightText: 2023 Hunter Johnston, CokaKoala, shadcn (src/lib/components/ui/LICENSE)
From shadcn-svelte; adapted for GnuCash SE.
-->
<script lang="ts">
	import * as Tooltip from "#lib/components/ui/tooltip/index.js";
	import { cn, type WithElementRef } from "#lib/utils.js";
	import {
		SIDEBAR_STORAGE_KEY,
		SIDEBAR_WIDTH,
		SIDEBAR_WIDTH_ICON,
	} from "./constants.js";
	import { setSidebar } from "./context.svelte.js";
	import type { HTMLAttributes } from "svelte/elements";

	let {
		ref = $bindable(null),
		open = $bindable(true),
		onOpenChange = () => {},
		class: className,
		style,
		children,
		...restProps
	}: WithElementRef<HTMLAttributes<HTMLDivElement>> & {
		open?: boolean;
		onOpenChange?: (open: boolean) => void;
	} = $props();

	const sidebar = setSidebar({
		open: () => open,
		setOpen: (value: boolean) => {
			open = value;
			onOpenChange(value);

			// Kept in this browser. (Not in a cookie: it would be sent to the
			// server with every request, which has no use for it.)
			try {
				localStorage.setItem(SIDEBAR_STORAGE_KEY, String(open));
			} catch {
				// It holds for this page, then.
			}
		},
	});
</script>

<svelte:window onkeydown={sidebar.handleShortcutKeydown} />

<Tooltip.Provider delayDuration={0}>
	<div
		data-slot="sidebar-wrapper"
		style="--sidebar-width: {SIDEBAR_WIDTH}; --sidebar-width-icon: {SIDEBAR_WIDTH_ICON}; {style}"
		class={cn(
			"group/sidebar-wrapper flex min-h-svh w-full has-data-[variant=inset]:bg-sidebar",
			className
		)}
		bind:this={ref}
		{...restProps}
	>
		{@render children?.()}
	</div>
</Tooltip.Provider>
