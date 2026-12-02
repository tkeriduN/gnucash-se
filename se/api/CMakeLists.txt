# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# openapi.yaml is the source of the API. The server is tested against it;
# here the description itself is checked.

find_package (Python3 COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
  add_test (NAME test-gcse-openapi
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/check-openapi.py
            ${CMAKE_CURRENT_SOURCE_DIR}/openapi.yaml)
  # Skipped where PyYAML or jsonschema is missing, as in the workflows
  # inherited from GnuCash; GnuCash SE's own workflow requires them.
  set_tests_properties (test-gcse-openapi PROPERTIES SKIP_RETURN_CODE 77)
endif()
