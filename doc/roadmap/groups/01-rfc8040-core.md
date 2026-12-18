# rfc8040-core — RFC 8040 cœur (transport, routage, erreurs)

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Attentes issues de RFC 8040 ( lu directement — ne pas réinventer ). Transport :
h2c uniquement, TLS terminé par le proxy. Chaque point cite la section exacte du
RFC ; aucune exigence n'est interprétée.

## Items

### listener-h2c — Listener h2c
**Status:** done
**Complexity:** complex
**Export:** non

Boucle d'acceptation sur socket h2c via nghttp2 (couche `http`, voir
doc/abstractions.md) ; une session nghttp2 par connexion ; livraison
requête→handler→réponse sans exposer nghttp2 ailleurs. **Jamais de TLS dans le
processus.** Thread 1 du modèle à 2 threads (voir groupe abstractions-ci, point
thread-model). **Progress (2026-12-17)** : bind configurable (`--bind` > `--config` >
défaut `127.0.0.1:8080`) ; socket unix préféré ; boucle poll (listen + ≤64 connexions
non-bloquantes, sweep idle 30 s, deadline write 5 s) ; assembly bornée ( pseudo
`:method`/`:path`, ≤64 en-têtes, ≤1 MiB body ) ; dispatch différé après `mem_recv` ;
rejets uniformes 400/413/500 ; fermeture gracieuse ; SETTINGS soumis
explicitement ; multiplexage ( une connexion = plusieurs streams — pool borné de
16, advertisement `MAX_CONCURRENT_STREAMS=16`, RST uniforme pool saturé ). Gates verts ; sondes vertes (
TCP + unix + config + POST + parallélisme ).

### root-discovery — Découverte racine
**Status:** done
**Complexity:** simple
**Export:** non

`GET /restconf` → relation `restconf` **exactement une** (§3.1, best practice
RFC 7320) ; corps YANG-encodé indiquant où vit l'API (§3.3). **Implémenté
(2026-12-17)** : `GET /.well-known/host-meta` → 200 `application/xrd+xml` ( une
relation `restconf`, tolérant la query ) ; `GET /restconf` → 200 corps §3.3 ( JSON
`{"ietf-restconf:restconf": {"data": {}, "operations": {}, "yang-library-version": "<rev>"}}`
et XML équivalent ) ; sélection sortie via `Accept` ( rien d'accepté → **406** ;
défaut JSON ) ; query présente → **400 uniforme** ; revision = révision de
`ietf-yang-library` implémentée ( `ly_ctx_get_module_implemented`, défaut sysrepo : 2019-01-04 ) ; pas
d'auth sur la ressource API ( métadonnées statiques — décision consignée ).
Gates verts ; sonde verte.

### media-types-encoding — Médias & encodage
**Status:** in_progress
**Complexity:** complex
**Export:** non

`application/yang-data+json` et `application/yang-data+xml` (§3.2, §11.3) ;
**MUST** supporter ≥1, **SHOULD** les deux ; `Content-Type` requis si body ;
`Accept` géré → **406** si rien d'accepté ; **415** si input non supporté (§5.2)
; défaut = préférence serveur si pas d'`Accept`. **UN chemin d'encodage** via la
couche `encode` (libyang : `lyd_print_mem` sortie, `lyd_parse_data` entrée) —
aucune duplication JSON/XML ailleurs. **Progress (2026-12-17)** : sélection
sortie câblée pour GET ( `Accept` géré, rien d'accepté → **406 uniforme**,
défaut JSON ) ; sélection entrée câblée au routeur sur les flux avec corps (
édition + RPC ) — **415 uniforme** si Content-Type non supporté ; corps vide →
**400 invalid-value** ; parse → **400 invalid-value** si arbre invalide. Sonde
verte. **Reste** : plain patch ( point séparé ci-dessous ).

### plain-patch — Plain patch (yang-data+xml|json)
**Status:** in_progress
**Complexity:** complex
**Export:** non

