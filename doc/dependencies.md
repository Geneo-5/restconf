# Dépendances — restconf

Deux catégories : **dépenses** (runtime, requises pour construire et faire
tourner le serveur) et **dépenses de dev** (outillage de développement, absentes
en production).

Les dépendances runtime sont construites par le bootstrap (`scripts/bootstrap.sh`) dans un préfixe
de développement (`build-ext/install`) car la cible n'a pas de droits root. En déploiement,
elles doivent être installées proprement (voir le point `supply-chain-deployment`
dans `doc/roadmap/`).

## Dépenses (runtime)

| Dépendance | Version | Rôle | Origine |
|---|---|---|---|
| sysrepo | 5.5.2 | Datastore YANG, sessions, NACM (RFC 8341) | bootstrap → `build-ext/install` |
| libyang | 6.5.2 (SOVERSION 5.13.21) | Compilation/validation YANG | bootstrap → `build-ext/install` |
| nghttp2 | 1.71.0 | Serveur HTTP/2 cleartext (h2c) | bootstrap → `build-ext/install` |
| libjwt | 3.8.0 | Validation JWT (Bearer) | bootstrap → `build-ext/install` |
| OpenSSL | 3.6.5 | Backend crypto de libjwt | système (imposé) |
| json-c | 0.19 | JSON pour libjwt ; imposé par ffrouting | système (imposé) |
| libkeyutils | 1.6.3 | Lecture des clés symétriques depuis le keyring Linux (profil JWT, doc/jwt-profile.md) | système — `libkeyutils-dev` (runtime déjà présent côté dev) ; **à installer par l'intégrateur** |

Notes :

- **libyang** : sysrepo v5.5.2 exige `LibYANG 5.13.19` (CONFIG) ; la SOVERSION
  5.13.21 de libyang 6.5.2 la satisfait.
- **nghttp2** : construit avec `ENABLE_LIB_ONLY=1` — pas de crypto, pas de proxy
  ; le TLS est terminé par le reverse proxy en amont.
- **libjwt** : construit avec `WITH_JSON_C=ON` contre le json-c système ; `WITH_GNUTLS=OFF`,
  `WITH_OPENSSL=ON`, `WITH_TESTS=OFF`.
- **sysrepo** : construit avec notifd/mongo/redis désactivés, mais avec
  `ENABLE_EXAMPLES=ON` et `ENABLE_SYSREPO_PLUGIND=ON` pour le plugin oven utilisé
  par le gate e2e. `REPO_PATH` et `SHM_DIR` pointés vers
  `build-ext/install/{sysrepo-repo,shm}`
  (chemins de dev, jamais `/dev/shm` ni `/var/lib`). Chemins runtime surchargeables via
  `SYSREPO_REPOSITORY_PATH`, `SYSREPO_SHM_DIR`, `SYSREPO_PLUGINS_DIR`.
- **json-c** : imposé par ffrouting sur la cible — ne pas introduire jansson ou
  autre parser JSON.
- **OpenSSL** : backend crypto imposé par libjwt ; pas de TLS dans le serveur
  lui-même.
- **libkeyutils** : dépendance système consommée par `src/auth.c` pour lire le
  user keyring Linux. La sélection cible combine `iss` (sous-keyring) et `kid`
  (clé décrite par `<ALG>:<kid>`), avec relecture à chaque validation. La
  rotation actée garde chaque clé 10 min et en crée une nouvelle toutes les
  5 min. Le code actuel ne sélectionne encore que par `iss` et `<ALG>` ; voir
  `doc/jwt-profile.md` et `jwt-profile-doc`. Le backend fichier est réservé aux
  tests/CI. Installation de développement :
  `sudo apt install libkeyutils-dev` (candidat Kali 1.6.3-6+b2).

## Dépenses de dev

| Outil | Version | Rôle |
|---|---|---|
| CMake | 4.3.4 | Build (out-of-source imposé) |
| gcc | 16.2.0 | Compilateur (C11) |
| make / ninja-build | — / 1.13.2 | Générateurs |
| pkg-config | 2.5.1 | Détection json-c / OpenSSL |
| cppcheck | 2.22.0 | Analyse statique (cible `cppcheck`) |
| clang-tidy | 21.1.8 (LLVM) | Analyse statique (cible `clang-tidy`) |
| uncrustify | 0.78.1 | Formatage kernel-style (cibles `format` / `format-check`) |
| lizard | 1.26.1 | Complexité cyclomatique (cible `complexity`, **CCN ≤ 10**) — venv dans `build-ext/lizard-venv`, créé par le bootstrap |
| git | — | Bootstrap (versions par tags mutables) |
| tar / build-essential | — | Bootstrap |

## Formatage

La mise en page suit le style du kernel Linux via `.uncrustify.cfg` (dérivé de
celui de sysrepo v5.5.2, 3615 lignes, GPL-2.0-or-later — voir en-tête du fichier
pour la provenance). Invoquer via `cmake --build build --target format` (réécrit
en place) ou `format-check` (vérifie, pour la CI).

## Complexité cyclomatique

**CCN ≤ 10 imposé dès maintenant.** La cible `complexity` (lizard, `-C 10 -i 0`) analyse
`src/` et échoue si une fonction dépasse le seuil. Le venv est créé par le
bootstrap dans `build-ext/lizard-venv` (gitignoré) ; ne pas installer lizard
globalement.

## Bootstrap

```sh
scripts/bootstrap.sh     # versions par tags → libyang → nghttp2 → libjwt → sysrepo → venv lizard, préfixe build-ext/install
```

Le bootstrap vit dans `scripts/bootstrap.sh` (versionné) et construit dans
`build-ext/` (gitignoré). Il clone les dépendances manquantes par **tags
mutables**, sans commit/signature vérifiée. Chaque exécution supprime aussi
`$PREFIX/sysrepo-repo` et `$PREFIX/shm` : il n’est pas idempotent et ne doit pas
être utilisé sur un état sysrepo à conserver. Ne jamais committer `build-ext/`
ni `build/`.
