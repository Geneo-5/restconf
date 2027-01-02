# restconf-h2c-server

Serveur RESTCONF en C, fondé sur HTTP/2 cleartext (h2c), sysrepo et libyang.
Le serveur se place derrière un reverse proxy qui termine le HTTPS ; il ne
contient pas de TLS. Le projet suit RFC 8040 et RFC 8527 avec NACM (RFC 8341)
et une authentification Bearer JWT. Il vise les exigences de RFC 8040 et
RFC 8527 ; il ne revendique pas leur conformité exhaustive à ce stade.

## Dépendances et prérequis

Le bootstrap construit les dépendances de développement sous `build-ext/install`.
L’environnement a besoin de CMake, d’un compilateur C11, de `pkg-config`, de
`git` et des outils de build. Les dépendances et leurs versions sont décrites
dans [doc/dependencies.md](doc/dependencies.md). Le backend JWT de production
utilise le user keyring Linux et libkeyutils ; le backend fichier est réservé
aux tests et à la CI.

## Construire

Depuis la racine du dépôt :

```sh
scripts/bootstrap.sh
PKG_CONFIG_PATH=build-ext/install/lib/pkgconfig \
  cmake -B build -S . \
    -DCMAKE_PREFIX_PATH=build-ext/install \
    -DCMAKE_INSTALL_PREFIX=build-ext/install
cmake --build build
```

Le build est out-of-source. Ne pas committer `build/` ou `build-ext/`.

## Vérifications

Le projet fournit des cibles de formatage et d’analyse :

```sh
cmake --build build --target format-check
cmake --build build --target cppcheck
cmake --build build --target clang-tidy
cmake --build build --target complexity
```

La CI exécute les tests unitaires Criterion, une gate e2e pytest/HAProxy et les
sanitizers. Des fuzzers locaux existent, mais ils ne constituent pas une gate CI
et la couverture fonctionnelle reste partielle. La stratégie détaillée est dans
[doc/testing.md](doc/testing.md) ; le rapport de couverture daté est historique.
Pour lancer les tests unitaires configurés dans le build :

```sh
ctest --test-dir build --output-on-failure
```

## Installer

```sh
cmake --install build
```

Le préfixe et les chemins d’installation sont choisis à la configuration CMake.
L’installation peut aussi lancer `setup.sh` pour installer les modules YANG
dans sysrepo. Les options de déploiement sont décrites dans
[AGENTS.md](AGENTS.md).

## Documentation

- [Architecture et périmètre](doc/architecture.md)
- [Audit de cohérence RFC](doc/rfc-audit.md)
- [Profil JWT](doc/jwt-profile.md)
- [Couches d’abstraction et risques](doc/abstractions.md)
- [Dépendances](doc/dependencies.md)
- [Stratégie de test](doc/testing.md)
- [Auto-audit des agents](doc/agent-audit.md)
- [Roadmap](doc/roadmap/README.md)