§4.6 : **MUST** supporter plain patch ; autres media types MAY ; découverte via
OPTIONS `Accept-Patch` (§4.1 **MUST** retourné) ; corps **MUST être
yang-data+xml|json** fusionné ; cible ne DOIT PAS être créée ; succès → **200 si
corps, sinon 204** ; non autorisé → **403 SHOULD / MAY 404 invalid-value** ;
leaf-list PATCH → **MUST NOT changer la valeur** ; list PATCH → clés corps
**MUST égaler** celles de l'URI. **Implémenté (2026-12-17)** : OPTIONS pose
`accept-patch: application/yang-data+json, application/yang-data+xml` ( §4.1
MUST ) ; flux PATCH câblé via le flux édition existant ( fusion — sysrepo
applique
la fusion en interne ) ; pré-vérification avant apply : lecture préalable →
cible introuvable → **404 unknown-element** ( politique consignée — le RFC dit
MUST NOT créer sans statut imposé ; cohérent avec le flux lecture ) ; cible
leaf-list → **405 operation-not-supported** ( politique consignée — le RFC dit
MUST NOT changer sans statut imposé ; tag operation-not-supported cohérent avec
les datastores read-only ) ; statut succès **204** ( pas de corps — cohérent
avec
§4.6 « 200 si corps, sinon 204 » ). Sonde verte : OPTIONS ✓ ; corps invalide →
**400 invalid-value** ✓ ; cible introuvable → **404 unknown-element** ✓ ; GET
operational ✓. **Non vérifié localement** : fusion positive sur conteneur
existant
( running vide — polluer le repo de dev non voulu ) ; leaf-list refusé ( pas de
leaf-list dans running connu ) ; list PATCH clés corps≡URI ( sysrepo non sondé —
consigner, ne pas deviner ). **Reste** : sonde fusion positive + leaf-list +
list-clé ; statut 200 si corps envoyé ( politique actuelle : toujours 204 — à
réévaluer si un corps de réponse est voulu ).

### methods-routing — Méthodes & routage
**Status:** in_progress
**Complexity:** complex
**Export:** non

OPTIONS / HEAD / GET / POST / PUT / PATCH / DELETE (§4) ; correspondance
CRUD↔NETCONF : HEAD/GET→`<get>`/`<get-config>` ; POST→`<edit-config>` create **ou** invocation d'opération
; PUT→`<copy-config>` (datastore) **ou** `<edit-config>` create/replace (data) ; PATCH→`<edit-config>`
selon contenu ; DELETE→`<edit-config>` delete. Router = couche pure sans dépendance externe.
**Progress (2026-12-17)** : couche `router` câblée ; flux HEAD/GET complet (
split path/query → parsing query → auth → session → traduction URI→chemin →
sélection sortie → lecture → print → **200** ; HEAD garde les en-têtes ) ; flux
édition câblé ( POST/PUT/PATCH/DELETE sur `/data` et `/ds/<datastore>` ; query
non vide → **400** — insert/point programmé ci-dessous ; prepare → apply →
statuts ) ; flux RPC câblé ( POST sur `/ds/ietf-datastores:operational` ) ;
OPTIONS étendu ( `Allow: GET, HEAD, OPTIONS, POST, PUT, PATCH, DELETE` +
**Accept-Patch annoncé** — yang-data+json|xml, point plain-patch ). Sonde verte.
**Reste** : insert/point ( point séparé ) ; fields ( point séparé ).

### content-param — Paramètre content
**Status:** done
**Complexity:** complex
**Export:** non

