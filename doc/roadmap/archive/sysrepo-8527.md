# sysrepo-8527 — sysrepo & RFC 8527 (NMDA datastores)

**Status:** archived
**Created:** 2026-12-16
**Archived:** 2027-01-01

Attentes issues de RFC 8527 (extensions RESTCONF pour NMDA, RFC 8342) et de
l’API sysrepo réelle. Chaque point cite la section exacte du RFC ; les choix
d’interprétation sont marqués. Voir aussi `rfc-profiles-audit` et
[doc/rfc-audit.md](../../rfc-audit.md).

> **Audit 2026-12-18 :** les progress et sondes historiques ne valent pas
> validation de conformité. La cible initiale couvrait **toutes les options RFC** ;
> l’arbitrage interactif ultérieur limite le périmètre à **tous les datastores
> gérés par sysrepo**. Les datastores RFC non gérés restent des résidus explicites
> dans `datastore-profile`, et les limites sysrepo sont distinguées des exigences
> RFC dans `datastore-profile` et `with-origin-defaults`, sans exclusion silencieuse.

## Items

### session-lifecycle — Cycle de vie session
**Status:** done
**Complexity:** complex
**Export:** non

**Fait (2026-12-31)** : extraction du claim `nc-id` (contrat `doc/jwt-profile.md`) — `rc_extract_nc_id` dans la couche `auth` (absent → 0, non-entier/négatif/overflow → token rejeté, uniform 401) ; `rc_identity_t.nc_id` propagé par `rc_router_flux_begin` à `rc_store_session_set_orig(session, sub, nc_id)`. Propagation prouvée de bout en bout par un test d'intégration (callback `sr_module_change_subscribe` DONE_ONLY lisant la session implicite : `orig_name` = `netopeer2`, chunk #0 = NCID, chunk #1 = sub). Atomicité vérifiée : test multi-modules (changement valide `enable-nacm` + interface sans le leaf `type` mandatory) — `sr_apply_changes` échoue et le changement valide n'est pas persisté (lecture fraîche : `enable-nacm` toujours `true`). Portée consignée : écritures sur `running` uniquement, pas d'`error-option`/`rollback-on-error` (NETCONF non exposé) ; candidate non exposé (voir `datastores-8527`/`datastore-profile`).

