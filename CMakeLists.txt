cmake_minimum_required(VERSION 3.22)

project(restconf
    VERSION 0.1.0
    DESCRIPTION "RESTCONF server (RFC 8040, RFC 8527) over h2c, backed by sysrepo"
    LANGUAGES C)

# Out-of-source builds only — deps live under build-ext/, objects under build/.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Out-of-source build required: cmake -B build -S .")
endif()

include(GNUInstallDirs)

# RECO 3 / RÈGLE 4 (ANSSI-PA-073 v1.2): connaître et documenter le compilateur.
execute_process(COMMAND ${CMAKE_C_COMPILER} --version
    OUTPUT_VARIABLE _compiler_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
message(STATUS "restconf: C compiler: ${CMAKE_C_COMPILER} (${_compiler_version}), standard: C${CMAKE_C_STANDARD}, build type: ${CMAKE_BUILD_TYPE}")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(RESTCONF_WERROR "Treat warnings as errors" ON)
option(RESTCONF_ANSSI_STRICT "Enable strict warning extras" ON)
option(RESTCONF_SANITIZE "Build with ASan/UBSan (dev only)" OFF)
option(RESTCONF_COVERAGE "Instrument with --coverage (local only, dev only)" OFF)
option(RESTCONF_CPPCHECK "Add a cppcheck target" ON)
option(RESTCONF_CLANG_TIDY "Add a clang-tidy target" ON)
option(RESTCONF_SYSREPO_SETUP "Install required modules with their default configuration into sysrepo using a script" ON)

# JWT validation profile (doc/jwt-profile.md) — compile-time, integrator-facing.
set(RESTCONF_JWT_ALG "HS256" CACHE STRING "Symmetric JWT algorithm (HS256|HS384|HS512)")
set_property(CACHE RESTCONF_JWT_ALG PROPERTY STRINGS HS256 HS384 HS512)
if(NOT RESTCONF_JWT_ALG MATCHES "^(HS256|HS384|HS512)$")
    message(FATAL_ERROR "RESTCONF_JWT_ALG must be HS256, HS384 or HS512 (got '${RESTCONF_JWT_ALG}')")
endif()
set(RESTCONF_JWT_KEYRING_ROOT "restconf" CACHE STRING "Linux keyring root holding one sub-keyring per issuer")
if(NOT RESTCONF_JWT_KEYRING_ROOT MATCHES "^[A-Za-z0-9_.-]+$")
    message(FATAL_ERROR "RESTCONF_JWT_KEYRING_ROOT must match [A-Za-z0-9_.-]+ (got '${RESTCONF_JWT_KEYRING_ROOT}')")
endif()
set(RESTCONF_JWT_MAX_SIZE "16384" CACHE STRING "Maximum JWT token size in bytes")
if(NOT RESTCONF_JWT_MAX_SIZE MATCHES "^[0-9]+$" OR RESTCONF_JWT_MAX_SIZE LESS 1)
    message(FATAL_ERROR "RESTCONF_JWT_MAX_SIZE must be a positive integer (got '${RESTCONF_JWT_MAX_SIZE}')")
endif()

# Keyring is a production dependency (kernel-backed, needs a compatible kernel).
# RESTCONF_JWT_KEYRING=OFF selects a test-only file backend for CI — never for
# production (doc/jwt-profile.md, "Backend fichier (test/CI uniquement)").
option(RESTCONF_JWT_KEYRING "Use the Linux keyring for JWT keys (production). OFF = test-only file backend for CI" ON)
set(RESTCONF_JWT_FILE_KEY_DIR "test-keys" CACHE STRING "Directory with one hex-encoded key file per issuer (test-only backend, RESTCONF_JWT_KEYRING=OFF)")
if(NOT RESTCONF_JWT_KEYRING)
    message(WARNING "RESTCONF_JWT_KEYRING=OFF — test-only file backend (${RESTCONF_JWT_FILE_KEY_DIR}), NOT for production")
endif()

# Deployment paths — integrator-facing, netopeer2-style. The binary goes to
# CMAKE_INSTALL_SBINDIR (a network-facing daemon); YANG modules and shared
# data go under CMAKE_INSTALL_DATADIR.
# Defaults are relative to the install prefix so that `cmake --install
# --prefix <dir>` (and DESTDIR) are honoured: baking CMAKE_INSTALL_PREFIX
# into these at configure time makes an install-time --prefix override
# silently install YANG modules and scripts under /usr/local instead.
# An absolute -D override is still honoured as-is. The install(CODE) below
# resolves the effective absolute directory at install time.
set(RESTCONF_YANG_MODULE_DIR "${CMAKE_INSTALL_DATADIR}/yang/modules/restconf" CACHE STRING "Directory where the YANG modules are installed (relative to the install prefix, or absolute)")
set(RESTCONF_DATA_DIR "${CMAKE_INSTALL_DATADIR}/restconf" CACHE STRING "Directory with shared restconf data (relative to the install prefix, or absolute)")
# /etc/restconf (default config) and /var/lib/restconf (state), likewise
# relative to the prefix by default so --prefix/DESTDIR are honoured.
set(RESTCONF_SYSCONFDIR "${CMAKE_INSTALL_SYSCONFDIR}/restconf" CACHE STRING "Directory with the default configuration file (relative to the install prefix, or absolute)")
set(RESTCONF_STATE_DIR "${CMAKE_INSTALL_LOCALSTATEDIR}/lib/restconf" CACHE STRING "Directory for runtime state (relative to the install prefix, or absolute)")
# The systemd unit is shipped under RESTCONF_DATA_DIR/systemd always;
# install it into the systemd unit directory only on request.
option(RESTCONF_INSTALL_SYSTEMD "Install the systemd unit into the systemd unit directory" OFF)
set(RESTCONF_MODULES_PERMS "0644" CACHE STRING "File access permissions set for all the server modules")
if(NOT RESTCONF_MODULES_OWNER)
    execute_process(COMMAND id -un RESULT_VARIABLE RET
    OUTPUT_VARIABLE RESTCONF_MODULES_OWNER OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_VARIABLE ERROR_STR OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(RET)
        message(WARNING "Learning server module user failed (${ERROR_STR}), the current user will be used.")
    endif()
endif()
set(RESTCONF_MODULES_OWNER "${RESTCONF_MODULES_OWNER}" CACHE STRING "System user that will become the owner of server modules, empty means the current user")
if(NOT RESTCONF_MODULES_GROUP AND RESTCONF_MODULES_OWNER)
    execute_process(COMMAND id -gn ${RESTCONF_MODULES_OWNER} RESULT_VARIABLE RET
    OUTPUT_VARIABLE RESTCONF_MODULES_GROUP OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_VARIABLE ERROR_STR OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(RET)
        message(WARNING "Learning server module group failed (${ERROR_STR}), the current user group will be used.")
    endif()
endif()
set(RESTCONF_MODULES_GROUP "${RESTCONF_MODULES_GROUP}" CACHE STRING "System group that the server modules will belong to, empty means the current user group")

include(cmake/ANSSI.cmake)

include(FindPkgConfig)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c>=0.16)
pkg_check_modules(LIBCONFIG REQUIRED IMPORTED_TARGET libconfig)
pkg_check_modules(OPENSSL REQUIRED IMPORTED_TARGET openssl>=3.0)
if(RESTCONF_JWT_KEYRING)
    pkg_check_modules(KEYUTILS REQUIRED IMPORTED_TARGET libkeyutils)
endif()

find_package(LibYANG REQUIRED)
find_package(Sysrepo REQUIRED)
find_package(nghttp2 REQUIRED)
find_package(LibJWT REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)

# sysrepo-shipped YANG modules (dependency modules installed by setup.sh).
# Derived from the sysrepo prefix when not set explicitly.
if(NOT SR_YANG_MODULE_DIR)
    get_filename_component(_sysrepo_prefix "${Sysrepo_SYSREPOCTL_EXECUTABLE}/../.." ABSOLUTE)
    set(SR_YANG_MODULE_DIR "${_sysrepo_prefix}/${CMAKE_INSTALL_DATADIR}/yang/modules/sysrepo" CACHE STRING "Directory with sysrepo-shipped YANG modules")
endif()

if(RESTCONF_SYSREPO_SETUP)
    # sysrepoctl of the found sysrepo, unless set explicitly
    if(NOT SYSREPOCTL_EXECUTABLE)
        set(SYSREPOCTL_EXECUTABLE "${Sysrepo_SYSREPOCTL_EXECUTABLE}")
    endif()
    if(NOT EXISTS "${SYSREPOCTL_EXECUTABLE}")
        message(FATAL_ERROR "Unable to find sysrepoctl \"${SYSREPOCTL_EXECUTABLE}\", set SYSREPOCTL_EXECUTABLE manually.")
    endif()
endif()

add_executable(restconf src/main.c src/config.c src/http.c src/auth.c src/nacm.c src/store.c src/encode.c src/router.c)
target_compile_definitions(restconf PRIVATE
    RESTCONF_VERSION="${PROJECT_VERSION}"
    RESTCONF_JWT_ALG="${RESTCONF_JWT_ALG}"
    RESTCONF_JWT_KEYRING_ROOT="${RESTCONF_JWT_KEYRING_ROOT}"
    RESTCONF_JWT_MAX_SIZE=${RESTCONF_JWT_MAX_SIZE}
    RESTCONF_JWT_KEYRING=$<BOOL:${RESTCONF_JWT_KEYRING}>
    RESTCONF_JWT_FILE_KEY_DIR="${RESTCONF_JWT_FILE_KEY_DIR}")
target_include_directories(restconf PRIVATE src ${JSONC_INCLUDE_DIRS})
restconf_apply_ansi(restconf)
target_link_libraries(restconf PRIVATE
    Sysrepo::sysrepo
    LibYANG::yang
    nghttp2::nghttp2
    LibJWT::jwt
    OpenSSL::SSL
    OpenSSL::Crypto
    Threads::Threads
    PkgConfig::JSONC
    PkgConfig::LIBCONFIG)
if(RESTCONF_JWT_KEYRING)
    target_link_libraries(restconf PRIVATE PkgConfig::KEYUTILS)
endif()

install(TARGETS restconf RUNTIME DESTINATION ${CMAKE_INSTALL_SBINDIR})

# YANG modules — only the ones missing from libyang/sysrepo (see yang/README.md).
file(GLOB RESTCONF_YANG_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/yang/*.yang)
install(FILES ${RESTCONF_YANG_FILES} DESTINATION ${RESTCONF_YANG_MODULE_DIR})

# runtime scripts installed into the shared data directory, executed at install time
# (bootstrap.sh stays a dev tool and is not installed)
install(FILES ${CMAKE_SOURCE_DIR}/scripts/setup.sh
    DESTINATION ${RESTCONF_DATA_DIR}/scripts
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ WORLD_READ)
install(FILES ${CMAKE_SOURCE_DIR}/scripts/common.sh
    DESTINATION ${RESTCONF_DATA_DIR}/scripts
    PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)

# Default configuration (/etc/restconf) and the systemd unit (shared
# copy; the unit directory only when RESTCONF_INSTALL_SYSTEMD=ON).
install(FILES ${CMAKE_SOURCE_DIR}/packaging/restconf.conf
    DESTINATION ${RESTCONF_SYSCONFDIR}
    PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)
# systemd unit rendered at install time from the deployment path
# options (absolute -D overrides honoured as-is; relative values
# resolved against the effective install prefix, including a
# `cmake --install --prefix` override). Rendering at install time
# keeps ExecStart/ReadWritePaths in sync with where the files land.
# make-deb.sh renders the same template with the /usr layout instead.
install(CODE "
    foreach(_rc_var _rc_sbindir _rc_sysconfdir _rc_statedir)
        if(\"\${_rc_var}\" STREQUAL \"_rc_sbindir\")
            set(_rc_val \"${CMAKE_INSTALL_SBINDIR}\")
        elseif(\"\${_rc_var}\" STREQUAL \"_rc_sysconfdir\")
            set(_rc_val \"${RESTCONF_SYSCONFDIR}\")
        else()
            set(_rc_val \"${RESTCONF_STATE_DIR}\")
        endif()
        if(IS_ABSOLUTE \"\${_rc_val}\")
            set(\${_rc_var} \"\${_rc_val}\")
        else()
            set(\${_rc_var} \"\${CMAKE_INSTALL_PREFIX}/\${_rc_val}\")
        endif()
    endforeach()
    file(READ \"${CMAKE_SOURCE_DIR}/packaging/systemd/restconf.service.in\" _rc_unit)
    string(REPLACE \"@RESTCONF_SBINDIR@\" \"\${_rc_sbindir}\" _rc_unit \"\${_rc_unit}\")
    string(REPLACE \"@RESTCONF_SYSCONFDIR@\" \"\${_rc_sysconfdir}\" _rc_unit \"\${_rc_unit}\")
    string(REPLACE \"@RESTCONF_STATE_DIR@\" \"\${_rc_statedir}\" _rc_unit \"\${_rc_unit}\")
    if(NOT IS_ABSOLUTE \"${RESTCONF_DATA_DIR}\")
        set(_rc_data_dir \"\${CMAKE_INSTALL_PREFIX}/${RESTCONF_DATA_DIR}\")
    else()
        set(_rc_data_dir \"${RESTCONF_DATA_DIR}\")
    endif()
    file(MAKE_DIRECTORY \"\$ENV{DESTDIR}\${_rc_data_dir}/systemd\")
    file(WRITE \"\$ENV{DESTDIR}\${_rc_data_dir}/systemd/restconf.service\" \"\${_rc_unit}\")
    if(${RESTCONF_INSTALL_SYSTEMD})
        file(MAKE_DIRECTORY \"\$ENV{DESTDIR}\${CMAKE_INSTALL_SYSTEMD_SYSTEMUNITDIR}\")
        file(WRITE \"\$ENV{DESTDIR}\${CMAKE_INSTALL_SYSTEMD_SYSTEMUNITDIR}/restconf.service\" \"\${_rc_unit}\")
    endif()
")
# HAProxy example (TLS termination in front of the h2c server).
install(FILES ${CMAKE_SOURCE_DIR}/packaging/haproxy/restconf.cfg
    DESTINATION ${RESTCONF_DATA_DIR}/haproxy
    PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)
# Runtime state directory (/var/lib/restconf), DESTDIR-aware.
install(CODE "
    if(IS_ABSOLUTE \"${RESTCONF_STATE_DIR}\")
        set(_rc_state_dir \"${RESTCONF_STATE_DIR}\")
    else()
        set(_rc_state_dir \"\${CMAKE_INSTALL_PREFIX}/${RESTCONF_STATE_DIR}\")
    endif()
    file(MAKE_DIRECTORY \"\$ENV{DESTDIR}\${_rc_state_dir}\")
")

if(RESTCONF_SYSREPO_SETUP)
    install(CODE "
        if(NOT \"\$ENV{DESTDIR}\" STREQUAL \"\")
            # DESTDIR staging: sysrepoctl writes into the live sysrepo
            # repository, which a staging tree cannot confine (setup.sh
            # refuses DESTDIR for the same reason). Stage the files only;
            # the integrator provisions sysrepo after a real install.
            message(WARNING \"DESTDIR set — skipping sysrepo module provisioning (setup.sh would modify the live sysrepo repository)\")
        else()
        message(STATUS \"Installing missing sysrepo modules (setup.sh)...\")
        # Resolve the effective absolute directories at install time:
        # CMAKE_INSTALL_PREFIX here reflects a `cmake --install --prefix`
        # override, while ${RESTCONF_YANG_MODULE_DIR} / ${RESTCONF_DATA_DIR}
        # are the configure-time values (relative by default, absolute if
        # explicitly overridden with -D).
        if(IS_ABSOLUTE \"${RESTCONF_YANG_MODULE_DIR}\")
            set(_rc_yang_module_dir \"${RESTCONF_YANG_MODULE_DIR}\")
        else()
            set(_rc_yang_module_dir \"\${CMAKE_INSTALL_PREFIX}/${RESTCONF_YANG_MODULE_DIR}\")
        endif()
        if(IS_ABSOLUTE \"${RESTCONF_DATA_DIR}\")
            set(_rc_data_dir \"${RESTCONF_DATA_DIR}\")
        else()
            set(_rc_data_dir \"\${CMAKE_INSTALL_PREFIX}/${RESTCONF_DATA_DIR}\")
        endif()
        set(ENV{RC_MODULE_DIR} \"\${_rc_yang_module_dir}\")
        set(ENV{RC_MODULE_PERMS} \"${RESTCONF_MODULES_PERMS}\")
        set(ENV{RC_MODULE_OWNER} \"${RESTCONF_MODULES_OWNER}\")
        set(ENV{RC_MODULE_GROUP} \"${RESTCONF_MODULES_GROUP}\")
        set(ENV{SR_MODULE_DIR} \"${SR_YANG_MODULE_DIR}\")
        set(ENV{SYSREPOCTL_EXECUTABLE} \"${SYSREPOCTL_EXECUTABLE}\")
        execute_process(COMMAND \"\$ENV{DESTDIR}\${_rc_data_dir}/scripts/setup.sh\"
                RESULT_VARIABLE CMD_RES
                OUTPUT_VARIABLE CMD_OUT
                ERROR_VARIABLE CMD_ERR
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_STRIP_TRAILING_WHITESPACE)
        if(NOT CMD_RES EQUAL 0)
            string(REPLACE \"\\n\" \"\\n \" CMD_OUT_F \"\${CMD_OUT}\")
            string(REPLACE \"\\n\" \"\\n \" CMD_ERR_F \"\${CMD_ERR}\")
            message(FATAL_ERROR \" OUTPUT:\\n \${CMD_OUT_F}\\n ERROR:\\n \${CMD_ERR_F}\")
        endif()
        endif()
    ")
else()
    message(WARNING "Server will refuse to start if the modules are not installed!")
endif()

# Unit tests — criterion (clean report). Pure-function coverage:
# encode (media types, Accept/Content-Type selection, with-defaults mapping),
# http (bind spec parsing), auth (JWT validation via the test-only file backend),
# nacm (method × target → operation mapping). JWT runs with the file backend
# forced here — it is reserved for CI/tests and never used in production.
# Disable with -DRESTCONF_TESTS=OFF.
option(RESTCONF_TESTS "Build unit tests (criterion)" ON)
if(RESTCONF_TESTS)
    pkg_check_modules(CRITERION IMPORTED_TARGET criterion>=2.0)
    if(CRITERION_FOUND)
        enable_testing()
        file(GLOB RESTCONF_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/test/*.c)
        add_executable(restconf-test ${RESTCONF_TEST_SOURCES} src/config.c src/encode.c src/http.c src/auth.c src/nacm.c src/store.c src/router.c)
        target_include_directories(restconf-test PRIVATE src ${JSONC_INCLUDE_DIRS})
        target_compile_definitions(restconf-test PRIVATE
            RESTCONF_VERSION="${PROJECT_VERSION}"
            RESTCONF_JWT_ALG="${RESTCONF_JWT_ALG}"
            RESTCONF_JWT_KEYRING_ROOT="${RESTCONF_JWT_KEYRING_ROOT}"
            RESTCONF_JWT_MAX_SIZE=${RESTCONF_JWT_MAX_SIZE}
            RESTCONF_JWT_KEYRING=0
            RESTCONF_JWT_FILE_KEY_DIR="test-keys"
            RESTCONF_TEST_YANG_DIR="${LibYANG_YANG_MODULE_DIR}"
            RESTCONF_TEST_SR_YANG_DIR="${SR_YANG_MODULE_DIR}"
            # Tests read the restconf YANG modules from the source tree,
            # never from the install prefix: CI runs ctest without
            # cmake --install, so the install dir may not exist.
            RESTCONF_TEST_RC_YANG_DIR="${CMAKE_SOURCE_DIR}/yang"
            # Integration tests fork+exec the real server binary over
            # h2c; only valid with the test-only file keyring backend.
            RESTCONF_TEST_SERVER_BIN="$<TARGET_FILE:restconf>"
            RESTCONF_TEST_FILE_BACKEND=$<IF:$<NOT:$<BOOL:${RESTCONF_JWT_KEYRING}>>,1,0>)
        restconf_apply_ansi(restconf-test)
        target_link_libraries(restconf-test PRIVATE
            Sysrepo::sysrepo
            LibYANG::yang
            nghttp2::nghttp2
            LibJWT::jwt
            OpenSSL::SSL
            PkgConfig::CRITERION
            PkgConfig::JSONC
            PkgConfig::LIBCONFIG
            Threads::Threads)
        # -j1: Criterion runs tests in parallel by default, but the
        # integration tests share one sysrepo dev repo and libsysrepo's
        # process-global NACM state (enable-nacm, initialized flag).
        # Parallel jobs race on ietf-netconf-acm applies and on the
        # DONE_ONLY drains those applies wait for (CI timeouts on
        # Store/Nacm/WithDefaultsOperational tests). Serialize.
        add_test(NAME restconf-test COMMAND restconf-test -j1)
        # A hung suite must fail, not block the job until the runner
        # timeout; CI additionally runs ctest --no-tests=error.
        set_tests_properties(restconf-test PROPERTIES TIMEOUT 600)
    else()
        message(STATUS "criterion not found — 'restconf-test' disabled (install libcriterion-dev)")
    endif()
    # Packaging layout + deb assembly (dpkg-deb only; skipped cleanly
    # where dpkg-deb is absent). Uses the already-built tree.
    find_program(DPKG_DEB_PROGRAM dpkg-deb)
    if(DPKG_DEB_PROGRAM)
        add_test(NAME packaging
            COMMAND bash ${CMAKE_SOURCE_DIR}/test/test_packaging.sh
                ${CMAKE_SOURCE_DIR})
        set_tests_properties(packaging PROPERTIES TIMEOUT 300)
    endif()
endif()

# Static analysis — added only when the tools are present.
if(RESTCONF_CPPCHECK)
    find_program(CPPCHECK_PROGRAM cppcheck)
    if(CPPCHECK_PROGRAM)
        # --error-exitcode=1: cppcheck exits 0 on findings by default,
        # which made the gate green despite diagnostics.
        add_custom_target(cppcheck
            COMMAND ${CPPCHECK_PROGRAM} --enable=warning,performance,portability --std=c11 --inline-suppr --suppress=missingInclude --error-exitcode=1 ${CMAKE_SOURCE_DIR}/src
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Running cppcheck on src/")
    else()
        message(STATUS "cppcheck not found — 'cppcheck' target disabled")
    endif()
endif()

if(RESTCONF_CLANG_TIDY)
    find_program(CLANG_TIDY_PROGRAM clang-tidy)
    if(CLANG_TIDY_PROGRAM)
        # -warnings-as-errors=*: clang-tidy exits 0 on warnings by
        # default. The insecureAPI analyzer check is disabled in
        # .clang-tidy (Annex K *_s functions do not exist in glibc).
        add_custom_target(clang-tidy
            COMMAND ${CLANG_TIDY_PROGRAM} -p ${CMAKE_BINARY_DIR} -warnings-as-errors='*' --extra-arg=-Wno-unknown-warning-option ${CMAKE_SOURCE_DIR}/src/*.c
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Running clang-tidy on src/")
    else()
        message(STATUS "clang-tidy not found — 'clang-tidy' target disabled")
    endif()
endif()

# Cyclomatic complexity gate — CCN <= 10, via lizard (bootstrap creates the venv).
find_program(LIZARD_PROGRAM lizard)
if(NOT LIZARD_PROGRAM AND EXISTS "${CMAKE_SOURCE_DIR}/build-ext/lizard-venv/bin/lizard")
    set(LIZARD_PROGRAM "${CMAKE_SOURCE_DIR}/build-ext/lizard-venv/bin/lizard")
endif()
if(LIZARD_PROGRAM)
    add_custom_target(complexity
        COMMAND ${LIZARD_PROGRAM} -C 10 -i 0 ${CMAKE_SOURCE_DIR}/src
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Checking cyclomatic complexity (CCN <= 10) with lizard")
else()
    message(STATUS "lizard not found — 'complexity' target disabled (run scripts/bootstrap.sh)")
endif()

# Layer-boundary gate — no external symbol outside its layer in src/
# (nghttp2_/jwt_/sr_*/libyang confined; rc_store_session_raw internal only).
add_custom_target(layer-check
    COMMAND ${CMAKE_SOURCE_DIR}/scripts/layer-check.sh ${CMAKE_SOURCE_DIR}/src
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Checking src/ layer boundaries")

# API documentation — Doxyfile.in generated by CMake, output in
# doc/doxygen/ (gitignored). Added only when doxygen is present.
find_package(Doxygen)
if(DOXYGEN_FOUND)
    configure_file(${CMAKE_SOURCE_DIR}/Doxyfile.in
        ${CMAKE_BINARY_DIR}/Doxyfile @ONLY)
    add_custom_target(doxygen
        COMMAND ${DOXYGEN_EXECUTABLE} ${CMAKE_BINARY_DIR}/Doxyfile
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Generating API documentation with Doxygen")
else()
    message(STATUS "doxygen not found — 'doxygen' target disabled")
endif()

# Kernel-style formatting — added only when uncrustify is present.
find_program(UNCRUSTIFY_PROGRAM uncrustify)
if(UNCRUSTIFY_PROGRAM)
    file(GLOB RESTCONF_FORMAT_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_SOURCE_DIR}/src/*.c ${CMAKE_SOURCE_DIR}/src/*.h
        ${CMAKE_SOURCE_DIR}/test/*.c ${CMAKE_SOURCE_DIR}/test/*.h)
    add_custom_target(format
        COMMAND ${UNCRUSTIFY_PROGRAM} -c ${CMAKE_SOURCE_DIR}/.uncrustify.cfg --no-backup --replace ${RESTCONF_FORMAT_SOURCES}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Formatting src/ with uncrustify")
    add_custom_target(format-check
        COMMAND ${UNCRUSTIFY_PROGRAM} -c ${CMAKE_SOURCE_DIR}/.uncrustify.cfg --check ${RESTCONF_FORMAT_SOURCES}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Checking src/ formatting with uncrustify")
else()
    message(STATUS "uncrustify not found — 'format' target disabled")
endif()
