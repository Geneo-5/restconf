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
threads : objectif un thread si possible, maximum deux threads sysrepo compris
(voir « Modèle de threads » ci-dessous).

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
  peut exiger un second thread (le code courant n’a pas le chemin notifications)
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
| **ANSSI-PA-073 v1.2** | Règles de programmation C sécurisées | Durcissement ; trace consignée dans cmake/ANSSI.cmake | **suivi** — audit fait ; identité/intégrité des dépendances, politique de logs, privilèges = ouverts pour install-packaging |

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
- `with-origin` vise operational ou les datastores `/ds` dont l’identité
  dérive de operational, pas `/data` en soi (RFC 8527 §3.2.2) ;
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
  `nghttp2_rcbuf *name, *value` (référence comptée). Stratégie visée :
  `nghttp2_rcbuf_incref()` pour garder sans copier ; `nghttp2_rcbuf_decref()` à
  la libération. **État réel : les headers sont encore copiés**
  (`rc_copy_bounded`) — migration programmée (groupe abstractions-ci, point
  headers-refcounted).
- **Body** : le callback `on_data_chunk_recv` donne
  `const uint8_t *data, size_t len` pointant dans le buffer d'entrée (réutilisé
  à chaque `mem_recv`) — **pas de référence comptée disponible pour les chunks
  de corps**. Le corps est assemblé dans un buffer borné (`max_body`, défaut
  `RC_HTTP_MAX_BODY` = 1 MiB) ;
  au-delà → poison → 413. C'est le seul endroit où une copie est inévitable, et
  elle est bornée.
- **Réponses** : `nghttp2_submit_response2` + provider de corps ; le corps du
  routeur est copié une fois à la soumission (submit copie le provider, le flush
  déréférence) puis libéré.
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
- Aucune duplication JSON/XML nulle part ailleurs dans le code.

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
  **Implémentée (2026-12-18)** dans `src/store.c` (`rc_store_uri_to_xpath`) et
  câblée dans le routeur (lectures et mutations, avant `sr_get_data` /
  `sr_edit_batch`) : split brut, décodage strict, ABNF, résolution tolérante,
  prédicats de clés, quoting, contrôles rejetés. Échec → 400 invalid-value.
  Politique consignée dans la roadmap (`uri-xpath`, groupe `rfc8040-audit`).
- Édition : `sr_edit_batch` (arbre NETCONF `<edit-config>` ; merge/replace ;
  prepare, appliqué après `sr_apply_changes`) + `sr_apply_changes` ;
  `sr_delete_item` pour DELETE. Scope running ; atomicité/rollback à vérifier (RFC 6241 §7.2 et §8.5).
- RPC : `sr_rpc_send_tree` — le projet vise à faire vérifier la NACM par
  sysrepo, mais le chemin exact doit être revérifié. **L’URI RESTCONF des RPC
  doit être `/operations/<operation>` (RFC 8040 §3.6 et §4.4.2)** ; le flux
  actuel sur `/ds/ietf-datastores:operational` est un écart suivi par
  `operation-uri`, pas une URI RPC normative.
- Push operational (capacités) : session OPERATIONAL **retenue toute la vie du
  processus** — stopper la session libère les données push operational
  (`sysrepo.c:910`).
  Remplacement atomique : arrêter la session retenue précédente AVANT de
  démarrer la nouvelle. **Implémenté** (`rc_store_push_oper`, appelé au
  démarrage après `rc_nacm_init`) — annonce les URIs de capacités supportées.
- NACM : `sr_nacm_init` (une fois par processus, `SR_SUBSCR_NO_THREAD`) ;
  ce flag concerne cette souscription. La source actuelle ne contient pas de
  souscription de notifications ni de module `sysrepo_worker.{c,h}` ; le nombre
  réel de threads lors des futures souscriptions reste à mesurer ;
  `sr_nacm_set_user(session, sub)` par session utilisateur ; `sr_nacm_destroy`
  à l'arrêt. Le passage de `sub` tel quel est un **choix local du propriétaire**,
  pas un mapping défini par RFC 8341 ; la résolution des utilisateurs/groupes,
  les cinq contrôles globaux (§3.3.4.1–§3.3.4.5), la recovery session et les
  defaults initiaux restent à vérifier (`nacm-enforcement`).
- **Profil JWT (décisions 2026-12-27)** : `aud` doit identifier `restconf` et
  provoquer 401 sinon ; l’en-tête `kid` sélectionne une clé `<ALG>:<kid>` dans
  le sous-keyring de `iss`. Une clé par équipement tourne toutes les 5 minutes
  et expire après 10 minutes ; elle est partagée avec le site statique. Le code
  actuel ne vérifie encore ni `aud` ni `kid` et sélectionne par `iss` + `ALG`.

### Authentification — libjwt (jamais de vérification maison)

- Validation via libjwt ; `iss` et `kid` non vérifiés servent uniquement à
  sélectionner une clé candidate `<ALG>:<kid>`, puis libjwt vérifie la signature.
  Les sous-keyrings provisionnés localement listent les issuers autorisés ;
  l’équipement n’a pas de domaine à épingler, et l’émetteur et RESTCONF sont
  deux services système distincts du même équipement. `aud=restconf` est
  l’identifiant logique du destinataire, pas un domaine. Backend keyring
  (production) ou fichier (tests/CI). Le contrôle cible `aud=restconf` est
  décidé mais non implémenté. Le profil HMAC local avec
  user keyring partagé est une dérogation explicite à RFC 9068/RFC 6750
  (`jwt-rfc9068`, `bearer-methods`), pas une alternative conforme.

