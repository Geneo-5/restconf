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

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Audit | Les tests suspects doivent-ils être corrigés avant les nouveaux tests ? | Oui : un oracle qui entérine un écart RFC ne doit pas servir de référence de conformité. |
