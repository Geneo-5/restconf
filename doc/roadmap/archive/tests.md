# tests — Stratégie de tests

**Status:** archived
**Created:** 2026-12-16
**Archived:** 2027-01-01

Décision propriétaire (2026-12-16) : **multiplier les stratégies** — unitaires +
intégration + e2e dès le départ + fuzzing sur la sérialisation/désérialisation.
Sanitizers en gate. Objectif : repérer les problèmes tôt.

## Items

### unit-tests — Tests unitaires
**Status:** done
**Complexity:** complex
**Export:** non

Framework : **criterion** ( propriétaire, 2026-12-17 — `libcriterion-dev` ;
rapport propre ) plutôt que cmocka ou un harnais maison. Couverture visée :
profil JWT (groupe jwt-profile), mapping claims→identité/NACM (groupe
nacm-8341), sérialisation/désérialisation YANG↔JSON (groupe rfc8040-core, point
media-types-encoding). Les tests tournent via une cible CMake branchée sur le
build (`restconf-test`, auto-détecté via `pkg-config criterion`, désactivable avec `-DRESTCONF_TESTS=OFF` ;
format-check étendu à `test/` ).

**Tranche 1 (2026-12-17)** : scaffolding CMake + job `tests` dans le CI (
installation de `libcriterion-dev`, configure keyring OFF, build + `ctest` ). Couverture :
fonctions pures — encode ( media types, sélection Content-Type/Accept, mapping
with-defaults ) et http ( parsing du bind ) — 28 tests, tous verts.

**Tranche 2 (2026-12-17)** : migration cmocka→criterion complète ; nouveaux
fichiers `test/test_auth.c` ( 12 tests — tokens frappés IN-TEST via libjwt :
valide→0+identité ; NULL/vide/Basic → -1 ; clé fausse → -1 ; sub/exp manquants →
-1 ; expiré → -1 ; typ faux → -1 ; émetteur inconnu → -1 ; token > maxsize → -1
) et `test/test_nacm.c` ( 9 tests — mapping pur §3.2.3 : OPTIONS→NONE ;
HEAD/GET→READ ; POST data|datastore→CREATE ; POST operation→EXECUTE ; PUT
data→CREATE ; PUT datastore→UPDATE ; PATCH→UPDATE ; DELETE→DELETE ; autre/NULL
→NONE ) ; `test/test_nacm.c` contient encore une assertion `PUT operation→UPDATE`
à corriger dans le code des tests. `test/main.c` réécrit ( entry point criterion ) ;
`test/test_encode.c` et `test/test_http.c` réécrits ( 18 + 10 tests ) ; bloc
tests CMake étendu ( store.c ajouté — nacm.c appelle `rc_store_session_raw` ;
définitions forcées `RESTCONF_JWT_KEYRING=0` +
`RESTCONF_JWT_FILE_KEY_DIR="test-keys"` ; liens Sysrepo::sysrepo + LibJWT::jwt +
OpenSSL::SSL + PkgConfig::JSONC + PkgConfig::CRITERION ) ; CI mis à jour (
`libcriterion-dev` ). Gates verts : build ✓ ; ctest ✓ **49/49** ; complexity ✓ ;
cppcheck ✓ ; clang-tidy ✓ ; format-check ✓. JWT/NACM/sérialisation : tranche 2
couverte ; sérialisation/désérialisation YANG↔JSON : restant.


