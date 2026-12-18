# sysrepo-8527 — sysrepo & RFC 8527 (NMDA datastores)

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Attentes issues de RFC 8527 ( extensions RESTCONF pour NMDA, RFC 8342 ) et de
l'API sysrepo réelle. Chaque point cite la section exacte du RFC ; aucune
exigence n'est interprétée.

## Items

### session-lifecycle — Cycle de vie session
**Status:** in_progress
**Complexity:** complex
**Export:** non

`sr_connect` → `sr_session_start(conn, datastore, &session)` → `sr_get_subtree`
/ `sr_edit_batch` / `sr_rpc_send_tree` → `sr_disconnect` ; couche `store` (voir
doc/abstractions.md) ; candidate vs running selon RFC 8342 ; atomicité des
edit-config (tout ou rien). **Progress (2026-12-17)** : construction du router —
`sr_connect` + session globale RUNNING + `rc_nacm_init` ; par requête — session
opérationnelle (`RC_DS_OPERATIONAL`) démarrée puis stoppée ; lecture via `sr_get_subtree`. **Édition/RPC
câblés (2026-12-17)** : flux édition — session RUNNING démarrée par requête ;
`sr_edit_batch` ou `sr_delete_item` ; puis `sr_apply_changes` ; **toujours**
`sr_discard_changes` ; flux RPC — session OPERATIONAL démarrée ; `sr_rpc_send_tree`. Sonde
verte. **Reste** : atomicité candidate ( scope = running au départ — consigné )
; errors-atomicity ( corps structurés câblés — groupe 01 structured-errors ).

### datastores-8527 — Datastores RFC 8527
**Status:** in_progress
**Complexity:** complex
**Export:** non

Ressources `{+restconf}/ds/<datastore>` où `<datastore>` = identityref dérivé de
l'identité `datastore` (ietf-datastores, forme namespace-qualifiée obligatoire,
encodage RFC 7951 §6.8) ; **operational MUST** ; running/intended MAY —
**operational uniquement au départ** (validé propriétaire, 2026-12-16) ; **YANG
actions uniquement en operational** ; datastores read-only → **405 Method Not
Allowed** + error-tag `operation-not-supported` ; détection NMDA via HEAD/GET
sur `{+restconf}/ds/ietf-datastores:operational` ; découverte via YANG library
(ietf-yang-library ≥ 2019-01-04, RFC 8525). **Câblé (2026-12-17)** : flux
lecture — `/ds/ietf-datastores:operational` et `/ds/ietf-datastores:running` lus
via `sr_get_subtree` ( intended → 404 — non implémentable, voir ci-dessous ) ;
flux édition — `/ds/ietf-datastores:running` édité ;
`/ds/ietf-datastores:operational` en édition → **405 operation-not-supported** ;
flux RPC — `/ds/ietf-datastores:operational` uniquement. Sonde verte. **Revue
/ds/ (2026-12-17, décision propriétaire)** :

- **operational** ( identity `operational`, dérivée de `datastore` ) — **MUST** ( RFC 8527
  §3.1 ) ; câblé.
- **running** ( identity `running`, dérivée de `datastore` ) — **MAY** ( RFC 8527 §3.1
  ) ; câblé.
- **intended** ( identity `intended`, dérivée de `datastore` ) — **MAY** ( RFC 8527
  §3.1 ) MAIS **NON IMPLÉMENTABLE** : absent de l'enum sysrepo ( `SR_DS_*` =
  STARTUP, RUNNING, CANDIDATE, OPERATIONAL, FACTORY_DEFAULT ) ; consigné, à
  réévaluer à chaque mise à jour de sysrepo.
- **candidate** ( identity `candidate`, dérivée de `datastore` ) — supporté par sysrepo
  MAIS **NON défini comme ressource RESTCONF par RFC 8527** ( qui ne définit que
  operational MUST + running/intended MAY ) ; programmé comme ressource
  optionnelle à évaluer ( RFC 8342 §5.1.2 décrit candidate comme manipulable
  sans impacter la config courante ).
