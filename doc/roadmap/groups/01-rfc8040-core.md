# rfc8040-core — RFC 8040 cœur (transport, routage, erreurs)

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Attentes issues de RFC 8040 ( lus directement — ne pas réinventer ). Transport : h2c uniquement, TLS terminé par le proxy.

## Items

### listener-h2c — Listener h2c
**Status:** done
**Complexity:** complex
**Export:** non

Boucle d'acceptation sur socket h2c via nghttp2 (couche `http`, voir doc/abstractions.md) ; une session nghttp2 par connexion ; livraison requête→handler→réponse sans exposer nghttp2 ailleurs. **Jamais de TLS dans le processus.** Thread 1 du modèle à 2 threads (voir groupe abstractions-ci, point thread-model). **Progress (2026-12-16):** bind configurable en ligne de commande ou fichier de conf ; socket unix préféré, TCP local par défaut — défaut validé par le propriétaire : `127.0.0.1:8080` (2026-12-16). **Implémenté (2026-12-16, fa7c771)** : boucle poll (listen + ≤64 connexions non-bloquantes, sweep idle 30 s, deadline write 5 s) ; assembly bornée ( pseudo `:method`/`:path`, ≤64 en-têtes, ≤1 MiB body ) ; dispatch différé après `mem_recv` ; handler synchrone ; rejets uniformes 400/413/500 ; fermeture gracieuse (shutdown + drain borné) ; preface SETTINGS soumis explicitement (nghttp2 n'en queue aucun pour un serveur) ; composition root (`--bind`/`--config`/`--help`/`--version`, priorité `--bind` > `--config` > défaut, handler stub 501 uniforme). Gates verts (complexity/format/cppcheck/build) ; smoke 15/15 TCP + unix + config + POST. **Multiplexage (2026-12-17)** : une connexion = plusieurs streams — `rc_conn_t` coupé en connexion (fd/session/handler/pool) + `rc_stream_t` (assembly par stream, pool borné de 16, en-têtes sur le tas) ; advertisement `MAX_CONCURRENT_STREAMS=16` ; dispatch synchrone par stream après chaque `mem_recv` ; connexion conservée entre requêtes ( plus de teardown par requête ) ; pool saturé → RST uniforme (`REFUSED_STREAM`) par stream, liste de refus bornée, débordement → fermeture ; RST peer → libération immédiate du slot ; GOAWAY ignoré ( sweep idle ). Sondes : 20 requêtes parallèles sur UNE connexion (ss : 1 connexion établie), 16 parallèles au plafond → 16×200, séquentiel survit, POST 2KB → 501, POST 1.1 MiB → 413, connexion survit aux corps. Non sondé : chemin RST pool-saturé ( client bien élevé queue ; nécessite un client qui ignore le setting ).

### root-discovery — Découverte racine
**Status:** done
**Complexity:** simple
**Export:** non

`GET /restconf` → relation `restconf` **exactement une** (§3.1, best practice RFC 7320) ; corps YANG-encodé indiquant où vit l'API. **Implémenté (2026-12-17, flux API resource)** : `GET /.well-known/host-meta` → 200 `application/xrd+xml`, corps XRD fixe avec **exactement une** relation `restconf` (href = racine `/restconf`), tolérant la query string ; `GET /restconf` → 200 avec corps §3.3 — JSON `{"ietf-restconf:restconf": {"data": {}, "operations": {}, "yang-library-version": "<rev>"}}` et XML `<restconf xmlns="urn:ietf:params:xml:ns:yang:ietf-restconf"><data/><operations/><yang-library-version><rev></yang-library-version></restconf>` ; sélection sortie via `Accept` ( rien d'accepté → **406** ; pas d'`Accept` → défaut JSON) ; query présente → **400 uniforme** ; HEAD garde les en-têtes (content-length explicite) et jette le corps ; revision = révision de `ietf-yang-library` **implémentée** (`ly_ctx_get_module_implemented`, netopeer pattern — défaut sysrepo : 2019-01-04) ; construction conceptuelle via `lyd_new_path` + `lyd_new_inner`/`lyd_new_term` sur le template `yang-api` (extension) puis `lyd_print_mem` avec `LYD_PRINT_EMPTY_CONT` ( sinon les conteneurs vides `data`/`operations` sont jetés par le printer — piège relevé : `lyd_new_inner` marque les conteneurs `LYD_DEFAULT` ) ; pas d'auth sur la ressource API ( métadonnées statiques, comme host-meta/OPTIONS — décision consignée ). Gates verts (complexity ≤ 10 après découpage en `rc_api_revision`/`rc_api_build`, format, cppcheck, clang-tidy) ; sonde JSON/XML/HEAD/406/400 verte.

