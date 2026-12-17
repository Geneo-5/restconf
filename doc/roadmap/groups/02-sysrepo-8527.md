# sysrepo-8527 — sysrepo & RFC 8527 (NMDA datastores)

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Attentes issues de RFC 8527 ( extensions RESTCONF pour NMDA, RFC 8342 ) et de l'API sysrepo réelle.

## Items

### session-lifecycle — Cycle de vie session
**Status:** in_progress
**Complexity:** complex
**Export:** non

`sr_connect` → `sr_session_start(conn, datastore, &session)` → `sr_get_subtree` / `sr_edit_batch` / `sr_rpc_send_tree` → `sr_disconnect` ; couche `store` (voir doc/abstractions.md) ; candidate vs running selon RFC 8342 ; atomicité des edit-config (tout ou rien). **Progress (2026-12-17)** : construction du router — `sr_connect` + session globale RUNNING + `rc_nacm_init` ; par requête — session opérationnelle (`RC_DS_OPERATIONAL`) démarrée puis stoppée ; lecture via `sr_get_subtree`. Reste : édition (`sr_edit_batch` + `sr_apply_changes` + `sr_discard_changes`) et RPC (`sr_rpc_send_tree`).

### datastores-8527 — Datastores RFC 8527
**Status:** todo
**Complexity:** complex
**Export:** non

Ressources `{+restconf}/ds/<datastore>` où `<datastore>` = identityref dérivé de l'identité `datastore` (ietf-datastores, forme namespace-qualifiée obligatoire, encodage RFC 7951 §6.8) ; **operational MUST** ; running/intended MAY — **operational uniquement au départ** (validé propriétaire, 2026-12-16) ; **YANG actions uniquement en operational** ; datastores read-only → **405 Method Not Allowed** + error-tag `operation-not-supported` ; détection NMDA via HEAD/GET sur `{+restconf}/ds/ietf-datastores:operational` ; découverte via YANG library (ietf-yang-library ≥ 2019-01-04, RFC 8525).

### with-defaults-operational — with-defaults sur operational
**Status:** todo
**Complexity:** complex
**Export:** non

Optionnel ; capability `urn:ietf:params:restconf:capability:with-operational-defaults:1.0` ; sans paramètre ou `explicit`/`report-all`/`report-all-tagged` → valeurs « in use » même si défaut YANG ; `trim` → exclut les valeurs égales au défaut ; valeur non supportée → **400** + error-tag `invalid-value`.

### with-origin — with-origin
**Status:** todo
**Complexity:** complex
**Export:** non

Optionnel ; capability `urn:ietf:params:restconf:capability:with-origin:1.0` ; ajout d'annotations `origin` (ietf-origin, RFC 8342 §5.3.4) ; **400** + error-tag `invalid-value` si datastore invalide ; annotations omises pour enfants dont la valeur matche le parent. **Différé** (validé propriétaire, 2026-12-16).

### libyang-context — Contexte libyang & modules
**Status:** done
**Complexity:** simple
**Export:** non

`sr_acquire_context(conn)` → contexte libyang ; modules installés sous le préfixe (`share/yang/modules/sysrepo`) ; validation des opérations contre les modules ; contexte partagé avec la couche `encode` (même contexte que sysrepo).

### errors-atomicity — Erreurs & atomicité
**Status:** todo
**Complexity:** complex
**Export:** non

Propager les erreurs sysrepo vers le corps d'erreur RFC 8040 structuré (groupe rfc8040-core, point structured-errors) ; garanties d'atomicité des edit-config ; chemins d'erreur candidate vs running distingués.