- **startup** ( identity `startup`, dérivée de `datastore` ) — supporté par sysrepo
  MAIS **NON défini comme ressource RESTCONF par RFC 8527** ; programmé comme
  ressource optionnelle à évaluer ( RFC 8342 §5.1.1 décrit startup comme chargé
  au boot ).
- **factory-default** ( identity `factory-default`, dérivée de `datastore` ) — défini par
  **RFC 8808** comme ressource **optionnelle** RESTCONF ( read-only, contenu
  défini par serveur, MUST persister, MUST être inclus dans la YANG library si
  supporté ) ; supporté par sysrepo ; programmé.

**Décision propriétaire (2026-12-17)** : operational + running maintenant ;
candidate/startup/factory-default programmés ; intended confirmé non
implémentable.

### with-defaults-operational — with-defaults sur operational
**Status:** done
**Complexity:** complex
**Export:** non

Optionnel ; capability
`urn:ietf:params:restconf:capability:with-operational-defaults:1.0` ; sans
paramètre ou `explicit`/`report-all`/`report-all-tagged` → valeurs « in use » même si défaut YANG ; `trim` →
exclut les valeurs égales au défaut ; valeur non supportée → **400** + error-tag
`invalid-value`. **Câblé (2026-12-17)** : le param `with-defaults` est honoré sur le flux
lecture et s'applique identiquement sur `/ds/ietf-datastores:operational` ;
capability poussée en operational. Sonde verte. **Non sondé / consigné** : rendu
200 avec données opérationnelles réelles ( repo de dev vide ).

### with-origin — with-origin
**Status:** done
**Complexity:** complex
**Export:** non

Optionnel ; capability `urn:ietf:params:restconf:capability:with-origin:1.0` ;
ajout d'annotations `origin` (ietf-origin, RFC 8342 §5.3.4) ; **400** +
error-tag `invalid-value` si datastore invalide ; annotations omises pour
enfants dont la valeur matche le parent. **Promu de différé (2026-12-17,
décision propriétaire — FLAGGER )** : sémantique câblée en lecture — le param
`with-origin` est honoré via `SR_OPER_WITH_ORIGIN` et la validation RFC 8527
§3.2.2 corrigée ( `with-origin` n'est valide que sur `/data` ou
`/ds/ietf-datastores:operational` sinon **400 invalid-value** ) ; capability
poussée en operational. Sonde verte. **Non sondé / consigné** : annotations
`origin` réelles dans le corps ( repo de dev vide ) ; annotations omises pour
enfants dont la valeur matche le parent ( comportement sysrepo — confiance pure
).

### libyang-context — Contexte libyang & modules
**Status:** done
**Complexity:** simple
**Export:** non

`sr_acquire_context(conn)` → contexte libyang ; modules installés sous le
préfixe (`share/yang/modules/sysrepo`) ; validation des opérations contre les modules ; contexte partagé
avec la couche `encode` (même contexte que sysrepo).

### errors-atomicity — Erreurs & atomicité
**Status:** todo
**Complexity:** complex
**Export:** non

Propager les erreurs sysrepo vers le corps d'erreur RFC 8040 structuré (groupe
rfc8040-core, point structured-errors) ; garanties d'atomicité des edit-config ;
chemins d'erreur candidate vs running distingués. **Programmé** : mapping
complet des erreurs sysrepo vers les error-tags RFC 8040 ( in-use→409,
resource-denied→409, data-exists→409, data-missing→409,
operation-not-supported→405, operation-failed→412/500, malformed-message→400 ) ;
sonde.

## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-17 | Propriétaire | /ds/ : plus que 3 cas ? candidate, startup, factory-default existent ? intended possible ? | operational MUST ; running MAY ; intended **NON IMPLÉMENTABLE** ( absent de l'enum sysrepo ) ; candidate/startup supportés par sysrepo mais NON définis comme ressources RESTCONF par RFC 8527 ( programmés ) ; factory-default défini par RFC 8808 comme ressource optionnelle ( programmé ). Décision : operational+running maintenant ; le reste programmé. |