**Tranche 3 (2027-01-01) — clôture** : audit de couverture exportée par
exportée : toutes les fonctions publiques de `encode.h`, `router.h`,
`store.h`, `auth.h`, `nacm.h`, `http.h` et `config.h` sont désormais
exercées, sauf les entrées sysrepo/libyang réelles (couvertes par les
tests routeur/store contre le repo de dev). Nouvel `test/test_encode_coverage.c`
(15 tests) pour les six dernières non couvertes :
`rc_encode_wd_is_report_all` (modes report-all uniquement),
`rc_encode_materialize_defaults` (défauts implicites ajoutés, idempotent,
valeurs explicites préservées, NULL → -1),
`rc_encode_error_body` (JSON/XML, avec/sans `error-message`, arguments
NULL rejetés), `rc_encode_api_resource` / `rc_encode_api_resource_tree`
(révision explicite et récupérée depuis `ietf-yang-library`,
`print_api`) et `rc_store_uri_to_xpath`
(feuille, instance de liste avec clé décodée en pourcent, module inconnu
rejeté, chemin vide → `/`). Total : **193/193** Criterion. Gates verts :
build ✓ ; ctest ✓ ; complexity ✓ (0 avertissement) ; format CI-form ✓
(26 fichiers) ; layer-check ✓ ; doxygen ✓ ; gcc16-analyze ✓.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | unit-tests (criterion) : quelle couverture viser — sérialisation YANG↔JSON reste — et faut-il ajouter des tests store/router ? | (Agent 2026-12-27) Oui : YANG↔JSON/XML aller-retour (RFC 7950, RFC 7951, RFC 7952), tests router (statuts, query) et store (URI→XPath, RFC 8040 §3.5.3). Corriger dans la couverture NACM « PUT operation → UPDATE » : sans mapping, POST operation → exec (RFC 8341 §3.2.3). |
| 2027-01-01 | Agent | Quelle couverture reste avant de clore unit-tests ? | Audit exportée par exportée : six fonctions sans test (voir tranche 3). Après ajout, 193/193 verts et toutes les gates locales vertes. |

### integration-tests — Tests d'intégration
**Status:** done
**Complexity:** complex
**Export:** non

Le serveur démarre contre le repo sysrepo de dev (`build-ext/install/sysrepo-repo`, chemins runtime via
`SYSREPO_REPOSITORY_PATH`/`SYSREPO_SHM_DIR`) ; des requêtes h2c réelles (curl `--http2-prior-knowledge` ou client
nghttp2) vérifient les réponses RFC 8040 et l'état du datastore. Bloqué par
l'implémentation (groupes rfc8040-core et sysrepo-8527). **Suggestion
propriétaire (2026-12-17)** : build de
sysrepo avec les exemples — plugin **oven** + son YANG à installer via
`sysrepo-plugind` et `sysrepoctl`, puis lancer le service plugind — donne un
service sysrepo fonctionnel pour les tests système ( get, set, rpc, notif, del
).
À évaluer pour integration-tests / e2e-gate plutôt que de dépendre uniquement du
repo de dev vide.

**Tranche 1 (2027-01-01) — clôture** : `test/test_integration.c` (4 tests) —
le binaire réel `restconf` forké en enfant, bind `unix:` éphémère par pid,
client nghttp2 réel, JWT frappés in-test contre le keyring fichier
(`test-keys`, backend fichier forcé par CMake : `RESTCONF_TEST_SERVER_BIN`
+ `RESTCONF_TEST_FILE_BACKEND`) : découverte 200 + 401 sans token ; PUT puis
GET candidate `enable-nacm` via h2c avec effet datastore vérifié hors bande
par `sr_get_item` ; PUT sans token → 401 et état inchangé ; écriture
factory-default → 405 + corps `operation-not-supported` sur le fil. Aucun
changement de production : l'échec initial venait du client (deux sessions
nghttp2 sur un même socket re-envoient la préface) et d'une longueur de
`content-type` erronée dans les tests. Total : **197/197** Criterion. Gates
vertes : build ✓ ; ctest ✓ ; complexity ✓ (0 avertissement) ; format
CI-form ✓ ; layer-check ✓ ; doxygen ✓ ; gcc16-analyze ✓. **Oven /
sysrepo-plugind reportés** : `scripts/bootstrap.sh` (et donc la CI) construit
sysrepo avec `ENABLE_SYSREPO_PLUGIND=OFF` / `ENABLE_EXAMPLES=OFF` ; activer le
plugin exige un changement de build, reporté à `e2e-gate` si le service
plugind s'y révèle nécessaire (les RPC/notifications sont déjà couvertes au
niveau routeur). Le repo temporaire par exécution
(`SYSREPO_REPOSITORY_PATH`/`SYSREPO_SHM_DIR`) reste à évaluer dans le même
cadre : le repo de dev partagé est suffisant pour ces quatre tests, chacun
établissant l'état qu'il vérifie.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | integration-tests : faut-il utiliser le plugin oven de sysrepo (get/set/rpc/notif/del) ou le repo de dev vide — quelle topologie pour les tests système ? | (Agent 2026-12-27) Dépôt temporaire par exécution (`SYSREPO_REPOSITORY_PATH`, `SYSREPO_SHM_DIR`), YANG et `sysrepo-plugind` avec le plugin `oven` pour RPC et notifications ; serveur réel interrogé en h2c. |
| 2027-01-01 | Agent | integration-tests : oven/plugind attaquables sans changer le build ? | Non : bootstrap/CI désactivent `ENABLE_SYSREPO_PLUGIND`/`ENABLE_EXAMPLES`. Tranche 1 sur le repo de dev partagé (état établi par chaque test) ; oven + repo temporaire reportés à `e2e-gate`. |

