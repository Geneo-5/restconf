# Roadmap — format et règles

La roadmap est découpée en **groupes** (`groups/NN-slug.md`). Le numéro `NN` est la **position
dans la backlog** : il change à tout moment (réordonnancement = renommage du
fichier + mise à jour de l'index) et **disparaît à l'archivage** (les fichiers
archivés n'ont pas de numéro). Il **ne doit jamais apparaître dans les
références** — commits, exports, AGENTS.md, Q&A, docs. Les points sont
identifiés par des **slugs stables** (premier mot du titre `### slug — Titre`) qui ne changent
jamais.

## Structure

```
doc/roadmap/
├── README.md          ← ce fichier (format + index)
├── groups/            ← groupes actifs, nom = position + slug (NN-slug.md)
│   └── NN-slug.md
└── archive/           ← groupes terminés, SANS numéro (lecture seule)
```

## Format d'un groupe

```markdown
# slug — Titre du groupe

**Status:** active | archived
**Created:** YYYY-MM-DD
**Archived:** YYYY-MM-DD | —

## Items

### slug — Titre du point
**Status:** todo | in_progress | blocked | done
**Complexity:** simple | complex | ambiguous
**Export:** oui | non

Description du point.

```export
Prompt auto-contenu pour un autre agent (contexte + question + ce qu'on attend
en retour).
```

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
```

- **Complexity** : `simple` (exécution directe), `complex` (beaucoup de travail,
  mais bien défini), `ambiguous` (décision ou information manquante — ne pas
  attaquer seul).
- **Export** : `oui` si le point a un bloc `export` — c'est lui qu'on colle à un
  autre agent/modèle.
- Le bloc `export` doit être **auto-contenu** : l'agent destinataire ne doit
  rien deviner sur le contexte (projet, RFCs, contraintes, livrable attendu).
- La section **Q&A** enregistre chaque échange : date, origine (qui a posé la
  question / qui a répondu), question, réponse synthétisée. Garder les réponses
  courtes ; pointer vers les fichiers/commits pour le détail.

## Règles

1. **Découpage** : un groupe ne doit pas grossir indéfiniment — si un groupe
   dépasse ~10 points ou mélange des sujets, le scinder en deux (nouveaux slugs,
   points déplacés, index mis à jour). Un point `complex` peut être conservé comme
   synthèse parent, avec des enfants `simple` portant de nouveaux slugs ; les
   parents et les enfants sont tous indexés.
2. **Archivage** : quand tous les points d'un groupe sont `done` (ou
   explicitement `wontfix`), passer `Status: archived`, renseigner `Archived:`, déplacer le fichier dans
   `archive/` **sans le numéro**, mettre à jour l'index ci-dessous. Ne jamais
   supprimer un groupe archivé.
3. **Blocage** : un point `ambiguous` ou `complex` qu'on ne maîtrise pas ne
   s'attaque pas seul — on exporte (bloc `export`), on attend la réponse, on la
   consigne dans **Q&A**, puis on attaque. Quand une réponse lève le blocage,
   reclasser le point en `todo` ou `in_progress` ; conserver `blocked` seulement
   pour une dépendance encore indisponible ou une décision explicitement en
   attente. `Export: oui` exige un bloc `export` encore utile.
4. **Réordonnancement** : changer la position d'un groupe = renommer
   `groups/NN-slug.md` en `groups/MM-slug.md` + mettre à jour l'index. Le numéro
   n'apparaît nulle part ailleurs — ni dans les points, ni dans les références,
   ni dans les commits.
5. **Index** : l'index ci-dessous est la seule vue globale ; il se met à jour à
   chaque création, réordonnancement, scindement ou archivage de groupe.

## Index

Groupes archivés : `skeleton-build` (archivé le 2026-12-16), `ci-keyring-option`
(archivé le 2026-12-16), `jwt-profile` (archivé le 2026-12-16), `ci-stabilization`
(archivé le 2026-12-18).

| Position | Groupe | Sujet | Statut | Points |
|---|---|---|---|---|
| 00 | nacm-8341 | NACM & JWT→utilisateur | active | map-identity (done), apply-in-flux (done), filtered-reads (done), filtered-notifications |
| 01 | rfc8040-core | RFC 8040 cœur | active | listener-h2c (done), root-discovery (todo), media-types-encoding (in_progress), plain-patch (in_progress), methods-routing (in_progress), content-param (done), depth-param (done), fields-param (done), insert-point (todo), location-header (in_progress), put-creation-status (in_progress), xml-multi-instance, leaf-default-get, operations-listing, entity-tag-datastore (in_progress), too-big-413 (done), status-caching (in_progress), structured-errors (in_progress), read-query-params (in_progress), capabilities (in_progress), monitoring, notifications |
| 02 | sysrepo-8527 | sysrepo & RFC 8527 | active | session-lifecycle (in_progress), datastores-8527 (in_progress), with-defaults-operational (in_progress), with-origin (in_progress), libyang-context (done), errors-atomicity |
| 03 | abstractions-ci | Abstractions & CI | active | couches (in_progress), headers-refcounted, drop-body-pre-auth, config-libconfig, doxygen, thread-model (in_progress), sysrepo-worker-doc (done), ci-github (done), ebios-review (in_progress) |
| 04 | tests | Stratégie de tests | active | unit-tests (in_progress), integration-tests, e2e-gate, fuzz-serialization, sanitizers-gate |
| 05 | ansi-deployment | ANSSI traceability & déploiement | active | ansi-audit (done), install-packaging, reverse-proxy |
| 06 | rfc8040-audit | Audit de cohérence RFC 8040 | active | transport-profile (in_progress), operation-uri, query-matrix, method-response-contract, conditional-metadata, error-contract, monitoring-capabilities, notification-profile (in_progress), uri-xpath (done), doc-state (done) |
| 07 | rfc-profiles-audit | Audit NMDA, NACM et profils associés | active | datastore-profile (in_progress), with-origin-defaults (in_progress), yang-library-nmda, nacm-enforcement (in_progress), jwt-rfc9068 (done), immutability-profile (blocked), bearer-methods (in_progress), yang-push-profile (in_progress), netconf-binding-scope (done), yang-references (done) |
| 08 | rfc8040-completeness | Ressources YANG, métadonnées et coexistence RFC 8040 | active | schema-resource, yang-library-rfc8040, metadata-encoding, netconf-coexistence (done) |
| 09 | notification-actions | Tâches simples de notifications | active | notification-sse, notification-subscriptions, notification-yang-push |
| 10 | profile-actions | Tâches simples NMDA, NACM, JWT et Bearer | active | nacm-read-write (in_progress), nacm-globals-recovery (in_progress), jwt-rfc9068-inventory (done), jwt-keyring-issuer (done), immutability-backend-control (blocked), immutability-rfc-checklist (blocked), bearer-401-challenge (in_progress), bearer-refresh-auth (done), jwt-profile-doc (done) |
