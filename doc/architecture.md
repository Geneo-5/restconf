# Architecture — restconf

Vue d'ensemble du serveur, des RFCs qui le contraignent, de la stratégie de
réutilisation des dépendances existantes et de la stratégie de ressources.
Document vivant — à mettre à jour à chaque évolution structurelle.

## Vue d'ensemble

Serveur **RESTCONF** en C (RFC 8040 + RFC 8527) parlant **h2c** (HTTP/2
cleartext) derrière un reverse proxy qui termine le HTTPS. Backend : **sysrepo**
+ **libyang** avec **NACM** (RFC 8341). Authentification :
`Authorization: Bearer <JWT>` (émetteur hors scope). Le profil JWT local HMAC
avec user keyring partagé est une dérogation explicitement documentée. Modèle de
threads : objectif propriétaire du 2027-01-02 — **une seule boucle `epoll`,
aucun thread sysrepo**, atteignable seulement dans un profil restreint
(voir « Modèle de threads » ci-dessous et `doc/single-loop-sysrepo.md`) ; le
code actuel reste à 1 thread principal + 1 worker sysrepo.

**Audit 2026-12-18 :** la cible FULL n’est pas acquise en l’état. La demande initiale du
propriétaire couvrait **toutes les options des RFC retenus**, y compris OPTIONAL/MAY ;
le h2c seul ne satisfait pas RFC 8040 §2.1 et plusieurs ressources, profils et
options restent des résidus bloqués ou à vérifier. Voir [l’audit RFC](rfc-audit.md) et les
groupes de roadmap `rfc8040-audit` / `rfc-profiles-audit` /
`rfc8040-completeness`.

**Arbitrages interactifs du 2026-12-18 :** proxy TLS comme frontière du service,
h2c interne non exposé directement ; profil JWT local HMAC avec user keyring
partagé entre les containers d’authentification et RESTCONF ; datastores limités
à ceux gérés par sysrepo ; profils RESTCONF de notifications complets ; aucun
endpoint NETCONF co-localisé ; matrice d’erreurs RFC. Ces décisions sont des
périmètres ou dérogations explicites, pas une déclaration de conformité exhaustive.

```
reverse proxy (HTTPS)
  │ h2c
  ▼
thread 1 — boucle h2c (src/http.c)
  nghttp2 → assemblage borné → dispatch
    → router (src/router.c)
      → auth (src/auth.c, libjwt)
      → NACM (src/nacm.c, sysrepo)
      → store (src/store.c, sysrepo)
      → encode (src/encode.c, libyang)
      → réponse

événements sysrepo — cible : SR_SUBSCR_NO_THREAD + event pipe dans la boucle
  principale seulement pour les callbacks compatibles ; `oper get` synchrone
  peut exiger un second thread ; le SSE de base et les notifications sysrepo
  existent, mais les profils complets restent à finir
  SSE RFC 8040, abonnements RFC 8639/8650, YANG-Push RFC 8641 (cible)
  RFC 8640 hors périmètre : pas d’endpoint NETCONF co-localisé
  ▼
sysrepo (repo + shm)  ←→  libyang (compilation/validation/encodage)
```

## RFCs impactant le projet

