# abstractions-ci — Abstractions & CI

**Status:** archived
**Created:** 2026-12-16
**Archived:** 2027-01-01

Couches d'abstraction (cadre EBIOS, voir `doc/abstractions.md`) et stratégie CI. Objectif :
limiter le risque de dépendance sans réécrire le serveur à chaque évolution
d'une lib.

## Items

### couches — Couches d'abstraction
**Status:** done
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
 câblé). **Fini (2026-12-31)** : vérification finale — aucun symbole externe
 hors de sa couche dans le code (seules des mentions en commentaires) ;
 `rc_store_session_raw` déplacé de `store.h` vers `src/store_internal.h`
 (seul `nacm.c` + tests l'incluent, `doc/abstractions.md` mis à jour) ;
 gate de régression `scripts/layer-check.sh` + cible CMake `layer-check`
 (job `static` de CI). `store` garde `ly_ctx_*`/`lyd_dup_single` pour la
 résolution d'URI/copie de notifications ; l'encodage reste unique à `encode`.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | couches (doc/abstractions.md) : rc_store_session_raw est-il justifié comme point de passage store/nacm — faut-il le supprimer ou le documenter ? | (Agent 2026-12-27) Le garder et le documenter dans `doc/abstractions.md` : seul `nacm` l'appelle, déclaration dans un en-tête interne à `store`/`nacm` pour que `router` ne puisse pas l'inclure. |

### headers-refcounted — Headers à référence comptée
**Status:** done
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

 **Fini (2026-12-31)** : `on_header_callback2` + `nghttp2_rcbuf` — assembly
 sans copie (incref à la réception, bornes vérifiées avant incref) ;
 matérialisation unique bornée à la dispatch ; decref centralisé dans
 `rc_stream_release()`, toujours avant `nghttp2_session_del()` (le serveur
 utilise la session à mémoire par défaut, pas la variante `new3` dont la
 fonction de libération garderait les rcbufs après destruction de la
 session — la phrase initiale « tant que la session vit » était donc
 corrigée). Pseudo-headers `:method`/`:path` en rcbuf aussi (last-wins) ;
 corps inchangé (copie bornée). Tests : intégration fork + client
 nghttp2 (`test/test_http.c`, dont `nghttp2_submit_settings` explicite
 requis en nghttp2 1.71) — 163/163, dont ASan.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | headers-refcounted (nghttp2 on_header_callback2) : faut-il remplacer l'assembly par copie bornée par référence comptée — quelle stratégie de durée de vie ? | (Agent 2026-12-27) Priorité basse (gain borné par `RC_HTTP_MAX_HEADERS`). Si fait : `nghttp2_rcbuf_incref` à la réception, `decref` à la fermeture du stream et au plus tard avant `nghttp2_session_del`. La phrase actuelle sur la survie après destruction est ambiguë : à vérifier dans la doc nghttp2. |

### drop-body-pre-auth — Drop du corps avant auth
**Status:** done
**Complexity:** simple
**Export:** non

 Un flux dont la requête n'a pas passé l'authentification ne doit PAS accumuler
 de corps — le corps est jeté dans le callback dès réception ( pas d'assembly ),
 et la réponse uniforme est soumise à la fin du flux. **Programmé** : désactiver
 l'assembly du corps pré-auth dans `src/http.c` ; la réponse uniforme ( 401 )
 est soumise à la fin du flux ; aucun corps transmis au routeur. Voir
 doc/architecture.md « Flux de requête ».

 **Fini (2026-12-31)** : gate pré-corps `rc_http_body_gate_t`
 (`rc_http_config_t.body_gate`) évaluée une fois, sur le premier chunk
 DATA, après matérialisation des headers (complets avant les DATA) —
 0 = tous les octets jetés, sans assembly ni contrôle `max_body`
 (surdimension pré-auth → 401, pas 413) ; le handler tourne toujours à
 END_STREAM avec un corps vide et revalide (401 uniforme +
 `WWW-Authenticate` RFC 6750 via `rc_router_body_gate` : OPTIONS et
 host-meta publics, sinon token Bearer valide requis). Tests d'abord :
 intégration http (drop/keep/surdimension pré-auth et autorisée, 413
 conservé) + gate routeur — 168/168.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | drop-body-pre-auth : faut-il désactiver l'assembly du corps pré-auth — quelle réponse uniforme poser à la fin du flux ? | (Agent 2026-12-27) Oui : jeter le corps, puis 401 à la fin du flux avec `WWW-Authenticate: Bearer` sans code d'erreur si aucun token, `error="invalid_token"` si token invalide (RFC 6750 §3.1). Exception à prévoir pour les ressources publiques (voir root-discovery). |

### config-libconfig — Fichier de config via libconfig
**Status:** done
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
| 2026-12-18 | Audit | config-libconfig : faut-il remplacer le parser maison de bind par libconfig — quelle priorité conserver (--bind > --config > défaut) ? | (Agent 2026-12-27) Oui, libconfig, priorité `--bind` > `--config` > `127.0.0.1:8080`. Choix local, aucune RFC concernée. Le format `bind = <spec>` doit devenir `bind = "<spec>";`. |

### doxygen — Documentation doxygen
**Status:** done
**Complexity:** simple
**Export:** non

 Documentation en **doxygen** — Doxyfile + cible CMake ; commentaires `///` dans
 les en-têtes et fonctions publiques ; sortie dans `doc/doxygen/` ; wrapée à 80
 colonnes. **Programmé** : ajouter Doxyfile + cible `doxygen` ; vérifier que la
 sortie est générée ; ne pas committer la sortie générée ( gitignorer ).

Fini (2026-12-31) : `Doxyfile.in` généré par CMake (`configure_file`), sortie
`doc/doxygen/` gitignorée, commentaires `///` sur tous les en-têtes publics
(src/*.h), cible `doxygen` + gate CI (static, `WARN_AS_ERROR=YES`, sans
graphviz). Vérifié : `cmake --build build --target doxygen` sans warning,
`doc/doxygen/html/index.html` généré.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | doxygen : quelle structure deDoxyfile retenir — sortie gitignorée, commentaires /// dans les en-têtes — et faut-il une cible CI ? | (Agent 2026-12-27) `Doxyfile.in` généré par CMake, sortie `doc/doxygen/` ignorée par git, `///` sur les en-têtes publics. CI : oui, avec `WARN_AS_ERROR` une fois la base documentée. |

### thread-model — Modèle de threads (objectif 1, maximum 2)
**Status:** done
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
synchrone, tester `SR_SUBSCR_NO_THREAD` + `sr_get_event_pipe` +
`sr_subscription_process_events` dans la boucle `poll` pour les callbacks qui
ne doivent pas répondre à un appel sysrepo bloquant. **Ne pas utiliser ce mode
pour une souscription `oper get` appelée par `sr_get_data()` synchrone** : le
get attend le callback jusqu’au timeout si la boucle principale est bloquée dans
l’appel sysrepo et ne peut pas traiter l’événement. Ce chemin nécessite soit un
worker sysrepo séparé, soit une architecture qui n’appelle pas synchroniquement
ce get. Mesurer les threads et les risques de réentrée/de blocage par type de
souscription. La file 256 ne sert qu’avec un second thread.


**Fini (2027-01-01) :** un seul thread prouvé par `ThreadModel::router_init_spawns_no_worker_thread` (`test/test_thread_model.c`, compte `/proc/self/task` avant/après `rc_router_new()` : aucune croissance, aucune fuite à `rc_router_free()`). Toutes les souscriptions sont `SR_SUBSCR_NO_THREAD` et vidangées dans la boucle principale (NACM et changement RUNNING en tête de `rc_router_handle`, notifications via le hook `pump` de `http`) ; l'état opérationnel passe par `rc_store_push_oper`, aucun `oper get` synchrone. Verdict par souscription et garde-fou `oper get` documentés dans `doc/abstractions.md` (§ Modèle de threads). La file bornée 256 n'est pas créée : elle n'a de sens qu'avec un second thread. Préalable : `format-check` local sur les en-têtes est non-idempotent avec uncrustify 0.78.1 sur les commentaires `///` (préexistant, indépendant de ce point) ; la gate CI `uncrustify --check src/*.c test/*.c` passe.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Agent | thread-model : un thread suffit-il, sans worker ? | Oui — prouvé par test (compte `/proc/self/task` inchangé à l'init). Garde-fou : aucun `oper get` sous `SR_SUBSCR_NO_THREAD` ; le second thread reste réservé aux profils futurs qui l'exigeraient. |
| 2026-12-18 | Audit | thread-model : sysrepo démarre-t-il réellement un thread à l'attache operational — faut-il vérifier le nombre réel et la file bornée 256 ? | (Agent 2026-12-27) Mesurer (`/proc/<pid>/task`) après chaque type de souscription. `SR_SUBSCR_NO_THREAD` + `sr_get_event_pipe` + `sr_subscription_process_events` dans `poll` peut éviter un worker pour certains callbacks, avec un risque de réentrée si ce thread applique un changement auquel il est abonné. La file 256 ne sert qu'avec un second thread. |
| 2026-12-27 | Propriétaire | Quelle limite faut-il consigner pour le callback `oper get` sans thread ? | `sr_get_data()` est synchrone. Avec `SR_SUBSCR_NO_THREAD`, s'il attend un callback `oper get` que la boucle principale ne peut pas traiter pendant l'appel, le get reste bloqué jusqu'au timeout. Ne pas retenir ce mode pour ce chemin synchrone ; le worker sysrepo peut être nécessaire. |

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

### sysrepo-worker-doc — Documenter l'état des threads sysrepo
**Status:** done
**Complexity:** simple
**Export:** non

Vérification du code (2026-12-27) : il n’existe pas de
`src/sysrepo_worker.{c,h}` ni de pipeline de notifications sysrepo. `src/nacm.c`
initialise sa souscription avec `SR_SUBSCR_NO_THREAD`, mais aucune boucle de
traitement d’événements n’est câblée. La documentation et `AGENTS.md` décrivent
maintenant l’état réel et la cible à un thread lorsque les appels synchrones le
permettent, avec un worker sysrepo possible en second thread. Le blocage de
`oper get` avec `sr_get_data()` synchrone est consigné dans `thread-model`.

### ebios-review — Revue EBIOS des dépendances
**Status:** done
**Complexity:** simple
**Export:** non

Dans `doc/abstractions.md`, noter pour chaque dépendance la gravité et la
probabilité sur une échelle 1–4, leur produit et l’atténuation. La matrice a été
mise à jour qualitativement pour inclure `libkeyutils` et OpenSSL ; il reste à
attribuer les scores et vérifier les dépendances système. `json-c` reste imposé
par ffrouting. Revue complète avant le premier déploiement (groupe
`ansi-deployment`).

**Fini (2027-01-01) :** matrice scorée dans `doc/abstractions.md` (§ Matrice risque → atténuation) : gravité et probabilité 1–4, produit et atténuation pour les 9 dépendances (sysrepo/libyang 12, nghttp2/libjwt 8, OpenSSL 6, libkeyutils 3, libconfig/json-c 2, pcre2/xxhash 1). Dépendances vérifiées contre `CMakeLists.txt` (pkg_check_modules/find_package) ; re-validation des versions/CVE reportée au premier déploiement (groupe `ansi-deployment`), comme le prévoyait le point.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | ebios-review : quelle matrice gravité×probabilité faut-il documenter dans doc/abstractions.md avant le premier déploiement ? | (Agent 2026-12-27) Noter gravité et probabilité de 1 à 4 par dépendance, avec le produit et l'atténuation. Ajouter libkeyutils (absente de la matrice) et vérifier les autres dépendances liées (OpenSSL). |
