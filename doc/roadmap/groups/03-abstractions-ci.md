# abstractions-ci — Abstractions & CI

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Couches d'abstraction (cadre EBIOS, voir `doc/abstractions.md`) et stratégie CI. Objectif : limiter le risque de dépendance sans réécrire le serveur à chaque évolution d'une lib.

## Items

### couches — Couches d'abstraction
**Status:** in_progress
**Complexity:** complex
**Export:** non

 Implémenter les couches proposées dans `doc/abstractions.md` : `http` (nghttp2), `auth` (libjwt), `encode` (libyang — UN chemin, pas de couche par format), `nacm` (sysrepo), `store` (sysrepo), `router` (pur). Composition root dans `main.c`. Critère : aucun `nghttp2_*`/`jwt_*`/`sr_*`/`sr_nacm_*` hors de sa couche ; aucun code JSON/XML écrit à la main. **Progress (2026-12-17)** : toutes les couches créées et câblées — `http` (boucle h2c), `auth` (validation JWT profil archivé), `encode` (sélection + print libyang), `nacm` (wrappers sur handles opaques store), `store` (connect/session/lecture + escape hatch `rc_store_session_raw` pour la couche nacm), `router` (flux découverte/OPTIONS/auth/NACM/lecture câblé). Reste : édition/RPC dans le flux ; vérification finale que aucun symbole externe n'apparaît hors de sa couche.

### thread-model — Modèle de threads (2 max)
**Status:** todo
**Complexity:** simple
**Export:** non

 **Maximum 2 threads, jamais plus** — pas de pool, pas de threads ad hoc :

 - **Thread 1** : boucle du serveur h2c (couche `http`) — acceptation, sessions nghttp2, dispatch, validation JWT, application NACM, réponses. Tout le flux synchrone vit ici.
 - **Thread 2** : souscription sysrepo aux modules YANG `ietf-restconf@2017-01-26`, `ietf-restconf-subscribed-notifications@2019-11-17` et `ietf-restconf-monitoring@2017-01-26` (YangModels/yang, `standard/ietf/RFC`) — alimente le chemin de notifications (groupe rfc8040-core, point notifications).

 Communication thread 1 ↔ thread 2 : file bornée en mémoire (pas de socket, pas de fichier) — **taille 256, drop + compteur** (validé propriétaire, 2026-12-16) ; thread 1 ne bloque jamais sur thread 2 et réciproquement. Tout ajout de thread nécessite une décision explicite du propriétaire du projet — ne pas en introduire par confort.

### ci-github — CI GitHub
**Status:** done
**Complexity:** simple
**Export:** non

 `.github/workflows/ci.yml` : jobs `format` (uncrustify), `build` (bootstrap caché → configure → build → smoke), `static` (cppcheck + clang-tidy + complexity), `sanitize` (ASan/UBSan, WERROR relâché). Cache `build-ext/install` clé sur `scripts/bootstrap.sh`. Tests volontairement ABSENTS — arrivent avec le groupe tests ; ne pas les simuler. Le smoke test ne lance PAS le serveur en avant-plan (il bloquerait jusqu'au timeout) : il vérifie `--version`/`--help`, démarre le serveur en arrière-plan sur `tcp:127.0.0.1:18080`, sonde le listener avec `curl --http2-prior-knowledge` (le serveur parle h2c uniquement) et tue le processus — code HTTP ≠ 000 requis.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-17 | propriétaire | Le smoke test bloque (lance le serveur en avant-plan → timeout) et le format-check échoue. | Smoke test réécrit en sonde + kill ; `src/encode.c` reformaté (`cmake --build build --target format`). Commit unique code + roadmap quand tous les gates passent. |

### ebios-review — Revue EBIOS des dépendances
**Status:** todo
**Complexity:** simple
**Export:** non

 À chaque ajout de dépendance : gravité × probabilité documentées dans `doc/abstractions.md` (matrice mise à jour) ; json-c exclu volontairement (imposé par ffrouting) ; revue complète avant le premier déploiement (groupe ansi-deployment).
