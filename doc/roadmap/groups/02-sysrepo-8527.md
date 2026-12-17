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

`sr_connect` → `sr_session_start(conn, datastore, &session)` → `sr_get_subtree` / `sr_edit_batch` / `sr_rpc_send_tree` → `sr_disconnect` ; couche `store` (voir doc/abstractions.md) ; candidate vs running selon RFC 8342 ; atomicité des edit-config (tout ou rien). **Progress (2026-12-17)** : construction du router — `sr_connect` + session globale RUNNING + `rc_nacm_init` ; par requête — session opérationnelle (`RC_DS_OPERATIONAL`) démarrée puis stoppée ; lecture via `sr_get_subtree`. **Édition/RPC câblés (2026-12-17)** : flux édition — session RUNNING démarrée par requête ; `sr_edit_batch` ( arbre YANG brut OPAQ | ONLY passé tel quel — netopeer pattern ) ou `sr_delete_item` pour DELETE ; puis `sr_apply_changes` ; **toujours** `sr_discard_changes` ( netopeer pattern — atomicité consignée : le candidat n'est pas utilisé ici, scope = running ) ; flux RPC — session OPERATIONAL démarrée ; `sr_rpc_send_tree` ( arbre construit puis print ). Sonde verte : POST /data corps {} → 500 ; feuille → 400 ; POST /ds/running corps plausible → 400 ( repo vide ) ; POST /ds/operational corps {} → 405 ; PUT/DELETE /ds/operational → 405. Reste : atomicité candidate ( scope = running au départ — consigné ) ; errors-atomicity ( corps structurés câblés — groupe 01 structured-errors ).

### datastores-8527 — Datastores RFC 8527
**Status:** in_progress
**Complexity:** complex
**Export:** non

Ressources `{+restconf}/ds/<datastore>` où `<datastore>` = identityref dérivé de l'identité `datastore` (ietf-datastores, forme namespace-qualifiée obligatoire, encodage RFC 7951 §6.8) ; **operational MUST** ; running/intended MAY — **operational uniquement au départ** (validé propriétaire, 2026-12-16) ; **YANG actions uniquement en operational** ; datastores read-only → **405 Method Not Allowed** + error-tag `operation-not-supported` ; détection NMDA via HEAD/GET sur `{+restconf}/ds/ietf-datastores:operational` ; découverte via YANG library (ietf-yang-library ≥ 2019-01-04, RFC 8525). **Câblé (2026-12-17)** : flux lecture — `/ds/ietf-datastores:operational` et `/ds/ietf-datastores:running` lus via `sr_get_subtree` ( intended → 404 — différé ) ; flux édition — `/ds/ietf-datastores:running` édité ( session RUNNING ) ; `/ds/ietf-datastores:operational` en édition → **405 operation-not-supported** ( lecture seule RFC 8527 ) ; `/ds/ietf-datastores:intended` → **404** ( différé ) ; flux RPC — `/ds/ietf-datastores:operational` uniquement ( POST ) ; autres → 405. Bug spec lengths corrigé dans `rc_router_ds_match_ds` ( longueurs codées en dur off-by-one → `strlen` ). Sonde verte : lecture /ds/operational, /ds/running → 404 ( repo vide filtré — cohérent ) ; édition /ds/running corps plausible → 400 ( repo vide ) ; édition /ds/operational → 405 ; lecture /ds/intended → 404 ; édition /ds/intended → 404. Reste : détection NMDA explicite ( HEAD/GET sur /ds/operational — consigné : même chemin que la lecture ) ; with-defaults-operational ( capability séparée — point suivant ) ; with-origin ( capability séparée — différé ).

### with-defaults-operational — with-defaults sur operational
**Status:** done
**Complexity:** complex
**Export:** non

Optionnel ; capability `urn:ietf:params:restconf:capability:with-operational-defaults:1.0` ; sans paramètre ou `explicit`/`report-all`/`report-all-tagged` → valeurs « in use » même si défaut YANG ; `trim` → exclut les valeurs égales au défaut ; valeur non supportée → **400** + error-tag `invalid-value`. **Câblé (2026-12-17)** : le param `with-defaults` est honoré sur le flux lecture ( mapping `explicit`→`LYD_PRINT_WD_EXPLICIT`, `trim`→`TRIM`, `report-all`→`ALL`, `report-all-tagged`→`ALL_TAG` dans la couche encode ; valeur invalide → 400 invalid-value ) et s'applique identiquement sur `/ds/ietf-datastores:operational` ( même helper de validation que le flux /data ) ; capability poussée en operational ( voir groupe rfc8040-core, point capabilities ). Sonde verte : capacités servies ( 200 ) incluant `with-operational-defaults:1.0` ; lecture /ds/operational passe la validation ( 404 repo vide — chemin identique au flux /data sondé ). **Non sondé / consigné** : rendu 200 avec données opérationnelles réelles ( repo de dev vide — chemin d'encodage identique au site API resource sondé ).

### with-origin — with-origin
**Status:** done
**Complexity:** complex
**Export:** non

Optionnel ; capability `urn:ietf:params:restconf:capability:with-origin:1.0` ; ajout d'annotations `origin` (ietf-origin, RFC 8342 §5.3.4) ; **400** + error-tag `invalid-value` si datastore invalide ; annotations omises pour enfants dont la valeur matche le parent. **Promu de différé (2026-12-17, décision propriétaire en cours de validation — FLAGGER )** : sémantique câblée en lecture — le param `with-origin` est honoré via `SR_OPER_WITH_ORIGIN` ( opts passés à `sr_get_data` dans la couche store ) et la validation RFC 8527 §3.2.2 est corrigée : `with-origin` n'est valide que sur `/data` ou `/ds/ietf-datastores:operational` ( sinon **400 invalid-value** ) ; capability poussée en operational ( voir groupe rfc8040-core, point capabilities ). Sonde verte (build jetable backend fichier, serveur réel sur `tcp:127.0.0.1:18099`, token typ=at+jwt frais) : `/ds/running?with-origin` → **400** ; `/ds/operational?with-origin` → passe la validation → **404** ( repo vide — chemin identique au flux /data sondé ). **Non sondé / consigné** : annotations `origin` réelles dans le corps ( repo de dev vide — chemin d'encodage identique au site API resource sondé ) ; annotations omises pour enfants dont la valeur matche le parent ( comportement sysrepo — confiance pure ).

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