### Ce qui n'est PAS isolé volontairement

- **json-c** : imposé par ffrouting — ne pas contourner, ne pas remplacer.
- **Le profil JWT** et le **mapping JWT→utilisateur NACM** : décisions métier
  isolées. Le passage de `sub` est décidé ; `aud=restconf` l’est aussi, mais le
  contrôle reste à implémenter. La cohérence RFC 9068 et la résolution NACM des
  utilisateurs/groupes restent à suivre.
- **sysrepo lui-même** : c'est le backend ; l'abstraction confine mais ne
  supprime pas la dépendance. Remplacement = chantier majeur.

## Stratégie de ressources — bornes et absence de copies inutiles

Principe : **tout est borné, rien n'est alloué sans borne, aucune copie n'est
faite là où une référence comptée existe.**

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
- Headers : migration programmée vers référence comptée — **actuellement
  copiés**
  (voir Transport).

**Drop à la volée avant auth** : un flux dont la requête n'a pas passé
l'authentification ne doit PAS accumuler de corps — le corps est jeté dans le
callback dès réception (pas d'assembly), et la réponse uniforme est soumise à la
fin du flux. **État réel : programmé** (groupe abstractions-ci, point
drop-body-pre-auth) — le corps est encore assemblé puis rejeté par le routeur.
Voir « Flux de requête ».

## Flux de requête (thread 1)

```
nghttp2 mem_recv
  → assemblage borné (headers copiés — migration programmée, corps borné)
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

**Auth avant assembly du corps** : le statut d'authentification est connu dès
les headers (présence/validité du Bearer) ; si le flux n'est pas authentifié, le
corps est jeté dans le callback de données — jamais assemblé, jamais transmis au
routeur. **État réel : programmé** — le corps est encore assemblé puis rejeté.

## Modèle de threads (objectif 1, maximum 2)

**Décision propriétaire du 2026-12-18 :** viser un thread si possible avec oper
push sysrepo. La limite de deux threads comprend les threads implicitement créés
par sysrepo ; un second thread sysrepo est autorisé si une souscription l’exige.
Tout troisième thread nécessite une nouvelle décision explicite du propriétaire.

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
  `sr_get_event_pipe` + `sr_subscription_process_events` — mode prioritaire
  pour les notifications et les changements. À l’état du code relu,
  `src/nacm.c` utilise `SR_SUBSCR_NO_THREAD`, mais aucune souscription de
  notification ni boucle d’événements sysrepo n’est câblée ; aucun
  `sysrepo_worker.{c,h}` n’existe. Le démarrage automatique d’un worker
  par des attaches de session ou des appels RPC n’est pas établi par le
  code relu.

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
- **Conversion URI→XPath** : implémentée et câblée (lectures et mutations) ;
  voir la politique consignée dans la roadmap (`uri-xpath`).
- **insert / point** : le serveur MUST les **supporter** pour POST
  datastore/data et PUT data (RFC 8040 §4.4.1, §4.5, §4.8.5 et §4.8.6), mais
  ils ne sont pas obligatoires dans chaque requête ; uniquement pour les listes
  ou leaf-lists `ordered-by user`, et `point` est requis avec `before`/`after`.
  EID 6277 précise le défaut pour un PUT sur une entrée existante. Décision
  propriétaire : stager `yang:insert=after` avec le prédécesseur actuel comme
  ancre, ou `first` si la cible est en tête. Sonder une modification concurrente
  entre la lecture de l’ordre courant et `sr_apply_changes`. Ce ne sont pas des
  paramètres de notification.
- **fields** : grammaire maison risquée — programmation requise (voir roadmap).
- **plain patch** : implémentation partielle (OPTIONS annonce
  `application/yang-data+json|xml` et le flux utilise `edit_batch`). La fusion
  positive, les clés de liste, les leaf-lists et les statuts de réponse restent
  à vérifier ; le point demeure `in_progress`.
- **xml-multi-instance** : sonde requise — ne pas deviner (voir roadmap).

## Arbitrages actés et résidus

1. **Transport :** proxy TLS comme frontière du service et h2c interne non exposé
   directement ; le contrat de certificats, d’identité client et d’authentification
   reste à vérifier.
2. **JWT et Bearer :** profil local HMAC avec user keyring partagé entre les
   containers acté comme dérogation à RFC 9068. Les sous-keyrings provisionnés
   sont la liste locale d’issuers autorisés ; aucune identité de domaine ou
   seconde valeur d’issuer attendue n’est configurée. `aud=restconf` est
   l’identifiant logique du service destinataire et son contrôle est à
   implémenter ; `kid` choisit la clé `<ALG>:<kid>` et les
   clés tournent tous les 5 min avec expiration à 10 min. Sans token, le
   challenge Bearer n’a pas `error`; un token invalide reçoit
   `error="invalid_token"`. `/auth` relève de l’émetteur ; form-body/query sont
   exclus explicitement.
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
codeur sont dans les groupes `rfc8040-audit`, `rfc-profiles-audit` et
`rfc8040-completeness` (voir l’index de la roadmap). Les arbitrages interactifs
sont consignés ci-dessus ; les points `blocked` correspondent aux implémentations
ou résidus encore à traiter, pas à des choix laissés implicites. Cette passe
n’autorise aucune modification de code ou de tests.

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
