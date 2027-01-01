// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * Where a window says that it is, as something to show: the kind of thing,
 * and which one. The names are those of the `change` events.
 */
export type PlaceKind = 'voucher' | 'invoice' | 'supplierInvoice' | 'settings';
export type Place = { kind: PlaceKind; id: string };

const kinds: Record<string, PlaceKind> = {
	vouchers: 'voucher',
	invoices: 'invoice',
	'supplier-invoices': 'supplierInvoice'
};

/** What a resource is, if it is one that a window can be at. */
export function placeOf(resource: string): Place | null {
	if (resource === 'company' || resource === 'invoice-settings')
		return { kind: 'settings', id: resource };
	const slash = resource.indexOf('/');
	if (slash < 1) return null;
	const kind = kinds[resource.slice(0, slash)];
	const id = resource.slice(slash + 1);
	return kind && id !== '' && !id.includes('/') ? { kind, id } : null;
}

/** The window of a person to show them by: the one where they are changing
 *  something, else the one where they are somewhere. */
export function mainWindow<W extends { resource: string; editing: boolean }>(
	windows: readonly W[]
): W | undefined {
	return (
		windows.find((one) => one.editing && placeOf(one.resource)) ??
		windows.find((one) => placeOf(one.resource)) ??
		windows[0]
	);
}
