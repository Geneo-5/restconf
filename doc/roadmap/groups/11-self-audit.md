# self-audit — Auto-audit de l’agent et des sous-agents

**Status:** active
**Created:** 2027-01-01
**Archived:** —

Protocole et points de contrôle pour renforcer ou changer le point de vue de l’agent
principal. Le document de référence est `doc/agent-audit.md`. Les sous-agents `explore`
sont utilisés en lecture seule pour contre-examiner les constats, sans build ni test.

## Items

### agent-context-contract — Contrat de contexte avant délégation
**Status:** done
**Complexity:** simple
**Export:** oui

Documenter le contexte obligatoire : projet, branche, HEAD complet, date UTC, périmètre,
autorisations, sources RFC/errata, CWE/CERT-C, distinctions statique/inférence/décision,
inconnues, Q&A et livrable avec preuve `fichier:ligne`. Le modèle est dans
`doc/agent-audit.md`.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Passe en lecture seule : aucun build,
test, sanitizer ou gate.
Tu es un sous-agent explore en lecture seule. Avant de répondre, reprends ce contexte :
projet /Users/melanie/Documents/restconf, branche muse/h2c, HEAD
e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC, passe
documentation sans build/test. Lis doc/agent-audit.md et le rapport audit-janvier-2027.
Question : quelle est la qualité des preuves et des qualifications ? Ta mission : vérifier que chaque affirmation a une preuve fichier:ligne et distinguer
constat statique, inférence, décision propriétaire et information inconnue. Livrable :
liste des réserves et contre-exemples, sans modifier aucun fichier.
```

### agent-independent-review — Contre-exemple indépendant
**Status:** in_progress
**Complexity:** complex
**Export:** oui

Demander à un sous-agent d’essayer de prouver faux les constats de l’agent principal,
notamment les cycles HTTP/SSE, JWT/NACM, NMDA/notifications, gates/supply chain et la
cohérence des slugs/index. Conserver les désaccords dans Q&A avant tout changement de
statut ou de priorité.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Passe en lecture seule : aucun build,
test, sanitizer ou gate.
Tu es un reviewer indépendant en lecture seule. Ne modifie aucun fichier et n’exécute
aucun build/test. Reprends le projet /Users/melanie/Documents/restconf, la branche muse/h2c, le HEAD
e31b698fca7341324e6114693a36cbdeb4713b82 et le périmètre de doc/agent-audit.md. Question : peux-tu prouver faux les constats du rapport audit-janvier-2027 ? Pour cela, recherche un cycle de vie
HTTP/SSE incorrect, un contrôle JWT/NACM manquant, un support backend supposé, un gate
qui peut être vert sans test ou une référence documentaire erronée. Livrable : constats
avec slug stable et preuve fichier:ligne, en distinguant fait, inférence et inconnu.
```

### agent-gate-evidence — Preuve des gates et des exécutions
**Status:** todo
**Complexity:** complex
**Export:** oui

Vérifier que chaque job est déclenché sur PR, que les outils obligatoires sont requis et
que zéro test, skip, échec de pipeline, hang, leak ou échec `gcov` ne peut produire un
vert. Si l’exécution est autorisée, journaliser HEAD, commandes, codes de sortie et artefacts.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Passe en lecture seule : aucun build,
test, sanitizer ou gate.
Tu es un auditeur CI en lecture seule sauf si une exécution est explicitement autorisée.
Contexte : la passe actuelle est documentaire et aucun gate n’a été exécuté. Lis
.github/workflows/ci.yml, CMakeLists.txt, scripts/fuzz.sh, scripts/coverage.sh et
doc/testing.md. Question : quel job peut réussir sans test effectif ou masquer un échec ?
Livrable : tableau job → preuve fichier:ligne → code de sortie → lacune et correction
fail-closed ; ne pas affirmer qu’un gate est vert sans exécution journalisée.
```

### agent-roadmap-consistency — Cohérence de la roadmap
**Status:** todo
**Complexity:** simple
**Export:** non

Contrôler après chaque réorganisation : slugs uniques, index complet, parents/enfants
indexés, aucun numéro de groupe dans les références, archives non réécrites, statuts `done`
compatibles avec les réserves et exports auto-contenus.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Audit | Pourquoi utiliser un sous-agent ? | Pour obtenir un contre-exemple indépendant et réduire les angles morts de l’agent principal, sans lui donner le droit de modifier le dépôt. |