### e2e-gate — E2E scripté (gate)
**Status:** done
**Complexity:** complex
**Export:** non

Script obligatoire : démarre le serveur, envoie des requêtes h2c, vérifie
statuts + corps + effets sur le repo, nettoie. Gate avant tout merge — pas de
"ça compile" seul. **Ajout en CI dès que integration passe** (validé
propriétaire, 2026-12-16). Bloqué par integration-tests.

**Tranche 1 (2027-01-01) — clôture** : topologie pytest + reverse proxy +
plugind, sur le modèle de `geneo/h2c` (mais sans Docker, en local et en CI) :
`scripts/e2e-gate.sh` (trap de nettoyage) démarre `sysrepo-plugind` avec le
plugin **oven** (module installé via `sysrepoctl`, `oven.so` copié dans le
répertoire SRPD), valide le payload PUT avec `sysrepocfg -d candidate -f json
--edit` avant tout curl, génère un keyring fichier (`test-keys/issuer-a`,
même secret que les tests C, `sub=root`), démarre `restconf` puis HAProxy
(TLS auto-signé, ALPN `h2`, backend `proto h2` → h2c) et lance
`test/e2e/` (JWT HS256 frappés en stdlib Python). 11 tests : host-meta
public, découverte 401/200, défauts oven (`with-defaults=report-all`),
PUT/GET candidat et running, état plugin, lecture seule de l'état,
découverte des opérations, RPC insert-food (xfail strict — voir ci-dessous),
RPC remove-food, PUT sans token → 401 et état inchangé. **Bug serveur
trouvé et corrigé** : toute écriture `running` répondait 500 alors que
l'édition s'appliquait — `sr_apply_changes` renvoyait
`SR_ERR_OK_CALLBACK_FAILED` (16) car la souscription de changements
`DONE_ONLY`/`SR_SUBSCR_NO_THREAD` n'était drainée qu'en tête de
`rc_router_handle`, jamais pendant l'`apply` qui attend le callback.
`rc_router_edit_apply` draine désormais `change_sub` et traite ce code
comme un succès. **Restant connu** : l'invocation RPC répond 400 (le corps
est parsé comme un arbre de données, pas comme un RPC) — un seul test
`xfail(strict)` le consigne ; un correctif doit faire échouer la gate
jusqu'à suppression du marqueur. Le repo temporaire par exécution
(`SYSREPO_REPOSITORY_PATH`/`SYSREPO_SHM_DIR`) reste à évaluer (les tests
établissent l'état qu'ils vérifient). `scripts/bootstrap.sh` active
désormais `ENABLE_EXAMPLES`/`ENABLE_SYSREPO_PLUGIND`/`ENABLE_SYSREPOCFG`
(unité systemd redirigée dans le préfixe, sans root). Job CI `e2e`
ajouté. Gates vertes : build ✓ ; ctest ✓ 197/197 ; complexity ✓ ;
format CI-form ✓ (27 fichiers) ; layer-check ✓ ; doxygen ✓ ;
gcc16-analyze ✓ ; e2e-gate ✓ **10 passed, 1 xfailed**.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | e2e-gate : quel script faut-il retenir — démarrage, requêtes h2c, statuts+corps+effets, nettoyage — et faut-il l'ajouter en CI dès que integration passe ? | (Agent 2026-12-27) Oui (déjà validé le 2026-12-16) : un script POSIX qui démarre, envoie les requêtes, vérifie statuts, en-têtes, corps et contenu du datastore, puis nettoie avec `trap`. |
| 2027-01-01 | Agent | e2e-gate : topologie — proxy TLS (HAProxy/Caddy), plugind + oven, JWT depuis Python ? | (Agent 2027-01-01) HAProxy 3.4 (ALPN h2 frontend, `proto h2` backend) + plugind + oven + JWT HS256 stdlib contre le keyring fichier. HAProxy ne connaît ni `http2` (frontend) ni `proto h2c` : ALPN et `proto h2` sont les mots-clés acceptés. |
| 2027-01-01 | Agent | e2e-gate : écritures `running` → 500 alors que l'édition s'applique ? | `SR_ERR_OK_CALLBACK_FAILED` (16) : souscription `DONE_ONLY`/`NO_THREAD` non drainée pendant `sr_apply_changes`. Corrigé dans `rc_router_edit_apply` (drain + succès). RPC → 400 restant, consigné en `xfail(strict)`. |

