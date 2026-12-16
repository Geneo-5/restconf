# RM-08 — Abstractions & CI

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Couches d'abstraction (cadre EBIOS, voir `doc/abstractions.md`) et stratégie CI. Objectif : limiter le risque de dépendance sans réécrire le serveur à chaque évolution d'une lib.

## Items

### RM-08.1 — Couches d'abstraction
**Status:** todo
**Complexity:** complex
**Export:** non

 Implémenter les couches proposées dans `doc/abstractions.md` : `http` (nghttp2), `auth` (libjwt), `encode` (libyang — UN chemin, pas de couche par format), `nacm` (sysrepo), `store` (sysrepo), `router` (pur). Composition root dans `main.c`. Critère : aucun `nghttp2_*`/`jwt_*`/`sr_*`/`sr_nacm_*` hors de sa couche ; aucun code JSON/XML écrit à la main.

### RM-08.2 — CI GitHub
**Status:** done
**Complexity:** simple
**Export:** non

 `.github/workflows/ci.yml` : jobs `format` (uncrustify), `build` (bootstrap caché → configure → build → smoke), `static` (cppcheck + clang-tidy), `sanitize` (ASan/UBSan, WERROR relâché). Cache `build-ext/install` clé sur `scripts/bootstrap.sh`. Tests volontairement ABSENTS — arrivent avec RM-07 ; ne pas les simuler.

### RM-08.3 — Revue EBIOS des dépendances
**Status:** todo
**Complexity:** simple
**Export:** non

 À chaque ajout de dépendance : gravité × probabilité documentées dans `doc/abstractions.md` (matrice mise à jour) ; json-c exclu volontairement (imposé par ffrouting) ; revue complète avant le premier déploiement (RM-06).
