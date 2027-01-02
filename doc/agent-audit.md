# Auto-audit de l’agent et des sous-agents

**Statut :** protocole vivant, mis à jour le 2027-01-01 UTC
**Objectif :** renforcer la relecture sans transformer une inférence statique en
conformité, un exploit ou un gate vert.

## Contexte obligatoire avant toute délégation

Tout prompt d’agent ou de sous-agent doit contenir :

```text
Projet / branche / HEAD complet / date UTC :
Périmètre et fichiers autorisés :
Contraintes : lecture seule ou modifications autorisées ; build/test interdits ou autorisés
Sources et sections RFC/errata à consulter :
CWE/CERT-C et gravité attendus :
Constats statiques, inférences et décisions du propriétaire à distinguer :
Inconnues, dépendances et réponses Q&A déjà consignées :
Livrable attendu, avec preuve fichier:ligne :
```

Pour une passe sans environnement de build, ajouter explicitement :
**« Aucun build, test, sanitizer, fuzz ou packaging n’a été exécuté. Ne pas revendiquer
de gate vert ni d’exploit reproduit. »**

## Protocole de relecture

1. **Agent principal** : vérifier la branche, le HEAD et le périmètre avant de lancer un sous-agent.
   Donner au sous-agent le rapport d’audit et les contraintes, pas seulement une question
   isolée.
2. **Sous-agent `explore`** : travail en lecture seule par défaut. Il doit retourner des
   constats avec slug stable et preuve `fichier:ligne`, sans modifier le dépôt.
3. **Contre-exemple** : demander au sous-agent d’essayer de prouver le résultat faux,
   y compris celui de l’agent principal. Signaler les faux positifs et les hypothèses.
4. **Qualification** : chaque affirmation porte l’une des mentions `constat statique`,
   `inférence`, `décision propriétaire`, `à vérifier dynamiquement` ou `inconnu`.
5. **Traçabilité** : une ambiguity devient `Status: blocked`, `Complexity: ambiguous`,
   `Export: oui`, avec un bloc export auto-contenu et une entrée Q&A. Ne pas deviner.
6. **Retour** : l’agent principal confronte les réponses aux sources, consigne les
   désaccords et ne change un statut que si la preuve le justifie.

## Grilles de contre-exemple

| Angle | Questions à poser au sous-agent |
|---|---|
| HTTP/mémoire | EOF, `RST_STREAM`, flow control, flush, close, ownership et réutilisation des slots ? |
| JWT/NACM | `aud`, `kid`, rotation, traversal, `sub=root`, lectures versus écritures/RPC/actions, filtrage par abonné ? |
| NMDA/notifications | Support backend réel versus présence du module, datastores, configured versus dynamique, threads et exceptions de filtrage ? |
| Gates/supply chain | Zéro test, skips, codes de sortie masqués, hangs, leaks, scripts destructeurs, secrets et dépendances non épinglées ? |
| Documentation | Slugs uniques, index complet, références sans numéro de groupe, archives non réécrites, HEAD des affirmations et exports auto-contenus ? |

## Checklist avant de conclure

- [ ] HEAD, branche, date et périmètre vérifiés.
- [ ] Chaque constat a une preuve `fichier:ligne`.
- [ ] Constat statique, inférence, décision et test dynamique sont distingués.
- [ ] Aucun build/test/sanitizer/packaging n’est affirmé dans une passe documentation.
- [ ] Si l’exécution est autorisée : commandes, codes de sortie, tests/skips et artefacts journalisés.
- [ ] Zéro test, skips, `pipefail`, hangs, leaks, isolation et secrets contrôlés.
- [ ] Aucun numéro de groupe dans les références ; archives en lecture seule.
- [ ] Ambiguïté consignée en `blocked` + export + Q&A, puis passage au point suivant.

## Trace de la passe documentaire

Des relectures ont été demandées avec un périmètre en lecture seule :
`doc-roadmap-review`, `doc-consistency-review`, `doc-test-review` et
`doc-final-review`, en plus des relectures spécialisées `audit-security`,
`audit-bugs-memory`, `audit-rfc-docs` et `audit-build-scripts`. La passe
documentaire n’a exécuté aucun build ou test. Leurs constats ont servi à créer
les chantiers documentaires et les points `self-audit` de la roadmap.
