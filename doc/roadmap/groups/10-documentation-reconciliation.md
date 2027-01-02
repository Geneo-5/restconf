# documentation-reconciliation — État courant et historique

**Status:** active
**Created:** 2027-01-01
**Archived:** —

Passe documentaire demandée le 2027-01-01. Les documents racine et les groupes actifs
sont alignés sur l’état statique connu ; les archives restent des instantanés historiques
en lecture seule. Les constats de code non corrigés restent dans les groupes d’action.

## Items

### readme-status — Statut des tests et liens de documentation
**Status:** in_progress
**Complexity:** simple
**Export:** non

Mettre à jour `README.md` et `AGENTS.md` : Criterion, existence des tests d’intégration,
e2e et fuzzers locaux, absence de fuzzing en gate CI, liens vers `doc/testing.md` et
`doc/agent-audit.md`. Ne pas prétendre à une couverture actuelle.

### architecture-current — Architecture et état des subscriptions
**Status:** in_progress
**Complexity:** complex
**Export:** non

Réconcilier `doc/architecture.md` avec les sources : headers rcbuf, body_gate/drop_body,
SSE et souscriptions existantes, worker RUNNING, push operational non atomique, exception
SSE XML, kid/aud targets et limites de budget. Conserver les réserves RFC.

### rfc-current-vs-history — RFC initial versus état courant
**Status:** in_progress
**Complexity:** complex
**Export:** non

Dater `doc/rfc-audit.md` comme audit initial et corriger les affirmations de chemin
courant : `/operations`, challenge auth-only, SSE de base, subscriptions, fields et
conversion URI→XPath. Ne pas réécrire les archives.

### jwt-current-target — JWT : cible versus implémentation
**Status:** in_progress
**Complexity:** complex
**Export:** non

Aligner `doc/jwt-profile.md` : claims actuels `iss`/`sub`/`exp`, `aud`/`kid` non validés,
challenge implémenté, backend fichier `<dir>/<iss>`, `RC_ISS_MAX=31`, NCID extrait et
propagé. `client_id` est OPTIONAL ; les formats `<ALG>:<kid>` et `<hex(iss)>/...` sont
la cible.

### dependencies-proxy-coverage — Dépendances, proxy et couverture
**Status:** in_progress
**Complexity:** complex
**Export:** non

Corriger `doc/dependencies.md` (examples/plugind activés, tags mutables, bootstrap non
idempotent), `doc/reverse-proxy.md` et `packaging/restconf.conf` (h2c non garanti isolé,
external-url sans duplication), et marquer `doc/coverage-2027-01-01.md` comme historique.

### source-comments-reconciliation — Comments de source à aligner
**Status:** todo
**Complexity:** simple
**Export:** non

Point réservé à une passe de code/commentaires : `src/main.c`, `src/router.c`,
`src/router.h`, `src/config.h`, `src/http.h`, `src/store.h` et `src/auth.h` contiennent
des commentaires obsolètes ou trop absolus (RPC, queries, 401 uniforme, ownership,
atomicité, claims). Aucun fichier `src/` n’est modifié dans la présente passe
documentaire ; créer un correctif séparé avec revue.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Audit | Faut-il réécrire les archives pour les aligner ? | Non : elles sont des instantanés historiques en lecture seule ; ajouter une note dans l’index si nécessaire. |