| RFC | Titre | Rôle dans le projet | Statut suivi |
|---|---|---|---|
| **RFC 8040** | RESTCONF Protocol | Ressources, méthodes, paramètres de requête, statuts, erreurs, monitoring et notifications | **profil proxy TLS acté — vérifications et options restantes** — h2c seul non conforme à §2.1 |
| **RFC 8527** | RESTCONF Extensions to Support the Network Management Datastore Architecture | Ressources `/ds/<datastore>`, détection NMDA, with-defaults/with-origin operational | **périmètre sysrepo acté — résidus RFC/backend** — YANG library et datastores non gérés à inventorier |
| **RFC 8342** | Network Management Datastore Architecture | Identités des datastores, actions dans operational et annotation `origin` | **périmètre sysrepo acté — résidus RFC/backend** — intended absent de sysrepo est une limite backend, pas une interdiction RFC |
| **RFC 8808** | A YANG Data Model for Factory Default Settings | Datastore `factory-default` et RPC `factory-reset`, tous deux optionnels dans le RFC | **périmètre sysrepo acté — résidu si absent** — datastore et RPC à inventorier, identité §4 |
| **RFC 8341** | Network Configuration Access Control Model | Autorisation NACM, filtrage de lecture, écritures, RPC et notifications | **cible exhaustive — bloqué** — comportement sysrepo et tous les contrôles à vérifier |
| **RFC 7950** | The YANG 1.1 Data Modeling Language | Modèle YANG et règles XML associées | **suivi** — via libyang, jamais de code XML maison |
| **RFC 7951** | JSON Encoding of Data Modeled with YANG | Encodage JSON et identityref (§6.8) | **suivi** — via libyang |
| **RFC 7952** | Defining and Using Metadata with YANG | Cadre des métadonnées YANG et encodage des annotations | **suivi** — `origin` est défini par RFC 8342 §7 |
| **RFC 6243** | With-defaults Capability for NETCONF | Sémantique `with-defaults` et basic-mode | **suivi** — distinguer le comportement operational de RFC 8527 §3.2.1 |
| **RFC 8525** | YANG Library | Modules, datastores, schemas et `content-id` | **suivi** — révision ≥ 2019-01-04 et découverte operational à vérifier |
| **RFC 8650** | Dynamic Subscription to YANG Events and Datastores over RESTCONF | Abonnements dynamiques RESTCONF et URI de subscription | **cible exhaustive — bloqué** — non implémenté ; TLS §3.1 |
| **RFC 8639** | Subscription to YANG Notifications | Modèle transport-agnostic des abonnements dynamiques et configurés | **cible exhaustive — bloqué** — feature `configured`, cycles de vie et transport §7 |
| **RFC 8641** | Subscription to YANG Notifications for Datastore Updates | YANG-Push périodique/on-change, filtres, encodages et abonnements aux datastores | **cible exhaustive — bloqué** — intégré à RFC 8650, non inventorié |
| **RFC 8640** | Dynamic Subscription to YANG Events and Datastores over NETCONF | Binding NETCONF des abonnements | **hors périmètre acté** — aucun endpoint NETCONF co-localisé ; non-conformité explicite si une cible exhaustive l’inclut |
| **RFC 6750** | OAuth 2.0 Authorization Framework: Bearer Token Usage | TLS §1, schéma `Authorization: Bearer` §2.1, méthodes Bearer et erreurs HTTP §3 | **profil acté — implémentation résiduelle** — challenge distinct selon token absent/invalide ; `/auth` relève de l’émetteur ; form-body/query exclus explicitement |
| **RFC 9068** | JSON Web Token (JWT) Profile for OAuth 2.0 Access Tokens | Profil JWT `at+jwt`, algorithmes, claims et validations | **dérogation locale actée — résidus documentés** — HMAC/user keyring partagé ; `aud=restconf` décidé mais non implémenté |
| **RFC 9110** | HTTP Semantics | Préconditions If-Match, If-None-Match, If-Modified-Since et priorité | **suivi** — matrice de validateurs à implémenter (remplace RFC 7232) |
| **RFC 6415** | Web Host Metadata | Découverte `/.well-known/host-meta` | **suivi** — avec RFC 8040 §3.1 |
| **RFC 10099** | YANG Metadata Annotation for the Immutable Flag | Métadonnée `immutable`, `with-immutability`, datastores valides et NACM | **résidu backend acté** — non supporté par le sysrepo actuel ; contrôle à chaque mise à jour de sysrepo |
| **RFC 10016** | System-Defined Configuration | Datastore `system` utilisé par RFC 10099 §3 et mise à jour de RFC 8342 | **résidu backend acté** — absent du profil sysrepo actuel ; contrôle à chaque mise à jour |
| **ANSSI-PA-073 v1.2** | Règles de programmation C sécurisées | Durcissement ; trace de flags consignée dans cmake/ANSSI.cmake | **suivi** — trace de flags existante, mais aucun audit ANSSI clause-par-clause complet ; identité/intégrité des dépendances, politique de logs et privilèges = ouverts pour `supply-chain-deployment` |

RFC 7953 n’est pas une référence de ce projet : il s’agit de « Calendar Availability ».

