# ci-stabilization — Stabiliser le CI

**Status:** active
**Created:** 2026-12-17
**Archived:** —

Priorité 1 : le CI doit être vert avant tout autre chantier. Deux échecs connus,
reproduits localement dans un conteneur `ubuntu:24.04` jetable (même
environnement
que le job `tests` du CI). Ne pas attaquer les autres points tant que ces deux
points ne sont pas `done`.

## Items

### criterion-worker-reentry — Re-entrée du worker criterion (job tests)
**Status:** in_progress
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

### bootstrap-python3-venv — Job tests sans python3-venv
**Status:** todo
**Complexity:** simple
**Export:** non

Le job `tests` du CI n'installe PAS `python3-venv` → `scripts/bootstrap.sh`
échoue à la ligne 79 ( `python3: command not found` créant le venv lizard ) sur
les runs à cache froid — **avant même** configure/build/ctest. Correction :
installer `python3-venv` dans le job `tests` ( comme le job `static` le fait )
ou rendre bootstrap tolérant à l'absence de python3 pour lizard ( sauter avec
avertissement — complexity n'est pas exécuté dans le job tests ). Critère :
job `tests` vert à cache froid.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-17 | propriétaire | Stabiliser le CI en priorité 1. | Groupe créé en position 1 ; deux points consignés ( criterion-worker-reentry, bootstrap-python3-venv ). |