§4.8.1 : `content` contrôle comment les nœuds descendants sont traités dans la
réponse ; valeurs **config | nonconfig | all** ( défaut **all** ) ; uniquement
GET sur datastore + data ; sinon **400 invalid-value** ; **MUST être supporté**.
**Implémenté (2026-12-17)** : parsing borné ( config|nonconfig|all, chaque param
au plus une fois, sinon **400 invalid-value** ) ; mapping vers
`SR_OPER_NO_STATE`
( config — configuration only ) / `SR_OPER_NO_CONFIG` ( nonconfig — state only )
posés dans `rc_router_read_oper_flags` ; défaut **all** ( aucun flag ) ;
capability
NON listée par §9.1.1 ( content n'a pas de capability URI — confirmé ). Sonde
verte.

### depth-param — Paramètre depth
**Status:** done
**Complexity:** simple
**Export:** non

§4.8.2 : `depth` limite la profondeur des sous-arbres retournés ; entier
**1..65535** ou **« unbounded »** ( défaut ) ; uniquement GET sur
API/datastore/data ; sinon **400 invalid-value** ; capability
`urn:ietf:params:restconf:capability:depth:1.0` listée ( déjà poussée ).
**Implémenté (2026-12-17)** : borne levée à **1..65535** ( `rc_router_parse_depth`,
« unbounded » → -1 transmis tel quel à sysrepo ) ; capability déjà poussée.
Sonde verte.

### fields-param — Paramètre fields
**Status:** todo
**Complexity:** complex
**Export:** non

§4.8.3 : `fields` identifie les nœuds à récupérer ; grammaire
`path "(" fields-expr ")" / path ";" fields-expr / path` ;
`path = api-identifier [ "/" path ]` ; uniquement GET sur API/datastore/data ;
sinon **400 invalid-value** ; capability `urn:ietf:params:restconf:capability:fields:1.0`. **Programmé** : grammaire maison
risquée ( sysrepo ne filtre pas ) — programmation requise ; capability à pousser
si implémenté.

### insert-point — Paramètres insert & point
**Status:** todo
**Complexity:** complex
**Export:** non

§4.8.5 / §4.8.6 : `insert` ( first | last | before | after ; défaut **last** )
et `point` ( chemin de l'instance d'insertion ) ; uniquement POST/PUT sur data ;
uniquement si la liste/leaf-list est **ordered-by user** ; `before`/`after` exigent
`point` ; sinon **400 invalid-value** ; **MUST être supportés** par POST
(§4.4.1) et PUT (§4.5) pour data. **Décision propriétaire (2026-12-17)** :
implémenter maintenant. **Programmé** : câbler `sr_move_item` ( before/after
requis ) ; statuts ; sonde.

### location-header — En-tête Location sur création
**Status:** done
**Complexity:** simple
**Export:** non

§4.4.1 : succès POST → **201 Created** + corps vide + **Location MUST**
identifiant la ressource créée. **Implémenté (2026-12-17)** : `Location` posé
sur
succès POST ( et PUT création ) via `rc_router_edit_pose_success` — chemin de la
requête ( identifiant de la ressource créée ), toujours posé si tient sous
`RC_HTTP_VALUE_MAX` ; corps vide. Sonde verte.

### put-creation-status — Statut PUT création vs modification
**Status:** done
**Complexity:** simple
**Export:** non

§4.5 : PUT crée → **201 Created** ; PUT modifie → **204 No Content**.
**Implémenté
(2026-12-17)** : lecture préalable ( `rc_router_put_is_create` — NOT_FOUND ou
arbre
nul → création ) ; flux PUT pose **201 + Location** si création, sinon **204** ;
POST pose toujours **201 + Location**. Sonde verte.

### xml-multi-instance — XML > 1 instance → 400
**Status:** todo
**Complexity:** simple
**Export:** non

§4.3 : retrieval sur leaf-list/list identifiant **plus d'une instance** + XML →
**400 invalid-value** MUST ; JSON → tableau JSON ( timestamp/entity-tag associé
au premier ) ; >1 élément XML MUST NOT être retourné. **Consigné — SONDE
REQUISE**
: libyang n'a pas de `lyd_next_sibling` publique ; vérifier la forme renvoyée
par
sysrepo pour >1 instance avant d'implémenter ( ne pas deviner ). Ne pas attaquer
sans sonde.

### leaf-default-get — Défaut leaf/leaf-list sur GET
**Status:** todo
**Complexity:** simple
**Export:** non

§3.5.4 : leaf/leaf-list manquant + défaut YANG → serveur **MUST utiliser le
défaut YANG** ; GET sur leaf/leaf-list avec défaut non instancié → serveur
**MUST retourner la valeur par défaut, MUST ignorer basic-mode** ;
conteneur/liste → MAY retourner les défauts selon basic-mode. **Programmé** :
vérifier le comportement sysrepo ( renvoie-t-il les défauts ? ) ; câbler si
nécessaire ; sonde.

### operations-listing — Opérations identifiées dans /operations
**Status:** todo
**Complexity:** complex
**Export:** non

§3.3.2 : ressource optionnelle `{+restconf}/operations` — conteneur donnant
accès aux RPC spécifiques au data-model ; toute RPC définie dans les modules
annoncés **MUST être disponible** comme nœud enfant ; représentée comme feuille
vide ; accès via `{+restconf}/operations/<operation>` (§3.6) ; actions NON
identifiées là ( appelées via `/data/<rd-identifier>/<action>` ). **Décision
propriétaire (2026-12-17)** : implémenter maintenant. **Programmé** : servir la
liste des opérations ; sonde.

### entity-tag-datastore — Entity-tag du datastore
**Status:** done
**Complexity:** complex
**Export:** non

§3.4 : le datastore **MUST maintenir un entity-tag unique opaque** et **MUST le
retourner dans ETag des réponses de récupération** ; chaque représentation = un
entity-tag différent ; co-located → running. §9.1 : conteneur capabilities
SHOULD maintenir entity-tag. **Implémenté (2026-12-17)** : compteur monotone par
datastore (`etag_seq[5]`, RUNNING et OPERATIONAL initialisés à 1 avant le push des
capacités ) ; flux lecture pose `"<dsname>-<seq>"` ( startup/running/candidate/
operational/factory-default ) entre guillemets ; bump sur édition RUNNING ;
api_resource garde FNV-1a ( métadonnée statique ) ; capabilities non maintenu
( SHOULD — consigné ). Sonde verte.

### too-big-413 — too-big → 413
**Status:** done
**Complexity:** simple
**Export:** non

§7 : mapping error-tag→statut — **too-big requête → 413** ; too-big réponse →
400. **Implémenté (2026-12-17)** : requête trop grande → **413** déjà câblé dans
http.c ; réponse trop grande → **400** ( uniforme, pas de fuite d'interne ) dans
`rc_dispatch_handler`. Sonde verte.

### status-caching — Statuts & mise en cache
**Status:** done
**Complexity:** simple
**Export:** non

`Cache-Control` **obligatoire** sur chaque réponse (§5.5) ; pas de cache par
défaut ; `ETag` émis ; `If-None-Match` → **304** ; HEAD renvoie les en-têtes
(§3.4.1, §3.5.2). **Progress (2026-12-17)** : `rc_router_finish()` pose
`cache-control: no-cache` (§5.5 MUST) ; si statut==200 ET `if-none-match`
présent ET `etag` posé ET match → **304** ; `ETag` posé sur les réponses 200
avec corps — flux lecture : entity-tag de datastore ( compteur monotone — point
entity-tag-datastore ) ; api_resource/RPC : FNV-1a du corps ( métadonnée
statique ) ;
`Last-Modified` NON émis ( métadonnée non maintenue — conforme ) ;
`If-Modified-Since` NON honoré. Sonde verte.

### structured-errors — Erreurs structurées
**Status:** done
**Complexity:** complex
**Export:** non

Corps `<errors>` (§3.9, §7.1) : `error-type` / `error-tag` / `error-path` /
`error-message` ; mapping error-tag→statut (§7 : `in-use`→409 ; `invalid-value`→400/404/406 ;
`too-big`→413 ; autres selon YANG ) ; **4xx** → corps SHOULD ; **5xx** → corps MAY ;
**1xx/2xx/3xx** → pas de corps d'erreur (§5.4). **Politique validée
(propriétaire, 2026-12-16)** : sur `/restconf/`, suivre les erreurs 4xx de la RFC — corps
JSON/XML avec info **générique** ; sur les autres chemins, corps générique
**sans plus d'info**. **Progress (2026-12-17)** : `rc_encode_error_body()` (
construction conceptuelle via le grouping `errors` de `ietf-restconf` puis
`lyd_print_mem` ) ; politique consignée — **4xx (sauf 401) → corps** errors (
error-type=protocol + error-tag générique ; pas de error-path ni error-message )
; **401 → pas de corps** ; **5xx → pas de corps** ; encodage selon `Accept`
sinon JSON ; HEAD → en-têtes conservés. Sonde verte. **Non fait / consigné** :
error-path et error-message NON émis ; mapping YANG→statut ( `in-use`→409, `too-big`→413
) NON câblé — viendra avec too-big-413 et edit-config.

### read-query-params — Query params lecture
**Status:** done
**Complexity:** complex
**Export:** non

`content`, `depth`, `fields`, `filter`, `insert`, `point`, `with-defaults` (§4.8 ; `with-defaults` :
explicit/trim/report-all/report-all-tagged selon RFC 6243 via libyang
`LYD_PRINT_WD_*` ) ; `start-time`/`stop-time` relèvent des notifications → voir point
notifications ci-dessous. **Progress (2026-12-17)** : parsing borné de la query
( chaque param au plus une fois ; clés vides/valeurs vides/segments vides →
**400 invalid-value** ; param inattendu → **400 invalid-value** consigné :
`fields`/`filter`/`insert`/`point`/`start-time`/`stop-time` différés ) ; **depth**
honoré ( borne levée à 1..65535 — point depth-param ) via `rc_store_get_data` ;
**content** honoré ( point content-param ) ; **with-defaults** honoré ( mapping
dans la couche encode ) ; HEAD identique à GET ; API resource : toute query →
**400 invalid-value**. Sonde verte. **Reste** : fields ( point séparé ) ;
filter/start-time/stop-time ( point notifications ).

### capabilities — Annonce des capacités
**Status:** done
**Complexity:** complex
**Export:** non

`{+restconf}/restconf-state/capabilities` (§9.1 ; module `ietf-restconf-monitoring@2017-01-26`) — conteneur
**mandatoire** tenant les URI de capacités supportées ; serveur maintient
entity-tag SHOULD ( non maintenu — consigné ) ; MUST inclure une entrée
leaf-list `capability` pour le mode "defaults" utilisé (§9.1.2 :
`urn:ietf:params:restconf:capability:defaults:1.0?basic-mode=<report-all|trim|explicit>`
— notre flux passe wd_flags=0 → `explicit` ) et une entrée par feature
optionnelle supportée (§9.1.1 : depth, fields, filter, replay, with-defaults +
autres hors doc ). **Implémenté (2026-12-17)** : annonce construite au démarrage
via `rc_encode_capabilities` puis poussée en **operational** via
`rc_store_push_oper` ( session OPERATIONAL retenue toute la vie du processus ) ;
servie par le flux /data existant ; URIs annoncées :
`defaults:1.0?basic-mode=explicit` ( MUST ) + `depth:1.0` + `with-defaults:1.0`
+ `with-operational-defaults:1.0` + `with-origin:1.0` ; NON annoncées : fields,
filter, replay, start-time, stop-time, with-immutability ; log-and-continue sur
échec. Sonde verte. **Reste** : pousser les nouvelles capacités quand les
features sont implémentées ( fields, content n'a pas de capability URI —
vérifier §9.1.1 ).

### monitoring — Monitoring
**Status:** todo
**Complexity:** simple
**Export:** non

`restconf-state/streams` (§9 ; module `ietf-restconf-monitoring`) ; MAY — programmé après le cœur
(validé propriétaire, 2026-12-16). `restconf-state/capabilities` vit dans le
point capabilities ci-dessus ( done ). **Programmé** : servir `streams` ( liste
des flux de notifications ) ; capability `replay` si start-time/stop-time
implémentés.

### notifications — Notifications
**Status:** todo
**Complexity:** complex
**Export:** non

SSE (§6 ; RFC 5277 via Server-Sent Events) ; ressource `stream` ; `start-time`
pour reprise ; MAY — programmé après le cœur (validé propriétaire, 2026-12-16).
Alimentées par le thread 2 (souscription sysrepo, voir groupe abstractions-ci,
point thread-model). Query params programmés : `filter` (§4.8.4 — XPath 1.0 sur
text/event-stream uniquement ) ; `start-time` (§4.8.7 — replay ) ; `stop-time`
(§4.8.8 — replay, MUST avec start-time ) ; capability `replay` (§9.1.1) si
supporté. `with-origin` (RFC 8527) vit dans le groupe sysrepo-8527, point
with-origin.

## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-17 | Propriétaire | Écarts MUST : content, Accept-Patch/plain patch, ETag datastore, insert/point, Location+statut PUT, /ds/ ressources, depth max, /operations — que faire ? | **Tous implémentés maintenant** : content (§4.8.1) ; plain patch + Accept-Patch (§4.6/§4.1) ; entity-tag de datastore réel (§3.4) ; insert/point (§4.8.5/§4.8.6) ; Location exacte + statut PUT création (§4.4.1/§4.5) ; depth lever à 65535 (§4.8.2) ; /operations servi (§3.3.2). /ds/ : operational+running maintenant ; candidate/startup/factory-default programmés ; intended confirmé non implémentable ( absent de l'enum sysrepo ). |
