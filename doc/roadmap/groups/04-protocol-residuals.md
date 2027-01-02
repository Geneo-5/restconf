# protocol-residuals — Notifications, monitoring et contrats résiduels (P2)

**Status:** active
**Created:** 2027-01-01
**Archived:** —

Points résiduels du rapport `audit-janvier-2027` et compléments d’inventaire. Les
profils non implémentés restent ouverts ; la présence d’un module ou d’un SSE de base
ne vaut pas conformité du profil complet.

## Items

### notification-sse-contract — SSE, notifications et URI
**Status:** in_progress
**Complexity:** complex
**Export:** oui

Couvrir `B21`–`B24` et `B38` : `Accept: text/event-stream` rejeté, copie superficielle
des notifications, enveloppe XML SSE manuelle, URI de monitoring non qualifiée et
construction du resource streams/URI relative. Livrable : tests de payload complet,
négociation SSE et URI absolue/qualifiée avec libyang.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert RESTCONF notifications RFC 8040 §§6/9 et libyang. Lecture seule.
Contexte : un SSE de base existe mais Accept standard, duplication et enveloppe XML
sont partiels ; les routes de monitoring utilisent un chemin non qualifié. Lis
src/router.c, src/encode.c, src/store.c et yang/ietf-restconf-monitoring@2017-01-26.yang.
Alias B21–B24/B38. Question : quels contrats de negotiation, duplication récursive,
enveloppe libyang, URI et location sont requis ? Livrable : tests avec enfants de
notification complets et URI attendues, en distinguant constat statique et sortie libyang.
```

### monitoring-capability-matrix — Monitoring et capabilities
**Status:** todo
**Complexity:** complex
**Export:** oui

Couvrir `B35` et les points existants `monitoring-capabilities`, `schema-resource`,
`yang-library-rfc8040` et `yang-library-nmda` : publication best-effort, module et
capabilities obligatoires, inventaire des modules/submodules, schemas, `content-id`
et provenance YANG. Livrable : matrice capability → ressource → test → preuve backend.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert YANG library RFC 8525 et monitoring RFC 8040 §§9–10. Lecture seule.
Contexte : le serveur peut continuer si la publication monitoring échoue et l’inventaire
installé n’est pas prouvé par le dépôt. Lis src/router.c, src/encode.c, yang/README.md
et scripts/common.sh. Alias B35. Question : quelle matrice des modules, capabilities,
resources, schemas, content-id et provenance faut-il tester ? Livrable : tableau avec
références RFC et dépendances backend, sans annoncer une capability absente.
```

### http-wire-contract — URL, cache et réponses de transport
**Status:** todo
**Complexity:** complex
**Export:** non

Couvrir `B25`–`B27` et `B29` : duplication du préfixe `external-url`, `Location`
omis/tronqué, `Cache-Control` absent sur erreurs uniformes, Content-Length sur 204/304
et OPTIONS uniforme. Livrable : tests de headers et corps sur toutes les réponses,
y compris celles générées hors `rc_router_finish()`.

### notification-filter-exceptions — Filtrage et exceptions des abonnements
**Status:** blocked
**Complexity:** complex
**Export:** oui

Complément manquant : filtrage par abonné, exclusion des event records non lisibles,
terminaison d’abonnement en cas de perte de droit, notifications d’état non filtrées et
cycle de vie `configured`. Dépend de `filtered-notifications` et de `notification-profile` ;
ne pas débloquer tant que ces profils ne sont pas tranchés.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert RFC 8341 §3.4.6 et RFC 8639 §§2.1/2.5/2.7. Lecture seule.
Contexte : SSE et abonnements ont des cycles de vie différents ; les notifications
d’état ne sont pas filtrées de la même façon que les event records de données.
Lis le groupe `nacm-8341`, le groupe `notification-actions` et le point
`notification-profile` du groupe `rfc8040-audit`. Question : quelle matrice de filtrage,
terminaison et configured faut-il conserver ? Livrable : décisions et tests, avec
blocage explicite si le profil n’est pas tranché ; ne pas modifier les archives.
```

### defaults-origin-metadata — Defaults, origin et métadonnées
**Status:** todo
**Complexity:** complex
**Export:** non

Complément manquant : matrice `/data` versus operational pour `with-defaults`,
héritage et top-level de `origin`, valeurs non supportées et encodage XML/JSON de
`default`, `origin` et `immutable`. Relier à `with-origin-defaults` et
`metadata-encoding` sans dupliquer leurs slugs.

### datastore-inventory — Inventaire des datastores et méthodes
**Status:** todo
**Complexity:** complex
**Export:** non

Complément manquant : inventorier les datastores sysrepo réellement exposés, leurs
méthodes autorisées, la correspondance `/data` ↔ operational, les résidus `intended`,
`system`, factory-default/reset et startup. Ne pas déduire le support du seul enum.

### yang-library-inventory — Inventaire YANG et schemas
**Status:** todo
**Complexity:** complex
**Export:** non

Complément manquant : modules/submodules, révisions, features, deviations, schemas,
URL/media type, authentification/NACM et `content-id`. Relier à `yang-library-rfc8040`,
`yang-library-nmda` et `schema-resource` sans dupliquer leurs slugs.

### bearer-challenge-contract — Challenge Bearer exact
**Status:** in_progress
**Complexity:** simple
**Export:** oui

Complément manquant : chemins qui émettent réellement le challenge, exception sans
token, token invalide, grammaire `1*SP` et chaîne actuelle `Bearer, error="invalid_token"`.
Le challenge existe dans le chemin auth-only ; les validations précoces restent un résidu.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert OAuth Bearer RFC 6750 §§2–3 et RESTCONF RFC 8040 §7.1. Lecture seule.
Contexte : rc_router_pose_bearer_challenge est appelé par rc_router_auth_only ; sans token
le header est Bearer, avec token invalide la chaîne contient une virgule avant error.
Lis src/router.c:1811-1847 et src/auth.c:410-428. Question : quelle grammaire et quels
chemins doivent être alignés, sans confondre absence de token et token invalide ?
Livrable : tableau chemin → header exact → test, avec réserve sur les validations précoces.
```

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Audit | Le SSE de base clos-il filtered-notifications ? | Non : le filtrage par abonné et les exceptions RFC 8639 restent bloqués par le profil de notifications. |
| 2027-01-01 | Agent | notification-filter-exceptions : quel profil de filtrage, terminaison et configured retenir ? | En attente de `filtered-notifications` et `notification-profile` ; conserver `blocked` et l’export jusqu’à leur arbitrage, sans modifier les archives. |
