# data-integrity — Intégrité des données et contrats (P1)

**Status:** active
**Created:** 2027-01-01
**Archived:** —

Chantiers P1 dérivés du rapport `audit-janvier-2027`. Les alias B/S/T renvoient au
tableau historique ; les slugs ci-dessous sont les identifiants stables de travail.
Aucun correctif de code ou de test n’est exécuté dans cette passe documentaire.

## Items

### edit-target-cardinality — Cible d’édition, RPC et cardinalité
**Status:** in_progress
**Complexity:** complex
**Export:** oui

Couvrir `B03`–`B07` : PUT non lié à `yang_path`, corps multi-racines/prédicats,
cardinalité POST/DELETE, input/output RPC et action imbriquée dont le parent est
utilisé au lieu du nœud action. Livrable : tests prouvant que seules les instances
cibles sont modifiées et que NACM/exécution visent le bon nœud.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert RESTCONF RFC 8040/8342 et sysrepo. Lecture seule, aucun build/test.
Contexte : le routeur prépare des arbres libyang puis appelle sr_edit_batch/sr_rpc_send_tree.
Lis src/router.c, src/encode.c et les tests e2e existants. Alias B03–B07.
RFC 8040 §§3.6, 4.4.1, 4.5, 4.6.1, 4.7 et RFC 8342 §6.2. Question : comment lier
le corps à yang_path, rejeter multi-racines/prédicats non valides, contrôler la
cardinalité et valider input/output/action imbriquée ? Livrable : correctifs proposés
et matrice d’oracles avec effet sur les frères et contrôle NACM, sans présumer le
comportement de sysrepo sans test.
```

### validator-datastore-contract — Validateurs, verrous et datastores
**Status:** in_progress
**Complexity:** complex
**Export:** oui

Couvrir `B08`–`B12`, `B16`–`B18` et `B34` : validateurs/verrous/bump hardcodés à
RUNNING, ETag par représentation et ring obsolète, normalisation ETag/date, defaults
absents, push operational non atomique, verrou fail-open et startup inscriptible.
Livrable : matrice datastore × représentation × précondition et tests de lost update.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert HTTP conditionnel RFC 9110 et NMDA RFC 8527/8342. Lecture seule.
Contexte : les validateurs et verrous utilisent running même pour candidate/startup ;
le ring ETag peut être drained tardivement ou droppé. Lis src/router.c, src/store.c
et les tests ETag/datastores. Alias B08–B12/B16–B18/B34. RFC 8040 §3.4.1/§3.5.4,
RFC 9110 §§5.6.7/13, RFC 8527 §§3.1–3.2 et RFC 8342 §5.1.1. Question : quelle
matrice de validateurs/verrous/defaults/startup et quels tests de concurrence ?
Livrable : constats avec lignes et plan de reproduction, sans affirmer un bypass non reproduit.
```

### uri-query-parsing — URI, query et XPath
**Status:** in_progress
**Complexity:** complex
**Export:** oui

Couvrir `S11`, `S12` et `B13`–`B15` : décodage `%00`, troncature des queries de
256 octets, listes à plus de huit clés, guillemets XPath, segments vides et modules
ambigus. Livrable : rejet strict ou conversion exacte avec tests de divergence proxy/serveur.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert URI RESTCONF RFC 8040 §3.5.3 et XPath libyang. Lecture seule.
Contexte : le décodage produit des chaînes C et rc_router_split_path utilise des tampons
bornés sans vérifier le dépassement. Lis src/store.c, src/router.c et src/encode.c.
Alias S11/S12/B13–B15 ; RFC 3986 et erratum EID 7866. Question : quels rejets et
conversions sont nécessaires pour NUL, queries longues, listes à 9 clés, guillemets
et normalisation ? Livrable : cas de test avec URI complète, XPath attendu et oracle
de rejet, sans affirmer un bypass sans reproduction.
```

### http-method-contract — Méthodes, médias et réponses HTTP
**Status:** in_progress
**Complexity:** complex
**Export:** non

Couvrir `B20`, `B28`–`B32` et `B37` : négociation Accept/q=0, HEAD, OPTIONS uniforme,
`Location`, queries vides/percent-décodage, configuration external-url et table
d’erreurs incomplète. Livrable : matrice méthode × ressource × paramètre × statut ×
headers × corps, avec tests e2e.

### test-quality — Oracles, isolation et mesure de test
**Status:** in_progress
**Complexity:** complex
**Export:** oui

Couvrir `T12`–`T17`, `T19`, `T20` et `T22` : validation de configuration, gate de couches,
helper de test sous-alloué, mutateur JWT expiré, agrégation de couverture, packaging
faible, tests qui entérinent des bugs et e2e partagé/permissif. Livrable : oracles
corrigés, fixtures isolées et mesure de couverture unionnée.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert qualité de tests et mesure de couverture. Lecture seule, aucun build/test.
Contexte : plusieurs tests attendent des comportements suspects et scripts/coverage.sh
prend un maximum par objet plutôt que l’union des lignes. Lis test/, scripts/coverage.sh,
scripts/layer-check.sh et fuzz/mutators/auth_mutator.py. Alias T12–T17/T19/T20/T22.
Question : quels oracles et fixtures doivent être corrigés avant d’ajouter des tests,
et comment mesurer une couverture reproductible ? Livrable : matrice cas → couche →
oracle → gate → référence, avec distinction entre correction de test et correction de code.
```

