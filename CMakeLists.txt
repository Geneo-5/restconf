cmake_minimum_required(VERSION 3.22)

project(restconf
    VERSION 0.1.0
    DESCRIPTION "RESTCONF server (RFC 8040, RFC 8527) over h2c, backed by sysrepo"
    LANGUAGES C)

# Out-of-source builds only — deps live under build-ext/, objects under build/.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Out-of-source build required: cmake -B build -S .")
endif()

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
option(RESTCONF_CPPCHECK "Add a cppcheck target" ON)
option(RESTCONF_CLANG_TIDY "Add a clang-tidy target" ON)

include(cmake/ANSSI.cmake)

include(FindPkgConfig)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c>=0.16)
pkg_check_modules(OPENSSL REQUIRED IMPORTED_TARGET openssl>=3.0)

find_package(LibYANG REQUIRED)
find_package(Sysrepo REQUIRED)
find_package(nghttp2 REQUIRED)
find_package(LibJWT REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)

add_executable(restconf src/main.c)
target_compile_definitions(restconf PRIVATE RESTCONF_VERSION="${PROJECT_VERSION}")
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
    PkgConfig::JSONC)

install(TARGETS restconf RUNTIME DESTINATION bin)

# Static analysis — added only when the tools are present.
if(RESTCONF_CPPCHECK)
    find_program(CPPCHECK_PROGRAM cppcheck)
    if(CPPCHECK_PROGRAM)
        add_custom_target(cppcheck
            COMMAND ${CPPCHECK_PROGRAM} --enable=warning,performance,portability --std=c11 --inline-suppr --suppress=missingInclude ${CMAKE_SOURCE_DIR}/src
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Running cppcheck on src/")
    else()
        message(STATUS "cppcheck not found — 'cppcheck' target disabled")
    endif()
endif()

if(RESTCONF_CLANG_TIDY)
    find_program(CLANG_TIDY_PROGRAM clang-tidy)
    if(CLANG_TIDY_PROGRAM)
        add_custom_target(clang-tidy
            COMMAND ${CLANG_TIDY_PROGRAM} -p ${CMAKE_BINARY_DIR} --extra-arg=-Wno-unknown-warning-option ${CMAKE_SOURCE_DIR}/src/*.c
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
            COMMENT "Running clang-tidy on src/")
    else()
        message(STATUS "clang-tidy not found — 'clang-tidy' target disabled")
    endif()
endif()

# Kernel-style formatting — added only when uncrustify is present.
find_program(UNCRUSTIFY_PROGRAM uncrustify)
if(UNCRUSTIFY_PROGRAM)
    file(GLOB RESTCONF_FORMAT_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_SOURCE_DIR}/src/*.c ${CMAKE_SOURCE_DIR}/src/*.h)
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
