# Architecture — restconf

Vue d'ensemble du serveur, des RFCs qui le contraignent, de la stratégie de
réutilisation des dépendances existantes et de la stratégie de ressources.
Document vivant — à mettre à jour à chaque évolution structurelle.

## Vue d'ensemble

Serveur **RESTCONF** en C (RFC 8040 + RFC 8527) parlant **h2c** (HTTP/2
cleartext) derrière un reverse proxy qui termine le HTTPS. Backend : **sysrepo**
+ **libyang** avec **NACM** (RFC 8341). Authentification :
`Authorization: Bearer <JWT>` (émetteur hors scope). Deux threads maximum (voir
« Modèle de threads » ci-dessous).

```
reverse proxy (HTTPS)
        │  h2c
        ▼
┌──────────────────────────────────────────────┐
│ thread 1 — boucle h2c (src/http.c)            │
│   nghttp2 → assembly bornée → dispatch        │
│     → router (src/router.c)                   │
│       → auth (src/auth.c, libjwt)             │
│       → NACM (src/nacm.c, sysrepo)            │
│       → store (src/store.c, sysrepo)          │
│       → encode (src/encode.c, libyang)        │
│       → réponse                               │
├──────────────────────────────────────────────┤
│ thread 2 — souscription sysrepo               │
│   (modules ietf-restconf, ietf-restconf-      │
│    subscribed-notifications, ietf-restconf-   │
│    monitoring — notifications, différé)       │
└──────────────────────────────────────────────┘
        │
        ▼
   sysrepo (repo + shm)  ←→  libyang (compilation/validation/encodage)
```

## RFCs impactant le projet

| RFC | Titre | Rôle dans le projet | Statut suivi |
|---|---|---|---|
| **RFC 8040** | RESTCONF | Cœur : ressources, méthodes, query params, statuts, corps d'erreur, capacités | **cible FULL** — revue en cours, écarts MUST consignés (voir roadmap) |
| **RFC 8527** | NMDA (RESTCONF pour NMDA) | Ressources `/ds/<datastore>`, détection NMDA, with-defaults/with-origin sur operational | **cible FULL** — revue en cours |
| **RFC 8342** | NMDA (architecture des datastores) | Architecture startup/running/candidate/intended/operational ; identités `datastore` dérivées ; annotations `origin` | **suivi** — référence pour /ds/ ; intended non supporté par sysrepo (voir ci-dessous) |
| **RFC 8808** | Factory-default | Datastore `factory-default` optionnel ; RPC `factory-reset` | **suivi** — datastore lu possible (sysrepo le supporte) ; RPC hors scope |
| **RFC 8341** | NACM | Autorisation par utilisateur ; filtrage en interne par sysrepo | **suivi** — appliqué par sysrepo, jamais maison |
| **RFC 7950** | YANG 1.1 | Modèle de données ; conteneurs/listes/leafs ; `config` ; identités | **suivi** — via libyang, jamais maison |
| **RFC 7951** | JSON pour YANG | Encodage JSON ; encodage identityref ; basic-mode | **suivi** — via libyang, jamais maison |
| **RFC 7952** | XML pour YANG | Encodage XML ; annotations | **suivi** — via libyang, jamais maison |
| **RFC 7953** | YANG metadata annotations | `origin` (via ietf-origin), `default` (via ietf-netconf-with-defaults) | **suivi** — via libyang |
| **RFC 6243** | with-defaults | Paramètre `with-defaults` ; sémantique report-all/trim/explicit/report-all-tagged | **suivi** — via libyang wd_flags |
| **RFC 8525** | YANG library | Découverte des modules implémentés ; `ietf-yang-library` ≥ 2019-01-04 | **suivi** — découverte via operational |
| **RFC 9068** | JWT typ | Pin `typ = at+jwt` dans le profil JWT | **suivi** — implémenté (doc/jwt-profile.md) |
| **RFC 10099** | Immutable flag | Drapeau `immutable` sur les nœuds | **suivi — NON supporté** par libyang 6.5.2 ni sysrepo 5.5.2 ; suivre l'évolution, ne pas deviner |
| **ANSSI-PA-073 v1.2** | Règles de programmation C sécurisées | Durcissement ; trace consignée dans cmake/ANSSI.cmake | **suivi** — audit fait ; identité/intégrité des dépendances, politique de logs, privilèges = ouverts pour install-packaging |

**Suivi des citations** : tout point de la roadmap qui référence une exigence
doit citer la section exacte (ex. « RFC 8040 §4.4.1 »). Aucune exigence n'est
interprétée ou spéculée — si la référence manque, on lit le RFC avant d'agir.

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
  16384) ;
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
- Lecture : `sr_get_subtree` / `sr_get_data` — **NACM appliqué en interne**
  (vérifié dans `modinfo.c` : `sr_modinfo_get_filter` appelle
  `sr_nacm_dup_subtree_read_filter` AVANT le filtrage, RFC 8341 §3.2.4) quand
  `session->nacm_user` est défini. **Le routeur ne filtre PAS.**
- Conversion URI→XPath : le format URI (`name=k1,k2`, virgules) diffère du
  format XPath libyang (`name[k1='v1'][k2='v2']`, leaf-list `name[.='v']`).
  **État réel : pas encore implémenté** — le router passe le chemin
  percent-décodé tel quel à sysrepo, ce qui casse les lectures sur chemins avec
  clés de liste. Programmé : `rc_store_uri_to_xpath` dans store.c (couche
  libyang).
- Édition : `sr_edit_batch` (arbre NETCONF `<edit-config>` ; merge/replace ;
  prepare, appliqué après `sr_apply_changes`) + `sr_apply_changes` ;
  `sr_delete_item` pour DELETE. Atomicité consignée : scope = running, pas de
  candidat.
