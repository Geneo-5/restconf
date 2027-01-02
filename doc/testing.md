# Stratégie de test — restconf

**Statut :** document vivant, mis à jour le 2027-01-01 UTC
**Périmètre :** stratégie et gates ; aucune exécution de build ou de test n’est affirmée dans cette passe.

Le projet multiplie les stratégies : tests unitaires Criterion, intégration contre un
repo sysrepo isolé, e2e avec HAProxy TLS et h2c, fuzzing local, sanitizers et
packaging dans un environnement jetable. La couverture fonctionnelle reste partielle ;
aucun pourcentage ne doit être présenté comme une mesure du HEAD sans réexécution.

## Principes

- **Un oracle par comportement** : statut HTTP, headers, corps, effet sur le datastore,
  absence d’effet hors bande, absence de hang, de fuite ou de crash.
- **Isolation** : repo sysrepo, ports, processus, utilisateurs NACM, clés JWT et
  certificats sont propres à chaque test. Aucun `pkill` global ni partage d’état running/candidate.
- **Fail-closed** : zéro test, skip inattendu, échec d’outil, pipeline masqué, hang,
  sanitizer ou artefact non traité doit faire échouer le gate.
- **Preuve** : pour chaque exécution, journaliser HEAD, commandes, codes de sortie,
  nombre de tests/skips et artefacts. Une présence de test ou un rapport historique
  ne prouve pas son exécution.
- **Sécurité des tests** : jamais de clé JWT de production, de recovery user par défaut,
  de TLS non vérifié ou de proxy exposé sur toutes les interfaces.

## Pyramide et gates

```text
unitaires Criterion
  → intégration routeur + sysrepo isolé + client h2c réel
  → e2e HAProxy TLS + h2c isolé
  → fuzz + ASan/UBSan/LSan
  → packaging dans conteneur/VM jetable
  → gates PR requis
```

| Niveau | Objectif | Outils et oracle | État actuel à ne pas surestimer |
|---|---|---|---|
| Unitaires | Fonctions pures, parsing, encodage, JWT, config, ETag | Criterion ; assertions exactes sur retour, sortie et erreur | Suite présente, mais plusieurs oracles suspects et helpers à corriger |
| Intégration | Routeur, sysrepo, NACM, datastores, RPC, threads | Serveur h2c réel + repo sysrepo isolé ; effets et fermeture vérifiés | Suite présente mais conditionnée et souvent centrée sur le recovery ; validation runtime à faire |
| E2E | Topologie proxy TLS → h2c, CRUD, SSE, JWT | pytest + HAProxy + client HTTP/2 ; statut, headers, corps et datastore | Gate présent ; isolation et assertions à renforcer |
| Fuzz | Parsing, media types, query, auth, bind | libFuzzer/AFL++, coverage feedback, crashes/hangs/sanitizers | Harnais locaux présents ; codes de sortie et oracles à corriger |
| Sanitizers | Mémoire, UB, leaks | ASan/UBSan sur ctest+e2e ; LSan dédié | ASan/UBSan présent, mais `detect_leaks=0` dans la CI |
| Packaging | Installation propre, postinst, systemd, HAProxy | DESTDIR + `.deb` + conteneur/VM ; installation et démarrage réels | Tests de layout présents, pas de validation runtime complète |

## Priorités de cas de test

### P0 — mémoire, sécurité et gates

| Cas | Couche | Oracle attendu | Référence historique |
|---|---|---|---|
| Réponse HTTP/2 > 65535 octets avec `WINDOW_UPDATE` différé, EOF et `RST_STREAM` | Intégration + ASan | Aucune UAF, fermeture propre, pas de slot réutilisé | `S01`, `S15` |
| Fermeture/RST d’un stream SSE | Intégration + ASan | Pas de double free, `on_close` appelé une fois | `S02` |
| Deux utilisateurs NACM sur le fanout SSE | E2E | Chaque abonné ne reçoit que son arbre autorisé | `S03`, `S24` |
| JWT `aud` absent/incorrect/multiple, `kid` absent/invalide, rotation | Unitaire + e2e | 401 et aucune sélection de clé incorrecte | `S04`–`S07` |
| Backend keyring avec payload > 512 octets | Unitaire/intégration keyring | Rejet ou allocation/retry, aucun over-read | `S06` |
| Backend fichier avec `iss` contenant `../` | Unitaire | Rejet, aucun chemin hors du répertoire de clés | `S07` |
| Corps non authentifié illimité, routes publiques et clients lents | Intégration | 413 ou borne globale, pas de monopolisation de la boucle | `S08`, `S22`, `S23` |
| Zéro test, skip, pipeline fuzz, hang ou leak | Gate CI | Échec explicite du job | `T01`–`T04`, `T21` |

