# rfc8040-core — RFC 8040 cœur (transport, routage, erreurs)

**Status:** archived
**Created:** 2026-12-16
**Archived:** 2027-01-01

Attentes issues de RFC 8040 (lu directement — ne pas réinventer). Transport :
h2c uniquement dans le processus, TLS terminé par le proxy ; ce choix est à
qualifier au regard de RFC 8040 §2.1. Chaque point cite la section exacte du
RFC ; les choix d’interprétation sont explicitement marqués.

**Qualification h2c + proxy (2026-12-31, interprétation de l’agent) :** RFC 8040
§2.1 interdit RESTCONF sur HTTP sans TLS. La conformité ne peut se revendiquer
que pour l’ensemble proxy + processus. Conditions de déploiement : le proxy
assure TLS et le certificat X.509 (§2.1, §2.2) ; le lien proxy→serveur est
limité à un socket unix ou au loopback (vérifier ce que `--bind` autorise) ;
aucun client n’atteint h2c directement. Le processus seul n’est pas conforme.

> **Audit 2026-12-18 :** les progress historiques ci-dessous ne valent pas
> validation de conformité. La cible demandée couvre **toutes les options RFC**,
> y compris celles marquées OPTIONAL/MAY ; une absence reste un point ouvert ou
> bloqué, pas une exemption. Les arbitrages interactifs du 2026-12-18 sont des
> dérogations ou périmètres explicites, pas des implémentations RFC. Les corrections
> et les étapes intermédiaires sont
> dans `rfc8040-audit`, `rfc8040-completeness` et
> [doc/rfc-audit.md](../../rfc-audit.md). En cas de contradiction, les références
> RFC, les errata et ces groupes d’audit priment.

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

`GET /.well-known/host-meta` → relation `restconf` **exactement une**
(RFC 8040 §3.1, RFC 6415 et best practice RFC 7320) ; la ressource API est
décrite en §3.3. **Implémenté
(2026-12-17)** : `GET /.well-known/host-meta` → 200 `application/xrd+xml` ( une
relation `restconf`, tolérant la query ) ; `GET /restconf` → 200 corps §3.3 ( JSON
`{"ietf-restconf:restconf": {"data": {}, "operations": {}, "yang-library-version": "<rev>"}}`
et XML équivalent ) ; sélection sortie via `Accept` ( rien d'accepté → **406** ;
défaut JSON ) ; query : appliquer la matrice §4.8 — `depth` et `fields` sont
autorisés sur API si supportés, les autres paramètres selon leur ressource ;
révision du module = révision de
`ietf-yang-library` implémentée ( `ly_ctx_get_module_implemented`, défaut sysrepo : 2019-01-04 ) ; ressource API protégée par JWT (voir la décision du 2026-12-27 ci-dessous). **Audit :** ce
choix doit être justifié ressource par ressource (RFC 8040 §2.5 et RFC 8341
§3.2.3) ; il n’est pas une exemption RFC automatique. La feuille de version
ne prouve pas la découverte YANG library NMDA (RFC 8527 §2) ni la bibliothèque
complète des modules/submodules (RFC 8040 §10) ; voir `yang-library-rfc8040` et
`schema-resource` pour la récupération optionnelle des schemas (§3.7).
Gates verts ; sonde verte.

**Décision propriétaire (2026-12-27)** : `/.well-known/host-meta` reste public ;
`/restconf` et ses sous-ressources sont protégés par JWT. Sans token, répondre
401 avec `WWW-Authenticate: Bearer` sans `error`. Cela couvre notamment
`operations` et `yang-library-version`. La ressource API elle-même n’est pas une
règle de données NACM ; ses ressources de données le sont selon leurs règles.
Au moment de la décision, `/restconf` était servi sans authentification.

**Implémenté (2026-12-27)** : `/restconf` servi APRÈS validation JWT — motif
partagé `rc_router_auth_only` ( pas de session, identité jetée — metadata
statique ) ; challenge posé partout : sans token → `WWW-Authenticate: Bearer`
sans `error` ; token présent mais invalide → `error="invalid_token"` ( profil
JWT règle 7 / RFC 6750 §3.1 ) ; `/.well-known/host-meta` et OPTIONS restent
publics ; sous-ressources déjà protégées via `rc_router_flux_begin` ( même
motif ). Sonde verte ( serveur réel, h2c ) : `/restconf` sans token → 401 +
challenge sans `error` ; token invalide → 401 + `error="invalid_token"` ;
token valide → 200 corps §3.3 ; `/.well-known/host-meta` sans token → 200 ;
`/restconf/data` sans token → 401 ; OPTIONS → 204 public. Gates verts.
RFC 8040 §2.5 impose l’authentification des ressources protégées ; RFC 8341
§3.2.3 mappe HEAD/GET vers `read` et OPTIONS vers `none`.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Propriétaire | Quelles ressources API sont protégées — découverte racine et ressource API comprises — et faut-il appliquer NACM à ces ressources ? | (2026-12-27, propriétaire) `/.well-known/host-meta` public, `/restconf` protégé par JWT (option c ; RFC 8040 §2.5, §3.1, §3.3). Sans token : 401 + `WWW-Authenticate: Bearer` (RFC 6750 §3.1). Interprétation de l'agent : la protection couvre les sous-ressources de l'API (`operations`, `yang-library-version`), sans règle NACM de données sur la ressource API. Implémenté le 2026-12-27. |

### media-types-encoding — Médias & encodage
**Status:** done
**Complexity:** complex
**Export:** non

`application/yang-data+json` et `application/yang-data+xml` (§3.2, §11.3) ;
**MUST** supporter au moins un format XML ou JSON, **MAY** supporter les deux
(RFC 8040 §5.2) ; `Content-Type` requis si body ;
`Accept` géré → **406** si rien d'accepté ; **415** si input non supporté (§5.2).
Sans `Accept`, avec un corps de requête, le format d’input **SHOULD** être utilisé
ou le serveur **MAY** choisir ; sans input, le défaut est la préférence serveur
(§5.2). **UN chemin d'encodage** via la
couche `encode` (libyang : `lyd_print_mem` sortie, `lyd_parse_data` entrée) —
aucune duplication JSON/XML ailleurs.

