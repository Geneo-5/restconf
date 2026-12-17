# tests — Stratégie de tests

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Décision propriétaire (2026-12-16) : **multiplier les stratégies** — unitaires + intégration + e2e dès le départ + fuzzing sur la sérialisation/désérialisation. Sanitizers en gate. Objectif : repérer les problèmes tôt.

## Items

### unit-tests — Tests unitaires
**Status:** in_progress
**Complexity:** complex
**Export:** non

Framework : **cmocka** (même choix que sysrepo — voir CI sysrepo, `libcmocka-dev`) plutôt qu'un harnais maison ou une dépendance exotique. Couverture visée : profil JWT (groupe jwt-profile), mapping claims→identité/NACM (groupe nacm-8341), sérialisation/désérialisation YANG↔JSON (groupe rfc8040-core, point media-types-encoding). Les tests tournent via une cible CMake branchée sur le build.

**Tranche 1 (2026-12-17)** : scaffolding CMake (`restconf-test`, auto-détecté via `pkg-config cmocka`, désactivable avec `-DRESTCONF_TESTS=OFF` ; branché sur `ctest` ; format-check étendu à `test/`) + job `tests` dans le CI (installation de `libcmocka-dev`, configure keyring OFF, build + `ctest`). Couverture : fonctions pures — encode (media types, sélection Content-Type/Accept, mapping with-defaults) et http (parsing du bind) — 28 tests, tous verts. JWT/NACM/sérialisation : restants.

### integration-tests — Tests d'intégration
**Status:** todo
**Complexity:** complex
**Export:** non

Le serveur démarre contre le repo sysrepo de dev (`build-ext/install/sysrepo-repo`, chemins runtime via `SYSREPO_REPOSITORY_PATH`/`SYSREPO_SHM_DIR`) ; des requêtes h2c réelles (curl `--http2-prior-knowledge` ou client nghttp2) vérifient les réponses RFC 8040 et l'état du datastore. Bloqué par l'implémentation (groupes rfc8040-core et sysrepo-8527).

### e2e-gate — E2E scripté (gate)
**Status:** todo
**Complexity:** complex
**Export:** non

Script obligatoire : démarre le serveur, envoie des requêtes h2c, vérifie statuts + corps + effets sur le repo, nettoie. Gate avant tout merge — pas de "ça compile" seul. **Ajout en CI dès que integration passe** (validé propriétaire, 2026-12-16). Bloqué par integration-tests.

### fuzz-serialization — Fuzzing sérialisation/désérialisation
**Status:** todo
**Complexity:** complex
**Export:** non

 cibles de fuzz sur les chemins de parsing (YANG↔JSON, Bearer/JWT, edit-config). Choix : **libFuzzer via clang** (LLVM déjà présent pour clang-tidy) avec corpus de graines ; repli : harnais maison + boucle de mutation si libFuzzer indisponible. **Après media-types vert** (validé propriétaire, 2026-12-16). Bloqué par media-types-encoding.

### sanitizers-gate — Sanitizers en gate
**Status:** todo
**Complexity:** simple
**Export:** non

Build `-DRESTCONF_SANITIZE=ON` (ASan/UBSan) comme gate de vérification en plus des niveaux ci-dessus. Ne jamais embarquer en production.
