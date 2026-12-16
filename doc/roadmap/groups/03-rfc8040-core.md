# RM-03 — RFC 8040 cœur (transport, routage, erreurs)

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Attentes issues de RFC 8040 ( lu directement — ne pas réinventer ). Transport : h2c uniquement, TLS terminé par le proxy.

## Items

### RM-03.1 — Listener h2c
**Status:** todo
**Complexity:** complex
**Export:** non

Boucle d'acceptation sur socket h2c via nghttp2 (couche `http`, voir `doc/abstractions.md`) ; une session nghttp2 par connexion ; livraison requête→handler→réponse sans exposer nghttp2 ailleurs. **Jamais de TLS dans le processus.**

### RM-03.2 — Découverte racine
**Status:** todo
**Complexity:** simple
**Export:** non

`GET /restconf` → relation `restconf` **exactement une** (§3.1, best practice RFC 7320) ; corps YANG-encodé indiquant où vit l'API.

### RM-03.3 — Médias & encodage
**Status:** todo
**Complexity:** complex
**Export:** non

`application/yang-data+json` et `application/yang-data+xml` (§3.2, §11.3) ; **MUST** supporter ≥1, **SHOULD** les deux ; `Content-Type` requis si body ; `Accept` géré → **406** si rien d'accepté ; **415** si input non supporté (§5.2) ; défaut = préférence serveur si pas d'`Accept`. **UN chemin d'encodage** via `encode` (libyang : `lyd_print_mem` sortie, `lyd_parse_data` entrée) — aucune duplication JSON/XML ailleurs.

### RM-03.4 — Méthodes & routage
**Status:** todo
**Complexity:** complex
**Export:** non

OPTIONS / HEAD / GET / POST / PUT / PATCH / DELETE (§4) ; correspondance CRUD↔NETCONF : HEAD/GET→`<get>`/`<get-config>` ; POST→`<edit-config>` create **ou** invocation d'opération ; PUT→`<copy-config>` (datastore) **ou** `<edit-config>` create/replace (data) ; PATCH→`<edit-config>` selon contenu ; DELETE→`<edit-config>` delete. Router = couche pure sans dépendance externe.

### RM-03.5 — Statuts & mise en cache
**Status:** todo
**Complexity:** simple
**Export:** non

`Cache-Control` **obligatoire** sur chaque réponse (§5.5) ; pas de cache par défaut ; `ETag`/`Last-Modified` émis ; `If-None-Match`/`If-Modified-Since` → **304** ; HEAD renvoie les en-têtes (§3.4.1, §3.5.2).

### RM-03.6 — Erreurs structurées
**Status:** todo
**Complexity:** complex
**Export:** non

Corps `<errors>` (§3.9, §7.1) : `error-type` / `error-tag` / `error-path` / `error-message` ; mapping error-tag→statut : `in-use`→409, `invalid-value`→400/404/406, `too-big`→413, autres selon YANG ; **4xx** → corps SHOULD ; **5xx** → corps MAY ; **1xx/2xx/3xx** → pas de corps d'erreur (§5.4).

### RM-03.7 — Query params lecture
**Status:** todo
**Complexity:** complex
**Export:** non

`content`, `depth`, `fields`, `filter`, `insert`, `point`, `with-defaults` (§4.8 ; `with-defaults` : explicit/trim/report-all/report-all-tagged selon RFC 6243 via libyang `LYD_PRINT_WD_*`) ; `start-time`/`stop-time` relèvent des notifications → voir RM-03.9.

### RM-03.8 — Monitoring
**Status:** todo
**Complexity:** simple
**Export:** non

`restconf-state/capabilities` et `restconf-state/streams` (§9 ; module `ietf-restconf-monitoring`) ; MAY — différé après le cœur.

### RM-03.9 — Notifications
**Status:** todo
**Complexity:** complex
**Export:** non

SSE (§6 ; RFC 5277 via Server-Sent Events) ; ressource `stream` ; `start-time` pour reprise ; MAY — différé après le cœur. `with-origin` (RFC 8527) vit dans RM-04.4.
