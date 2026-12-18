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
   points déplacés, index mis à jour).
2. **Archivage** : quand tous les points d'un groupe sont `done` (ou
   explicitement `wontfix`), passer `Status: archived`, renseigner `Archived:`, déplacer le fichier dans
   `archive/` **sans le numéro**, mettre à jour l'index ci-dessous. Ne jamais
   supprimer un groupe archivé.
3. **Blocage** : un point `ambiguous` ou `complex` qu'on ne maîtrise pas ne
   s'attaque pas seul — on exporte (bloc `export`), on attend la réponse, on la
   consigne dans **Q&A**, puis on attaque.
4. **Réordonnancement** : changer la position d'un groupe = renommer
   `groups/NN-slug.md` en `groups/MM-slug.md` + mettre à jour l'index. Le numéro
   n'apparaît nulle part ailleurs — ni dans les points, ni dans les références,
   ni dans les commits.
5. **Index** : l'index ci-dessous est la seule vue globale ; il se met à jour à
   chaque création, réordonnancement, scindement ou archivage de groupe.

## Index

Groupes archivés : `skeleton-build` (archivé le 2026-12-16), `ci-keyring-option`
(archivé le 2026-12-16), `jwt-profile` (archivé le 2026-12-16).

| Position | Groupe | Sujet | Statut | Points |
|---|---|---|---|---|
| 00 | ci-stabilization | Stabiliser le CI | active | criterion-worker-reentry (in_progress), bootstrap-python3-venv (todo) |
| 01 | nacm-8341 | NACM & JWT→utilisateur | active | map-identity (done), apply-in-flux (in_progress), filtered-reads (in_progress), filtered-notifications |
| 02 | rfc8040-core | RFC 8040 cœur | active | listener-h2c (done), root-discovery (done), media-types-encoding (in_progress), plain-patch (in_progress), methods-routing (in_progress), content-param (done), depth-param (done), fields-param, insert-point, location-header (done), put-creation-status (done), xml-multi-instance, leaf-default-get, operations-listing, entity-tag-datastore (done), too-big-413 (done), status-caching (done), structured-errors (done), read-query-params (done), capabilities (done), monitoring, notifications |
| 03 | sysrepo-8527 | sysrepo & RFC 8527 | active | session-lifecycle (in_progress), datastores-8527 (in_progress), with-defaults-operational (done), with-origin (done), libyang-context (done), errors-atomicity |
| 04 | abstractions-ci | Abstractions & CI | active | couches (in_progress), headers-refcounted, drop-body-pre-auth, config-libconfig, doxygen, thread-model, ci-github (done), ebios-review |
| 05 | tests | Stratégie de tests | active | unit-tests (in_progress), integration-tests, e2e-gate, fuzz-serialization, sanitizers-gate |
| 06 | ansi-deployment | ANSSI traceability & déploiement | active | ansi-audit (done), install-packaging, reverse-proxy |
