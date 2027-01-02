# AGENTS.md — restconf

## Ce qu'est ce projet

Serveur **RESTCONF** en C (RFC 8040 + RFC 8527) qui parle **h2c** (HTTP/2 cleartext) derrière un reverse proxy qui termine le HTTPS (HTTP/1.1, h2 ou h3). Backend : **sysrepo** + **libyang 6** avec **NACM** (RFC 8341). Authentification : `Authorization: Bearer <JWT>` (émetteur hors scope). Développement aligné sur les recommandations ANSSI pour le C.

## Layout

```
src/            code du serveur (à croître)
yang/           modules YANG absents de libyang/sysrepo (provenance dans yang/README.md)
scripts/        bootstrap.sh (dev) + setup.sh/common.sh (runtime, installés)
                + gcc16-analyze.sh / gcc16-build.sh (analyse/durcissement local GCC 16)
cmake/          modules de build (ANSSI.cmake = durcissement)
doc/            dependencies.md, abstractions.md, roadmap/
build-ext/      dépendances bootstrapées + venv lizard (gitignoré — JAMAIS committer)
build/          build out-of-source (gitignoré)
```

## Build

Préfixe de dev (pas de droits root sur la cible) — changer de préfixe = nouveau build dir (les chemins sont en cache) :

```sh
scripts/bootstrap.sh   # dépendances + venv lizard → build-ext/install (si absentes)
PKG_CONFIG_PATH=build-ext/install/lib/pkgconfig \
  cmake -B build -S . -DCMAKE_PREFIX_PATH=build-ext/install -DCMAKE_INSTALL_PREFIX=build-ext/install
cmake --build build
```

Cibles utiles : `format` / `format-check` (uncrustify, kernel-style), `cppcheck`, `clang-tidy`, `complexity` (lizard, **CCN ≤ 10**). Sanitizers : `-DRESTCONF_SANITIZE=ON` (dev uniquement). Werror : `-DRESTCONF_WERROR=OFF` pour relâcher.

### GCC 16 — analyse et durcissement (local uniquement)

La machine de dev a un GCC 16 ; la CI peut utiliser un GCC plus ancien.
**Aucun drapeau GCC 16 n'est ajouté à `CMakeLists.txt` ni à `cmake/ANSSI.cmake`** :
tout passe par deux scripts dev (non installés), avec des variables
d'environnement, sur un répertoire de build dédié `build-gcc16/` (gitignoré).
Prérequis : GCC ≥ 16, `python3`, `scripts/bootstrap.sh` déjà exécuté.

```sh
scripts/gcc16-analyze.sh [BUILD_DIR]   # passe -fanalyzer seule (défaut: build)
scripts/gcc16-build.sh                 # build durci + tests + passe -fanalyzer
```

`gcc16-analyze.sh` rejoue chaque entrée `src/`/`test/` de `compile_commands.json`
(`CMAKE_EXPORT_COMPILE_COMMANDS` est déjà ON) en `-fsyntax-only` avec GCC 16 :
`-fanalyzer`, `-Wanalyzer-malloc-leak`, `-D_FORTIFY_SOURCE=3`, plus
`-Wvla -Wframe-larger-than=8192 -Wcast-align=strict -Wstringop-overflow=4
-Warray-bounds=2 -Wrestrict -Wshadow=local -Werror=implicit-function-declaration
-Werror=implicit-int -fno-omit-frame-pointer`, le tout avec `-Werror` : tout
diagnostic fait échouer le script. Le driver enlève le `-D_FORTIFY_SOURCE=2`
enregistré par `ANSSI.cmake` pour éviter une redéfinition.

