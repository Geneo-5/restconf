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
 format), `nacm` (sysrepo), `store` (sysrepo), `router` (orchestration via
 interfaces). Composition root dans `main.c`. Critère : aucun
 `nghttp2_*`/`jwt_*`/`sr_*`/`sr_nacm_*` hors de sa couche ; aucun code JSON/XML
 écrit à la main. **Audit :** `rc_store_session_raw` est une point de passage à
 justifier dans la frontière store/nacm ; le routeur n’est pas une couche pure
 sans dépendances. **Progress (2026-12-17)** : toutes les couches créées
 et câblées — `http` (boucle h2c), `auth` (validation JWT, profil
 `doc/jwt-profile.md` avec audit `jwt-rfc9068`),
 `encode` (sélection + print libyang), `nacm` (wrappers sur handles opaques
 store), `store` (connect/session/lecture + point de passage `rc_store_session_raw`
 pour la couche nacm), `router` (flux découverte/OPTIONS/auth/NACM/lecture
 câblé). Reste : vérification finale que aucun symbole externe n'apparaît hors
 de sa couche.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | couches (doc/abstractions.md) : rc_store_session_raw est-il justifié comme point de passage store/nacm — faut-il le supprimer ou le documenter ? | En attente — à répondre par un autre agent. |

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


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | headers-refcounted (nghttp2 on_header_callback2) : faut-il remplacer l'assembly par copie bornée par référence comptée — quelle stratégie de durée de vie ? | En attente — à répondre par un autre agent. |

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


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | drop-body-pre-auth : faut-il désactiver l'assembly du corps pré-auth — quelle réponse uniforme poser à la fin du flux ? | En attente — à répondre par un autre agent. |

### config-libconfig — Fichier de config via libconfig
**Status:** todo
**Complexity:** simple
**Export:** non

 Si le serveur a besoin d'un fichier de config, utiliser **libconfig** ( package
 `libconfig-dev` installé ) plutôt qu'un parser maison. **Programmé** :
 remplacer le parser maison de `src/main.c` ( lignes `bind = <spec>`, borné à 4096 octets,
 `strtok_r` ) par libconfig ; priorité `--bind` > `--config` > défaut conservée
 ; sonde.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | config-libconfig : faut-il remplacer le parser maison de bind par libconfig — quelle priorité conserver (--bind > --config > défaut) ? | En attente — à répondre par un autre agent. |

### doxygen — Documentation doxygen
**Status:** todo
**Complexity:** simple
**Export:** non

 Documentation en **doxygen** — Doxyfile + cible CMake ; commentaires `///` dans
 les en-têtes et fonctions publiques ; sortie dans `doc/doxygen/` ; wrapée à 80
 colonnes. **Programmé** : ajouter Doxyfile + cible `doxygen` ; vérifier que la
 sortie est générée ; ne pas committer la sortie générée ( gitignorer ).


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | doxygen : quelle structure deDoxyfile retenir — sortie gitignorée, commentaires /// dans les en-têtes — et faut-il une cible CI ? | En attente — à répondre par un autre agent. |

### thread-model — Modèle de threads (objectif 1, maximum 2)
**Status:** in_progress
**Complexity:** complex
**Export:** non

**Arbitrage interactif du 2026-12-18 :** viser **un thread si possible**, en
privilégiant les oper push sysrepo. Si l’enregistrement d’une souscription
impose RPC, operational change ou operational get et qu’un thread sysrepo
supplémentaire est nécessaire, ce thread peut être laissé créé **à la
souscription**. Le maximum reste **deux threads**, threads implicites sysrepo
compris ; tout troisième thread exige une nouvelle décision explicite du
propriétaire.

 - **Thread principal** : boucle du serveur h2c (couche `http`) — acceptation,
   sessions nghttp2, dispatch, validation JWT, application NACM, réponses. Tout
   le flux synchrone vit ici lorsque le modèle à un thread est possible.
 - **Thread sysrepo** : sysrepo le démarre automatiquement lors d’une attache
   operational change/get ou RPC, sans création explicite dans `main.c`. Les
   modules `ietf-restconf-subscribed-notifications@2019-11-17` et
   `ietf-restconf-monitoring@2017-01-26` sont des candidats. Les profils
   RESTCONF retenus sont SSE RFC 8040, abonnements dynamiques/configurés
   RFC 8639/8650 et YANG-Push RFC 8641 ; RFC 8640 est hors périmètre car aucun
   endpoint NETCONF co-localisé n’est retenu.

Communication prévue entre le thread principal et le thread sysrepo : file
bornée en mémoire (pas de socket, pas de fichier) — **taille 256, drop +
compteur** (choix propriétaire 2026-12-16). L’API client sysrepo étant
synchrone, une souscription peut bloquer sur la récupération des informations
YANG RESTCONF ; il faut éviter ce chemin lorsque oper push suffit et vérifier
le nombre réel de threads. Ne pas déduire l’inactivité du worker de l’absence
d’un `pthread` dans `main.c`.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | thread-model : sysrepo démarre-t-il réellement un thread à l'attache operational — faut-il vérifier le nombre réel et la file bornée 256 ? | En attente — à répondre par un autre agent. |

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

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | ebios-review : quelle matrice gravité×probabilité faut-il documenter dans doc/abstractions.md avant le premier déploiement ? | En attente — à répondre par un autre agent. |
