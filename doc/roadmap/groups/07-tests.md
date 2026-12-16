# RM-07 — Stratégie de tests

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Décision propriétaire (2026-12-16) : **multiplier les stratégies** — unitaires + intégration + e2e dès le départ + fuzzing sur la sérialisation/désérialisation. Sanitizers en gate. Objectif : repérer les problèmes tôt.

## Items

### RM-07.1 — Tests unitaires
**Status:** todo
**Complexity:** complex
**Export:** non

Framework : **cmocka** (même choix que sysrepo — voir CI sysrepo, `libcmocka-dev`) plutôt qu'un harnais maison ou une dépendance exotique. Couverture visée : profil JWT (RM-02), mapping claims→identité/NACM (RM-05), sérialisation/désérialisation YANG↔JSON (RM-03). Les tests tournent via une cible CMake (`ctest` ou `check`) branchée sur le build.

### RM-07.2 — Tests d'intégration
**Status:** todo
**Complexity:** complex
**Export:** non

Le serveur démarre contre le repo sysrepo de dev (`build-ext/install/sysrepo-repo`, chemins runtime via `SYSREPO_REPOSITORY_PATH`/`SYSREPO_SHM_DIR`) ; des requêtes h2c réelles (curl `--http2-prior-knowledge` ou client nghttp2) vérifient les réponses RFC 8040 et l'état du datastore. Bloqué par RM-03/RM-04.

### RM-07.3 — E2E scripté (gate)
**Status:** todo
**Complexity:** complex
**Export:** non

Script obligatoire : démarre le serveur, envoie des requêtes h2c, vérifie statuts + corps + effets sur le repo, nettoie. Gate avant tout merge — pas de "ça compile" seul. Bloqué par RM-07.2.

### RM-07.4 — Fuzzing sérialisation/désérialisation
**Status:** todo
**Complexity:** complex
**Export:** non

 cibles de fuzz sur les chemins de parsing (YANG↔JSON, Bearer/JWT, edit-config). Choix : **libFuzzer via clang** (LLVM déjà présent pour clang-tidy) avec corpus de graines ; repli : harnais maison + boucle de mutation si libFuzzer indisponible. Bloqué par RM-03.3.

### RM-07.5 — Sanitizers en gate
**Status:** todo
**Complexity:** simple
**Export:** non

Build `-DRESTCONF_SANITIZE=ON` (ASan/UBSan) comme gate de vérification en plus des niveaux ci-dessus. Ne jamais embarquer en production.