**Suivi des citations** : tout point de la roadmap qui référence une exigence
doit citer la section exacte (ex. « RFC 8040 §4.4.1 »). Les niveaux MUST,
SHOULD et MAY sont conservés ; une interprétation ou un choix du propriétaire
est explicitement marqué et ne doit pas être présenté comme une obligation RFC.

## Conformité et audit RFC

L’audit du 2026-12-18 identifie des écarts et des points d’interprétation dans
[doc/rfc-audit.md](rfc-audit.md). Les suites sont suivies dans les groupes de
roadmap `rfc8040-audit`, `rfc-profiles-audit` et `rfc8040-completeness`. En
particulier :

- le processus h2c seul ne satisfait pas RFC 8040 §2.1 ; le rôle TLS du proxy,
  la validation des certificats et l’authentification client doivent être
  documentés avant toute revendication de conformité ;
- les RPC utilisent `/operations/<operation>` et les actions la forme RFC 8040
  `/data/<data-resource-identifier>/<action>` (RFC 8040 §3.6) ; toute forme
  dérivée sous `/ds` reste une interprétation à vérifier (RFC 8527 §3.1–§3.2) ;
- En l’état, `with-origin` n’accepte que `RC_FLUX_DS_OPERATIONAL`. La cible
  RFC 8527 §3.2.2 vise operational et les datastores dérivés `/ds` dont
  l’identité dérive de operational, pas `/data` en soi ; les datastores
  dérivés ne sont pas encore implémentés ;
- le module de monitoring et les capabilities sont obligatoires (RFC 8040
  §9.1), tandis que les streams sont optionnels dans le RFC (§9.2) mais restent
  dans la cible exhaustive ; toute équivalence `/ds` pour le monitoring doit
  être justifiée par RFC 8527 §3.2 ;
- le profil JWT local HMAC/user keyring est une dérogation actée à RFC
  9068/RFC 6750 ; il ne constitue pas une alternative conforme et ses résidus
  restent dans `jwt-rfc9068` et `bearer-methods`.

## Stratégie de réutilisation — ne pas réécrire ce que les dépendances font déjà

Principe directeur : **sysrepo fait le backend, libyang fait l'encodage, nghttp2
fait le transport, libjwt fait l'authentification.** Le serveur n'écrit que le
câblage fin (composition, dispatch, statuts). Toute réécriture d'une partie
existante est un signal d'alarme.

### Transport — nghttp2 (jamais de serveur maison)

- Boucle h2c complète dans nghttp2 : sessions, multiplexage de flux, HPACK,
  SETTINGS, RST.
- **Headers** : callback `nghttp2_session_callbacks_set_on_header_callback2` →
  `nghttp2_rcbuf *name, *value` (référence comptée). Les en-têtes sont conservés
  avec `nghttp2_rcbuf_incref()`/`nghttp2_rcbuf_decref()` et matérialisés bornés
  au dispatch (`src/http.c`).
- **Body** : le callback `on_data_chunk_recv` donne
  `const uint8_t *data, size_t len` pointant dans le buffer d'entrée (réutilisé
  à chaque `mem_recv`) — **pas de référence comptée disponible pour les chunks
  de corps**. Le corps est assemblé dans un buffer borné par stream (`max_body`,
  défaut `RC_HTTP_MAX_BODY` = 1 MiB) ; au-delà → poison → 413. Le `body_gate`
  est câblé : après un échec d’authentification, `drop_body` ignore les octets
  au lieu de les accumuler. Il n’existe pas encore de budget global de
  consommation entre les streams.
- **Réponses** : `nghttp2_submit_response2` + provider de corps. Le cycle de
  vie du provider doit rester valide jusqu’à EOF/`on_stream_close`, y compris
  avec flow control et `RST_STREAM` ; ce point est suivi dans le chantier
  `http2-sse-memory` de la roadmap.
- SETTINGS envoyé explicitement à l'accept (le serveur n'en queue pas par
  défaut) ; `MAX_CONCURRENT_STREAMS` annoncé = taille du pool de flux.

### Encodage — libyang (UN chemin, jamais de code JSON/XML maison)

- Sortie : `lyd_print_mem(&out, tree, LYD_JSON | LYD_XML, wd_flags)` — sélection
  du format par Content-Type/Accept ; with-defaults via `LYD_PRINT_WD_*` (RFC
  6243 via libyang).