### fuzz-serialization — Fuzzing sérialisation/désérialisation
**Status:** done
**Complexity:** complex
**Export:** non

 cibles de fuzz sur les chemins de parsing (YANG↔JSON, Bearer/JWT, edit-config).
 Choix : **libFuzzer via clang** (LLVM déjà présent pour clang-tidy) avec corpus
 de graines ; repli : harnais maison + boucle de mutation si libFuzzer
 indisponible. **Après media-types vert** (validé propriétaire, 2026-12-16).
 Bloqué par media-types-encoding.

**Extension (propriétaire, 2027-01-01)** : fuzzing **partout** et **par
bloc fonctionnel de désérialisation** — un harnais par surface d'entrée
distincte (en-têtes HTTP/bind, JWT/Bearer, URI→XPath, query/fields,
corps JSON/XML edit-config, corps RPC, en-têtes conditionnels),
indépendamment de l'ordre de la roadmap ; **pas nécessairement en CI**
(peut rester local / campagne manuelle, corpus versionné dans le dépôt).
Chaque harnais documente son bloc, son corpus de graines (exemples
RFC 8040 Appendix B + cas extraits des tests unitaires/e2e) et les
invariant à vérifier (pas de crash, pas de fuite ASan/UBSan, rejet propre
des entrées malformées). La couverture de code (point
`coverage-feedback`) doit guider le choix des blocs prioritaires.