### media-types-encoding — Médias & encodage
**Status:** in_progress
**Complexity:** complex
**Export:** non

`application/yang-data+json` et `application/yang-data+xml` (§3.2, §11.3) ; **MUST** supporter ≥1, **SHOULD** les deux ; `Content-Type` requis si body ; `Accept` géré → **406** si rien d'accepté ; **415** si input non supporté (§5.2) ; défaut = préférence serveur si pas d'`Accept`. **UN chemin d'encodage** via la couche `encode` (libyang : `lyd_print_mem` sortie, `lyd_parse_data` entrée) — aucune duplication JSON/XML ailleurs. **Progress (2026-12-17)** : sélection sortie câblée pour GET — `Accept` géré, rien d'accepté → **406 uniforme**, défaut = JSON si pas d'`Accept` ; sortie via `rc_encode_print(tree, fmt, 0, &out)` ; `Content-Type: application/yang-data+<fmt>` ; sélection entrée IMPLÉMENTÉE dans la couche encode (`rc_encode_select_input` — Content-Type strict `application/yang-data+{json,xml}`, suffixe `; charset=...` toléré, -1 sinon) mais NON câblée au routeur — aucun site avec corps aujourd'hui (POST/PUT/PATCH arrivent avec methods-routing) ; corps d'erreur pose son propre encodage via Accept/défaut JSON. Reste : câblage 415 au routeur avec POST/PUT/PATCH.

### methods-routing — Méthodes & routage
**Status:** in_progress
**Complexity:** complex
**Export:** non

OPTIONS / HEAD / GET / POST / PUT / PATCH / DELETE (§4) ; correspondance CRUD↔NETCONF : HEAD/GET→`<get>`/`<get-config>` ; POST→`<edit-config>` create **ou** invocation d'opération ; PUT→`<copy-config>` (datastore) **ou** `<edit-config>` create/replace (data) ; PATCH→`<edit-config>` selon contenu ; DELETE→`<edit-config>` delete. Router = couche pure sans dépendance externe. **Progress (2026-12-17)** : couche `router` câblée ; `OPTIONS` → 204 avec `Allow: GET, HEAD, OPTIONS` + `Accept-Patch: application/json-patch+json` (§4.1 MUST) ; flux HEAD/GET complet : split path/query → parsing query borné (depth/with-defaults honorés ; autres → **400 invalid-value** — read-query-params) → auth (extraction `authorization` insensible à la casse ; `rc_auth_validate` ; échec → **401 uniforme**) → session opérationnelle (échec → 500) → `rc_nacm_set_user(session, sub)` (échec → 500) → traduction URI→chemin YANG (strip racine + `/data` littéral ; percent-decode borné ; hors racine → **404 uniforme**) → sélection sortie via `Accept` (échec → **406 uniforme**) → `rc_store_get_data` (ret != 0 sauf NOT_FOUND(5) → 500 ; NOT_FOUND ou data NULL → **404 uniforme**) → `rc_encode_print` (échec → 500) → **200** avec `content-type: <média>` ; HEAD garde les en-têtes (dont `content-length` explicite = longueur du corps qu'il aurait eu) et jette le corps. Statuses seuls — corps structurés arrivent avec le point structured-errors. Reste : POST/PUT/PATCH/DELETE réels (edit-config via `sr_edit_batch` + `sr_apply_changes` + `sr_discard_changes` ; RPC via `sr_rpc_send_tree`).