- Entrée : `lyd_parse_data(ctx, parent, in, LYD_JSON | LYD_XML, …)` — un seul
  chemin.
- Construction d'arbres : `lyd_new_path` / `lyd_new_inner` / `lyd_new_term`
  (fonctionne pour leaf ET leaf-list).
- Les arbres de données sont encodés par libyang. **Exception actuelle** : l’enveloppe
  SSE `<notification>/<eventTime>` est assemblée manuellement dans `src/encode.c`;
  cette exception est documentée et reste à aligner sur le principe « un chemin libyang ».

### Backend — sysrepo (jamais de stockage maison)

- Cycle de vie : `sr_connect` → `sr_session_start(conn, ds, &session)` →
  opérations → `sr_disconnect`.
- Lecture : `sr_get_subtree` / `sr_get_data` — le projet vise à s’appuyer sur
  le filtrage NACM interne de sysrepo quand `session->nacm_user` est défini
  (RFC 8341 §3.2.4 et §3.4.5). **La vérification du chemin exact dans
  sysrepo 5.5.2 reste un point d’audit** ; le routeur ne doit pas inventer un
  second filtre maison. Les écritures `edit-config` non autorisées doivent être
  rejetées (`access-denied`, RFC 8341 §3.2.5), pas silencieusement filtrées ;
  les RPC entrants/exécution suivent §3.4.4 et les nœuds de données/actions
  §3.4.5.
- Conversion URI→XPath : le format URI (`name=k1,k2`, virgules) diffère du
  format XPath libyang (`name[k1='v1'][k2='v2']`, leaf-list `name[.='v']`).
  **Implémentée** dans `src/store.c` (`rc_store_uri_to_xpath`) et câblée dans le
  routeur (lectures et mutations, avant `sr_get_data` / `sr_edit_batch`). Les
  valeurs d’instance rejettent les octets de contrôle, mais les identifiants
  passent encore par un décodage/C-string et les clés sont plafonnées à huit :
  les cas limites sont suivis dans `uri-query-parsing`.
- Édition : `sr_edit_batch` (arbre NETCONF `<edit-config>` ; merge/replace ;
  prepare, appliqué après `sr_apply_changes`) + `sr_apply_changes` ;
  `sr_delete_item` pour DELETE. Le datastore édité doit être propagé aux verrous et
  validateurs ; atomicité/rollback à vérifier (RFC 6241 §7.2 et §8.5).
- RPC : `sr_rpc_send_tree` — le chemin `/operations/<operation>` est routé
  (`src/router.c`) et la NACM est appelée avant l’exécution. Les actions sous
  `/data` et `/ds/...operational` sont aussi gérées ; la forme `/ds` reste une
  interprétation normative à qualifier dans `operation-uri`.
- Push operational (capacités) : session OPERATIONAL **retenue toute la vie du
  processus** — stopper la session libère les données push operational
  (`build-ext/src/sysrepo/src/sysrepo.c:910`). **Le remplacement n’est pas atomique** :
  `rc_store_push_oper()` arrête l’ancienne session avant de créer et valider la
  nouvelle ; en cas d’échec, l’ancien état operational est perdu. La publication
  est best-effort et reste suivie dans `data-integrity`.
- NACM : `sr_nacm_init` (une fois par processus, `SR_SUBSCR_NO_THREAD`) ;
  `sr_nacm_set_user(session, sub)` par session utilisateur et `sr_nacm_destroy`
  à l’arrêt. La souscription RUNNING utilise une API threadée
  (`src/store.c`) ; les notifications utilisent `SR_SUBSCR_NO_THREAD`
  (`src/store.c`, `src/router.c`). Il n’existe pas de `sysrepo_worker.{c,h}`
  dans le projet, mais le nombre réel de threads reste à mesurer. Le passage de
  `sub` tel quel est un **choix local du propriétaire**, pas un mapping défini
  par RFC 8341 ; les contrôles globaux, la recovery et le filtrage par abonné
  restent à vérifier (`nacm-enforcement`, `nacm-notifications`).
