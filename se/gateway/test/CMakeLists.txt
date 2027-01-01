# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Isak Adamssvärd
#
# The tests of the gateway. Only Python's standard library is needed.

find_package (Python3 COMPONENTS Interpreter)
if (Python3_Interpreter_FOUND)
  # The gateway is the program that the network reaches. That it has none of
  # the engine in it is a property to keep, and is checked on what was built.
  add_test (NAME test-gcse-gateway-links
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-links.py
            $<TARGET_FILE:gcse-gateway>)
  set_tests_properties (test-gcse-gateway-links PROPERTIES
    ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
    SKIP_RETURN_CODE 77
    TIMEOUT 600)

  # The program as whoever runs the server uses it: its settings and its
  # commands.
  add_test (NAME test-gcse-gateway-commands
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-gateway.py
            $<TARGET_FILE:gcse-gateway>)
  set_tests_properties (test-gcse-gateway-commands PROPERTIES
    ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
    TIMEOUT 600)

  # The gateway and its book hosts: against a program that ends as each
  # test asks, and against gcse-server.
  if (WITH_SQL)
    add_test (NAME test-gcse-gateway-supervisor
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-supervisor.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-supervisor PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 600)

    # Book hosts on demand: a company rests until it is asked for.
    add_test (NAME test-gcse-gateway-on-demand
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-on-demand.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-on-demand PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 600)

    # On a person's own machine: the local profile, a company as one file,
    # and the program that starts it all.
    add_test (NAME test-gcse-gateway-local
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-local.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server> $<TARGET_FILE:gcse-desktop>)
    set_tests_properties (test-gcse-gateway-local PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 900)

    # The gateway as callers meet it: who they are, which companies they
    # reach, and their requests passed on to the company's book host.
    add_test (NAME test-gcse-gateway-proxy
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-proxy.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-proxy PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 600)

    # The gateway as a browser meets it: choosing a password, signing in
    # and out, and what keeps other sites and guessers out.
    add_test (NAME test-gcse-gateway-sessions
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-sessions.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-sessions PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 900)

    # The second factor: turning it on, signing in with a code, what a
    # guesser meets, and an organisation that asks for it.
    add_test (NAME test-gcse-gateway-two-factor
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-two-factor.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-two-factor PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 900)

    # Signing in through a sign-in service (OpenID Connect), against
    # sign-in-service.py: the way there and back, who the service's word
    # makes a user, and a refusal for each thing that can be wrong with
    # it. Skipped where openssl is missing.
    add_test (NAME test-gcse-gateway-oidc
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-oidc.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-oidc PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      SKIP_RETURN_CODE 77
      TIMEOUT 900)

    # Behind a reverse proxy that is believed: one that signs users in and
    # names them in a header, and says where a request first came from;
    # and the same headers from anybody else. The proxy of the test calls
    # from 127.0.0.2.
    add_test (NAME test-gcse-gateway-trusted-proxy
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-trusted-proxy.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-trusted-proxy PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 900)

    # A program that is let in with a code that its user types at a browser,
    # and gcse as such a program: login and logout, also over TLS. The part
    # about TLS is skipped where openssl is missing.
    add_test (NAME test-gcse-gateway-device
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-device.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server> $<TARGET_FILE:gcse>)
    set_tests_properties (test-gcse-gateway-device PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 900)

    # What the gateway answers out of its own database: the caller's own
    # account, the users, the members of a company, new companies, the log.
    add_test (NAME test-gcse-gateway-admin
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-admin.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server> $<TARGET_FILE:gcse>)
    set_tests_properties (test-gcse-gateway-admin PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 900)

    # Several organisations on one server: what is one's is not reached
    # from another, guests, the owner of the server, and one that is shut.
    add_test (NAME test-gcse-gateway-organisations
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-organisations.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server> $<TARGET_FILE:gcse>)
    set_tests_properties (test-gcse-gateway-organisations PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 900)

    # What an organisation may have, and registration: the limits refuse
    # what is over them and never the bookkeeping, and whoever registers is
    # nobody until the address is theirs and the owner has said yes.
    # Skipped where openssl is missing.
    add_test (NAME test-gcse-gateway-quotas
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-quotas.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server> $<TARGET_FILE:gcse>)
    set_tests_properties (test-gcse-gateway-quotas PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      SKIP_RETURN_CODE 77
      TIMEOUT 900)

    # Where the control database is: the file or a database on a server,
    # and the move between them. What needs a server is run where
    # GCSE_PG_URL says that there is one.
    add_test (NAME test-gcse-gateway-database
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-database.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-database PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 600)

    # The backup of a whole server and its way back into one that has
    # nothing; and, where GCSE_PG_URL says that there is a database
    # server, the role that each company's database has there.
    add_test (NAME test-gcse-gateway-backup
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-backup.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>)
    set_tests_properties (test-gcse-gateway-backup PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      TIMEOUT 900)

    # Mail through the gateway: the accounts, sending with reports as PDFs,
    # the log, the limit per hour and invitations, against smtp-sink.py.
    # Skipped where openssl is missing.
    add_test (NAME test-gcse-gateway-mail-api
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-mail-api.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server> $<TARGET_FILE:gcse>)
    set_tests_properties (test-gcse-gateway-mail-api PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      SKIP_RETURN_CODE 77
      TIMEOUT 900)

    # The gateway against the description of the API: every operation that
    # it answers or passes on. Skipped where PyYAML or jsonschema is
    # missing, as test-gcse-contract is.
    add_test (NAME test-gcse-gateway-contract
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-contract-gateway.py
              $<TARGET_FILE:gcse-gateway> $<TARGET_FILE:gcse-server>
              ${CMAKE_SOURCE_DIR}/se/api/openapi.yaml)
    set_tests_properties (test-gcse-gateway-contract PROPERTIES
      ENVIRONMENT "GNC_UNINSTALLED=YES;GNC_BUILDDIR=${CMAKE_BINARY_DIR}$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
      SKIP_RETURN_CODE 77
      TIMEOUT 900)
  endif()
