# AGENTS.md — restconf

## Ce qu'est ce projet

Serveur **RESTCONF** en C (RFC 8040 + RFC 8527) qui parle **h2c** (HTTP/2 cleartext) derrière un reverse proxy qui termine le HTTPS (HTTP/1.1, h2 ou h3). Backend : **sysrepo** + **libyang 6** avec **NACM** (RFC 8341). Authentification : `Authorization: Bearer <JWT>` (émetteur hors scope). Développement aligné sur les recommandations ANSSI pour le C.

## Layout

```
src/            code du serveur (à croître)
cmake/          modules de build (ANSSI.cmake = durcissement)
doc/            dependencies.md, roadmap/
build-ext/      dépendances bootstrapées (gitignoré — JAMAIS committer)
build/          build out-of-source (gitignoré)
```

## Build

Préfixe de dev (pas de droits root sur la cible) :

```sh
scripts/bootstrap.sh   # dépendances → build-ext/install (si absentes)
PKG_CONFIG_PATH=build-ext/install/lib/pkgconfig \
  cmake -B build -S . -DCMAKE_PREFIX_PATH=build-ext/install
cmake --build build
```

Cibles utiles : `format` / `format-check` (uncrustify, kernel-style), `cppcheck`, `clang-tidy`. Sanitizers : `-DRESTCONF_SANITIZE=ON` (dev uniquement). Werror : `-DRESTCONF_WERROR=OFF` pour relâcher.

## CI

`.github/workflows/ci.yml` : format → build → static → sanitize ; cache du bootstrap. Tests volontairement absents tant que RM-07 n'est pas implémenté.

## Abstractions

Couches dans `doc/abstractions.md` ( cadre EBIOS ) : `http`/`auth`/`encode`/`nacm`/`store`/`router`. Aucun `nghttp2_*`/`jwt_*`/`sr_*`/`sr_nacm_*` hors de sa couche ; UN chemin d'encodage via libyang (`lyd_print_mem`/`lyd_parse_data`) — jamais de code JSON/XML maison.

## Conventions

- **Formatage** : style kernel Linux via `.uncrustify.cfg` — lancer `cmake --build build --target format` avant de committer. Ne pas introduire clang-format.
- **Build** : out-of-source uniquement ; Release par défaut ; C11 ; pas d'extensions.
- **Pas de TLS dans le processus** — le proxy termine le HTTPS. Ne jamais ajouter de certificats/clés au serveur.
- **Dépendances** : construites par `build-ext/bootstrap.sh` dans `build-ext/install` ( chemins bakés vers `build-ext/install/{sysrepo-repo,shm}` ). En déploiement, installation propre requise (RM-06). Ne jamais committer `build-ext/` ou `build/`.
- **json-c imposé par ffrouting** — ne pas introduire jansson ni autre parser JSON.
- **Profil JWT volontairement indéfini** — ne pas le deviner ; poser la question (RM-02). Même chose pour le mapping JWT→utilisateur NACM (RM-05) et l'audit ANSSI clause-par-clause (RM-06) : utiliser les blocs `export` des fichiers de la roadmap plutôt que d'inventer.
- **Pas de numérotation de clauses ANSSI** tant que l'audit RM-06.1 n'est pas fait.

## Roadmap

`doc/roadmap/README.md` documente le format (groupes, points `RM-NN.M`, blocs `export` pour déléguer à un autre modèle, archivage des groupes finis). Consulter l'index avant de commencer un chantier ; mettre à jour statuts et Q&A au fil de l'eau.

## Tests

Stratégie (décision propriétaire, 2026-12-16) : **multiplier les stratégies** — unitaires (cmocka), intégration (serveur h2c réel contre le repo sysrepo de dev), e2e scripté en gate, fuzzing sur la sérialisation/désérialisation (libFuzzer via clang), sanitizers (`-DRESTCONF_SANITIZE=ON`) en gate. Voir RM-07 dans `doc/roadmap/`. Ne pas prétendre à une couverture qui n'existe pas.
