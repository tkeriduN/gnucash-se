// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/**
 * Every package that the web client is built from or with is free
 * software under a licence that goes together with AGPL-3.0-or-later.
 * This goes through the whole locked dependency tree and fails on a
 * licence that is not on the list, or on a package that names none.
 *
 *   node scripts/licenses.js           write THIRD-PARTY-NOTICES
 *   node scripts/licenses.js --check   fail if the file is not up to date
 *
 * The licence of a package is what its own package.json says; the
 * registry's record in package-lock.json is used where that is missing.
 * A licence expression is taken as written: "A OR B" needs one of the two
 * on the list, "A AND B" both.
 */

import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';

const allowed = new Set([
	'MIT',
	'MIT-0',
	'ISC',
	'BSD-2-Clause',
	'BSD-3-Clause',
	'0BSD',
	'Apache-2.0',
	'MPL-2.0',
	'OFL-1.1',
	'CC0-1.0',
	'CC-BY-4.0',
	'BlueOak-1.0.0',
	'Unlicense',
	'Python-2.0'
]);

/**
 * Packages whose package.json names no licence, each checked by hand
 * against the LICENSE file that it ships. Version by version: a new
 * version is looked at again.
 */
const checkedByHand = new Map([
	// The package ships the MIT licence text (Hunter Johnston, Thomas G.
	// Lopes) and GitHub records the repository as MIT; checked 2026-12-03.
	['svelte-toolbelt@0.10.7', 'MIT']
]);

const root = new URL('../', import.meta.url).pathname;
const lock = JSON.parse(readFileSync(join(root, 'package-lock.json'), 'utf8'));

function permitted(expression) {
	const text = expression.replace(/[()]/g, ' ').trim();
	if (/\sOR\s/.test(text)) return text.split(/\sOR\s/).some(permitted);
	if (/\sAND\s/.test(text)) return text.split(/\sAND\s/).every(permitted);
	return allowed.has(text);
}

function copyrightOf(directory) {
	for (const name of ['LICENSE', 'LICENSE.md', 'LICENSE.txt', 'LICENCE', 'license', 'license.md'])
		if (existsSync(join(directory, name))) {
			const line = readFileSync(join(directory, name), 'utf8')
				.split('\n')
				.find((candidate) => /^\s*(Copyright|\(c\)|©)/i.test(candidate));
			if (line) return line.trim();
		}
	return '';
}

const problems = [];
const packages = [];
for (const [path, entry] of Object.entries(lock.packages)) {
	if (path === '') continue;
	const name = path.slice(path.lastIndexOf('node_modules/') + 'node_modules/'.length);
	const directory = join(root, path);
	const manifest = existsSync(join(directory, 'package.json'))
		? JSON.parse(readFileSync(join(directory, 'package.json'), 'utf8'))
		: {};
	// A package for another platform is in the lock but not installed.
	let license = manifest.license ?? entry.license ?? checkedByHand.get(`${name}@${entry.version}`);
	if (typeof license === 'object' && license !== null) license = license.type;
	if (!license) problems.push(`${name}@${entry.version}: names no licence`);
	else if (!permitted(license))
		problems.push(`${name}@${entry.version}: ${license} is not on the list`);
	const repository =
		typeof manifest.repository === 'string'
			? manifest.repository
			: (manifest.repository?.url ?? '');
	packages.push({
		name,
		version: entry.version,
		license: license ?? '?',
		repository: repository.replace(/^git\+/, '').replace(/\.git$/, ''),
		copyright: copyrightOf(directory)
	});
}

if (problems.length > 0) {
	console.error('licenses: not every dependency is free software on the list:');
	for (const problem of problems) console.error(`  ${problem}`);
	process.exit(1);
}

packages.sort((a, b) => a.name.localeCompare(b.name) || a.version.localeCompare(b.version));
const seen = new Set();
const lines = [
	'Third-party software in the web client of GnuCash SE',
	'=====================================================',
	'',
	'The web client is built from and with the packages below. The ones that',
	'end up in what a browser is sent are, among others, Svelte, SvelteKit,',
	'Bits UI, Tailwind CSS, openapi-fetch, Lucide and the Inter typeface; the',
	'components under src/lib/components/ui come from shadcn-svelte (MIT).',
	'The texts of the licences are in se/LICENSES/.',
	'',
	'This file is written by scripts/licenses.js from package-lock.json.',
	''
];
for (const entry of packages) {
	const key = `${entry.name}@${entry.version}`;
	if (seen.has(key)) continue;
	seen.add(key);
	lines.push(`${key}  (${entry.license})`);
	if (entry.repository) lines.push(`    ${entry.repository}`);
	if (entry.copyright) lines.push(`    ${entry.copyright}`);
}
const notices = lines.join('\n') + '\n';
const file = join(root, 'THIRD-PARTY-NOTICES');

const counts = {};
for (const entry of packages) counts[entry.license] = (counts[entry.license] ?? 0) + 1;
const summary = Object.entries(counts)
	.sort((a, b) => b[1] - a[1])
	.map(([license, count]) => `${license}: ${count}`)
	.join(', ');

if (process.argv.includes('--check')) {
	if (!existsSync(file) || readFileSync(file, 'utf8') !== notices) {
		console.error('licenses: THIRD-PARTY-NOTICES is not up to date; run "npm run licenses".');
		process.exit(1);
	}
	console.log(`licenses: ${seen.size} packages, all on the list (${summary})`);
} else {
	writeFileSync(file, notices);
	console.log(`licenses: ${seen.size} packages written to THIRD-PARTY-NOTICES (${summary})`);
}