endif()

# The control database and the secrets, by calling them.
set (test_gcse_gateway_store_INCLUDES
  ${CMAKE_SOURCE_DIR}/se/gateway
  ${CMAKE_BINARY_DIR}/common # for config.h
)
set (test_gcse_gateway_store_LIBS gcse-gateway-core gtest)
gnc_add_test (test-gcse-gateway-store test-gcse-gateway-store.cpp
  test_gcse_gateway_store_INCLUDES test_gcse_gateway_store_LIBS)
target_compile_definitions (test-gcse-gateway-store PRIVATE BOOST_JSON_NO_LIB)
# The same tests with the control database on a PostgreSQL server, where
# GCSE_PG_URL says that there is one (util/se/pg-env); they are skipped
# where there is none.
add_test (NAME test-gcse-gateway-store-postgres
  COMMAND test-gcse-gateway-store --gtest_filter=StoreTest.*)
set_tests_properties (test-gcse-gateway-store-postgres PROPERTIES
  ENVIRONMENT "GCSE_STORE_ON=postgres$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>")

# E-mail: a message put together and handed to an SMTP server, which
# smtp-sink.py stands in for. gcse-mail-probe runs the mail module on what
# the test gives it. Skipped where openssl is missing.
add_executable (gcse-mail-probe mail-probe.cpp)
target_link_libraries (gcse-mail-probe PRIVATE gcse-gateway-core)
target_compile_definitions (gcse-mail-probe PRIVATE BOOST_JSON_NO_LIB)
add_dependencies (check gcse-mail-probe)
if (Python3_Interpreter_FOUND)
  add_test (NAME test-gcse-gateway-mail
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test-mail.py
            $<TARGET_FILE:gcse-mail-probe> ${CMAKE_CURRENT_SOURCE_DIR}/smtp-sink.py)
  set_tests_properties (test-gcse-gateway-mail PROPERTIES
    ENVIRONMENT "GNC_UNINSTALLED=YES$<$<CONFIG:Asan>:;ASAN_OPTIONS=${ASAN_TEST_OPTIONS}>"
    SKIP_RETURN_CODE 77
    TIMEOUT 600)
endif()