- **Profil JWT (décisions 2026-12-27)** : la cible est `aud=restconf` et une
  sélection par `iss` + `<ALG>:<kid>`, avec rotation toutes les 5 minutes et
  expiration à 10 minutes. **État actuel** : seuls `iss`, `sub` et `exp` sont
  exigés ; `aud` et `kid` ne sont pas validés et la clé est sélectionnée par `iss` +
  algorithme (`src/auth.c`). Le challenge Bearer est implémenté dans le chemin
  auth-only, mais toutes les validations ne sont pas encore uniformément
  authentifiées avant les erreurs.

### Authentification — libjwt (jamais de vérification maison)

- Validation via libjwt. **État actuel** : la clé est sélectionnée par `iss` +
  algorithme ; `kid` n’est pas lu et `aud` n’est pas validé. **Cible** :
  sélection par `iss` + `<ALG>:<kid>`, puis vérification de la signature par
  libjwt et contrôle de `aud=restconf`. Les sous-keyrings provisionnés
  localement listent les issuers autorisés ; l’équipement n’a pas de domaine à
  épingler, et l’émetteur et RESTCONF sont deux services système distincts du
  même équipement. `aud=restconf` est l’identifiant logique du destinataire,
  pas un domaine. Backend keyring (production) ou fichier (tests/CI). Le profil
  HMAC local avec user keyring partagé est une dérogation explicite à
  RFC 9068/RFC 6750 (`jwt-rfc9068`, `bearer-methods`), pas une alternative
  conforme.

### Ce qui n'est PAS isolé volontairement

- **json-c** : imposé par ffrouting — ne pas contourner, ne pas remplacer.
- **Le profil JWT** et le **mapping JWT→utilisateur NACM** : décisions métier
  isolées. Le passage de `sub` est décidé ; `aud=restconf` l’est aussi, mais le
  contrôle reste à implémenter. La cohérence RFC 9068 et la résolution NACM des
  utilisateurs/groupes restent à suivre.
- **sysrepo lui-même** : c'est le backend ; l'abstraction confine mais ne
  supprime pas la dépendance. Remplacement = chantier majeur.

## Stratégie de ressources — bornes et absence de copies inutiles

Principe : **les corps sont bornés par stream et les références comptées sont
préférées aux copies**, mais il n’existe pas encore de budget global de
consommation et certains chemins (notamment SSE) ont un ownership à corriger.

| Ressource | Borne | Mécanisme |
|---|---|---|
| Headers requête | `RC_HTTP_MAX_HEADERS` × (`RC_HTTP_NAME_MAX` / `RC_HTTP_VALUE_MAX`) | assemblage borné ; dépassement → poison → 400 |
| Corps requête | `max_body` (défaut `RC_HTTP_MAX_BODY` = 1 MiB ; `RESTCONF_JWT_MAX_SIZE` pour le token) | assemblage borné ; dépassement → poison → **413** |
| Corps réponse | `max_body` | vérification avant soumission ; dépassement → **400** (RFC 8040 §7, too-big réponse) |
| Chemin / méthode | `RC_HTTP_PATH_MAX` / `RC_HTTP_METHOD_MAX` | `snprintf` borné |
| Flux par connexion | `RC_HTTP_MAX_STREAMS` (16) | pool fixe ; débordement → RST uniforme (`REFUSED_STREAM`) ; liste de rejet bornée puis teardown |
| Connexions | `RC_HTTP_MAX_CONNS` (64) | table fixe |
| Token JWT | `RESTCONF_JWT_MAX_SIZE` (défaut 16384) | rejet avant validation |
| Corps d'erreur | générique, borné | pas de message ni de chemin (politique consignée) |

**Copies inévitables et pourquoi** :
- Corps requête : le callback donne un pointeur dans le buffer d'entrée
  réutilisé — copie bornée obligatoire.
- Corps réponse au submit : nghttp2 copie le provider — une copie synchronisée,
  puis libération.
- Headers : conservation en `nghttp2_rcbuf` avec incref/decref (voir Transport).

**Drop à la volée avant auth** : le `body_gate` est câblé. Pour un flux dont la
requête n’a pas passé l’authentification, `drop_body` ignore les octets dans le
callback et la requête est traitée avec un corps vide ; la réponse uniforme est
soumise à la fin du flux. Les routes publiques et les budgets globaux restent à
réviser (`http-resource-deployment`).

## Flux de requête (thread 1)