### etag-sans-thread — Validateurs SHA-256 sans souscription aux changements
**Status:** in_progress
**Complexity:** complex
**Export:** non

**Décision propriétaire du 2027-01-02 :** hachage **SHA-256** (déjà embarqué
pour le JWT) calculé **pendant la sérialisation** via `lyd_print_clb()` dans le
buffer de réponse — stratégie S6 de `doc/etag-strategies.md`. Repli : hachage du
buffer produit par `lyd_print_mem()` (S5) si `lyd_print_clb` est absent de la
version libyang embarquée.

But : calculer ETag et Last-Modified à la demande, sans thread abonné aux
événements `change`. Contrainte : plugin de datastore non garanti (`mtime`
exclus). Versions : sysrepo 5.5.2. Complète `conditional-metadata`.
Priorité remontée dans ce groupe (P1) le 2027-01-02.

Étapes :

1. Confirmer la présence/signature de `lyd_print_clb` sur la version libyang
   embarquée ; sinon repli S5.
2. Implémenter le hachage SHA-256 dans le callback d'écriture, par
   représentation (XML/JSON, `depth`, `fields`, `content`, `with-defaults`,
   `with-origin`) et vue NACM.
3. `/data` top-level et ressources de configuration sous `/data` : hasher une
   **vue configuration seule** (`SR_OPER_NO_STATE` côté ETag), pas le corps
   operational combiné (RFC 8040 §3.4.1.2, §3.5.2).
4. `If-Match` : `sr_lock()` **avant** lecture/hash de la même vue NACM,
   `sr_unlock()` sur tous les chemins, échecs fail-closed (validation
   dynamique requise).
5. Au retrait de la souscription RUNNING (`change-subscription-removal`) :
   adapter `test_etag.c`, `ThreadModel::router_init_spawns_one_sysrepo_worker`,
   `AGENTS.md`.

Décisions propriétaire restantes : (c) politique `Last-Modified` (omission =
écart au SHOULD §3.4.1.1 pour le datastore top-level) ; (e) tension
NACM/configuration (hash de la vue filtrée vs génération non filtrée, tests
non-root obligatoires). Bugs B1-B6 documentés dans `doc/etag-strategies.md` §2.

### lock-probe-fail-open — Sonde de verrou fail-open et granularité
**Status:** todo
**Complexity:** complex
**Export:** non

Constat statique (revue croisée 2027-01-02) : `rc_store_running_locked()` peut
retourner `-1` (`src/store.c:1337-1349`), mais
`rc_router_edit_refuse_locked()` ne refuse que si le résultat est exactement
`1` (`src/router.c:3061-3069`) → toute erreur de sonde est traitée comme
« non verrouillé » (**fail-open**). De plus
`sr_get_lock(..., module_name=NULL, ...)` ne détecte que le verrou du
datastore entier porté par une même session, pas les verrous par module.
Exiger un échec fail-closed (409 ou 500) et une granularité de verrou cohérente
avec le validateur ; vérifier le contrat `sr_get_lock`/`sr_lock` de sysrepo
v5.5.2 et tester sous contention.

### edit-preconditions-datastore — Préconditions d’édition toujours sur RUNNING
**Status:** todo
**Complexity:** complex
**Export:** non

