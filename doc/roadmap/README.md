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
(archivé le 2026-12-18), `rfc8040-core` (archivé le 2027-01-01), `sysrepo-8527`
(archivé le 2027-01-01), `abstractions-ci` (archivé le 2027-01-01), `tests`
(archivé le 2027-01-01), `ansi-deployment` (archivé le 2027-01-01),
`audit-janvier-2027` (archivé le 2027-01-01).

Les groupes archivés sont des **instantanés historiques en lecture seule** et ne
décrivent pas le HEAD courant. Leurs affirmations sur threads, NCID, datastores,
RPC, plugins ou xfail ne doivent pas être utilisées comme état actuel. Les alias
S/B/T du rapport d’audit sont historiques ; les slugs des groupes actifs sont les
références de travail.

L’ordre des positions suit les priorités : sécurité/mémoire et NACM (P0), intégrité
des données et tests (P1), contrats résiduels (P2), puis documentation et auto-audit.
Les groupes transverses ajoutés après coup sont annexés en fin de backlog (slug
`single-loop-sysrepo`) sans renuméroter les groupes existants.

| Position | Groupe | Sujet | Statut | Points |
|---|---|---|---|---|
| 00 | security-remediation | Sécurité, mémoire et exposition (P0) | active | http2-sse-memory (in_progress), jwt-keyring-audience (in_progress), nacm-notifications (in_progress), http-resource-deployment (in_progress), gate-integrity (in_progress), supply-chain-deployment (in_progress) |
| 01 | nacm-8341 | NACM & JWT→utilisateur | active | map-identity (in_progress), apply-in-flux (in_progress), filtered-reads (in_progress), filtered-notifications (blocked) |
| 02 | data-integrity | Intégrité des données et contrats (P1) | active | edit-target-cardinality (in_progress), validator-datastore-contract (in_progress), uri-query-parsing (in_progress), http-method-contract (in_progress), test-quality (in_progress), etag-sans-thread (in_progress), lock-probe-fail-open (todo), edit-preconditions-datastore (todo), preconditions-parsing (todo) |
| 03 | test-strategy | Stratégie de test et gates | active | test-pyramid (in_progress), unit-oracles, integration-security, e2e-isolation, fuzz-sanitizers (in_progress), packaging-coverage |
| 04 | protocol-residuals | Notifications, monitoring et contrats résiduels (P2) | active | notification-sse-contract (in_progress), monitoring-capability-matrix, http-wire-contract, notification-filter-exceptions (blocked), defaults-origin-metadata, datastore-inventory, yang-library-inventory, bearer-challenge-contract (in_progress) |
| 05 | rfc-profiles-audit | Audit NMDA, NACM et profils associés | active | datastore-profile (in_progress), with-origin-defaults (in_progress), yang-library-nmda, nacm-enforcement (in_progress), jwt-rfc9068 (in_progress), immutability-profile (blocked), yang-references (done), bearer-methods (in_progress), yang-push-profile (in_progress), netconf-binding-scope (done) |
| 06 | rfc8040-audit | Audit de cohérence RFC 8040 | active | transport-profile (in_progress), operation-uri (in_progress), query-matrix, method-response-contract, conditional-metadata, error-contract, monitoring-capabilities, notification-profile (in_progress), uri-xpath (in_progress), doc-state (in_progress) |
| 07 | rfc8040-completeness | Ressources YANG, métadonnées et coexistence RFC 8040 | active | schema-resource, yang-library-rfc8040, metadata-encoding, netconf-coexistence (done) |
| 08 | notification-actions | Tâches simples de notifications | active | notification-sse (in_progress), notification-subscriptions, notification-yang-push, notification-thread-budget, notification-configured-profile |
| 09 | profile-actions | Tâches simples NMDA, NACM, JWT et Bearer | active | nacm-read-write (in_progress), nacm-globals-recovery (in_progress), jwt-rfc9068-inventory (done), jwt-keyring-issuer (in_progress), immutability-backend-control (blocked), immutability-rfc-checklist (blocked), bearer-401-challenge (in_progress), bearer-refresh-auth (done), jwt-profile-doc (in_progress) |
| 10 | documentation-reconciliation | État courant et historique | active | readme-status (in_progress), architecture-current (in_progress), rfc-current-vs-history (in_progress), jwt-current-target (in_progress), dependencies-proxy-coverage (in_progress), source-comments-reconciliation |
| 11 | self-audit | Auto-audit de l’agent et des sous-agents | active | agent-context-contract (done), agent-independent-review (in_progress), agent-gate-evidence, agent-roadmap-consistency |
| 12 | single-loop-sysrepo | Boucle unique epoll et zéro thread sysrepo (transverse) | active | single-loop-profile (in_progress), epoll-event-pipe, oper-no-subs-push, change-subscription-removal, nacm-write-isolation (blocked), rpc-notif-wait-profile, yang-push-thread-exclusion (blocked), oper-push-atomicity, single-loop-dynamic-validation, zero-thread-scope (blocked) |