```
nghttp2 mem_recv
  → assemblage borné (headers en rcbuf, corps borné par stream)
  → END_STREAM → ready
  → dispatch synchrones :
      poison ? → réponse uniforme (400/413)
      sinon → router ( méthode × URI ) :
        OPTIONS → Accept-Patch, statuts
        `/.well-known/host-meta` public
        `/restconf` et ses sous-ressources → auth JWT
        lecture → auth → NACM (interne) → store → encode → réponse
        édition → auth → NACM (interne) → store → encode → réponse
        RPC → auth → NACM (interne) → store → encode → réponse
  → submit réponse → flush → libération du flux
```

**Auth avant assembly du corps** : le `body_gate` examine les headers et active
`drop_body` pour une requête non authentifiée ; les octets DATA sont ignorés et
le routeur reçoit un corps vide. Certains chemins valident encore l’URI ou la
query avant l’authentification : le 401 n’est pas uniforme sur toutes les erreurs.

## Modèle de threads (objectif 1, maximum 2)

**Décision propriétaire du 2026-12-18 :** viser un thread si possible avec oper
push sysrepo. La limite de deux threads comprend les threads implicitement créés
par sysrepo ; un second thread sysrepo est autorisé si une souscription l’exige.
Tout troisième thread nécessite une nouvelle décision explicite du propriétaire.

> **Mise à jour du 2027-01-02 :** l’objectif propriétaire est désormais **une
> seule boucle `epoll` et aucun thread sysrepo**, qui supersède la décision
> du 2026-12-18 ci-dessus. Atteignable seulement dans un profil restreint ;
> contraintes et matrice API : `doc/single-loop-sysrepo.md`. Stratégie ETag de
> remplacement (le worker RUNNING sert aujourd’hui aux ETag) :
> `doc/etag-strategies.md`. Le texte ci-dessous décrit l’état actuel du code.

- **Thread principal** : boucle h2c — acceptation, sessions nghttp2, assemblage,
  dispatch, validation JWT, application NACM (interne sysrepo), réponses.
- **Priorité oper push** : l’état opérationnel poussé par le serveur
  (`rc_store_push_oper`, session OPERATIONAL retenue) évite tout callback
  `oper get` : un `oper get` requis par `sr_get_data()` synchrone ne peut
  pas utiliser `SR_SUBSCR_NO_THREAD` (le get resterait bloqué jusqu’au
  timeout pendant que la boucle attend l’appel) et oblige sysrepo à créer
  un worker. Privilégier le push pour toute donnée opérationnelle servie
  par ce serveur.
- **Traitement des événements** : les souscriptions non bloquantes
  (`sr_module_change_subscribe`, `sr_notif_subscribe`/`_tree`) acceptent
  `SR_SUBSCR_NO_THREAD` et sont drainées dans la boucle `poll` via
  `sr_get_event_pipe` + `sr_subscription_process_events`. La souscription
  RUNNING utilise une API threadée (`src/store.c`) ; NACM et les notifications
  utilisent `SR_SUBSCR_NO_THREAD`. Le SSE de base et les souscriptions de
  notifications existent, mais les profils RFC 8639/8650/8641 et le filtrage
  NACM par abonné restent ouverts. Le nombre réel de threads doit être mesuré.

Si une souscription impose un second thread, communication par file bornée en
mémoire (taille 256, drop + compteur), sans blocage croisé. Avec le traitement
dans la boucle principale, cette file n’est pas nécessaire. Mesurer le nombre
réel de threads pour chaque mode et vérifier les risques de réentrée/de blocage
si le thread d’événements applique un changement auquel il est abonné.

## Limites connues et points bloqués

- **intended** : absent de l’enum sysrepo relu (`SR_DS_*` = STARTUP, RUNNING,
  CANDIDATE, OPERATIONAL, FACTORY_DEFAULT). C’est une limite backend à
  documenter, pas une interdiction de RFC 8527. Le périmètre acté est tous les
  datastores gérés par sysrepo ; intended et les autres datastores RFC non gérés
  restent des résidus explicites (`datastore-profile`).