**Implémenté (2026-12-27)** : sélection sortie câblée pour GET ( `Accept`
géré, rien d'accepté → **406 uniforme**, défaut JSON ) et pour le flux RPC
( trou trouvé cette passe — `rc_router_rpc_flux` ignorait `Accept` et posait
toujours le format d'input ; extraction d'un helper
`rc_router_rpc_select_output` pour rester sous CCN 10 ; défaut = format d'input
quand `Accept` absent — SHOULD consigné ; échec → **406** ) ; sélection
entrée câblée au routeur sur
les flux avec corps ( édition + RPC ) — **415 uniforme** si Content-Type non
supporté ; corps vide → **400 invalid-value** ; parse → **400 invalid-value**
si arbre invalide. Sonde verte ( serveur réel, h2c ) : RPC + `Accept: text/html`
→ **406** ; RPC sans `Accept` → sélection passe → **405 pose en JSON** ; RPC +
`Accept: application/yang-data+xml` → sélection passe → **405 pose en XML** ;
lecture + `Accept: text/html` → **406**. Format de sortie réel posé APRÈS
exécution — NON SONDÉ ( seul RPC installé = `factory-reset`, destructif ).

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | media-types-encoding (RFC 8040 §3.2/§5.2/§11.3) : quelle politique de sélection d'input/output faut-il retenir — Accept géré, 406 si rien d'accepté, 415 si input non supporté, défaut JSON — et faut-il annoncer application/yang-data+json ET +xml comme MUST ? | (Agent 2026-12-27) Supporter JSON et XML ; la RFC n'en exige qu'un (RFC 8040 §5.2, MUST un, MAY deux). 406 si aucun format de `Accept` n'est supporté, 415 si l'input ne l'est pas, `Content-Type` requis avec corps (§5.2). Sans `Accept` : format de l'input (SHOULD) ; sans input : préférence serveur, JSON (§5.2). |

### plain-patch — Plain patch (yang-data+xml|json)
**Status:** done
**Complexity:** complex
**Export:** non

§4.6 : **MUST** supporter plain patch ; autres media types MAY ; découverte via
OPTIONS `Accept-Patch` (§4.1 **MUST** retourné) ; corps **MUST être
yang-data+xml|json** fusionné ; cible ne DOIT PAS être créée ; succès → **200 si
corps, sinon 204** ; non autorisé → **403 SHOULD / MAY 404 invalid-value** ;
leaf-list PATCH → **MUST NOT changer la valeur** ; list PATCH → clés corps
**MUST égaler** celles de l'URI ; le plain patch ne doit **pas supprimer
d’enfant** (§4.6.1). **Implémenté (2026-12-28)** : OPTIONS pose
`accept-patch: application/yang-data+json, application/yang-data+xml` ( §4.1
MUST ) ; flux PATCH câblé via le flux édition existant ( fusion — sysrepo
applique la fusion en interne ) ; lecture préalable câblée : cible introuvable →
**404 invalid-value** ( remplace `unknown-element` — Q&A Agent 2026-12-27 ) ;
autre erreur → laisser apply décider ; navigation corps→cible via
`rc_encode_find_target` ( haut-niveau du corps ≠ cible — conteneur racine ) →
échec → **400 invalid-value** ; comparaison corps/URI via
`rc_encode_patch_compatible` : leaf-list → même valeur → 204, autre valeur →
**400 invalid-value** ; liste → clés corps = clés de l'URI, sinon **400
invalid-value** (§4.6.1) ; conteneur/feuille → autorisé ; statut succès **204**
( pas de corps — politique conservée, Q&A 2026-12-27 ). Sonde verte ( serveur
réel, h2c, repo de dev ) : fusion identique sur instance leaf-list → **204** ;
valeur différente → **400 invalid-value** + GET confirme aucun changement ;
DELETE nettoie l'instance de sonde ; rule-list inutilisable pour la sonde liste
( sous `nacm:default-deny-all` — comportement correct de sysrepo, consigné ) ;
aucun module installé offre une liste ordered-by user adressable hors
default-deny ( schema-comparison interne, tls-common/yang-patch non installés )
→ sonde liste non réalisable localement, consignée. Statut 200 si corps envoyé :
politique actuelle toujours 204 ( pas de corps de réponse ) — consigné.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | plain-patch (RFC 8040 §4.6/§4.6.1) : statut succès 200 si corps sinon 204 — faut-il émettre un corps sur PATCH réussi ? Et faut-il corriger le couple 404 unknown-element / 405 operation-not-supported consignés comme interprétations ? | (Agent 2026-12-27) 204 sans corps est conforme (RFC 8040 §4.6). Cible absente : ne pas créer (§4.6), répondre 404 `invalid-value` comme GET (§4.3), remplacer `unknown-element`. Leaf-list : la valeur ne doit pas changer (§4.6.1) : même valeur → 204, autre valeur → 400 `invalid-value` (choix local). Liste : clés du corps = clés de l'URI, sinon 400 (§4.6.1). |

### methods-routing — Méthodes & routage
**Status:** done
**Complexity:** complex
**Export:** non

OPTIONS / HEAD / GET / POST / PUT / PATCH / DELETE (§4) ; correspondance
CRUD↔NETCONF : HEAD/GET→`<get>`/`<get-config>` ; POST→`<edit-config>` create **ou** invocation d'opération
; PUT→`<copy-config>` (datastore) **ou** `<edit-config>` create/replace (data) ; PATCH→`<edit-config>`
selon contenu ; DELETE→`<edit-config>` delete. Le routeur orchestre les interfaces
`auth`/`nacm`/`store`/`encode` ; il n’est pas une couche sans dépendances.
**Progress (2026-12-17)** : couche `router` câblée ; flux HEAD/GET complet (
split path/query → parsing query → auth → session → traduction URI→chemin →
sélection sortie → lecture → print → **200** ; HEAD garde les en-têtes ) ; flux
édition câblé ( POST/PUT/PATCH/DELETE sur `/data` et `/ds/<datastore>` ; query
non vide → **400** dans l’état actuel — la matrice `query-matrix` doit distinguer
les paramètres autorisés ; prepare → apply → statuts ) ; **écart d’URI :** le flux
RPC actuel sur `/ds/ietf-datastores:operational` n’est pas l’URI des RPC
RFC 8040 §3.6/§4.4.2 (`/operations/<operation>`) ; voir `operation-uri` ;
OPTIONS étendu ( `Allow: GET, HEAD, OPTIONS, POST, PUT, PATCH, DELETE` +
**Accept-Patch annoncé** — yang-data+json|xml, point plain-patch ). Sonde verte.
insert/point et fields sont faits (points `insert-point`, `fields-param`).
**Reste** : matrice complète (`query-matrix`) et URI des RPC (`operation-uri`).

**Fait (2026-12-28).** Matrice méthode × query (§4.8.5/§4.8.6) extraite en
`rc_router_edit_query_allowed` (exportée, `router.h`) : insert/point
acceptés sur POST/PUT uniquement, toute query non vide sur PATCH/DELETE →
-1 (400 `invalid-value` en amont), tout autre paramètre rejeté sur toutes
les méthodes, règles croisées before/after ↔ point. `rc_router_mutation_data_query`
l'appelle ; les écarts restants (URI RPC `/operations/` → `operation-uri`,
matrice query complète → `query-matrix`) sont des points séparés.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | methods-routing (RFC 8040 §4) : quelle matrice CRUD↔NETCONF faut-il retenir et comment traiter la query sur édition (aujourd'hui 400 global) — insert/point et fields restent des points séparés ? | (Agent 2026-12-27) Matrice RFC 8040 §4 : OPTIONS (§4.1), HEAD (§4.2), GET (§4.3), POST create/RPC (§4.4), PUT create/replace (§4.5), PATCH merge (§4.6), DELETE (§4.7). Remplacer le 400 global : accepter `insert`/`point` sur POST datastore/data et PUT data (§4.8.5, §4.8.6), 400 `invalid-value` pour tout autre paramètre (§4.8). Oui, points séparés. |

### content-param — Paramètre content
**Status:** done
**Complexity:** complex
**Export:** non

§4.8.1 : `content` contrôle comment les nœuds descendants sont traités dans la
réponse ; valeurs **config | nonconfig | all** (défaut **all**) ; GET/HEAD sur
datastore + data selon la matrice §4.8 et §4.2 ; sinon **400 invalid-value** ;
**MUST être supporté**.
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
**1..65535** ou **« unbounded »** (défaut) ; GET/HEAD sur
API/datastore/data selon §4.8.2 et §4.2 ; sinon **400 invalid-value** ; capability
`urn:ietf:params:restconf:capability:depth:1.0` listée ( déjà poussée ).
**Implémenté (2026-12-17)** : borne levée à **1..65535** ( `rc_router_parse_depth`,
« unbounded » → -1 transmis tel quel à sysrepo ) ; capability déjà poussée.
Sonde verte.

### fields-param — Paramètre fields
**Status:** done
**Complexity:** complex
**Export:** non

§4.8.3 : `fields` identifie les nœuds à récupérer ; grammaire
`path "(" fields-expr ")" / path ";" fields-expr / path` ;
`path = api-identifier [ "/" path ]` ; GET/HEAD sur API/datastore/data selon
§4.8.3 et §4.2 ; sinon **400 invalid-value** ; capability `urn:ietf:params:restconf:capability:fields:1.0`.
**Implémenté (2026-12-18)** : parser maison ( descente récursive, bornes
512/16/32/64 ) dans `src/encode.c` — `rc_encode_fields_validate` ( validation
seule ) et `rc_encode_prune_fields` ( élagage par sibling du corps sysrepo :
shell dup du nœud haut-niveau + copie récursive ou chemins sélectionnés ;
clés de liste exclues des chemins car déjà dans le shell ; correspondance par
module de définition + nom ). Câblé dans le routeur ( flux_read + api_resource ) ;
capability poussée. Sonde verte ( grammar + pruning, y compris DEUX instances
de liste ) ; format/complexity/cppcheck/clang-tidy verts.

### insert-point — Paramètres insert & point
**Status:** done
**Complexity:** complex
**Export:** non

§4.8.5 / §4.8.6 : `insert` ( first | last | before | after ) et `point`
(chemin de l’instance d’insertion) ; POST datastore/data et PUT data,
uniquement si la liste/leaf-list est **ordered-by user**. Le serveur **MUST
supporter** ces paramètres, mais ils ne sont pas obligatoires dans chaque
requête. `before`/`after` exigent `point` ; `point` sans `insert=before|after`
provoque **400** (§4.8.6). Par défaut, `insert=last` pour une création, mais
EID 6277 précise que pour un PUT sur une ressource existante le remplacement
conserve la position sauf `insert` explicite. Ce ne sont pas des paramètres de
notification. **Décision propriétaire (2026-12-17)** :
implémenter maintenant. **Programmé** : câbler `sr_move_item` ( before/after
requis ) ; statuts ; sonde.

**Constat et décision (2026-12-27).** Sysrepo peut déplacer l’instance pendant
un PUT replace sans `yang:insert` explicite : `EDIT_APPLY_REPLACE_R` conduit à
`INSERT_FIRST` si aucun ancrage n’est stagé, ce qui contredit l’erratum EID
6277. Le propriétaire retient l’option (b) : pour un PUT sur une instance
existante sans `insert`, stager `yang:insert=after` avec le prédécesseur actuel
comme ancre, ou `first` si la cible est en tête. L’ancre de liste utilise
`yang:key`; celle d’une leaf-list utilise `yang:value` (RFC 7950 §§7.8.6,
7.7.9).

Constat relus ( `build-ext/src/sysrepo/src/edit_diff.c` ) :

- `sr_edit_apply_replace` pose `*flags_r |= EDIT_APPLY_REPLACE_R` en fin de
  fonction ( ligne ~1760 ) — propagation aux enfants.
- À l’apply d’un enfant user-ordered, `sr_edit_find` ( ligne ~933 ) voit le
  flag et, sans `userord_anchor` ( pas de `yang:insert` stagé ), déduit le
  déplacement depuis l’ordre de l’édition : précédent dans l’édition = NULL
  → `insert = INSERT_FIRST`.
- `sr_edit_userord_is_moved(match, INSERT_FIRST, NULL)` : si le match n’est
  pas le premier, `sibling` ( précédent dans les données ) est non-NULL ;
  `lyd_compare_single(sibling, NULL, 0)` retourne `LY_ENOT` ( non-zéro ) ;
  `!LY_ENOT` = 0 → pas de `return 0` → **return 1 → déplacé**.
- Conséquence : pour PUT modification sur une instance qui n’est pas la
  première, sysrepo **déplace l’instance en premier** même sans `insert`
  explicite — contre EID 6277 ( PUT sur ressource existante = remplacement
  SANS altérer la position sauf `insert` explicite ).
- netopeer2 ne rencontre pas ce cas : il n’implémente pas insert/point du tout
  ( serveur NETCONF ; grep vide sur `sr_move_item` ).

Références :

- RFC 8040 §4.8.5 ( insert — défaut last SAUF PUT + cible existante ) ;
  §4.8.6 ( point — même applicabilité ; before/after exigent point ) ;
  §4.4.1 ( POST — corps = enfant à créer ; succès 201 + Location ) ;
  §4.5 ( PUT — créer ou remplacer ; clés MUST être identiques à l’URI ) ;
  Appendix B.3.4 / B.3.5 ( exemples insert=first et point ).
- Erratum 6277 ( Verified/Technical, Kent Watsen → Rob Wilton ) : défaut
  « last » SAUF PUT + cible déjà existante → défaut = remplacer SANS altérer
  la position dans la liste/leaf-list ordered-by user. Erratum 6271 ( Rejected,
  remplacé par 6277 ) : insert/point seulement pour entrées NON EXISTANTES —
  REJETÉ.
- sysrepo : `build-ext/src/sysrepo/src/edit_diff.c` lignes 99–180 ( `sr_edit_op` — lit
  `yang:insert` + anchor meta ; BEFORE/AFTER sans anchor → VALIDATION_FAILED ),
  lignes 719–760 ( `sr_edit_userord_is_moved` — INSERT_DEFAULT jamais déplacé ;
  FIRST/AFTER vérifient le précédent ; LAST/BEFORE vérifient le suivant ),
  lignes 877–960 ( `sr_edit_find` — déduction depuis l’édition sous
  EDIT_APPLY_REPLACE_R ), lignes 1590–1646 ( `sr_edit_apply_move` +
  `sr_edit_created_subtree_apply_move` ), lignes 1740–1760 ( pose du flag ),
  lignes 4385–4470 ( `sr_edit_batch` — haut-niveau MUST avoir AUCUN data
  parent ; dup récursive préserve les metas ; opération posée sur le haut-niveau
  seulement ),
  lignes 3161–3330 ( `sr_edit_add` — pose l’opération sur le nœud ET met à jour
  les descendants via `sr_edit_add_update_op` ; staging yang:insert + anchor ).
- libyang : `lyd_compare_single` retourne `LY_ENOT` si l’un est NULL et l’autre
  non ( `build-ext/src/libyang/src/tree_data.c` ligne ~1924 ).

Plan d’implémentation : accepter `insert`/`point` uniquement pour POST
datastore/data et PUT data sur des listes/leaf-lists `ordered-by user` ; rejeter
les autres combinaisons par 400 `invalid-value`. Pour PUT d’une instance
existante sans `insert`, lire son ordre courant et ajouter l’ancre de
préservation. Sonder une modification concurrente entre cette lecture et
`sr_apply_changes` et définir le traitement si la position a changé. POST et
PUT sur création gardent le comportement `last` par défaut.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Propriétaire | Comment implémenter PUT modification SANS `insert` explicite sachant que sysrepo déduit un déplacement sous EDIT_APPLY_REPLACE_R ? | (2026-12-27, propriétaire) Option (b) : PUT sur une entrée existante sans `insert` → stager `yang:insert=after` avec le prédécesseur actuel comme ancre, ou `first` si elle est en tête (`yang:key` pour une liste, `yang:value` pour une leaf-list ; RFC 7950 §7.8.6, §7.7.9). Conserve la position (RFC 8040 §4.8.5, EID 6277). Sonder une modification concurrente par un autre client sysrepo entre lecture et application. |

**Implémenté.** `rc_router_mutation` parse `insert`/`point` via
`rc_router_parse_mutation_query` (POST/PUT data uniquement ; query sur
PATCH/DELETE ou opérationel → 400 ; point sans before/after, ou
before/after sans point → 400). `rc_router_edit_flux` stage les metas
`yang:insert` + ancre sur la racine du corps avant apply
(`rc_encode_stage_insert`), par lecture du parent via
`rc_router_read_parent_node` ; PUT existant sans query → prédécesseur
actuel (EID 6277). Une sonde relit l’ancre juste avant apply et
renvoie 409 `resource-denied` si elle a bougé. Corps imbriqué :
`rc_encode_re_root` avant `sr_edit_batch` (chaîne parent fraîche,
metas conservées). L’ancre multi-clés `[k='v'][k2='v2']` est acceptée
par `ly_path_check_predicate` (boucle do-while sur `[`) — format
vérifié dans `build-ext/src/libyang/src/path.c`.

**Amélioration proposée (2026-12-31) :** la relecture avant apply laisse une
fenêtre de concurrence. Sonder `sr_lock` sur le module (running) autour de la
lecture et de l’application ; verrou indisponible → erreur `lock-denied`.

### location-header — En-tête Location sur création
**Status:** done
**Complexity:** simple
**Export:** non

§4.4.1 et §5.1 : succès POST de création → **201 Created**, corps vide et
**Location MUST** identifiant la ressource enfant créée. La cible POST étant le
parent, le chemin de la requête ne suffit pas : il faut construire l’URI de
l’enfant. **Implémenté (2026-12-29)** : `rc_encode_child_segment` construit le
segment de l’enfant (§3.5.3 — [module:]nom[=clé1,clé2] liste /
[module:]nom=valeur leaf-list / [module:]nom sinon ; bytes hors unreserved
percent-encodés ; préfixe module iff module enfant ≠ parent ou parent vide) ;
`rc_router_edit_post_prepare` construit `Location` = raw_path + "/" + segment
(référence relative, RFC 9110 §10.2.2) ; lecture préalable de l’enfant — arbre
non vide → **409 resource-denied** ; sinon 201 + Location.
**Sonde (2026-12-29, serveur réel + keyring jetable)** :
POST /restconf/data corps `{"ietf-interfaces:interfaces": {}}` → **201** +
`location: /restconf/data/ietf-interfaces:interfaces` ; re-POST → **409**
`resource-denied` ; GET → 200 ; POST corps nested vide
`{"ietf-network-instance:network-instances": {}}` → **201** + Location.
Gates verts (build, format, format-check, complexity, ctest, cppcheck,
clang-tidy).


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | location-header (RFC 8040 §4.4.1/§5.1) : construire l'URI de l'enfant créé depuis le corps — quelle forme exacte (nom + clés percent-encodées) et faut-il 409 resource-denied sur cible existante ? | (Agent 2026-12-27) `Location` obligatoire et désigne l'enfant créé (RFC 8040 §4.4.1) : URI du parent + `module:nom` si le module change, `=clé1,clé2` percent-encodées (§3.5.3, EID 5255/7866). Une référence relative est admise (RFC 9110 §10.2.2) et évite de deviner l'hôte du proxy. Cible existante : oui, 409 `resource-denied` (§4.4.1). Corps : exactement une instance (§4.4.1). |

### put-creation-status — Statut PUT création vs modification
**Status:** done
**Complexity:** simple
**Export:** non

§4.5 : PUT crée → **201 Created** ; PUT modifie → **204 No Content**. La
lecture préalable doit distinguer une ressource absente d’une ressource existante
vide. **Implémenté (2026-12-29)** : `rc_router_put_is_create` ne compte que
`SR_ERR_NOT_FOUND` (ret == 5) comme création — arbre vide ≠ preuve d’absence ;
`rc_router_edit_pose_success` : PUT + création → 201, sinon 204 ; clés corps ≡
clés URI → 400 invalid-value (vérifié via `rc_encode_patch_compatible`).
**Sonde (2026-12-29, serveur réel, NACM write-default temporairement permit
pour la sonde puis restauré)** : PUT
/restconf/data/ietf-network-instance:network-instances (existant) → **204** ;
PUT /restconf/data/ietf-interfaces:interfaces-state (config false) → 400
invalid-value ; POST → 201 + Location ; re-POST → 409. La création PUT (201)
reste vérifiée par le code (`put_create` = 1 iff NOT_FOUND) et les gates ;
le datastore de dev ne fournit pas de cible valide absente non-config-false
pour la sonder en direct (les conteneurs seedés existent déjà).
Gates verts (build, format, format-check, complexity, ctest, cppcheck,
clang-tidy).


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | put-creation-status (RFC 8040 §4.5) : comment distinguer création (201) de modification (204) — lecture préalable NOT_FOUND ou arbre vide suffit-il ? Et faut-il vérifier les clés corps≡URI ? | (Agent 2026-12-27) 201 si créée, 204 si modifiée (RFC 8040 §4.5). Tester l'existence dans running (pas operational), sans confondre une instance masquée par NACM avec une instance absente, et sans la révéler si l'écriture est refusée (403, §4.5). Un arbre vide n'est pas une preuve : un conteneur sans enfant existe peut-être. Clés corps≡URI : MUST (§4.5), sinon 400. |

### xml-multi-instance — XML > 1 instance → 400
**Status:** done
**Complexity:** simple
**Export:** non

§4.3 : retrieval sur leaf-list/list identifiant **plus d'une instance** + XML →
**400 invalid-value** MUST ; JSON → tableau JSON ( timestamp/entity-tag associé
au premier ) ; >1 élément XML MUST NOT être retourné.

**Sonde réalisée (2026-12-27)** — édition réelle dans le repo de dev ( nacm /
rule-list, 2 instances `sonde-a`/`sonde-b`, nettoyage vérifié ) + arbre en
mémoire :

- Haut-niveau renvoyé par `sr_get_data` = **le conteneur parent**
  ( ex. `nacm` ), PAS les instances elles-mêmes — même quand le chemin
  demandé est la liste elle-même. Les instances apparaissent comme
  enfants de la liste imbriquée dans l'arbre renvoyé.
- XML via `lyd_print_mem(LYD_XML, 0)` : **>1 élément** ( ex. 2 `<rule-list>`
  enfants du conteneur ) — exactement ce que §4.3 interdit →
  **400 invalid-value MUST**.
- JSON via `lyd_print_mem(LYD_JSON, 0)` : **tableau**
  ( ex. `"rule-list": [{...}, {...}]` ).
- Comptage des instances : marcher l'arbre renvoyé jusqu'à la liste cible et
  compter ses enfants ( ou `lyd_find_xpath` comme suggéré par la Q&A ) — ne PAS
  compter les frères du haut-niveau ( c'est le conteneur ).

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | xml-multi-instance (RFC 8040 §4.3) : quelle forme sysrepo renvoie-t-il pour >1 instance en XML — faut-il 400 invalid-value MUST ? Sonde requise avant implémentation. | (Agent 2026-12-27) Oui : plus d'une instance en XML → 400 `invalid-value` (RFC 8040 §4.3, MUST) ; JSON → tableau (§4.3). Compter les instances avec `lyd_find_xpath` sur le résultat ; forme exacte du retour sysrepo à sonder avant de coder. |
| 2026-12-27 | Sonde | forme exacte du retour sysrepo pour >1 instance ? | Haut-niveau = conteneur parent ; instances = enfants de la liste ; XML = >1 élément ; JSON = tableau. Voir constat ci-dessus. |

**Implémenté.** `rc_encode_multi_instance_count` compte les instances
de la cible (navigation `rc_encode_find_target` — frères de même
schéma via `lyd_first_sibling` ; prédicat de dernier segment = 1
instance) ; `rc_router_flux_read_pose` refuse 400 `invalid-value` en
XML quand le compte est d’au moins 2 (à vérifier dans le code), avant élagage
`fields`. JSON inchangé
(tableau). Tests `multi_instance_count_*` dans
`test/test_encode_tree.c`.

### leaf-default-get — Défaut leaf/leaf-list sur GET
**Status:** done
**Complexity:** simple
**Export:** non

§3.5.4 : leaf/leaf-list manquant + défaut YANG → serveur **MUST utiliser le
défaut YANG** ; GET sur leaf/leaf-list avec défaut non instancié → serveur
**MUST retourner la valeur par défaut, MUST ignorer basic-mode** ;
conteneur/liste → MAY retourner les défauts selon basic-mode. **Portée :** le
paragraphe 3 de §3.5.4 ne s’applique pas sous `/ds` (RFC 8527 §3.2) ; ne pas
généraliser ce comportement aux datastores NMDA. **Programmé :** vérifier le
comportement sysrepo et le mapping avec `with-defaults-operational`.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | leaf-default-get (RFC 8040 §3.5.4) : sysrepo renvoie-t-il les défauts YANG sur GET — faut-il les injecter côté serveur ou s'appuyer sur sysrepo ? Et comment traiter basic-mode sous /ds (RFC 8527 §3.2) ? | (Agent 2026-12-27) Sur `/data` : GET d'un leaf/leaf-list non instancié avec défaut → renvoyer la valeur en usage, en ignorant basic-mode (RFC 8040 §3.5.4). S'appuyer sur les nœuds par défaut de sysrepo/libyang, pas d'injection maison (à sonder). Sous `/ds/...:operational`, suivre RFC 8527 §3.2.1 (valeurs « in use »). |

**Implémenté.** Constat (sources `build-ext/src`, pas `/tmp`) :
`sr_get_data` ne matérialise pas les défauts (pas de `LYD_PRINT_WD_*` ;
`sr_lyd_new_implicit_tree(..., LYD_IMPLICIT_NO_DEFAULTS)` pour
l’opérationnel) ; libyang n’ajoute les nœuds implicites qu’à la
validation — absents de l’arbre lu. `rc_encode_default_wd_flags`
force `LYD_PRINT_WD_ALL` quand la cible de `rc_router_flux_read` est
un leaf/leaf-list (`rc_encode_find_target`), quel que soit le mode
demandé (basic-mode `explicit` = `LYD_PRINT_WD_EXPLICIT` = 0x00) ;
conteneurs/listes et cibles absentes gardent le mode demandé.
Portée `/data`/`/ds/...:operational` (RFC 8527 §3.2.1) inchangée.

**Fait (2026-12-31) :** sondé et corrigé. `lyd_new_implicit_tree` sur l’arbre
lu matérialise les défauts absents (vérifié : leaf, leaf-list et chaîne
d’ancêtres non-presence) ; un flag `WD` seul ne suffit pas. Nouvelle fonction
exportée `rc_encode_materialize_leaf_default` (encode) : navigation schématique
`rc_encode_find_target_schema` (réutilise le lecteur de segments), garde sur la
présence d’un défaut (`lysc_node_leaf.dflt.str` / `lysc_node_leaflist.dflts`),
appelée dans `rc_router_flux_read` avant `rc_encode_default_wd_flags` qui
force alors `LYD_PRINT_WD_ALL`. Les cibles conteneur/liste et les leaves sans
défaut ne sont jamais matérialisés (basic-mode préservé). 6 tests unitaires
`EncodeDefaults` (module `test-encode-defaults`, YANG 1.1 requis pour
`default` sur leaf-list).

### operations-listing — Opérations identifiées dans /operations
**Status:** done
**Complexity:** complex
**Export:** non

§3.3.2 : ressource optionnelle `{+restconf}/operations` — conteneur donnant
accès aux RPC spécifiques au data-model ; toute RPC définie dans les modules
annoncés **MUST être disponible** comme nœud enfant ; représentée comme feuille
vide ; accès via `{+restconf}/operations/<operation>` (§3.6). Les actions ne
sont pas listées ici : elles sont invoquées dans le contexte operational
(RFC 8342 §6.2, le nœud de l’action MUST exister dans operational) et, pour les
ressources `/ds`, uniquement sous operational (RFC 8527 §3.1). Le gabarit exact
d’une action dérivée sous `/ds` reste à vérifier dans `operation-uri`.
**Décision propriétaire (2026-12-17)** : implémenter maintenant.
**Programmé :** servir la liste des opérations et corriger la distinction avec
`operation-uri` ; sonde.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | operations-listing (RFC 8040 §3.3.2/§3.6) : quelle liste d'opérations servir — RPC des modules implémentés — et comment distinguer /operations/<rpc> de /ds/.../<action> ? | (Agent 2026-12-27) Lister tous les RPC des modules implémentés, en leaf `empty` (RFC 8040 §3.3.2). Invocation RPC : `POST {+restconf}/operations/<module:rpc>` (§3.6, §4.4.2). Les actions ne sont pas listées : `/data/<chemin>/<action>` (§3.6) ou `/ds/ietf-datastores:operational/<chemin>/<action>` seulement (RFC 8527 §3.1). |

**Implémenté.** `rc_encode_operations_tree` itère les modules
implémentés (`ly_ctx_get_module_iter`) et leurs RPCs
(`mod->compiled->rpcs` — pas la liste `data` ; actions exclues).
Le conteneur `operations` n’a pas de schéma enfant : les feuilles
vides sont opaques (`lyd_new_opaq`, valeur JSON `[null]`, §3.3.2).
`{root}/operations` servie par `rc_router_operations_resource`
(JWT requis, `fields` admis §4.8.3). L’invocation POST
`{root}/operations/<module:rpc>` reste du point `operation-uri`.

### entity-tag-datastore — Entity-tag du datastore
**Status:** done
**Complexity:** complex
**Export:** non

§3.4.1.2 : le datastore **MUST maintenir un entity-tag unique opaque** et le
retourner dans ETag des réponses de récupération ; l’ETag du datastore ne change
que pour les données de configuration et **chaque représentation (XML/JSON)
requiert un ETag différent**. Co-located NETCONF → running. §9.1 : capabilities
SHOULD maintenir entity-tag.

**Fait (2026-12-31)** :

- **Version = horloge monotone** (propriétaire) : `rc_router_ds_etag` construit
  le tag `"<ds>-<version>-<j|x>"` où `version` est un timestamp
  `CLOCK_MONOTONIC` en ns du dernier changement de configuration, initialisé au
  démarrage du service (`rc_router_init_datastores`). Plus d’horodatage de
  démarrage séparé : un ancien tag ne redevient pas valide après restart (le
  domaine de version est la durée de vie du processus). `rc_router_etag_bump`
  garantit une monotonie stricte (au moins +1 ns, même à deux changements dans
  le même tick) et rafraîchit `last_modified` (wall clock).
- **Écritures externes** : couche store — `rc_store_subscribe_running_changes`
  (une souscription par module *implemented* de `ly_ctx_get_module_iter`,
  `SR_SUBSCR_NO_THREAD | SR_SUBSCR_PASSIVE | SR_SUBSCR_DONE_ONLY` : passive =
  aucune entrée en operational, done-only = aucun veto, no-thread = aucun
  worker sysrepo, pas d’interblocage avec notre `sr_apply_changes` — le
  callback ne fire qu’à l’application). Dérivé dans `rc_router_handle` (boucle
  principale, avant chaque requête) via `rc_store_process_change_events` ;
  le callback `rc_router_etag_bump_cb` bump la version de running. Échec de
  souscription non fatal (log, les propres éditions bumpent toujours).
  `rc_store_sub_free` dans `rc_router_free`.
- **Verrou externe** : `rc_store_running_locked` (`sr_get_lock`, `module_name`
  NULL — vrai seulement si tous les modules sont verrouillés par la même
  session) → `rc_router_edit_refuse_locked` : 409 `lock-denied` avant
  préconditions. Les verrous par module remontent en `SR_ERR_LOCKED` de
  `sr_apply_changes`, déjà mappés 409 `lock-denied` par
  `rc_router_edit_status` (errors-atomicity).
- **`/data` vs running** : vérifié — `rc_router_flux_ds` mappe `/data` (et
  `/ds/...:operational`) sur **operational**, ce qui est correct (RFC 8527 :
  `/data` = vue opérationnelle ; `If-Match` running ne s’applique qu’aux
  éditions, qui visent running). Les deux datastores portent leur propre
  version. Aucun changement.

**Tests** : `test/test_etag.c` (6) — format JSON/XML distinct, changement de
version, autres datastores, troncature sûre, intégration (connect réel,
`running_locked == 0`, souscription de tous les modules, drain sans événement
spontané). Gates : build, ctest, complexity (0 warning), format-check,
gcc16-analyze verts. Les sondes live ETag JSON/XML/304/412 datées du
2026-12-29 restent valables (seul le format du tag change :
`"<ds>-<ns>-<j|x>"` au lieu de `"<ds>-<seq>-<j|x>"`).

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | entity-tag-datastore (RFC 8040 §3.4.1.2/§9.1) : comment calculer l'ETag par représentation (XML/JSON distincts) et ne le faire changer que pour les données de configuration ? | (Agent 2026-12-27) ETag distinct par encodage (RFC 8040 §3.4.1.2, §3.5.2) : compteur de génération de running suffixé `-j`/`-x`. Le compteur ne change que sur la configuration et doit voir les écritures des autres clients sysrepo (abonnement module-change, à sonder : risque d'interblocage avec notre propre `sr_apply_changes`). NACM : l'ETag datastore n'est pas filtré par utilisateur (§12). |
| 2026-12-29 | Implémentation | Le tag d'édition doit-il être accepté pour les deux représentations ou seulement celle du corps ? | Les deux : le client peut avoir lu l'une ou l'autre représentation (GET Accept) ; le tag de running est le même compteur. La lecture compare strictement à la représentation servie. |
| 2026-12-29 | Implémentation | L'abonnement module-change pour voir les écritures des autres clients sysrepo est-il requis ? | Non pour ce point : RFC 8040 §3.4.1.2 — ces mécanismes sont hors périmètre du document. À réévaluer avec le groupe de notifications si le propriétaire le demande. |
| 2026-12-31 | Agent | Correction de la réponse précédente sur les écritures externes. | L’abonnement est requis : tout changement de configuration doit mettre à jour l’ETag (RFC 8040 §3.4.1). |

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

`Cache-Control` **obligatoire dans chaque réponse** (§5.5, formulation « every
response » du texte RFC) — déjà câblé dans `rc_router_finish`. Les validateurs
suivent RFC 9110 §§13.1–13.2 (RFC 7232 est obsolétée) :

- **ETag** : posé sur chaque réponse de lecture (datastore courant,
  `<ds>-<seq>`, incrémenté à chaque édition running) — §3.4.1.2 ;
- **Last-Modified** : posé sur chaque réponse de lecture (timestamp du
  datastore, §3.4.1.1 ; resources data → fallback §3.5.1) ;
- **If-Match** (strong, §13.1.1) : « * » → true ; liste → strong comparison ;
  faux → 412 ;
- **If-Unmodified-Since** (§13.1.4) : ignoré si If-Match présent ; faux → 412 ;
- **If-None-Match** (weak, §13.1.2) : « * » → false si ressource existe ;
  liste → weak comparison ; faux → 304 (GET/HEAD) / 412 (autres) ;
- **If-Modified-Since** (§13.1.3) : GET/HEAD uniquement ; ignoré si
  If-None-Match présent ; faux → 304 ;
- **Cache-Control** : `no-cache` dans chaque réponse (§5.5).

Ordre d'évaluation §13.2.2 : If-Match, puis If-Unmodified-Since, puis
If-None-Match, puis If-Modified-Since. Les préconditions s'appliquent aux
lectures (GET/HEAD, `rc_router_finish`) et aux éditions (`rc_router_edit_flux`,
avant toute application). **Note de scope** : le chemin RPC
(`rc_router_rpc_flux`) ne reçoit pas d'évaluation de préconditions — hors
pré-périmètre de ce point (à consigner si le point RPC le requiert).

**Implémenté (2026-12-29)** : parseur strict d'HTTP-date (29 caractères,
sans strptime), helpers extraits (`rc_router_step_1_2` / `rc_router_step_3_4`,
`rc_router_edit_preconditions`, `rc_router_edit_prepare_tree`), helpers
`rc_router_etag_item_match` / `rc_router_http_*`. Sondes live : GET
If-None-Match match/mismatch/« * »/weak-prefix, If-Modified-Since futur/passé,
If-Unmodified-Since futur/passé (200/412), HEAD 304, POST If-Match faux → 412
(corps d'erreur), POST If-Match « * » → passe les préconditions.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | status-caching (RFC 8040 §5.5 + RFC 7232) : quelle politique de validateurs retenir — If-None-Match→304 pour GET/HEAD seulement, 412 sinon, If-Match/If-Modified-Since traités dans l'ordre §6 ? | (Agent 2026-12-27) RFC 7232 est obsolétée par RFC 9110 ; ordre §13.2.2 : If-Match, puis If-Unmodified-Since, puis If-None-Match, puis If-Modified-Since. If-None-Match faux : 304 pour GET/HEAD, 412 sinon ; If-Match faux : 412. `Cache-Control` dans chaque réponse (RFC 8040 §5.5). |
| 2026-12-29 | Audit | status-caching : le chemin RPC doit-il évaluer les préconditions ? | Hors périmètre de ce point — à consigner si le point RPC le requiert. |

### structured-errors — Erreurs structurées
**Status:** done
**Complexity:** complex
**Export:** non

Corps `<errors>` (§3.9, §7.1, §8) : `error-type` / `error-tag` /
`error-path` / `error-message`, plus les champs optionnels `error-app-tag` et
`error-info` ; reprendre **toute** la table error-tag→statut de §7, avec
`missing-element` → 400 ajouté par EID 7311, et les cas contextuels des
méthodes, y compris RPC/action (§3.6.3). **4xx** → corps SHOULD sauf 403 ;
**5xx** → corps MAY ; **1xx/2xx/3xx** → pas de corps d’erreur (§5.4). **Politique validée
(propriétaire, 2026-12-16)** : sur `/restconf/`, suivre les erreurs 4xx de la RFC — corps
JSON/XML avec info **générique** ; sur les autres chemins, corps générique
**sans plus d'info**. **Audit :** la politique actuelle « 4xx sauf 401 → corps ; 401 → pas de corps ;
5xx → pas de corps » est à réviser. RFC 8040 §7.1 recommande un corps pour les
4xx **sauf 403**, pas pour exclure 401 ; §5.4 permet un corps 5xx mais ne l’impose
pas. Les erreurs RPC/action suivent §3.6.3. Une politique d’informations
génériques peut limiter les fuites, mais elle ne supprime pas les error-tag
requis. `error-path`, `error-message`, `error-app-tag` et `error-info` sont
optionnels ; la table complète et les mappings contextuels restent à faire
(`error-contract`). RFC 8040 §12 impose 401 pour une opération « not properly
authorized », tandis que §§4.3–4.7 prévoient 403 SHOULD ou 404 MAY selon la
méthode : la matrice doit documenter cette tension au lieu d’inventer un mapping
unique.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | structured-errors (RFC 8040 §3.9/§7/§8) : quelle politique de corps — 4xx sauf 403 avec corps, 401 inclus ou non, 5xx MAY — et faut-il couvrir error-app-tag/error-info ? | (Agent 2026-12-27) Corps `errors` pour les 4xx sauf 403 (SHOULD, RFC 8040 §7.1), donc aussi sur 401 ; 5xx facultatif (§5.4). `error-app-tag`/`error-info` optionnels (§7.1, §8) : relayer `error-app-tag` YANG quand sysrepo le fournit, sans donnée non lisible. Lecture refusée : 401 SHOULD ou 404 MAY (§4.3), pas 403 ; retenir 404 `invalid-value`. Écriture refusée : 403 (§4.4–§4.7). §12 (401 MUST) contredit ces sections : suivre §4.x et le documenter. |

**Implémenté.** `rc_router_error` pose un corps `errors` pour les
4xx **sauf 403** (401 inclus, §7.1) ; 5xx sans corps (MAY, §5.4).
`rc_encode_error_tag` porte la table §7 (400/401/404/405/406/409/
412/413/415 ; `missing-element` 400 via EID 7311 pour un corps
vide en édition, posé par `rc_router_edit_prepare_tree`).
`rc_router_error_pose` retombe sur la table quand le site n’a pas
de tag explicite. Tension §12 vs §§4.3–4.7 consignée ci-dessus ;
le détail `error-app-tag`/`error-info` relève de `error-contract`
(groupe rfc8040-audit).

### read-query-params — Query params lecture
**Status:** done
**Complexity:** complex
**Export:** non

Paramètres selon leur ressource et leur méthode (§4.8–§4.8.9) : `content`,
`depth`, `fields` et `with-defaults` pour la récupération ; `filter`,
`start-time` et `stop-time` uniquement pour les event streams ; `insert` et
`point` pour POST/PUT, pas pour les notifications. `with-origin` suit RFC 8527
§3.2.2 et `with-immutability` RFC 10099 §4.2.2. HEAD suit GET (§4.2).
**Implémenté (2026-12-31) :** matrice appliquée — lecture data/datastore :
`depth` (via `sr_get_data` max_depth), `content`, `with-defaults`,
`with-origin` (operational uniquement), `fields` ; API / `operations` :
`depth` + `fields` uniquement (`rc_router_api_parse_query`, chaque param au
plus une fois, sinon 400 `invalid-value`). Le `depth` sur arbre conceptuel
passe par `rc_encode_prune_depth` (duplication libyang, profondeur 1 = nœuds
de premier niveau seuls), appliqué avant `fields`. La matrice complète
méthode×ressource reste à consolider dans `query-matrix`.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | read-query-params (RFC 8040 §4.8–§4.8.9) : quelle matrice complète méthode×ressource×paramètre faut-il retenir — content/depth/fields/with-defaults pour lecture, filter/start-time/stop-time pour streams, insert/point pour édition ? | (Agent 2026-12-27) Oui : `content`, `with-defaults` : GET/HEAD datastore/data (RFC 8040 §4.8.1, §4.8.9) ; `depth`, `fields` : GET/HEAD API/datastore/data (§4.8.2, §4.8.3) ; `insert`, `point` : POST datastore/data, PUT data (§4.8.5, §4.8.6) ; `filter`, `start-time`, `stop-time` : event stream (§4.8.4, §4.8.7, §4.8.8) ; `with-origin` : operational (RFC 8527 §3.2.2). Sinon 400 `invalid-value`. |

### capabilities — Annonce des capacités
**Status:** done
**Complexity:** complex
**Export:** non

`{+restconf}/data/ietf-restconf-monitoring:restconf-state/capabilities`
(chemin illustré en §6.2 et Appendix B.1.3 ; module
`ietf-restconf-monitoring@2017-01-26`) — conteneur **mandatoire** tenant les
URI de capacités supportées ; le module de monitoring est obligatoire (§9).
Toute équivalence `/ds/...` doit être citée explicitement à RFC 8527 §3.2 et
marquée comme interprétation, pas déduite de §9.1. Le serveur SHOULD maintenir
l’entity-tag. MUST inclure `defaults:1.0?basic-mode=<report-all|trim|explicit>`
(§9.1.2) et une entrée par option supportée. Les capabilities RFC 8040 sont
`depth`, `fields`, `filter`, `replay` et `with-defaults` (§9.1.1/§11.4),
ainsi que les extensions RFC 8527/RFC 10099. **Audit :** `start-time` et
`stop-time` ne sont pas des capabilities autonomes dans §9.1.1/§11.4, bien que
l’Appendix B.1.3 montre des URI correspondants ; signaler cette ambiguïté du
texte RFC au lieu d’inventer deux capabilities. Ne pas déduire `explicit` de
`wd_flags=0` sans vérifier RFC 6243 et le comportement réel ; chaque capability
annoncée doit correspondre à une fonction implémentée. **Implémenté
(2026-12-17)** : annonce construite au démarrage via `rc_encode_capabilities`
puis poussée en **operational** via `rc_store_push_oper` (session OPERATIONAL
retenue toute la vie du processus) ; servie par le flux /data existant ; URIs
annoncées : `defaults:1.0?basic-mode=explicit` (MUST) + `depth:1.0` +
`with-defaults:1.0` + `with-operational-defaults:1.0` + `with-origin:1.0` ;
NON annoncées : `fields`, `filter`, `replay`, `with-immutability`. Dans la
cible exhaustive, ces absences sont des écarts à traiter, pas des exemptions.
`content` n’a pas de capability URI dans §9.1.1, mais `insert`/`point` sont des
obligations de support de méthode sans capability dédiée. Les capabilities
`with-origin` et `with-defaults` doivent être revérifiées avec
`with-origin-defaults`, et l’inventaire relié à `schema-resource` et
`yang-library-rfc8040`. **Reste :** pousser les nouvelles capacités seulement
quand les features sont implémentées et vérifiées. **Finalisé (2026-12-31) :**
inventaire extrait en `rc_router_capability_uris()` (testé : présence des 6
URI implémentées, absence de filter/replay/with-immutability/start-time/
stop-time) ; `rc_encode_capabilities` testé sur l'arbre
`ietf-restconf-monitoring` réel. `fields` déjà annoncée depuis le commit
précédent. `with-operational-defaults` conservée (flag wd appliqué
identiquement sur les flux opérationnels) ; `with-immutability` exclue
(résidu backend RFC 10099 acté). `filter`/`replay` suivront les streams
(`notifications`/`monitoring`).


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | capabilities (RFC 8040 §9/§9.1/§11.4) : quelles capabilities annoncer — defaults MUST, depth/fields/filter/replay/with-defaults — et comment traiter start-time/stop-time (Appendix B.1.3 vs §9.1.1) ? | (Agent 2026-12-27) `defaults?basic-mode=...` obligatoire (RFC 8040 §9.1.2) ; puis uniquement ce qui fonctionne : `depth`, `fields` (implémenté depuis le 2026-12-18, à annoncer), `with-defaults` (§9.1.1) ; `filter` et `replay` avec les streams. `start-time`/`stop-time` sont couverts par `replay` (§4.8.7, §9.1.1) : pas de capability propre. |

### monitoring — Monitoring
**Status:** done
**Complexity:** simple
**Export:** non

Le module `ietf-restconf-monitoring` et `restconf-state/capabilities` sont
**obligatoires** (RFC 8040 §9 et §9.1). `restconf-state/streams` est optionnel
dans le RFC si aucun stream n’est supporté (§9.2), mais il reste dans la cible
exhaustive et ne doit pas être présenté comme le module entier en MAY.
**Programmé après le cœur :** servir `streams` pour les profils de notifications
retenus ; capability `replay` pour `start-time`/`stop-time` selon §9.1.1/§11.4,
en signalant l’ambiguïté de l’Appendix B.1.3. Voir `monitoring-capabilities`
et `notification-profile`.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | monitoring (RFC 8040 §9/§9.2) : faut-il servir restconf-state/streams — optionnel si aucun stream — et quelle capability replay faut-il annoncer pour start-time/stop-time ? | (Agent 2026-12-27) `streams` est optionnel sans stream (RFC 8040 §9.2), mais le servir dès que le stream NETCONF existe (§6.3.1, SHOULD). Annoncer `urn:ietf:params:restconf:capability:replay:1.0` seulement si le replay est supporté (§9.1.1). |

### notifications — Notifications
**Status:** done
**Complexity:** complex
**Export:** non

**Fait (2026-12-31) — étapes 1–5 (stream NETCONF SSE minimal) :**
- Source : `sr_notif_subscribe_tree` par module *implemented* définissant
  au moins une notification (store : `rc_store_subscribe_notifications`,
  `SR_SUBSCR_NO_THREAD`) ; callback dupliqué via `lyd_dup_single` et
  drainé uniquement dans la boucle principale (`rc_router_pump`, hook
  `pump` de `rc_http_serve`). Publication synchrone (`wait=1`) incompatible
  avec `NO_THREAD` (timeout du sender, événement perdu) — le test publie
  en `wait=0`.
- HTTP long : data provider `NGHTTP2_ERR_DEFERRED` + `nghttp2_session_resume_data`
  depuis le pump, `on_stream_close`, exemption des streams SSE du sweep
  idle, file bornée par abonné (64 événements, fermeture propre sur
  dépassement), heartbeat `: heartbeat` toutes les 15 s.
- `GET {root}/data/restconf-state/streams` (§6.2, XML/JSON) et
  `GET …/streams/NETCONF` (SSE, XML seulement, pas de `event`/`id`,
  `<eventTime>` RFC 3339 ; tout paramètre de requête → 400). `location`
  absolue via `--external-url` / `external-url` dans le fichier de
  configuration ; relative sinon. Méthodes non-GET sur les URI de
  streams → 405.
- Non fait ici, suivi dans les points dédiés : replay `start-time`/
  `stop-time` + `filter` + capability `replay` (étape 6 → `notification-profile`),
  abonnements dynamiques RFC 8639/8650 (étape 7 → `notification-subscriptions`),
  YANG-Push RFC 8641 (étape 8 → `yang-push-profile`). Le filtrage NACM
  par événement est différé à `filtered-notifications` (auth vérifiée
  à l'ouverture du flux).

Notifications RFC 8040 **optionnelles dans le RFC** (§6.1), mais toutes dans la
cible exhaustive : stream list/location puis SSE (§6.2–§6.4), avec le modèle de
notification RFC 5277 §4. Le stream NETCONF est SHOULD (§6.3.1), les streams
additionnels et `filter`/`start-time`/`stop-time` sont MAY ; `retry` est MAY,
`event`/`id` SHOULD NOT et `Last-Event-ID` dépend de l’envoi de `id` (§6.4).
`filter` (§4.8.4), `start-time` (§4.8.7) et `stop-time` (§4.8.8) sont limités
aux `text/event-stream` ; la capability est `replay` (§9.1.1/§11.4), avec
l’ambiguïté de l’Appendix B.1.3 documentée dans `monitoring-capabilities`.
**Distinct :** le module `ietf-restconf-subscribed-notifications@2019-11-17`
appartient au binding RESTCONF RFC 8650 (RPC POST + URI de subscription +
GET/SSE, §§3–3.4). Les profils RESTCONF complets sont retenus : abonnements
dynamiques (RFC 8650) et YANG-Push RFC 8641 via `notification-profile` et
`yang-push-profile`. Les abonnements configurés sont une extension hors
conformité RESTCONF : RFC 8650 ne couvre que les dynamiques. RFC 8640 est hors périmètre car
aucun endpoint NETCONF co-localisé n’est retenu. Le modèle vise un thread si
possible avec oper push ; un thread sysrepo supplémentaire à la souscription est
autorisé si RPC/change/oper get l’exige, sans dépasser deux threads sans nouvelle
décision. Le code courant ne contient pas les souscriptions de notifications.
Mesurer les threads avec les souscriptions réelles ; `SR_SUBSCR_NO_THREAD` sur
un callback `oper get` peut bloquer `sr_get_data()` synchrone jusqu’au timeout,
voir `thread-model`.

**Réponse (2026-12-31, agent) — source et profil :** notifications YANG publiées
(`sr_notif_subscribe`), pas les diffs `sr_module_change_subscribe`, qui ne sont
pas des notifications RFC 5277. Le serveur relaie ce que les clients sysrepo
émettent ; s’abonner aux seuls modules définissant des notifications. Démarrer
par le stream `NETCONF` en SSE.

**À faire, dans l’ordre :**

1. `http` (nghttp2) : réponse longue par data provider,
   `NGHTTP2_ERR_DEFERRED` puis `nghttp2_session_resume_data`, callback
   `on_stream_close`, file bornée par abonné avec une politique pour les clients
   lents.
2. `http` : exempter les flux SSE du sweep idle de 30 s et revoir la deadline
   d’écriture de 5 s ; dimensionner les limites de 16 streams et 64 connexions
   (le proxy concentre les clients).
3. Boucle `poll` : `SR_SUBSCR_NO_THREAD`, `sr_get_event_pipe`,
   `sr_subscription_process_events`.
4. URL externe configurable pour `location` (celle du proxy ; les exemples de
   §6.2 sont absolus).
5. `restconf-state/streams` + stream `NETCONF` XML (§6.3.1) ; un événement SSE
   par `<notification>` avec `eventTime` (§6.4) ; ni `event` ni `id` ; NACM
   appliqué par abonné.
6. Replay (`start-time`, `stop-time`, capability `replay`) et `filter` XPath.
7. Abonnements dynamiques (RFC 8639 + 8650) : RPC `establish`, `modify`,
   `delete`, `kill`, URI SSE par abonnement, 409 sur un second GET,
   `subscription-modified`, erreurs de RFC 8650 §3.3.
8. YANG-Push (RFC 8641) : `periodic`, puis `on-change` et `resync`.

**Limites avec h2c derrière un proxy :**

| Sujet | Constat | Décision proposée |
|---|---|---|
| SSE | Le proxy peut tamponner ou couper un flux inactif | Désactiver le tampon, régler les timeouts, envoyer des commentaires SSE périodiques |
| Heartbeat TLS (RFC 8650) | TLS se termine au proxy | Le proxy doit fermer le flux amont quand il perd le client ; fin d’abonnement sur `on_stream_close`. Équivalence à valider selon le proxy, sinon écart documenté |
| QoS `weighting` / `dependency` (RFC 8650 §4) | La priorité HTTP/2 n’est pas transmise de bout en bout | Ne pas annoncer la feature `qos` (facultative) |
| DSCP | La connexion vers l’abonné appartient au proxy | Ne pas annoncer la feature `dscp` (facultative) |
| Abonnements configurés | Transport HTTPS encore en brouillon (`draft-ietf-netconf-https-notif`) | Hors cible de conformité RESTCONF |

Avant de revendiquer la conformité, établir une checklist section par section de
RFC 8639 et RFC 8641 : elles n’ont pas été relues en détail pour cette réponse.

**Constat historique (2026-12-31, avant la réponse ci-dessus) :** implémenter le SSE complet
en une passe est hors de portée fiable : (1) la couche `http` ne sait
envoyer qu’une seule réponse complète synchronisée — `rc_submit_response`
copie tout le corps, aucune DATA chunked, aucun `on_stream_close` ni
callback de fin de stream ; (2) `main.c` n’expose pas d’URL externe
configurable, or `location` doit être une URL absolue (RFC 8040 §6.2) ;
(3) la source des notifications est indécidée : `sr_notif_subscribe`
exige un module publié par un émetteur (le serveur ne publie rien) et
`sr_module_change_subscribe` donne des diffs, pas des notifications RFC
5277 ; (4) l’asynchrone est prioritaire (AGENTS.md / architecture.md) :
`SR_SUBSCR_NO_THREAD` + `sr_get_event_pipe`/`sr_subscription_process_events`
dans la boucle `poll` (250 ms) — API confirmée dans `sysrepo.h` — mais le
drainage n’est câblé nulle part. **Options réelles :** A) découper en
`notification-sse` (groupe notification-actions, `simple`) : stream NETCONF publié via
`sr_module_change_subscribe` NO_THREAD + SSE minimal (header 200
`text/event-stream`, chunks DATA, pas de replay) ; B) abandonner le
stream NETCONF, SSE uniquement pour les abonnements RFC 8650 (dépend de
`notification-subscriptions`) ; C) laisser le point en l’état et passer
au suivant. **Ne pas deviner** : la source (change vs notif) et le
profil de démarrage (A/B) changent toute l’architecture du point.