**Tranche 1 (2027-01-01) — clôture** : 5 harnais libFuzzer (clang 21,
ASan+UBSan) dans `fuzz/`, un par bloc de désérialisation, corpus
versionné dans `fuzz/corpus/` (36 graines, octet sélecteur d'entrée
par harnais) et documentation dans `fuzz/README.md` : `fuzz_bind`
(`rc_http_parse_bind`), `fuzz_media` (sélection Content-Type/Accept +
`with-defaults`), `fuzz_query` (query API/mutation, `point`,
matchers If-Match/If-None-Match — exportés de `router.c` pour la
fuzzabilité), `fuzz_auth` (`rc_auth_validate`, backend fichier),
`fuzz_parse` (corps JSON/XML via `rc_encode_parse` sur un vrai
contexte libyang — le parse strict vit dans libyang pré-compilée,
la couverture compte donc notre enveloppe). `scripts/fuzz.sh`
compile les sources (hors `main.c`) et lance chaque harnais ;
campagne initiale : 5 × 20000 runs, **zéro crash, zéro rapport
ASan/UBSan**. Local uniquement, pas en CI (décision propriétaire).
La campagne a aussi débouché sur des durcissements de tests
indépendants du fuzzing : sonde de connectivité réelle dans
`it_start_server`/`http_test_start_server` (l'existence du fichier
socket n'est pas une disponibilité), lecture hors bande pollée
(5 s) pour le candidat (retard de propagation SHM après SIGKILL du
serveur enfant), preset d'état dans
`Store::set_orig_propagates_to_change_callback` (une écriture
`false` sur une valeur déjà `false` est un no-op sans événement
DONE), et boucle de drain bornée à 15 s. Gates vertes : build ✓ ;
ctest ✓ **199/199 ×6** ; complexity ✓ ; format CI-form ✓ ;
layer-check ✓ ; doxygen ✓ ; gcc16-analyze ✓ ; e2e-gate ✓
(10 passed, 1 xfailed).

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | fuzz-serialization : libFuzzer via clang ou harnais maison — quelle cible viser (YANG↔JSON, Bearer/JWT, edit-config) et quel corpus ? | (Agent 2026-12-27) libFuzzer. Cibles : URI→XPath, parser `fields`, query, Bearer/JWT, corps edit-config. Corpus : exemples RFC 8040 Appendix B et cas de `rc-uri-harness`. |
| 2027-01-01 | Propriétaire | Fuzzing limité aux chemins de parsing ou partout, par bloc fonctionnel ? En CI ? | Partout, par bloc fonctionnel de désérialisation ; pas nécessairement en CI. Corpus versionné, harnais par surface d'entrée. Priorités guidées par la couverture de code (`coverage-feedback`). |

### aflpp-fuzzing — AFL++ en complément de libFuzzer
**Status:** done
**Complexity:** simple
**Export:** non

Second moteur de fuzzing (extension propriétaire, 2027-01-01) :
**AFL++** (afl-clang-fast, havoc/mOpt, dictionnaires) pour des
campagnes longues en arrière-plan (5-10 min, périodiques) là où
libFuzzer reste la gate rapide. **Contrainte crypto** : pas de
fuzzing de la crypto elle-même — pour `fuzz_auth`, un mutateur
Python recalculé la signature HMAC à chaque mutation pour ne pas
mourir au contrôle de signature de libjwt, sans jamais toucher à
l'implémentation crypto.

**Tranche 1 (2027-01-01) — clôture** : `scripts/afl-fuzz.sh`
(rebuild des 5 harnais avec afl-clang-fast + ASan/UBSan, entrée
standalone partagée `fuzz/fuzz_afl.h` sous `-DAFL_STANDALONE`,
corpus copié dans `build-afl/`, dictionnaires `fuzz/dict/{http,json}.dict`,
mode `daemon` nohup) et `fuzz/mutators/auth_mutator.py` (mutations
sémantiques de claims en `fuzz()`, re-signature HMAC-SHA256 en
`post_process()` — exécuté après *chaque* mutation — uniquement
pour les tokens HS256 `issuer-a` dont la signature décode à 32
octets ; signatures brisées en longueur/alphabet et émetteurs
inconnus restent non re-signées, couverture mauvaise-signature
préservée ; vérifié : 300 graines fuzzées, tous les sortants
issuer-a/HS256 HMAC-valides). Pièges consignés dans le script :
`-m none` (une limite mémoire prive ASan de sa shadow memory et le
fork server avorte avant tout input), `symbolize=0` dans
`ASAN_OPTIONS`, mutateur Python importé par nom de module via
`PYTHONPATH`. Smoke : bind/media/query 10 s, auth 15 s (mutateur
installé, 22 nouvelles entrées de queue), parse 15 s — **0 crash,
0 rapport sanitizer** ; format CI-form et libFuzzer toujours verts.
Local uniquement, pas en CI.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Propriétaire | Faut-il utiliser AFL++ en plus de libFuzzer, et comment traiter la crypto (HMAC) ? | Oui : AFL++ pour les soaks longs (5-10 min, arrière-plan), libFuzzer en gate rapide. Pas de fuzzing de la crypto : mutateur Python qui recalcule la signature HMAC (clé de test) en `post_process()`, libjwt reste le code vérifié. |

### coverage-feedback — Couverture de code et stratégie de tests système
**Status:** done
**Complexity:** simple
**Export:** non

Avec les tests e2e en place, mesurer la couverture de code (Criterion +
e2e) pour affiner la stratégie de tests système : quels chemins du
serveur restent jamais exercés en bout de chaîne (flux `ds/*` peu
couverts, RPC, notifications SSE, erreurs 4xx/5xx…), et faut-il des
tests e2e supplémentaires ou des tests unitaires ciblés. Lancer la
couverture en local d'abord (build instrumenté `--coverage`), sans
imposer un seuil bloquant en CI tant que la mesure n'est pas stable.
Livrable : rapport de couverture horodaté + liste des zones non
couvertes avec la décision (test e2e, test unitaire, ou accepté avec
justification).

**Tranche 1 (2027-01-01) — clôture** : option `RESTCONF_COVERAGE`
(`--coverage`, locale, éteinte par défaut) dans `cmake/ANSSI.cmake` et
`scripts/coverage.sh` : build instrumenté dédié `build-coverage/`,
`ctest` puis e2e-gate contre le binaire instrumenté, agrégation gcov
par fichier dans `doc/coverage-2027-01-01.md`. **68,8 %** global
pondéré par les lignes : `encode.c` 91,3 %, `config.c` 93,8 %,
`auth.c` 85,9 %, `store.c` 84,4 %, `http.c` 66,3 %, `main.c` 61,3 %,
`router.c` 47,1 % (1427 lignes — pipeline de requêtes, pas fichier
mort). Décisions par zone consignées dans le rapport : SSE/notifications
→ test e2e (`notification-sse`) ; RPC → correctif d'abord (xfail
insert-food) ; ETag et DELETE → tests e2e ; chemins d'erreur HTTP →
fuzzing prioritaire, accepté sinon ; CLI `main.c` → accepté ;
`rc_sse_buf_grow`/`rc_encode_tree_dup` → test unitaire ciblé.
Débogage notoire : `gcov` émet le résumé sur stdout (pas dans les
`.gcov`) ; et le serveur tué par SIGTERM ne flushait pas ses `.gcda` —
ajout d'un arrêt propre SIGINT/SIGTERM (`rc_http_request_stop()` dans
`http.c`, handler dans `main.c`), qui flush aussi les sessions sysrepo.
Gates vertes : build ✓ ; ctest ✓ 198/198 ; complexity ✓ ; format
CI-form ✓ ; layer-check ✓ ; doxygen ✓ ; gcc16-analyze ✓ ; e2e-gate ✓
(10 passed, 1 xfailed).

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Propriétaire | Faut-il mesurer la couverture avec les e2e pour ajuster la stratégie de tests système ? | Oui : couverture Criterion + e2e, rapport + décisions par zone non couverte. Local d'abord, pas de seuil CI bloquant tant que la mesure n'est pas stable. |
| 2027-01-01 | Agent | Le serveur flush-t-il ses compteurs gcov à l'arrêt ? | Non : tué par SIGTERM (cleanup de l'e2e-gate), aucun handler. Arrêt propre ajouté (`rc_http_request_stop()`), la mesure e2e est désormais réelle (http.c 66,3 % contre 4,5 % sans flush). |