- **candidate / startup / factory-default / datastores dynamiques** : RFC 8527
  §3.1 permet d’autres ressources de datastore ; RFC 8527 §3.2 exclut les
  datastores de configuration dynamiques des opérations génériques et demande
  une revue propre. Le périmètre sysrepo est acté, mais les datastores RFC non
  gérés restent inventoriés comme résidus de non-conformité exhaustive. RFC 8808 §3 rend
  factory-default/factory-reset optionnels et exige factory-default dans la
  YANG library s’il est supporté ; l’identité est définie en §4. RFC 10016
  introduit aussi le datastore `system` utilisé par RFC 10099.
- **RFC 10099/RFC 10016** : le propriétaire a acté que ces fonctionnalités ne
  sont pas supportées par le sysrepo actuel et ne sont pas implémentables. Elles
  restent un résidu backend explicite, à contrôler à chaque nouvelle version de
  sysrepo. Aucune capability `immutable`/`with-immutability` ne doit être annoncée
  sans implémentation ; cette exclusion ne rend pas la cible exhaustive conforme.
- **Notifications** : les streams SSE RFC 8040 sont optionnels dans le RFC
  (§6.1), mais les profils RESTCONF complets sont retenus : abonnements
  dynamiques et configurés RFC 8639/8650 et YANG-Push RFC 8641. RFC 8640 est
  hors périmètre car aucun endpoint NETCONF co-localisé n’est retenu. Les URI,
  TLS, l’authentification mutuelle et l’application NACM restent à vérifier
  (`notification-profile`, `yang-push-profile`).
- **Conversion URI→XPath** : implémentée et câblée (lectures et mutations), mais
  pas exhaustive : `%00`, normalisation des segments, modules ambigus et listes
  à plus de huit clés restent des cas limites suivis dans `uri-query-parsing`.
- **insert / point** : le serveur MUST les **supporter** pour POST
  datastore/data et PUT data (RFC 8040 §4.4.1, §4.5, §4.8.5 et §4.8.6), mais
  ils ne sont pas obligatoires dans chaque requête ; uniquement pour les listes
  ou leaf-lists `ordered-by user`, et `point` est requis avec `before`/`after`.
  EID 6277 précise le défaut pour un PUT sur une entrée existante. Décision
  propriétaire : stager `yang:insert=after` avec le prédécesseur actuel comme
  ancre, ou `first` si la cible est en tête. Sonder une modification concurrente
  entre la lecture de l’ordre courant et `sr_apply_changes`. Ce ne sont pas des
  paramètres de notification.
- **fields** : `depth` et `fields` sont parsés et appliqués sur l’API et
  `/operations` ; la validation complète, le décodage percent et la troncature
  des queries restent à terminer (`query-matrix`, `uri-query-parsing`).
- **plain patch** : implémentation partielle (OPTIONS annonce
  `application/yang-data+json|xml` et le flux utilise `edit_batch`). La fusion
  positive, les clés de liste, les leaf-lists et les statuts de réponse restent
  à vérifier ; le point demeure `in_progress`.
- **XML multi-instance** : la sonde `rc_encode_multi_instance_count()` est déjà
  appelée dans `rc_router_flux_read_pose` (`src/router.c`) ; la réserve active
  est bornée à la validation exhaustive des cas et des statuts, sans rouvrir
  l’ancien point archivé.

## Arbitrages actés et résidus

1. **Transport :** proxy TLS comme frontière du service et h2c interne non exposé
   directement ; le contrat de certificats, d’identité client et d’authentification
   reste à vérifier.
2. **JWT et Bearer :** profil local HMAC avec user keyring partagé entre les
   containers acté comme dérogation à RFC 9068. La cible est `aud=restconf` et
   une sélection `<ALG>:<kid>` avec rotation ; **l’implémentation actuelle ne
   valide ni `aud` ni `kid`** et recherche la clé par `iss` + algorithme. Le
   challenge Bearer est implémenté dans le chemin auth-only : sans token,
   `WWW-Authenticate: Bearer` sans `error` ; un token invalide reçoit
   `error="invalid_token"`. Les validations précoces peuvent encore produire
   d’autres erreurs avant le 401. `/auth` relève de l’émetteur ; form-body/query
   sont exclus explicitement.
3. **Datastores :** tous les datastores gérés par sysrepo sont dans le périmètre ;
   intended, system et les autres datastores RFC non gérés restent des résidus.
4. **Notifications et threads :** profils RESTCONF complets retenus ; objectif un
   thread si possible avec oper push, et un thread sysrepo supplémentaire à la
   souscription si nécessaire, sans dépasser deux threads sans nouvelle décision.
