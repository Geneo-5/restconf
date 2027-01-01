# Hardening and warning flags for restconf, aligned with the ANSSI secure-C
# development recommendations (Guide ANSSI « Règles de programmation pour le
# développement sécurisé de logiciels en langage C », ANSSI-PA-073, v1.2, 21/07/2020).
#
# Traceability (clauses verified against the v1.2 document, Annexe B for flags):
#   RECO 3  — connaître/documenter les options (message de configure ci-dessous)
#   RÈGLE 4 — options définies précisément (standard C11, Release par défaut, NDEBUG, -Werror)
#   RÈGLE 5 — options de durcissement obligatoires (relocalisable, ASLR, pile, tas, chargement)
#   RÈGLE 7 — compiler sans erreur ni avertissement, options exigeantes (-Wall -Wextra -Wpedantic + strict sondé)
#   RECO 8  — options les plus exigeantes ; -Weverything écarté (annexe B.1.2 : non systématique)
#   RÈGLE 9 — production compilée en mode release (défaut CMake)
#   RECO 174 — complexité cyclomatique limitée (lizard ≤ 10, gate `complexity`)
#   RECO 175 — fonction = un traitement, longueur raisonnable (AvgNLOC ~18)
# Flags (Annexe B.1/B.2) : base -Wall -Wextra -pedantic ; durcissement gras —
# -Wformat=2, -Wformat-security, -Wwrite-strings, -Wstack-protector (nous : -fstack-protector-strong, plus fort) ;
# durcissement — -pie/-fPIE, -D_FORTIFY_SOURCE=2, -Wl,-z,relro -Wl,-z,now.
# Flags non cités par le guide ( CET, stack-clash, noexecstack, strict sondé ) :
# pratiques de durcissement courantes, conservées et justifiées ci-dessous.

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
                -Wundef
                -Wwrite-strings)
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

    # Coverage instrumentation — local only, never for deployment.
    if(RESTCONF_COVERAGE)
        target_compile_options(${target} PRIVATE --coverage)
        target_link_options(${target} PRIVATE --coverage)
    endif()

    # Sanitizers — dev only, never for deployment.
    # Probed with a real compile+link: check_c_compiler_flag only adds the
    # flag to the compile step, so the ASan runtime is missing at link
    # time and the probe always fails (observed with CMake 4.3 / GCC 16),
    # which silently turned the sanitizer gate into a plain build.
    # RESTCONF_SANITIZE=ON with an unsupported toolchain must fail the
    # configure instead of building unsanitized binaries.
    if(RESTCONF_SANITIZE)
        if(NOT DEFINED RESTCONF_SANITIZE_SUPPORTED)
            set(_san_probe_src "${CMAKE_CURRENT_BINARY_DIR}/sanitize-probe.c")
            file(WRITE "${_san_probe_src}" "int main(void) { return 0; }\n")
            try_compile(RESTCONF_SANITIZE_SUPPORTED
                "${CMAKE_CURRENT_BINARY_DIR}"
                "${_san_probe_src}"
                CMAKE_FLAGS
                    "-DCMAKE_C_FLAGS=-fsanitize=address,undefined"
                    "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined")
            set(RESTCONF_SANITIZE_SUPPORTED "${RESTCONF_SANITIZE_SUPPORTED}"
                CACHE INTERNAL "ASan+UBSan compile+link probe result")
        endif()
        if(RESTCONF_SANITIZE_SUPPORTED)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        else()
            message(FATAL_ERROR
                "RESTCONF_SANITIZE=ON but -fsanitize=address,undefined "
                "does not compile+link with ${CMAKE_C_COMPILER} — refusing "
                "to build an unsanitized 'sanitizer' gate")
        endif()
    endif()
endfunction()