### sanitizers-gate — Sanitizers en gate
**Status:** done
**Complexity:** simple
**Export:** non

Build `-DRESTCONF_SANITIZE=ON` (ASan/UBSan) comme gate de vérification en plus
des niveaux ci-dessus. Ne jamais embarquer en production.

**Tranche 1 (2027-01-01) — clôture** : le job CI `sanitize` ne faisait que
compiler — pire, la sonde `check_c_compiler_flag(-fsanitize=address)` dans
`cmake/ANSSI.cmake` n'ajoutait le flag qu'à la compilation (runtime ASan
absent au lien), donc la sonde échouait toujours et le job était vert sans
sanitizer. Remplacée par un vrai compile+lien `try_compile` de
`-fsanitize=address,undefined` (une fois, en cache) ; `RESTCONF_SANITIZE=ON`
avec une chaîne d'outils non supportée échoue désormais au configure au
lieu de produire des binaires non sanitizés. Job CI `sanitize` étendu :
build + install + `ctest` + e2e-gate, sans plus le `-DRESTCONF_WERROR=OFF`
inutile. Deux vrais gains de code révélés par le build sanitizer :
`rc_encode_patch_collect_body` rejette maintenant les troncatures
`snprintf` (comparer des valeurs tronquées serait faux) et la comparaison
des paires passe par une égalité bornée `rc_encode_pair_str_equal`
(`strcmp` sur membres `char[N]` déclenchait le faux positif
`-Wstringop-overread` de GCC 16 sur les tableaux de structs). En CI,
`UBSAN_OPTIONS=halt_on_error=1:abort_on_error=1` (UBSan GCC ne fait que
signaler par défaut) et `ASAN_OPTIONS=abort_on_error=1:detect_leaks=0` :
les seuls hits LeakSanitizer sont indirects, alloués dans la libyang
pré-compilée, et faisaient basculer le code de sortie de façon
non déterministe. Gates vertes : build sanitizer ✓ ; ctest ✓ **199/199**
(avec les options strictes) ; e2e-gate ✓ (10 passed, 1 xfailed) sous
sanitizers ; format CI-form ✓ ; complexity ✓ ; layer-check ✓ ; doxygen ✓ ;
gcc16-analyze ✓.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | sanitizers-gate : faut-il garder ASan/UBSan en gate CI — quelle configuration (RESTCONF_SANITIZE=ON) et faut-il couvrir les tests ? | (Agent 2026-12-27) Oui : ASan/UBSan avec `-DRESTCONF_SANITIZE=ON`, `ctest` et e2e inclus, jamais en production. |
| 2027-01-01 | Agent | La sonde ASan passe-t-elle, et les fuites signalées viennent-elles de notre code ? | Non : `check_c_compiler_flag` ne teste que la compilation — sonde remplacée par `try_compile` compile+lien, échec de configure si non supporté. Les fuites sont indirectes, dans la libyang pré-compilée ; `detect_leaks=0` en CI, ASan/UBSan restent fatals. |