`gcc16-build.sh` configure `build-gcc16/` en `RelWithDebInfo` avec
`RESTCONF_SANITIZE=ON` et, via `CFLAGS`/`LDFLAGS` uniquement :
`-O2 -fstack-protector-all -ftrivial-auto-var-init=pattern -fno-omit-frame-pointer
-fsanitize=address,undefined,bounds-strict,pointer-compare,pointer-subtract`
(`pointer-*` exige ASan, d'où `RESTCONF_SANITIZE=ON`). Il lance ensuite
`ctest` puis `gcc16-analyze.sh`. `_FORTIFY_SOURCE=3` n'est appliqué que dans
la passe d'analyse : `ANSSI.cmake` définit déjà `=2` pour le build, un second
`-D` le redéfinirait.

Règle : un diagnostic de ces deux scripts est un bug à corriger — ne jamais le
masquer par `-Wno-*` ni par `#pragma GCC diagnostic ignored` sans justification
écrite à côté du code (faux positif documenté). Lancer `gcc16-build.sh` avant
de committer un point qui touche à la mémoire, aux buffers ou aux casts.

Installation (binaire → `${CMAKE_INSTALL_SBINDIR}`, modules YANG → `RESTCONF_YANG_MODULE_DIR`, scripts → `RESTCONF_DATA_DIR/scripts`, puis `setup.sh` installe les modules dans sysrepo via `sysrepoctl`) :

```sh
cmake --install build   # préfixe défini à la configure ; voir « Chemins de déploiement » ci-dessous
```

## Chemins de déploiement (options CMake)

Style netopeer2 — l'intégrateur final choisit où chaque chose va :

| Option | Défaut | Rôle |
|---|---|---|
| `CMAKE_INSTALL_PREFIX` | `/usr/local` | préfixe racine |
| `CMAKE_INSTALL_SBINDIR` | `sbindir` | binaire du serveur (démon réseau) |
| `RESTCONF_YANG_MODULE_DIR` | `share/yang/modules/restconf` (relatif au préfixe, résolu à l'installation ; absolu accepté) | modules YANG installés |
| `RESTCONF_DATA_DIR` | `share/restconf` (relatif au préfixe, résolu à l'installation ; absolu accepté) | données partagées (scripts) |
| `RESTCONF_MODULES_PERMS` | `0644` | perms des modules installés |
| `RESTCONF_MODULES_OWNER` / `_GROUP` | auto (`id -un` / `id -gn`) | propriétaire des modules |
| `SR_YANG_MODULE_DIR` | dérivé du préfixe sysrepo | modules sysrepo installés par setup.sh |
| `RESTCONF_SYSREPO_SETUP` | `ON` | exécuter setup.sh à l'install |
| `RESTCONF_SYSCONFDIR` | `etc/restconf` (relatif au préfixe ; **absolu** `/etc/restconf` pour un préfixe `/usr`) | conf par défaut installée (`packaging/restconf.conf`) |
| `RESTCONF_STATE_DIR` | `lib/restconf` sous `localstatedir` (relatif au préfixe ; **absolu** `/var/lib/restconf` pour un préfixe `/usr`) | répertoire d'état créé à l'install |
| `RESTCONF_INSTALL_SYSTEMD` | `OFF` | installer l'unité dans le répertoire systemd (sinon copie partagée sous `RESTCONF_DATA_DIR/systemd`) |

Packaging : `scripts/make-deb.sh <build-dir> <output.deb>` (dpkg-deb, pas de debhelper) exige un build `-DRESTCONF_SYSREPO_SETUP=OFF -DRESTCONF_SYSCONFDIR=/etc/restconf -DRESTCONF_STATE_DIR=/var/lib/restconf` ; le postinst crée l'utilisateur système `restconf`, le répertoire d'état et provisionne sysrepo en root, sans jamais activer l'unité systemd (optionnelle). Test CTest `packaging` (`test/test_packaging.sh`) : layout DESTDIR + assembly deb.

## CI

`.github/workflows/ci.yml` : format → build/smoke → tests unitaires Criterion → static → sanitize ; cache du bootstrap. La couverture unitaire est partielle. Les tests d’intégration, la gate e2e et les fuzzers locaux existent, mais les fuzzers ne constituent pas une gate CI. Voir `doc/testing.md`. Ne pas prétendre à une couverture qui n'existe pas.

## Modèle de threads

> **Objectif propriétaire du 2027-01-02 (supersède la ligne ci-dessous)** :
> **une seule boucle `epoll`, aucun thread créé par sysrepo**. L'atteignabilité
> n'est atteignable que dans un **profil restreint** (pas de souscription de
> changements active pendant son propre `sr_apply_changes()`, operational en
> push + `SR_OPER_NO_SUBS`, souscriptions `NO_THREAD` drainées entre les appels
> bloquants, NACM/RPC/notifications `wait` externes ou évités, **aucune API
> YANG-Push / subscribed-notifications / replay**). Analyse et matrice des
> contraintes : `doc/single-loop-sysrepo.md` ; stratégie ETag de remplacement :
> `doc/etag-strategies.md` ; points de roadmap : groupe `single-loop-sysrepo`.
> Le texte ci-dessous décrit l'**état actuel du code** (1 thread principal +
> 1 worker sysrepo), pas la cible.

**État actuel : un thread. Maximum 2, jamais plus** — pas de pool, pas de threads ad hoc. Le serveur vise l'asynchrone : tout ce qui peut être traité dans la boucle principale le sera. Le modèle actuel est **1 thread principal + 1 worker sysrepo** (maximum, vérifié par `ThreadModel::router_init_spawns_one_sysrepo_worker`) ; aucune contrainte « no thread », seulement « no lock » entre les deux : le worker ne touche jamais l'état du serveur, il enqueue dans un anneau SPSC borné 256 sans mutex.

- **Thread principal** : boucle h2c (acceptation, sessions nghttp2, dispatch, validation JWT, application NACM, réponses) — c'est le seul thread tant que possible.
- **Priorité oper push** : pour l'état opérationnel, pousser les données (`rc_store_push_oper`, session OPERATIONAL retenue) plutôt que répondre à des `oper get` : un callback `oper get` requis par `sr_get_data()` synchrone ne peut PAS utiliser `SR_SUBSCR_NO_THREAD` (le get resterait bloqué jusqu'au timeout pendant que la boucle attend l'appel) et oblige sysrepo à créer un worker.
- **Souscriptions non bloquantes** : `sr_module_change_subscribe` / `sr_notif_subscribe` (y compris `_tree`) acceptent `SR_SUBSCR_NO_THREAD` — l'API expose `sr_get_event_pipe` + `sr_subscription_process_events` pour drainer les événements dans la boucle principale (poll 250 ms, `src/http.c`). Priorité à ce mode ; ne l'abandonner que si une API l'interdit, et le consigner.
- **Second thread (actuel, unique)** : la souscription de changements RUNNING (`rc_store_subscribe_running_changes`, `PASSIVE | DONE_ONLY`, **sans** `NO_THREAD`) — un `DONE_ONLY` en `NO_THREAD` ferait attendre chaque `sr_apply_changes()` le timeout de callback de 5 s (`SR_CHANGE_CB_TIMEOUT`), car seule la boucle principale pourrait drainer et elle est bloquée dans l'apply. Tous les modules partagent **une** structure de souscription, donc sysrepo ne crée qu'**un** thread (`sr_subscr_new` : un `pthread_create` par structure ; `sr_unsubscribe` fait le `pthread_join`). Son callback (`rc_store_change_done_cb`) n'enqueue que dans l'anneau SPSC atomique de `store` (drop + compteur `rc_store_change_dropped` si plein, jamais de blocage) ; le callback applicatif ne tourne que dans `rc_store_process_change_events`, en tête de `rc_router_handle`. Ne pas écrire `SR_ERR_OK_CALLBACK_FAILED` (16) comme succès : avec le worker, l'ack vient indépendamment de l'apply.
- **NACM et notifications restent `NO_THREAD`** : `sr_nacm_init` n'accepte que `0` ou `SR_SUBSCR_NO_THREAD` — les autres bits sont rejetés, mais **`opts=0` est accepté et créerait un worker** (correction 2027-01-02, sysrepo v5.5.2 `src/utils/nacm.c:1070`) ; le projet utilise `NO_THREAD`, et ses deux souscriptions internes (module-change `ietf-netconf-acm` + oper get `sysrepo-monitoring`) héritent de ce drapeau ; les notifications NETCONF sont drainées via le hook `pump` de `http` (`rc_router_pump`). Caveat NACM connu : un `sr_apply_changes()` de ce processus contre `ietf-netconf-acm` attend l'ack du callback que seul le drain peut produire — les écritures NACM doivent venir d'un autre processus.
- **Second thread toléré** uniquement si une souscription l'impose (ex. `oper get` non contournable) — vérifier le nombre réel pour chaque type de souscription. Le code courant ne contient ni `sysrepo_worker.{c,h}`.

La file bornée de 256 éléments, avec drop et compteur, ne sert que si un second thread communique avec le principal. Aucun des deux ne doit bloquer sur l'autre. Tout troisième thread nécessite une décision explicite du propriétaire.

## Abstractions

Couches dans `doc/abstractions.md` ( cadre EBIOS ) : `http`/`auth`/`encode`/`nacm`/`store`/`router`. Aucun `nghttp2_*`/`jwt_*`/`sr_*`/`sr_nacm_*` hors de sa couche ; UN chemin d'encodage via libyang (`lyd_print_mem`/`lyd_parse_data`) — jamais de code JSON/XML maison.

## Recherche dans les sources externes (cscope / ctags)

Les sources externes (libjwt, libyang, nghttp2, sysrepo) vivent dans
`build-ext/src/`. Elles sont indexées par une seule base cscope et un seul
fichier de tags — utiliser ces outils d'abord, lire les fichiers seulement
pour comprendre un détail précis.

Génération (une fois, puis après chaque mise à jour des sources) :

```sh
cd build-ext/src && cscope -R -b
cd build-ext/src && find . -name '*.c' -o -name '*.h' | sort > cscope.files
cd build-ext/src && ctags -R --languages=C --extras=+q \
  -f /tmp/tags/external.tags .
```

Note : `cscope -q` (index inversé) casse la recherche — ne pas l'utiliser.
`cscope.files` doit être créé à la main (la génération ne l'écrit pas).

Usage en ligne de commande (depuis `build-ext/src`) :

```sh
cd build-ext/src && cscope -d -L -0 sr_edit_batch   # toutes les occurrences
cd build-ext/src && cscope -d -L -1 sr_edit_batch   # la définition
cd build-ext/src && cscope -d -L -2 sr_edit_batch   # fonctions appelées
cd build-ext/src && cscope -d -L -3 sr_edit_batch   # fonctions qui appellent
```

Numéros 0 à 8 (0 = toutes occurrences, 1 = définition, 2 = appels internes,
3 = appelants, 4/5/6 = motif texte, 7/8 = fichiers). Depuis la racine du
dépôt, ajouter `-f` et `-P` :

```sh
cscope -d -f build-ext/src/cscope.out -P build-ext/src -L -0 sr_edit_batch
```

ctags (recherche rapide dans le fichier de tags) :

```sh
grep -P "^sr_edit_batch\t" /tmp/tags/external.tags
```

## Conventions

- **Formatage** : style kernel Linux via `.uncrustify.cfg` — lancer `cmake --build build --target format` avant de committer. Ne pas introduire clang-format.
- **Complexité cyclomatique** : **CCN ≤ 10** imposé dès maintenant — cible `complexity` (lizard) en gate ; ne pas contourner en gonflant les fonctions.
- **Build** : out-of-source uniquement ; Release par défaut ; C11 ; pas d'extensions.
- **Pas de TLS dans le processus** — le proxy termine le HTTPS. Ne jamais ajouter de certificats/clés au serveur.
- **Dépendances** : construites par `scripts/bootstrap.sh` dans `build-ext/install` ( chemins bakés vers `build-ext/install/{sysrepo-repo,shm}` ). En déploiement, installation propre requise (point `supply-chain-deployment`). Ne jamais committer `build-ext/` ou `build/`.
- **json-c imposé par ffrouting** — ne pas introduire jansson ni autre parser JSON.
- **JSON et XPath** : jamais de préfixe — toujours le nom de module complet (`test-userord:parent`, `/test-userord:parent/nested-ll[.='v2']`). Les préfixes déclarés dans un module YANG (`prefix tu;`) ne servent qu'à la représentation XML/YIN, jamais dans les données ni les chemins.
- **Profil JWT défini** dans `doc/jwt-profile.md` : HMAC configurable (défaut HS256) dans un user keyring ; **cible** de sélection de l'émetteur par `iss` et de la clé par le `kid` protégé avec une description `<ALG>:<kid>` (état actuel : `iss` + algorithme, `kid` non lu), rotation des clés toutes les 5 min et expiration noyau après 10 min, `aud` attendu `restconf` (non validé actuellement), identité = `sub`, pin `typ` = `at+jwt`, tolérance d'horloge 0. Le 401 sans token n'a pas de code d'erreur Bearer ; un token invalide reçoit `error="invalid_token"`. La documentation distingue les décisions du propriétaire des éléments encore non implémentés. Ne pas contourner le profil ; toute évolution passe par le propriétaire. Même chose pour le mapping JWT→utilisateur NACM (point `map-identity`) et l'audit ANSSI clause-par-clause, qui reste à faire (point `supply-chain-deployment`) : utiliser les blocs `export` des fichiers de la roadmap plutôt que d'inventer.
- **Pas de numérotation de clauses ANSSI** tant que l'audit ANSSI clause-par-clause n'est pas fait ; `cmake/ANSSI.cmake` contient une trace de flags existante, pas un audit complet.

## Roadmap

`doc/roadmap/README.md` documente le format (groupes `groups/NN-slug.md` où `NN` est la position vivante de la backlog et disparaît à l'archivage ; points identifiés par slugs stables ; blocs `export` pour déléguer à un autre modèle ; archivage des groupes finis). Le numéro ne doit JAMAIS apparaître dans les références — utiliser les slugs. Consulter l'index avant de commencer un chantier ; mettre à jour statuts et Q&A au fil de l'eau.

**Règle de passage en ambigu.** Si un point devient ambigu (décision ou
information manquante que l'agent ne maîtrise pas), ne pas rester bloqué ni
deviner : (1) marquer le point `Status: blocked` + `Complexity: ambiguous` +
`Export: oui` ; (2) consigner l'état — constat détaillé, références exactes
(lignes de sources, sections RFC, errata), options réelles — dans le point ;
(3) ajouter un bloc `export` auto-contenu (contexte projet + lecture préalable
+ question précise + livrable attendu) ; (4) ajouter une entrée Q&A ; (5) mettre
à jour l'index ; (6) **passer au point suivant** — l'avancée du projet ne
dépend pas d'une réponse unique. Ne revenir au point bloqué qu'une fois la
réponse consignée dans Q&A.

## Tests

Stratégie (décision propriétaire, 2026-12-16) : **multiplier les stratégies** — unitaires (Criterion), intégration (serveur h2c réel contre le repo sysrepo de dev), e2e scripté en gate, fuzzing sur la sérialisation/désérialisation (libFuzzer via clang), sanitizers (`-DRESTCONF_SANITIZE=ON`) en gate. Voir `doc/testing.md`, le groupe `test-strategy` dans `doc/roadmap/` et le protocole `doc/agent-audit.md`. Ne pas prétendre à une couverture qui n'existe pas.

## Fin de point de roadmap

Une fois un point terminé, marqué `done` et commit/push avec tous les gates verts, **compacter le contexte** (`compact_context`) avant de passer au point suivant : le préfill et le décodage ralentissent avec un gros contexte. La compaction doit conserver : l'état git (branche, HEAD), les gates verts, la liste des points `done`/`blocked`/`in_progress`, et le prochain point à traiter.
