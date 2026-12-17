// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/** A document as the list of a voucher shows it. */
export type Listed = {
	id: string;
	name: string;
	kind: string;
	size: number;
	struck?: boolean;
	struck_by?: string;
	struck_at?: string;
	reason?: string;
};

/** What a browser shows by itself; the same list as in the server
 *  (gcse::is_shown_by_browsers), which gives out the rest to be saved. */
const pictures = new Set(['image/png', 'image/jpeg', 'image/gif', 'image/webp']);

export type Showing = 'picture' | 'pdf' | 'none';

/** How a document of this kind can be looked at in the page. */
export function showingOf(kind: string): Showing {
	if (pictures.has(kind)) return 'picture';
	return kind === 'application/pdf' ? 'pdf' : 'none';
}

const names: Record<string, string> = {
	'application/pdf': 'PDF',
	'application/zip': 'ZIP',
	'image/gif': 'GIF',
	'image/heic': 'HEIC',
	'image/jpeg': 'JPEG',
	'image/png': 'PNG',
	'image/tiff': 'TIFF',
	'image/webp': 'WebP'
};

/** The kind in a few letters: what the server judged it to be, and where
 *  that says little, what the name of the file ends with. */
export function kindName(kind: string, fileName: string): string {
	// A Word or Excel file is a ZIP file to one who looks at its content.
	const ending = /\.([A-Za-z0-9]{1,5})$/.exec(fileName)?.[1].toUpperCase() ?? '';
	if (kind === 'application/zip') return ending || 'ZIP';
	return names[kind] ?? ending;
}

/** A size for people: "840 kB", "1,2 MB". */
export function formatSize(bytes: number, language: string): string {
	const write = (value: number, digits: number) =>
		new Intl.NumberFormat(language, { maximumFractionDigits: digits }).format(value);
	if (bytes < 1024) return `${write(bytes, 0)} B`;
	if (bytes < 1024 * 1024) return `${write(bytes / 1024, 0)} kB`;
	return `${write(bytes / 1024 / 1024, 1)} MB`;
}

/** The address of a document's content, to show or to save. */
export function contentAddress(company: string, document: string, download = false): string {
	const path = `/api/v1/companies/${encodeURIComponent(company)}/documents/${encodeURIComponent(document)}/content`;
	return download ? `${path}?download=true` : path;
}

/** The files that were dropped, without the directories among them, which
 *  a browser also calls files but cannot read. */
export function droppedFiles(data: DataTransfer): File[] {
	const directories = new Set<string>();
	for (const item of data.items) {
		const entry = item.kind === 'file' ? item.webkitGetAsEntry() : null;
		if (entry?.isDirectory) directories.add(entry.name);
	}
	return [...data.files].filter((file) => !directories.has(file.name));
}

/**
 * The files that were pasted. None when there is text too: a cell that was
 * copied in a spreadsheet comes both as text and as a picture of itself,
 * and it is the text that was meant.
 */
export function pastedFiles(data: DataTransfer, nameOf: (ending: string) => string): File[] {
	if (data.types.includes('text/plain')) return [];
	return [...data.files].map((file) => {
		// A picture that was copied has no name of its own.
		const unnamed = /^image\.(\w+)$/.exec(file.name);
		return unnamed ? new File([file], nameOf(unnamed[1]), { type: file.type }) : file;
	});
}