**export**

> Contexte : serveur RESTCONF C/h2c, sysrepo 5.5.2, 1 thread objectif
> (asynchrone, oper push prioritaire, `SR_SUBSCR_NO_THREAD` pour change/
> notif). Lecture préalable : `doc/roadmap/archive/rfc8040-core.md`
> (point `notifications`), `doc/roadmap/groups/07-notification-actions.md`
> (`notification-sse`), `AGENTS.md` (Modèle de threads), `src/http.c`
> (dispatch synchrone, poll 250 ms), `src/store.c` (`rc_store_push_oper`).
> Question précise : quelle source de notification retenir pour le premier
> stream (diffs `sr_module_change_subscribe` vs notifications publiées
> `sr_notif_subscribe`) et quel profil SSE de démarrage (A : NETCONF
> minimal ; B : SSE seulement pour abonnements RFC 8650) ? Livrable :
> réponse consignée dans la Q&A du point ; l’implémentation suit
> ensuite en une passe découpée (`notification-sse`).


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | notifications (RFC 8040 §6 + RFC 5277 §4) : quel profil retenir — SSE seul, dynamiques, configurés, YANG-Push — et comment annoncer retry/event/id/Last-Event-ID ? | (Agent 2026-12-27) Profils déjà actés le 2026-12-18 (tous RESTCONF). Ordre proposé : SSE NETCONF, dynamiques (RFC 8650), YANG-Push (RFC 8641), configurés (RFC 8639 §2.5). Aucune annonce pour `retry` (MAY), `event`/`id` (SHOULD NOT) ; `Last-Event-ID` seulement si `id` est envoyé (RFC 8040 §6.4). |
| 2026-12-31 | Agent | notifications : source des notifications (diffs `sr_module_change_subscribe` vs notifications publiées `sr_notif_subscribe`) et profil SSE de démarrage (stream NETCONF minimal vs SSE seulement pour abonnements RFC 8650) ? | (Agent 2026-12-31) `sr_notif_subscribe` ; profil A (stream `NETCONF` en SSE), sans `sr_module_change_subscribe` comme source. Voir la réponse du point ; le bloc `export` est conservé pour l’historique. |
## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-17 | Propriétaire | Écarts MUST : content, Accept-Patch/plain patch, ETag datastore, insert/point, Location+statut PUT, /ds/ ressources, depth max, /operations — que faire ? | **Réponse historique à réactualiser :** certains éléments sont câblés, mais l’audit 2026-12-18 montre que insert/point, /operations, Location, ETag, les requêtes API et le routage RPC ne sont pas tous terminés. Voir `rfc8040-audit` ; ne pas utiliser cette réponse comme preuve de conformité. |
| 2026-12-31 | Agent | Mise à jour de la réponse du 2026-12-17. | D’après les points ci-dessus : content, Accept-Patch/plain patch, insert/point, Location, statut PUT, depth et la liste `/operations` sont déclarés faits. Restent l’ETag datastore, les défauts sur GET, `operation-uri` et `query-matrix`. |