### P1 — intégrité des données et contrats

| Cas | Couche | Oracle attendu | Référence historique |
|---|---|---|---|
| PUT `/temperature` avec corps `oven:oven` | Intégration | Seule la cible est modifiée ; les frères restent intacts | `B03` |
| Corps multi-racines, prédicats, POST/DELETE multiples | Unitaire + intégration | Rejet 400/409 selon le contrat, aucune instance hors URI modifiée | `B04`, `B05` |
| RPC/action avec input/output mandatory et action imbriquée | Intégration | Contrôle NACM et exécution visent le bon nœud | `B06`, `B07` |
| running/candidate/startup/operational avec ETag et verrous | Intégration | Validateur et verrou du datastore réel ; pas de lost update | `B08`–`B12`, `B17`, `B18`, `B34` |
| URI `%00`, query > 255 octets, listes à 9 clés, guillemets XPath | Unitaire + intégration | Rejet ou conversion exacte, jamais de troncature silencieuse | `S11`, `S12`, `B13`–`B15` |
| Media types `q=0`, wildcards, HEAD/OPTIONS, 204/304, `Location` | Unitaire + e2e | Négociation et contrats HTTP exacts | `B20`, `B26`–`B32`, `B37` |
| Notifications avec enfants complets et enveloppe SSE | Intégration + e2e | Payload complet, XML/libyang cohérent, pas de perte d’enfant | `B22`, `B23` |

### P2 — profils résiduels et deployment

- SSE standard `Accept: text/event-stream`, URI de monitoring qualifiées, `location`
  absolue et capabilities (`B21`, `B24`, `B25`, `B35`, `B38`).
- Installation Release avec keyring de production, `DESTDIR`, postinst, sysrepo,
  systemd et HAProxy dans un environnement jetable (`T08`–`T11`, `T17`).
- Isolation e2e, utilisateurs non recovery, certificats vérifiés, ports et processus
  uniques (`T10`, `T22`).
- Inventaire des modules YANG, datastores, métadonnées et profils de notifications
  non implémentés ; ne pas annoncer une capability absente.

## Correction préalable des oracles

Avant d’ajouter de la couverture, corriger les tests qui figent un comportement suspect :
prédicat ignoré (`test/test_encode_tree.c`), mapping NACM PUT (`test/test_nacm.c`),
startup inscriptible (`test/test_datastores.c`), chemin de clé brut (`test/test_auth.c`)
et helper `craft()` sous-alloué. Ces corrections sont des chantiers de code/tests ;
cette passe documentaire ne les a pas exécutées.

## Mesure de couverture

`doc/coverage-2027-01-01.md` est un **rapport historique**, pas une mesure du HEAD
courant. `scripts/coverage.sh` conserve actuellement un maximum par fichier entre deux
jeux d’objets au lieu d’unir les lignes exécutées. Avant tout seuil CI :

1. union des ensembles de lignes et branches, avec gestion des échecs `gcov` ;
2. réexécution sur un HEAD identifié et journal des commandes ;
3. séparation couverture unitaire/intégration/e2e/fuzz ;
4. seuil seulement après stabilisation et correction des oracles.

## Exécution quand l’environnement est disponible

Les commandes de build et les gates sont celles d’`AGENTS.md` :
`scripts/bootstrap.sh`, configuration CMake out-of-source, `cmake --build build`,
`ctest --test-dir build --output-on-failure`, cibles `format-check`, `cppcheck`,
`clang-tidy`, `complexity`, puis `scripts/gcc16-build.sh` et les gates e2e/fuzz
appropriés. **Ces commandes n’ont pas été exécutées dans la passe documentaire.**

## Auto-audit

Le protocole d’auto-audit de l’agent principal et des sous-agents est décrit dans
[agent-audit.md](agent-audit.md). Les points correspondants sont dans le groupe de
roadmap `self-audit`.