### status-caching — Statuts & mise en cache
**Status:** done
**Complexity:** simple
**Export:** non

`Cache-Control` **obligatoire** sur chaque réponse (§5.5) ; pas de cache par défaut ; `ETag`/`Last-Modified` émis ; `If-None-Match`/`If-Modified-Since` → **304** ; HEAD renvoie les en-têtes (§3.4.1, §3.5.2).
**Progress (2026-12-17)** : `rc_router_finish()` appliqué à TOUS les chemins de dispatch (host-meta, OPTIONS, API resource, flux, 501) — pose `cache-control: no-cache` si absent (§5.5 MUST) ; si statut==200 ET `if-none-match` présent ET `etag` posé ET match → libère le corps, statut=**304**, retire `content-length` (nghttp2 ré-ajoute `content-length: 0`), garde cache-control/etag/content-type. `ETag` posé sur les réponses 200 avec corps (flux + API resource, GET et HEAD — HEAD transporte l'ETag) dérivé du corps via **FNV-1a** (16 hex, guillemets — pas une primitive de sécurité, juste un validateur de cache). `If-None-Match` : liste séparée par virgules, préfixe faible `W/`/`w/` retiré, guillemets retirés, `*` matche ; côté attendu normalisé SYMÉTRIQUEMENT. **Politique consignée** : `Last-Modified` NON émis (métadonnée non maintenue — conforme à « if this metadata is maintained ») ; `If-Modified-Since` NON honoré (pas de Last-Modified à comparer) ; access control peut rendre l'ETag peu fiable sur ressources filtrées (consigné — flux filtré par NACM peut changer entre deux lectures identiques). Sonde verte : 304 exact/faible/liste/étoile (GET+HEAD), mismatch→200, flux sans auth→401 avec Cache-Control, host-meta/OPTIONS avec Cache-Control, corps API resource inchangé.

### structured-errors — Erreurs structurées
**Status:** done
**Complexity:** complex
**Export:** non

Corps `<errors>` (§3.9, §7.1) : `error-type` / `error-tag` / `error-path` / `error-message` ; mapping error-tag→statut : `in-use`→409, `invalid-value`→400/404/406, `too-big`→413, autres selon YANG ; **4xx** → corps SHOULD ; **5xx** → corps MAY ; **1xx/2xx/3xx** → pas de corps d'erreur (§5.4). **Politique validée (propriétaire, 2026-12-16)** : sur `/restconf/`, suivre les erreurs 4xx de la RFC — corps JSON/XML avec info **générique** ; sur les autres chemins (`/yang/`, …), corps générique **sans plus d'info**.
**Progress (2026-12-17)** : `rc_encode_error_body()` (couche encode, UN chemin d'encodage — construction conceptuelle via le grouping `errors` de `ietf-restconf` : `lyd_new_path("/ietf-restconf:errors")` + `lyd_new_list("error")` + `lyd_new_term` error-type/error-tag/error-message puis `lyd_print_mem`) ; politique de routage consignée — **4xx (sauf 401) → corps** errors (error-type=protocol + error-tag générique ; **pas de error-path ni error-message** — info générique, pas de fuite d'interne ; même corps sur `/restconf/` et ailleurs aujourd'hui — la distinction consignée reviendra avec les chemins `/yang/`) ; **401 → pas de corps** (uniforme — ni cause ni statut ne fuient) ; **5xx → pas de corps** (corps MAY ; uniforme ; pas de fuite) ; encodage selon `Accept` si sélectionnable, sinon JSON (défaut serveur) ; HEAD → en-têtes conservés (content-length explicite), corps jeté. Mapping statut→tag consigné : **400/406 → invalid-value ; 404 → unknown-element**. Sites câblés : flux (400 query, 404 hors racine, 404 NOT_FOUND, 406 accept, 500×3), API resource (400, 406, 500×2), dispatch 501 ; host-meta laisse ses 500 nus (5xx — conforme). Sonde verte : corps JSON/XML ( Accept honoré ), HEAD 400 ( en-têtes + corps jeté ), 401/501 nus, 200 inchangé. **Non fait / consigné** : error-path et error-message NON émis (info générique) ; mapping YANG→statut (`in-use`→409, `too-big`→413) NON câblé — viendra avec edit-config (erreurs sysrepo) ; chemins authentifiés câblés mais non sondés localement (pas de JWT — consigner ; même chemin de code que les sites sondés).

### read-query-params — Query params lecture
**Status:** done
**Complexity:** complex
**Export:** non

`content`, `depth`, `fields`, `filter`, `insert`, `point`, `with-defaults` (§4.8 ; `with-defaults` : explicit/trim/report-all/report-all-tagged selon RFC 6243 via libyang `LYD_PRINT_WD_*`) ; `start-time`/`stop-time` relèvent des notifications → voir point notifications ci-dessous.
**Progress (2026-12-17)** : parsing borné de la query (`rc_router_parse_query` + sous-helpers — chaque param au plus une fois ; clés vides/valeurs vides/segments vides → **400 invalid-value** ; param inattendu → **400 invalid-value** consigné : `content`/`fields` non offerts par sysrepo ici ; `filter`/`insert`/`point`/`start-time`/`stop-time` relèvent des notifications/édition — différés) ; **depth** honoré (1..1000 — borne d'implémentation consignée, RFC ne fixe pas de max ; absent → illimité) via `rc_store_get_data` (wrapper sysrepo `sr_get_data` avec `max_depth` natif ; clés de liste toujours renvoyées) ; **with-defaults** honoré (`explicit`→`LYD_PRINT_WD_EXPLICIT`, `trim`→`TRIM`, `report-all`→`ALL`, `report-all-tagged`→`ALL_TAG` — mapping dans la couche encode via `rc_encode_wd_flag`, le routeur ne voit jamais les flags libyang) ; valeur invalide → **400 invalid-value** ; HEAD identique à GET (même parsing, même traitement) ; API resource : toute query → **400 invalid-value** (statique — paramètres non applicables, consigné) ; ordre consigné : parsing AVANT auth (les 400 ne fuient ni identité ni cause). Sonde verte (build jetable backend fichier, serveur réel sur `tcp:127.0.0.1:18082`, token typ=at+jwt émis localement) : no-auth→401 ; no-query→404 (repo opérationnel vide — attendu) ; depth=1→404 ; wd=trim→404 ; dup depth→400 ; param inconnu→400 ; wd invalide→400 ; depth=0→400 ; combo→404 ; API+?depth=1→400 ; API normale→200 ; HEAD depth=1→404. **Non sondé / consigné** : rendu 200 avec données opérationnelles (repo de dev vide — même consignation que structured-errors ; chemin d'encodage identique au site API resource sondé) ; mapping depth/wd vers l'output réel ( flags passés tels quels à `lyd_print_mem` — revue à l'œil ).

### monitoring — Monitoring
**Status:** todo
**Complexity:** simple
**Export:** non

`restconf-state/capabilities` et `restconf-state/streams` (§9 ; module `ietf-restconf-monitoring`) ; MAY — **différé après le cœur** (validé propriétaire, 2026-12-16).

### notifications — Notifications
**Status:** todo
**Complexity:** complex
**Export:** non

SSE (§6 ; RFC 5277 via Server-Sent Events) ; ressource `stream` ; `start-time` pour reprise ; MAY — **inclus après le cœur** (validé propriétaire, 2026-12-16). Alimentées par le thread 2 (souscription sysrepo, voir groupe abstractions-ci, point thread-model). `with-origin` (RFC 8527) vit dans le groupe sysrepo-8527, point with-origin.