`sr_connect` → `sr_session_start(conn, datastore, &session)` → `sr_get_subtree`
/ `sr_edit_batch` / `sr_rpc_send_tree` → `sr_disconnect` ; couche `store` (voir
doc/abstractions.md) ; candidate vs running selon RFC 8342 ; atomicité des
edit-config à vérifier (RFC 6241 §7.2 et §8.5, pas une garantie implicite).
**Progress (2026-12-17)** : construction du router —
`sr_connect` + session globale RUNNING + `rc_nacm_init` ; par requête — session
opérationnelle (`RC_DS_OPERATIONAL`) démarrée puis stoppée ; lecture via `sr_get_subtree`. **Édition/RPC
câblés (2026-12-17)** : flux édition — session RUNNING démarrée par requête ;
`sr_edit_batch` ou `sr_delete_item` ; puis `sr_apply_changes` ; **toujours**
`sr_discard_changes` ; flux RPC — session OPERATIONAL démarrée ; `sr_rpc_send_tree`. Sonde
verte. **Propagation d’origine (2026-12-18, décision propriétaire)** : recherche dans
les sources sysrepo — seule exception comportementale par programme :
`netopeer2` (`modinfo.c:3872/3888`, changed-by) ; `rousette` et `sysrepo-cli`
sont des orig_name conventionnels documentés (`sysrepo.h:404-406`) SANS
exception comportementale ; `magneto2` introuvable (erreur de transcription
antérieure). Fallback sans exception : `nc_user = session->user` = nom
d’utilisateur OS du processus (`getuid()` + `sr_get_pwd()`, `sysrepo.c:755-757`)
— ni JWT sub ni nom du service. rousette ne pose RIEN non plus → même trou.
Décision propriétaire : `orig_name = "netopeer2"` + push de 2 chunks au format
netopeer (chunk #1 = NCID uint32 = 0 — aucun session NETCONF n’existe →
session-id « 0 » ; chunk #2 = JWT sub NUL-terminé) → changed-by = JWT sub ✓.
Conséquence consignée : `orig_name` propagé aux abonnés lit « netopeer2 » — la
distinction de canal (restconf vs cli vs NETCONF) est PERDUE ; les abonnés
croiront que la modification vient d’un canal NETCONF. `orig_sid` est
automatique (notre `session->sid`, écrit en tête de l’événement par
`shm_sub.c:782-843`) ; `sr_session_set_orig` (statique) sert à la reconstruction
côté abonné uniquement — non utilisable. Contrat NCID documenté dans
`doc/jwt-profile.md` (section « Propagation d’origine — contrat NCID ») : aucun
claim JWT standard ne porte un uint32 de session ; claim propriétaire `nc-id`
acté le 2026-12-27, un identifiant par session (0 si absent), partagé par les
tokens de cette session — extraction côté RESTCONF programmée, non implémentée.
**Reste** : atomicité candidate ( scope = running au départ — consigné )
; errors-atomicity ( corps structurés câblés — point structured-errors ).


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | session-lifecycle (RFC 6241 §7.2/§8.5 + RFC 8527) : quelle garantie d'atomicité sysrepo offre-t-il — faut-il documenter candidate/running et vérifier rollback-on-error ? | (Agent 2026-12-27) `rollback-on-error` est une capability conditionnelle (RFC 6241 §8.5) et NETCONF n'est pas exposé : RESTCONF n'offre pas d'`error-option`. Documenter « écritures sur running uniquement » et ne revendiquer l'atomicité de `sr_apply_changes` qu'après un test d'échec multi-modules. |
| 2026-12-27 | Propriétaire | Claim `nc-id` : un identifiant par session ou par token ? | Un identifiant par session (uint32, 0 si absent ; contrat dans `doc/jwt-profile.md`). Extraction côté serveur non implémentée. |
| 2026-12-31 | Agent | Extraction `nc-id` implémentée ? Atomicité `sr_apply_changes` prouvée ? | Oui : `rc_extract_nc_id` (absent→0, invalide→401) → `rc_identity_t.nc_id` → `rc_store_session_set_orig(..., nc_id)` ; propagation vérifiée dans un callback DONE_ONLY (orig_name/netopeer2, chunks NCID+sub). Test multi-modules : apply rejeté (mandatory manquant), changement valide non persisté. |

### datastores-8527 — Datastores RFC 8527
**Status:** done
**Complexity:** complex
**Export:** non

Ressources `{+restconf}/ds/<datastore>` où `<datastore>` = identityref dérivé de
l'identité `datastore` (ietf-datastores, forme namespace-qualifiée obligatoire,
encodage RFC 7951 §6.8) ; **operational MUST** ; running/intended MAY, et les autres datastores MAY ;
la cible exhaustive doit les inventorier et les traiter, pas les omettre sur la
base de la décision historique « operational uniquement ». **YANG actions
uniquement en operational**, avec le nœud action présent dans operational
(RFC 8342 §6.2). Pour les datastores en lecture seule **par nature** (ex.
intended), une modification doit produire **405 Method Not Allowed** +
`operation-not-supported` (RFC 8527 §3.2), pas pour toute ressource read-only.
Les datastores de configuration dynamiques sont exclus des opérations génériques
de §3.2 et exigent une revue propre de leurs opérations. Détection NMDA via HEAD/GET
sur `{+restconf}/ds/ietf-datastores:operational` ; découverte via YANG library
(ietf-yang-library ≥ 2019-01-04, RFC 8525). **Câblé (2026-12-17)** : flux
lecture — `/ds/ietf-datastores:operational` et `/ds/ietf-datastores:running` lus
via `sr_get_subtree` ( intended → 404 dans l’état actuel, limite backend à
documenter et non conclusion RFC, voir ci-dessous ) ;
flux édition — `/ds/ietf-datastores:running` édité ;
`/ds/ietf-datastores:operational` en édition → **405 operation-not-supported** ;
**écart d’URI :** un POST RPC ne doit pas être routé sur `/ds/ietf-datastores:operational` ;
RFC 8040 §3.6/§4.4.2 utilise `/operations/<operation>`, tandis que RFC 8527
§3.1 réserve les actions YANG à operational. Voir `operation-uri`. Sonde verte.
**Revue
/ds/ (2026-12-17, décision propriétaire)** :

