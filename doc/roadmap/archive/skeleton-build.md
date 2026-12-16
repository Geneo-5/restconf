# skeleton-build — Squelette & build

**Status:** archived
**Created:** 2026-12-16
**Archived:** 2026-12-16

## Items

### bootstrap-deps — Bootstrap des dépendances
**Status:** done
**Complexity:** simple
**Export:** non

libyang 6.5.2, nghttp2 1.71.0, libjwt 3.8.0, sysrepo 5.5.2 construits dans `build-ext/install` (préfixe de dev, chemins bakés vers `build-ext/install/{sysrepo-repo,shm}`). Voir `doc/dependencies.md`.

### ansi-hardening-module — Module de durcissement ANSSI
**Status:** done
**Complexity:** complex
**Export:** non

`cmake/ANSSI.cmake` : warnings (+ strict probés par compilateur), `-fstack-protector-strong`, `_FORTIFY_SOURCE=2` (optimisé uniquement), PIE, CET, stack-clash, RELRO/NOW/noexecstack, `-Werror`, sanitizers optionnels. **Traceability clause-par-clause : ansi-audit** (pas de numérotation de clauses tant que l'audit n'est pas fait).

### out-of-source-skeleton — Build out-of-source + squelette
**Status:** done
**Complexity:** simple
**Export:** non

`CMakeLists.txt` (C11, Release par défaut, `find_package` pour LibYANG/Sysrepo/nghttp2/LibJWT + OpenSSL + Threads + json-c via `pkg_check_modules(IMPORTED_TARGET)`), `src/main.c` (point d'entrée honnête), cibles `format`/`format-check`/`cppcheck`/`clang-tidy` gardées par présence des outils. Build vert, binaire exécutable.

### dependencies-doc — Documentation des dépendances
**Status:** done
**Complexity:** simple
**Export:** non

`doc/dependencies.md` : dépenses (runtime) et dépenses de dev, origines, chemins, notes de compatibilité.
