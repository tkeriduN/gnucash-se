// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * After the build: tell the book host what the content security policy
 * has to let in. SvelteKit writes a small script into index.html that
 * starts the client; the server lets no script in that is written into a
 * page unless it is named by its checksum. The checksums go into
 * build/gcse-web.json, which gcse-server reads (and does not serve).
 *
 * The components set styles on elements (positions of menus, widths), so
 * style attributes are allowed; style sheets and scripts are not relaxed.
 */

import { createHash } from 'node:crypto';
import { copyFileSync, readFileSync, writeFileSync } from 'node:fs';

const build = new URL('../build/', import.meta.url);
const page = readFileSync(new URL('index.html', build), 'utf8');

const scripts = [];
for (const match of page.matchAll(/<script(\s[^>]*)?>([\s\S]*?)<\/script>/g)) {
	const [, attributes = '', body] = match;
	if (/\ssrc\s*=/.test(attributes)) continue; // A file of the server's own.
	scripts.push(`'sha256-${createHash('sha256').update(body).digest('base64')}'`);
}
if (/<style[\s>]/.test(page))
	throw new Error('index.html has a style sheet written into it; the policy does not allow one.');

const settings = { 'script-src': scripts, 'style-src-attr': ["'unsafe-inline'"] };
writeFileSync(new URL('gcse-web.json', build), JSON.stringify(settings, null, '\t') + '\n');
console.log(`gcse-web.json: ${scripts.length} script checksum(s)`);

// What the client is made of goes with it: the list of third-party
// software, and the licence of the typeface that is sent to the browser.
copyFileSync(
	new URL('../THIRD-PARTY-NOTICES', import.meta.url),
	new URL('third-party-notices.txt', build)
);
copyFileSync(
	new URL('../../LICENSES/OFL-1.1-Inter.txt', import.meta.url),
	new URL('inter-license.txt', build)
);