- **operational** ( identity `operational`, dérivée de `datastore` ) — **MUST** ( RFC 8527
  §3.1 ) ; câblé.
- **running** ( identity `running`, dérivée de `datastore` ) — **MAY** ( RFC 8527 §3.1
  ) ; câblé.
- **intended** (identity `intended`, dérivée de `datastore`) — ressource MAY
  selon RFC 8527 §3.1, mais absente de l’enum sysrepo relu (`SR_DS_*` = STARTUP,
  RUNNING, CANDIDATE, OPERATIONAL, FACTORY_DEFAULT). C’est une limite backend,
  pas une interdiction RFC ; à réévaluer avec le profil `datastore-profile`.
- **candidate** (identity `candidate`, dérivée de `datastore`) — datastore
  décrit par RFC 8342 §5.1.2 et identité définie dans le module YANG §7 ;
  sysrepo supporte le datastore. RFC 8527 §3.1 permet d’autres ressources de
  datastore ; l’exposition doit être couverte par la cible exhaustive, pas
  présentée comme une absence de définition RFC.
- **startup** (identity `startup`, dérivée de `datastore`) — datastore décrit
  par RFC 8342 §5.1.1 et identité définie dans le module YANG §7 ; sysrepo
  supporte le datastore. Même règle : point `datastore-profile`, pas affirmation
  qu’il est « non défini » par RFC 8527.
- **factory-default** (identity `factory-default`, dérivée de `datastore`) —
  datastore **optionnel** défini par RFC 8808 §3, avec l’identité YANG en §4 :
  en lecture seule, contenu persistant, inclusion dans la YANG library si
  supporté. L’URI suit le gabarit `/ds/...` de RFC 8527 §3.1. Le RPC
  `factory-reset`, également optionnel dans RFC 8808 §3, doit être couvert par
  `datastore-profile` dans la cible exhaustive, pas écarté silencieusement.

**Fait (2026-12-31)** : tous les datastores sysrepo exposés sous `/ds/` — `operational` (MUST), `running`, `candidate`, `startup` (lecture + écriture via `rc_router_flux_ds`/`rc_router_flux_write_ds`, sessions `rc_store_session_start` sur l'enum `RC_DS_*`) et `factory-default` (identité `ietf-factory-default:factory-default`, RFC 8808 §4 ; lecture seule : écriture → 405 `operation-not-supported`, RFC 8527 §3.2). `intended` reste 404 (absent de l'énum sysrepo — résidu backend documenté) ; `system` (RFC 10016) non exposé, résidu. RPC `factory-reset` non branché (résidu `datastore-profile`). Tests routeur de bout en bout (JWT recovery user, `rc_router_handle`) : PUT/GET candidate + startup avec isolation entre datastores, 405 factory-default, 404 intended, rejet sysrepo direct sur factory-default.

**Décision propriétaire (2026-12-17)** : operational + running maintenant ;
candidate/startup/factory-default à évaluer. **Arbitrage interactif du
2026-12-18 :** le périmètre retenu est **tous les datastores gérés par sysrepo**.
Intended est absent de l’énum sysrepo relue : c’est une limite backend à
documenter, pas une interdiction RFC. Les datastores définis par les RFC mais
absents de sysrepo (`intended`, `system`, et tout autre cas non géré) restent
inventoriés comme écarts résiduels ; ils ne sont pas présentés comme couverts
par cette décision de périmètre.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | datastores-8527 (RFC 8527 §3.1/§3.2 + RFC 8342 §5) : quels datastores exposer — operational MUST, running MAY, candidate/startup/factory-default — et comment traiter intended (absent de sysrepo) ? | (Agent 2026-12-27) Périmètre acté le 2026-12-18 : operational (MUST, RFC 8527 §3.1), running, candidate, startup, factory-default (RFC 8808 §3, lecture seule : 405 `operation-not-supported`, RFC 8527 §3.2). `intended` : non implémenté, donc 404, consigné comme résidu backend. |

### with-defaults-operational — with-defaults sur operational
**Status:** done
**Complexity:** complex
**Export:** non