- RPC : `sr_rpc_send_tree` — NACM vérifié en interne (`sysrepo.c:8119` appelle
  `sr_nacm_check_op` sur l'entrée quand `nacm_user` est défini).
- Push operational (capacités) : session OPERATIONAL **retenue toute la vie du
  processus** — stopper la session libère les données push oper
  (`sysrepo.c:910`).
  Remplacement atomique : arrêter la session retenue précédente AVANT de
  démarrer la nouvelle. **Implémenté** (`rc_store_push_oper`, appelé au
  démarrage après `rc_nacm_init`) — annonce les URIs de capacités supportées.
- NACM : `sr_nacm_init` (une fois par processus, `SR_SUBSCR_NO_THREAD`) ;
  `sr_nacm_set_user(session, sub)` par session utilisateur ; `sr_nacm_destroy` à
  l'arrêt. Le mapping identité→utilisateur est résolu : `sub` du JWT passé tel
  quel.
- Souscription thread 2 : modules `ietf-restconf@2017-01-26`,
  `ietf-restconf-subscribed-notifications@2019-11-17`,
  `ietf-restconf-monitoring@2017-01-26` — notifications, différé par décision
  propriétaire.

### Authentification — libjwt (jamais de vérification maison)

- Validation via libjwt ; sélection maison par `iss` (parse non vérifié —
  n'autorise jamais) ; backend keyring (production) ou fichier (test-only, CI) ;
  profil consigné dans doc/jwt-profile.md.

### Ce qui n'est PAS isolé volontairement

- **json-c** : imposé par ffrouting — ne pas contourner, ne pas remplacer.
- **Le profil JWT** et le **mapping JWT→utilisateur NACM** : décisions métier,
  isolés mais non résolus avant leur point respectif.
- **sysrepo lui-même** : c'est le backend ; l'abstraction confine mais ne
  supprime pas la dépendance. Remplacement = chantier majeur.

## Stratégie de ressources — bornes et absence de copies inutiles

Principe : **tout est borné, rien n'est alloué sans borne, aucune copie n'est
faite là où une référence comptée existe.**

| Ressource | Borne | Mécanisme |
|---|---|---|
| Headers requête | `RC_HTTP_MAX_HEADERS` × `RC_HTTP_HEADER_MAX` | assembly bornée ; dépassement → poison → 400 |
| Corps requête | `max_body` (défaut 16384, `RESTCONF_JWT_MAX_SIZE` pour le token) | assembly bornée ; dépassement → poison → **413** |
| Corps réponse | `max_body` | vérification avant soumission ; dépassement → 500 uniforme |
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
  → assembly bornée (headers copiés — migration programmée, corps borné)
  → END_STREAM → ready
  → dispatch synchrones :
      poison ? → réponse uniforme (400/413)
      sinon → router ( méthode × URI ) :
        OPTIONS → Accept-Patch, statuts
        root discovery → API resource
        lecture → auth → NACM (interne) → store → encode → réponse
        édition → auth → NACM (interne) → store → encode → réponse
        RPC → auth → NACM (interne) → store → encode → réponse
  → submit réponse → flush → libération du flux
```

**Auth avant assembly du corps** : le statut d'authentification est connu dès
les headers (présence/validité du Bearer) ; si le flux n'est pas authentifié, le
corps est jeté dans le callback de données — jamais assemblé, jamais transmis au
routeur. **État réel : programmé** — le corps est encore assemblé puis rejeté.

## Modèle de threads (2 maximum, jamais plus)

- **Thread 1** : boucle h2c — acceptation, sessions nghttp2, assembly, dispatch,
  validation JWT, application NACM (interne sysrepo), réponses.
- **Thread 2** : souscription sysrepo aux modules `ietf-restconf@2017-01-26`,
  `ietf-restconf-subscribed-notifications@2019-11-17`,
  `ietf-restconf-monitoring@2017-01-26` — alimente le chemin de notifications.

Communication : file bornée en mémoire (taille 256, drop + compteur) ; ni l'un
ni l'autre ne bloque sur l'autre. Tout ajout de thread nécessite une décision
explicite du propriétaire du projet.

## Limites connues et points bloqués

- **intended** : absent de l'enum sysrepo (`SR_DS_*` = STARTUP, RUNNING,
  CANDIDATE, OPERATIONAL, FACTORY_DEFAULT) — **non implémentable** ; consigné,
  à trancher par le propriétaire (voir roadmap).
- **candidate / startup / factory-default** : supportés par sysrepo mais **non
  définis comme ressources RESTCONF par RFC 8527** (qui ne définit que
  operational MUST + running/intended MAY) ; RFC 8808 définit `factory-default`
  comme ressource optionnelle. À trancher (voir roadmap).
- **RFC 10099** (immutable) : ni libyang 6.5.2 ni sysrepo 5.5.2 ne le supportent
  — suivre l'évolution.
- **Notifications** : streams, start-time/stop-time, filter — différés par
  décision propriétaire antérieure.
- **Conversion URI→XPath** : pas encore implémenté — lectures sur chemins avec
  clés de liste cassées ; programmation consignée (voir roadmap).
- **insert / point** : MUST pour POST/PUT sur data (RFC 8040 §4.4.1/§4.5) —
  investigation faite (sr_move_item inutilisable après edit_batch ; construction
  manuelle de l'arbre d'édition consignée) ; programmation consignée.
- **fields** : grammaire maison risquée — programmation requise (voir roadmap).
- **plain patch** : **FAIT** (OPTIONS annonce yang-data+json|xml ; fusion via
  edit_batch ; statuts consignés).
- **xml-multi-instance** : sonde requise — ne pas deviner (voir roadmap).