5. **NETCONF :** aucun endpoint co-localisé ; RFC 8640 est hors périmètre explicite
   et l’atomicité sysrepo reste à vérifier.
6. **Erreurs et validateurs :** matrice RFC retenue, avec distinction entre 401
   pour l’authentification et 403/404 pour l’autorisation selon la méthode.

## Roadmap associée

Les étapes intermédiaires, les slugs stables et les blocs d’export pour un agent
codeur sont dans les groupes `security-remediation`, `data-integrity`,
`test-strategy`, `protocol-residuals`, `rfc8040-audit`, `rfc-profiles-audit` et
`rfc8040-completeness` (voir l’index de la roadmap). Les arbitrages interactifs
sont consignés ci-dessus ; les points `blocked` correspondent aux implémentations
ou résidus encore à traiter, pas à des choix laissés implicites. La présente passe
documentaire ne modifie ni le code ni les tests ; le protocole d’auto-audit est
dans `doc/agent-audit.md`.

## Références RFC Editor

- [RFC 8040 — RESTCONF Protocol](https://www.rfc-editor.org/rfc/rfc8040.txt)
- [RFC 8527 — RESTCONF Extensions to Support the Network Management Datastore Architecture](https://www.rfc-editor.org/rfc/rfc8527.txt)
- [RFC 8342 — Network Management Datastore Architecture](https://www.rfc-editor.org/rfc/rfc8342.txt)
- [RFC 8525 — YANG Library](https://www.rfc-editor.org/rfc/rfc8525.txt)
- [RFC 8341 — Network Configuration Access Control Model](https://www.rfc-editor.org/rfc/rfc8341.txt)
- [RFC 8650 — Dynamic Subscription to YANG Events and Datastores over RESTCONF](https://www.rfc-editor.org/rfc/rfc8650.txt)
- [RFC 8639 — Subscription to YANG Notifications](https://www.rfc-editor.org/rfc/rfc8639.txt)
- [RFC 8641 — Subscription to YANG Notifications for Datastore Updates](https://www.rfc-editor.org/rfc/rfc8641.txt)
- [RFC 8640 — Dynamic Subscription to YANG Events and Datastores over NETCONF](https://www.rfc-editor.org/rfc/rfc8640.txt)
- [RFC 8808 — A YANG Data Model for Factory Default Settings](https://www.rfc-editor.org/rfc/rfc8808.txt)
- [RFC 10099 — YANG Metadata Annotation for the Immutable Flag](https://www.rfc-editor.org/rfc/rfc10099.txt)
- [RFC 10016 — System-Defined Configuration](https://www.rfc-editor.org/rfc/rfc10016.txt)
- [RFC 9068 — JSON Web Token (JWT) Profile for OAuth 2.0 Access Tokens](https://www.rfc-editor.org/rfc/rfc9068.txt)
- [RFC 8725 — JSON Web Token Best Current Practices](https://www.rfc-editor.org/rfc/rfc8725.txt)
- [RFC 6750 — OAuth 2.0 Authorization Framework: Bearer Token Usage](https://www.rfc-editor.org/rfc/rfc6750.txt)
- [RFC 9110 — HTTP Semantics](https://www.rfc-editor.org/rfc/rfc9110.txt)
- [RFC 6241 — Network Configuration Protocol](https://www.rfc-editor.org/rfc/rfc6241.txt)
- [RFC 6243 — With-defaults Capability for NETCONF](https://www.rfc-editor.org/rfc/rfc6243.txt)
- [RFC 7950 — The YANG 1.1 Data Modeling Language](https://www.rfc-editor.org/rfc/rfc7950.txt)
- [RFC 7951 — JSON Encoding of Data Modeled with YANG](https://www.rfc-editor.org/rfc/rfc7951.txt)
- [RFC 7952 — Defining and Using Metadata with YANG](https://www.rfc-editor.org/rfc/rfc7952.txt)
- [RFC 5277 — Network Configuration Protocol (NETCONF) Event Notifications](https://www.rfc-editor.org/rfc/rfc5277.txt)
- [RFC 6415 — Web Host Metadata](https://www.rfc-editor.org/rfc/rfc6415.txt)
