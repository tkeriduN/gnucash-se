// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-FileCopyrightText: 2026 Isak Adamssvärd

/* The one translation unit that compiles Boost.JSON, which is used in
 * its header-only form so that nothing has to be added to the list of
 * Boost components in the build files inherited from GnuCash. Every
 * other file includes <boost/json.hpp> and links this. */

#include <boost/json/src.hpp>
