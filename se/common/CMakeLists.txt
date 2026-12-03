# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# What the server and the command line client share.

add_library (gcse-json STATIC json.cpp)
set_target_properties (gcse-json PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Boost's own code is not held to this project's warnings.
target_compile_options (gcse-json PRIVATE -w)