Optionnel dans RFC 8527, mais inclus dans la cible exhaustive ; capability
`urn:ietf:params:restconf:capability:with-operational-defaults:1.0`.
RFC 8527 §3.2.1 distingue cette sémantique du basic-mode générique de RFC 8040
§4.8.9 : sans paramètre ou avec `explicit`/`report-all`/`report-all-tagged`,
retourner les valeurs operational « in use » ; `trim` exclut les valeurs
égales au défaut ; valeur non supportée → **400** + `invalid-value`. Le RFC
permet de ne pas supporter toutes les valeurs operational ; la cible exhaustive
doit donc les couvrir ou bloquer explicitement ce choix, sans présenter cette
liberté du RFC comme une implémentation complète. **Câblé (2026-12-17)** : le param `with-defaults` est honoré sur le flux
lecture et la capability operational est poussée. **Audit :** ne pas dire
« applique identiquement » : la sémantique operational est spécifique
(RFC 8527 §3.2.1). Le rendu 200 avec données opérationnelles réelles n’est pas
vérifié ; le point reste `in_progress`.

**Implémenté :** le rendu 200 avec données opérationnelles réelles est
vérifié (`test/test_with_defaults_operational.c`, 1 test, push
`rc_store_push_oper` de `ietf-restconf-monitoring:streams` — feuille
`replay-support` `config false`, défaut `false` — lu via
`/ds/ietf-datastores:operational`). Découverte : le printer libyang ne
synthétise pas les défauts implicites absents de l'arbre (il ne
renvoie que les nœuds `LYD_DEFAULT`), et sysrepo ne les matérialise
pas — `report-all`/`report-all-tagged` sur un conteneur ne renvoyait
donc rien. Correctif : `rc_encode_materialize_defaults()` (nouveau,
`lyd_new_implicit_tree`) appelé depuis `rc_router_flux_read` quand
les flags effectifs sont `WD_ALL`/`WD_ALL_TAG`
(`rc_encode_wd_is_report_all`, prédicat encode pour garder les
constantes libyang hors routeur) ; `materialize_leaf_default`
inchangé pour les cibles feuille. Vérifié : sans paramètre /
`explicit` / `trim` masquent le défaut implicite ; `report-all`
renvoie `replay-support: false` sans annotation ; `report-all-tagged`
renvoie l'annotation `ietf-netconf-with-defaults:default: true` ;
`explicit` garde une valeur explicite égale au défaut, `trim` la
supprime ; `with-defaults=bogus` → 400 `invalid-value`. Gates :
build OK, ctest 161 tests, complexity 0 warning, format-check PASS,
gcc16-analyze OK.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | with-defaults-operational (RFC 8527 §3.2.1) : quelle sémantique operational retenir — report-all/trim/explicit/report-all-tagged — et faut-il annoncer la capability ? | (Agent 2026-12-27) RFC 8527 §3.2.1 : sans paramètre, `explicit`, `report-all`, `report-all-tagged` → valeurs « in use » (`tagged` ajoute l'attribut `default`, RFC 8040 §5.3) ; `trim` exclut les valeurs égales au défaut ; valeur non supportée → 400 `invalid-value`. Annoncer `with-operational-defaults:1.0` seulement après test des quatre valeurs. |

### with-origin — with-origin
**Status:** done
**Complexity:** complex
**Export:** non

Optionnel dans RFC 8527, mais inclus dans la cible exhaustive ; capability
`urn:ietf:params:restconf:capability:with-origin:1.0`.
RFC 8527 §3.2.2 : `with-origin` est valide sur
`{+restconf}/ds/ietf-datastores:operational` ou sur un datastore **dont
l’identité de `<datastore>` dans `/ds/<datastore>`** dérive de operational ; oute autre cible `/ds` doit retourner **400 `invalid-value`**. La règle ne
s’applique pas à `/data` en soi : ne pas déduire qu’une identité dérivée rend
`/data` valide. Les annotations `origin` sont définies par RFC 8342 §5.3.4 et
§7 : elles concernent les configuration data nodes, hors non-presence containers ;
l’omission hérite du parent, et l’origin doit être spécifiée pour les top-level
configuration data nodes. `default` n’est utilisé que sans autre source et
`unknown` est recommandé si la source ne peut pas être déterminée avec exactitude.
**Implémenté (2026-12-27, HEAD `with-origin`) :** correction §3.2.2 —
`with-origin` accepté uniquement sur le flux `RC_FLUX_DS_OPERATIONAL`
(prédicat exporté `rc_router_with_origin_allowed()` dans `router.h`,
testé `test_query.c:with_origin_only_operational_ds`) ; `/data` et les
autres flux → 400 `invalid-value` (avant : `/data` accepté à tort).
Vérification sur données push réelles (probe scratch, non commité, via
`rc_store_push_oper` + `rc_store_get_data(..., RC_OPER_WITH_ORIGIN)` sur
`ietf-interfaces:interfaces`/`oper-status`) : annotation top-level
`"@":{"ietf-origin:origin":"ietf-origin:unknown"}`, enfants hérités
(omis) ; sans flag : aucune annotation. `SR_OPER_WITH_ORIGIN` (0x10) =
`RC_OPER_WITH_ORIGIN` déjà câblé. Gates : build OK, 129/129 tests,
complexity 0 warning, format-check PASS.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | with-origin (RFC 8527 §3.2.2 + RFC 8342 §5.3.4/§7) : comment vérifier le flag sysrepo et les annotations origin réelles — omission hérite du parent, top-level requis ? | (Agent 2026-12-27) Oui : `origin` peut être omis s'il est celui du parent et doit être présent sur les nœuds de configuration top-level (RFC 8342 §5.3.4 ; RFC 8527 §3.2.2). Sur `/data` : 400 `invalid-value`. Vérifier `SR_OPER_WITH_ORIGIN` par un test sur des données push réelles avant `done`. |

### libyang-context — Contexte libyang & modules
**Status:** done
**Complexity:** simple
**Export:** non

`sr_acquire_context(conn)` → contexte libyang ; modules installés sous le
préfixe (`share/yang/modules/sysrepo`) ; validation des opérations contre les modules ; contexte partagé
avec la couche `encode` (même contexte que sysrepo).

### errors-atomicity — Erreurs & atomicité
**Status:** done
**Complexity:** complex
**Export:** non

Propager les erreurs sysrepo vers le corps d’erreur RFC 8040 structuré
(`structured-errors`) et reprendre la table complète RFC 8040 §7, y compris
`access-denied`→401/403, `lock-denied`→409, `partial-operation`→500 et les
alternatives `operation-not-supported`→405/501. **Atomicité :** ne pas affirmer
« tout ou rien » sans garantie sysrepo ; RFC 6241 §7.2 définit `error-option`
et §8.5 rend `rollback-on-error` conditionnel à une capability. Documenter le
comportement réel en cas d’erreur et distinguer candidate/running. **Programmé** :
mapping complet des erreurs sysrepo et vérification du rollback ; sonde.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | errors-atomicity (RFC 6241 §7.2/§8.5 + RFC 8040 §7) : quel mapping complet sysrepo→corps structuré faut-il retenir et quelle garantie de rollback existe-t-il ? | (Agent 2026-12-27) Table RFC 8040 §7 : `EXISTS` → 409 `resource-denied` sur POST (§4.4.1) ; `UNAUTHORIZED` → 403 `access-denied` ; `LOCKED` → 409 `lock-denied` ; `VALIDATION_FAILED`/`INVAL_ARG` → 400 `invalid-value` ; `UNSUPPORTED` → 501 `operation-not-supported` ; `NOT_FOUND` → 404 `invalid-value` ; autres internes → 500 `operation-failed`. Rollback : non garanti tant que non testé. |
## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-17 | Propriétaire | /ds/ : plus que 3 cas ? candidate, startup, factory-default existent ? intended possible ? | **Arbitrage interactif du 2026-12-18 :** operational est MUST, running/intended sont MAY, et RFC 8527 §3.1 permet d’autres ressources. Le périmètre retenu est tous les datastores gérés par sysrepo. intended est absent de l’enum sysrepo relu (limite backend) ; intended/system et les autres datastores RFC non gérés restent des résidus explicites dans `datastore-profile`. |
| 2026-12-18 | Propriétaire | orig_name : « restconf » (canal préservé, identité perdue) ou « netopeer2 » (identité propagée, canal perdu) ? | **netopeer2** (décision propriétaire) : seule exception comportementale de sysrepo (`modinfo.c:3872/3888`) ; push 2 chunks [NCID=0, JWT sub] ; changed-by = JWT sub ; distinction de canal perdue — consignée. |