Constat statique : les préconditions d’édition (`If-Match`,
`If-Unmodified-Since`) et la sonde de verrou utilisent toujours
`RC_DS_RUNNING` (`src/router.c:2659-2682`, appelées depuis le flux générique
`src/router.c:3108-3155`, sonde `src/router.c:3061-3069` appelée à `3129`),
alors que le succès d’édition incrémente toujours RUNNING
(`src/router.c:2419`), y compris pour candidate/startup. Aligner le datastore
des préconditions, du bump et de la sonde sur la cible réelle de l’édition ;
voir `doc/etag-strategies.md` §2 (B2) et le point `etag-sans-thread`.

### preconditions-parsing — Parsing des en-têtes de préconditions
**Status:** todo
**Complexity:** complex
**Export:** non

Constats statiques (revue ETag 2027-01-02), conséquences de flux à reproduire
dynamiquement — pas un bypass affirmé sans test :

1. `rc_router_etag_trim()` (`src/router.c:1300-1312`) : après
   `dst[n - 1] = '\0'; memmove(dst, dst + 1, n - 2);`, le NUL n'est pas rétabli
   à la nouvelle fin → pour `"abc"` (n=5), la chaîne résultante est `abcc`
   au lieu de `abc` (caractère résiduel).
2. `rc_router_etag_matches_kind()` utilise `strtok_r(buf, ",", ...)`
   (`src/router.c:1365-1375`) : il coupe les virgules **y compris à l'intérieur
   d'un tag quoted**, alors que `etagc` RFC 9110 §8.8.3 autorise la virgule
   (0x2C) dans l'opaque-tag → découpage incorrect de
   `If-None-Match: "a,b", "c"`.
3. `rc_router_edit_preconditions()` (`src/router.c:2659-2681`) réutilise la même
   variable `pre` pour l'essai JSON puis XML : un échec `If-None-Match` détecté
   sur JSON (`pre == 1`) peut être **effacé** par l'essai XML (`pre == 0`) et
   l'édition est performée alors que 412 était requis. Accepter indifféremment
   l'un ou l'autre tag est défendable pour `If-Match`, pas pour `If-None-Match`
   (la correspondance sur **une** représentation doit donner 412).

Corriger le parsing (terminaison NUL, découpage respectueux des quotes) et
séparer la sémantique If-Match / If-None-Match ; couvrir par des tests unitaires
sur les en-têtes et un test d'intégration 412.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-02 | Audit | Sonde de verrou et préconditions : constats de la revue single-loop ? | `lock-probe-fail-open` et `edit-preconditions-datastore` créés : erreur de sonde traitée comme « non verrouillé » (fail-open), `sr_get_lock` whole-DS seulement, préconditions/bump/sonde toujours RUNNING même pour candidate/startup. |
| 2027-01-02 | Audit | Parsing des préconditions ETag : constats ? | `preconditions-parsing` créé : NUL non rétabli après `memmove` dans `rc_router_etag_trim`, `strtok_r` coupe les virgules dans les tags quoted, second essai XML pouvant effacer un 412 `If-None-Match` JSON. À reproduire dynamiquement avant correction. |
| 2027-01-02 | Propriétaire | Quelle stratégie ETag retenir pour supprimer le worker ? | **SHA-256 calculé pendant la sérialisation via `lyd_print_clb()`** (S6), repli S5 (buffer `lyd_print_mem`). Point `etag-sans-thread` déplacé ici (priorité P1) et passé `in_progress`. Restent : (c) Last-Modified, (d) verrou If-Match à valider, (e) tension NACM/configuration. |
| 2027-01-02 | Agent | etag-sans-thread : analyse sysrepo v5.5.2 + RFC terminée ? | Oui : `sr_get_content_id()` = hash du module set YANG (solution monitoring invalide pour les données) ; bugs B1-B6 dans `doc/etag-strategies.md` ; citation représentation → RFC 8040 §3.4.1.2 ; If-Match : verrou **avant** lecture (TOCTOU). |
| 2027-01-01 | Propriétaire | Les ETag peuvent-ils s'appuyer sur le `mtime` ? | Non, le plugin JSON n'est pas garanti. |
| 2027-01-01 | Agent | etag-sans-thread : quelle solution retenir ? | En attente à cette date ; décision du 2027-01-02 ci-dessus (SHA-256 + `lyd_print_clb`). |
| 2027-01-01 | Audit | Les tests suspects doivent-ils être corrigés avant les nouveaux tests ? | Oui : un oracle qui entérine un écart RFC ne doit pas servir de référence de conformité. |
