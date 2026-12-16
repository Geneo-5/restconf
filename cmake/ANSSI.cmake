# Hardening and warning flags for restconf, aligned with the ANSSI
# secure-C development recommendations.
#
# Traceability note: flags below implement the widely documented intent of
# the ANSSI guidance (warnings, stack protection, RELRO/NOW, PIE, CET,
# FORTIFY, noexecstack) rather than quoting numbered clauses. A clause-level
# audit against the current ANSSI document is a roadmap item (ansi-audit) — do not
# cite clause numbers until that audit is done.

include(CheckCCompilerFlag)

# Apply the ANSSI-aligned flag set to a C target.
# Options (variables, not cache options — see CMakeLists.txt):
#   RESTCONF_WERROR       treat warnings as errors (default ON)
#   RESTCONF_ANSSI_STRICT enable strict warning extras (default ON)
#   RESTCONF_SANITIZE     build with ASan/UBSan (default OFF)
function(restconf_apply_ansi target)
    if(NOT TARGET ${target})
        message(FATAL_ERROR "restconf_apply_ansi: no target '${target}'")
    endif()

    # Base warnings — always on.
    target_compile_options(${target} PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
        -Wformat=2
        -Wformat-security)

    # Strict extras — our own code should be clean; flip with -DRESTCONF_ANSSI_STRICT=OFF.
    # Each flag is probed: GCC and clang disagree on a few of them.
    if(RESTCONF_ANSSI_STRICT)
        foreach(flag IN ITEMS
                -Wconversion
                -Wduplicated-cond
                -Wduplicated-branches
                -Wlogical-op
                -Wnull-dereference
                -Wuseless-cast
                -Wundef)
            string(MAKE_C_IDENTIFIER "RESTCONF_HAS_${flag}" flag_var)
            check_c_compiler_flag(${flag} ${flag_var})
            if(${flag_var})
                target_compile_options(${target} PRIVATE ${flag})
            endif()
        endforeach()
    endif()

    # _FORTIFY_SOURCE only pays off with optimization — never in Debug.
    if(CMAKE_BUILD_TYPE STREQUAL "Release" OR
       CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo" OR
       CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
        target_compile_definitions(${target} PRIVATE _FORTIFY_SOURCE=2)
    endif()

    # Stack protection.
    check_c_compiler_flag(-fstack-protector-strong RESTCONF_HAS_STACK_PROTECTOR)
    if(RESTCONF_HAS_STACK_PROTECTOR)
        target_compile_options(${target} PRIVATE -fstack-protector-strong)
    endif()

    # Position-independent executable.
    check_c_compiler_flag(-fPIE RESTCONF_HAS_FPIE)
    if(RESTCONF_HAS_FPIE)
        target_compile_options(${target} PRIVATE -fPIE)
        target_link_options(${target} PRIVATE -pie)
    endif()

    # Control-flow enforcement (Intel CET / ARM BTI-PAC where supported).
    check_c_compiler_flag(-fcf-protection=full RESTCONF_HAS_FCF)
    if(RESTCONF_HAS_FCF)
        target_compile_options(${target} PRIVATE -fcf-protection=full)
    endif()

    # Stack-clash protection.
    check_c_compiler_flag(-fstack-clash-protection RESTCONF_HAS_STACK_CLASH)
    if(RESTCONF_HAS_STACK_CLASH)
        target_compile_options(${target} PRIVATE -fstack-clash-protection)
    endif()

    # Link-time hardening.
    check_c_compiler_flag(-Wl,-z,relro RESTCONF_HAS_RELRO)
    if(RESTCONF_HAS_RELRO)
        target_link_options(${target} PRIVATE -Wl,-z,relro)
    endif()
    check_c_compiler_flag(-Wl,-z,now RESTCONF_HAS_NOW)
    if(RESTCONF_HAS_NOW)
        target_link_options(${target} PRIVATE -Wl,-z,now)
    endif()
    check_c_compiler_flag(-Wl,-z,noexecstack RESTCONF_HAS_NOEXECSTACK)
    if(RESTCONF_HAS_NOEXECSTACK)
        target_link_options(${target} PRIVATE -Wl,-z,noexecstack)
    endif()

    # Warnings as errors.
    if(RESTCONF_WERROR)
        target_compile_options(${target} PRIVATE -Werror)
    endif()

    # Sanitizers — dev only, never for deployment.
    if(RESTCONF_SANITIZE)
        check_c_compiler_flag(-fsanitize=address RESTCONF_HAS_ASAN)
        check_c_compiler_flag(-fsanitize=undefined RESTCONF_HAS_UBSAN)
        if(RESTCONF_HAS_ASAN AND RESTCONF_HAS_UBSAN)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        else()
            message(WARNING "RESTCONF_SANITIZE=ON but ASan/UBSan unsupported — ignored")
        endif()
    endif()
endfunction()
