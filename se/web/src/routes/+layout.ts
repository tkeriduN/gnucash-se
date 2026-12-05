// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

// The web client is static files that run in the browser alone: nothing is
// rendered on a server, and the book host gives index.html for every
// address of the client's.
export const ssr = false;
export const prerender = false;
