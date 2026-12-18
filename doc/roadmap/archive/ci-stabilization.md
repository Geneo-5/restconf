# ci-stabilization — Stabiliser le CI

**Status:** archived
**Created:** 2026-12-17
**Archived:** 2026-12-18

Priorité 1 : le CI doit être vert avant tout autre chantier. Deux échecs connus,
reproduits localement dans un conteneur `ubuntu:24.04` jetable (même
environnement
que le job `tests` du CI). Ne pas attaquer les autres points tant que ces deux
points ne sont pas `done`.

## Items

### criterion-worker-reentry — Re-entrée du worker criterion (job tests)
**Status:** done
**Complexity:** complex
**Export:** non

Le job `tests` du CI échoue avec :

```
criterion: Re-entering criterion from a test worker. This is a catastrophic bug, please report it on the issue tracker.
Bailing out to avoid fork-bombing the system.
criterion: Could not spawn test instance: Protocol error
```

Reproduit dans un conteneur `ubuntu:24.04` jetable ( criterion 2.4.1-2build2,
boxfort **statique** — même version que Kali mais résultat différent ). Kali
local passe ( 50/50 ) ; le conteneur échoue ( exit 8 ). Correction locale
commitée ( initialize AVANT handle_args ; exit code `rc == 0` ) — **ne suffit
pas** dans le conteneur. Diagnostic fait : le main stock d'Ubuntu délègue à
boxfort sans appeler `criterion_run_all_tests` lui-même ; pistes ouvertes :
(a) laisser criterion fournir son main via le `.a` statique au lieu d'un main
maison ; (b) vérifier quel artefact pkg-config sélectionne sur Ubuntu ;
(c) vérifier `-Bsymbolic-functions` réel ; (d) inspecter comment boxfort spawn
les workers. **Ne pas supprimer `test/main.c` sans vérifier que le lien passe**
( le `.so` ne fournit pas de main ). Critère : build + `ctest` verts dans le
conteneur ubuntu ET localement.

**Résolu (2026-12-17)** : cause trouvée — le main stock de criterion délègue
tout à `criterion_handle_args(argc, argv, true)` ( qui spawn les workers via
boxfort et retourne le code de sortie ) et n'appelle **jamais**
`criterion_run_all_tests` lui-même. Notre `test/main.c` appelait handle_args
ET run_all_tests → double entrée → abort « Re-entering criterion from a test
worker » dans le worker. Correction : suppression de `test/main.c` — le lien
utilise le main stock exporté par `libcriterion.so` ( présent aussi sur Kali ).
Vérifié dans le conteneur ubuntu:24.04 jetable ( 100% tests passés ) ET
localement
( 50/50 ). Le glob `test/*.c` retire automatiquement la source.

### bootstrap-python3-venv — Job tests sans python3-venv
**Status:** done
**Complexity:** simple
**Export:** non

Le job `tests` du CI n'installe PAS `python3-venv` → `scripts/bootstrap.sh`
échoue à la ligne 79 ( `python3: command not found` créant le venv lizard ) sur
les runs à cache froid — **avant même** configure/build/ctest. Correction :
installer `python3-venv` dans le job `tests` ( comme le job `static` le fait )
ou rendre bootstrap tolérant à l'absence de python3 pour lizard ( sauter avec
avertissement — complexity n'est pas exécuté dans le job tests ). Critère :
job `tests` vert à cache froid.

**Résolu (2026-12-17)** : rendu tolérant dans `scripts/bootstrap.sh` — si
`python3` est absent, le venv lizard est sauté avec un avertissement ( le job
`tests` n'exécute pas complexity ) ; si `python3` existe mais que la création
du venv échoue, l'échec reste bruyant. Branche vérifiée dans un conteneur nu
`ubuntu:24.04` ( pas de python3 → avertissement ).

**Résolu (2026-12-18)** : reproduction complète à cache froid dans un conteneur
`ubuntu:24.04` jetable ( copie fraîche du dépôt sans `build-ext`/`build`/`.git`,
étapes identiques au job `tests` : apt → `scripts/bootstrap.sh` → configure →
build → `ctest` ) — sortie attendue observée : `WARNING: python3 not found —
skipping lizard venv` → `ALL_DEPS_DONE` → configure ( `lizard not found —
'complexity' target disabled` ) → build vert → `100% tests passed, 0 tests
failed out of 1` → `COLD_RUN_OK` ( exit 0 ). Critère « job `tests` vert à cache
froid » atteint localement ; confirmation GitHub à cache froid non vérifiable
localement ( pas de `gh` ) — consignée en Q&A.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-17 | propriétaire | Stabiliser le CI en priorité 1. | Groupe créé en position 1 ; deux points consignés ( criterion-worker-reentry, bootstrap-python3-venv ). |
| 2026-12-18 | agent | Confirmation CI à cache froid ? | Reproduction locale conteneur jetable verte ( warning lizard → configure → build → ctest 100% ) ; confirmation GitHub non vérifiable localement — consignée, le point passe `done`. |
