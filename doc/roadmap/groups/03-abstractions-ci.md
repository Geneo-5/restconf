# abstractions-ci — Abstractions & CI

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Couches d'abstraction (cadre EBIOS, voir `doc/abstractions.md`) et stratégie CI. Objectif :
limiter le risque de dépendance sans réécrire le serveur à chaque évolution
d'une lib.

## Items

### couches — Couches d'abstraction
**Status:** in_progress
**Complexity:** complex
**Export:** non

 Implémenter les couches proposées dans `doc/abstractions.md` : `http`
 (nghttp2), `auth` (libjwt), `encode` (libyang — UN chemin, pas de couche par
 format), `nacm` (sysrepo), `store` (sysrepo), `router` (pur). Composition root
 dans `main.c`. Critère : aucun `nghttp2_*`/`jwt_*`/`sr_*`/`sr_nacm_*` hors de sa couche ; aucun code
 JSON/XML écrit à la main. **Progress (2026-12-17)** : toutes les couches créées
 et câblées — `http` (boucle h2c), `auth` (validation JWT profil archivé),
 `encode` (sélection + print libyang), `nacm` (wrappers sur handles opaques
 store), `store` (connect/session/lecture + escape hatch `rc_store_session_raw`
 pour la couche nacm), `router` (flux découverte/OPTIONS/auth/NACM/lecture
 câblé). Reste : vérification finale que aucun symbole externe n'apparaît hors
 de sa couche.

### headers-refcounted — Headers à référence comptée
**Status:** todo
**Complexity:** complex
**Export:** non

 nghttp2 propose `nghttp2_session_callbacks_set_on_header_callback2` →
 `nghttp2_on_header_callback2(session, frame, nghttp2_rcbuf *name, nghttp2_rcbuf *value, uint8_t flags, user_data)`
 — name/value sont des **références comptées** ( pas de `char *` ). Stratégie :
 `nghttp2_rcbuf_incref()` pour garder sans copier ; `nghttp2_rcbuf_decref()` à
 la libération ; `nghttp2_rcbuf_get_buf()` → `nghttp2_vec { base, len }` ;
 `nghttp2_rcbuf_is_static()` ; tant que la session vit, name/value survivent à
 sa destruction. **Programmé** : remplacer l'assembly par copie bornée dans
 `src/http.c` par référence comptée ; aucune copie de chaîne pour les headers.
 Corps : PAS de référence comptée — copie bornée obligatoire ( consigné dans
 doc/architecture.md ).

### drop-body-pre-auth — Drop du corps avant auth
**Status:** todo
**Complexity:** simple
**Export:** non

 Un flux dont la requête n'a pas passé l'authentification ne doit PAS accumuler
 de corps — le corps est jeté dans le callback dès réception ( pas d'assembly ),
 et la réponse uniforme est soumise à la fin du flux. **Programmé** : désactiver
 l'assembly du corps pré-auth dans `src/http.c` ; la réponse uniforme ( 401 )
 est soumise à la fin du flux ; aucun corps transmis au routeur. Voir
 doc/architecture.md « Flux de requête ».

### config-libconfig — Fichier de config via libconfig
**Status:** todo
**Complexity:** simple
**Export:** non

 Si le serveur a besoin d'un fichier de config, utiliser **libconfig** ( package
 `libconfig-dev` installé ) plutôt qu'un parser maison. **Programmé** :
 remplacer le parser maison de `src/main.c` ( lignes `bind = <spec>`, borné à 4096 octets,
 `strtok_r` ) par libconfig ; priorité `--bind` > `--config` > défaut conservée
 ; sonde.

### doxygen — Documentation doxygen
**Status:** todo
**Complexity:** simple
**Export:** non

 Documentation en **doxygen** — Doxyfile + cible CMake ; commentaires `///` dans
 les en-têtes et fonctions publiques ; sortie dans `doc/doxygen/` ; wrapée à 80
 colonnes. **Programmé** : ajouter Doxyfile + cible `doxygen` ; vérifier que la
 sortie est générée ; ne pas committer la sortie générée ( gitignorer ).

### thread-model — Modèle de threads (2 max)
**Status:** todo
**Complexity:** simple
**Export:** non

 **Maximum 2 threads, jamais plus** — pas de pool, pas de threads ad hoc :

 - **Thread 1** : boucle du serveur h2c (couche `http`) — acceptation, sessions
   nghttp2, dispatch, validation JWT, application NACM, réponses. Tout le flux
   synchrone vit ici.
 - **Thread 2** : souscription sysrepo aux modules YANG `ietf-restconf@2017-01-26`,
   `ietf-restconf-subscribed-notifications@2019-11-17` et
   `ietf-restconf-monitoring@2017-01-26` (YangModels/yang, `standard/ietf/RFC`) — alimente le
   chemin de notifications (groupe rfc8040-core, point notifications).

 Communication thread 1 ↔ thread 2 : file bornée en mémoire (pas de socket, pas
 de fichier) — **taille 256, drop + compteur** (validé propriétaire, 2026-12-16)
 ; thread 1 ne bloque jamais sur thread 2 et réciproquement. Tout ajout de
 thread nécessite une décision explicite du propriétaire du projet — ne pas en
 introduire par confort.

### ci-github — CI GitHub
**Status:** done
**Complexity:** simple
**Export:** non

 `.github/workflows/ci.yml` : jobs `format` (uncrustify), `build` (bootstrap
 caché → configure → build → smoke), `tests` (libcriterion-dev → configure
 keyring OFF → build + `ctest`), `static` (cppcheck + clang-tidy + complexity),
 `sanitize` (ASan/UBSan, WERROR relâché). Cache `build-ext/install` clé sur `scripts/bootstrap.sh`.
 Le smoke test ne lance PAS le serveur en avant-plan : il vérifie `--version`/`--help`,
 démarre le serveur en arrière-plan sur `tcp:127.0.0.1:18080`, sonde le listener avec
 `curl --http2-prior-knowledge` et tue le processus — code HTTP ≠ 000 requis.
 `actions/checkout@v7` et `actions/cache@v6` ( node24+ ).

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-17 | propriétaire | Le smoke test bloque (lance le serveur en avant-plan → timeout) et le format-check échoue. | Smoke test réécrit en sonde + kill ; `src/encode.c` reformaté. Commit unique code + roadmap quand tous les gates passent. |

### ebios-review — Revue EBIOS des dépendances
**Status:** todo
**Complexity:** simple
**Export:** non

 À chaque ajout de dépendance : gravité × probabilité documentées dans
 `doc/abstractions.md` (matrice mise à jour) ; json-c exclu volontairement
 (imposé par ffrouting) ; revue complète avant le premier déploiement (groupe
 ansi-deployment).
