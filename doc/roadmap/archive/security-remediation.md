# security-remediation — Sécurité, mémoire et exposition (P0)

**Status:** archived
**Created:** 2027-01-01
**Archived:** 2027-01-02

Chantiers dérivés du rapport `audit-janvier-2027`. Les identifiants S/B/T sont des
alias historiques du tableau d’audit ; chaque point ci-dessous possède son slug
stable. Les constats sont statiques : aucune reproduction dynamique n’est revendiquée.
Cette passe ne modifie pas le code ; les exports demandés sont des revues en lecture
seule avec livrable de correctif/tests à valider dans un environnement de build.

## Items

### http2-sse-memory — Cycle de vie HTTP/2, SSE et ownership mémoire
**Status:** done
**Complexity:** complex
**Export:** oui

Couvrir les alias `S01`, `S02`, `S15`, `S16`, `B01`, `B02` et `B33` : provider HTTP/2
valide jusqu’à EOF/`on_stream_close`, double free SSE, préconditions sur streams,
arrêt sans teardown, fuite du pré-vol et perte du pointeur `realloc`, ownership du
corps et du flag d’arrêt. Livrable : correctif de cycle de vie et tests ASan avec
réponse > 65535 octets, `WINDOW_UPDATE` différé, `RST_STREAM` et fermeture SSE.


**Fait (2027-01-02, gates locaux verts) :** slots HTTP/2 conservés jusqu’au
`resp_done` (EOF signalé par `rc_mem_read`) ou à `on_stream_close` (chemin unique,
idempotent) ; `ready` remis à 0 après chaque dispatch (double dispatch corrigé,
régression trouvée par le nouveau test) ; RST_STREAM ne libère plus les providers
SSE ; échecs de submit/flush nettoyés par disposition du provider ou teardown de
connexion ; sortie de `rc_http_serve()` avec teardown de toutes les connexions
actives et `rc_stop_requested` réinitialisé. Ownership SSE clarifié : `on_close`
prend possession de `provider->user` (fin du double free), `rc_provider_dispose()`
unique point de disposition ; contrat `resp.body` corrigé dans `http.h`. B01 :
pré-vol libère l’arbre sur échec ; B02 : `rc_fields_push` conserve l’ancien
pointeur sur échec `realloc` ; garde `cap == 0` dans `rc_sse_buf_grow`. Tests :
3 cas `Http` (100000 octets avec fenêtre 1024 et `WINDOW_UPDATE` différé,
`RST_STREAM` puis requête suivante intacte, fermeture SSE sur RST avec
`on_close` unique). Gates : 212/212, format, complexité 0, couches, doxygen,
gcc16, ASan Http 19/19, e2e 11/11. Flake préexistant `Store::set_orig_*` et
`Integration::write_without_token_*` (charge de suite, vert isolé) non aggravé.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Projet : serveur RESTCONF en C, h2c/nghttp2, sysrepo/libyang, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82. Passe en lecture seule : ne modifier aucun fichier et ne
lancer aucun build/test. Le rapport historique est le groupe `audit-janvier-2027` ; les alias sont
S01/S02/S15/S16/B01/B02/B33.
Contexte : provider attaché à s->mem_body, slots libérés après rc_flush, on_close SSE
et ownership de provider->user, fuites sur pré-vol/realloc et arrêt des connexions.
Question : vérifie le cycle de vie sur EOF, flow control, RST_STREAM, close et flush,
et propose les invariants de ownership et les tests ASan nécessaires. Distingue
constat statique et reproduction requise. Livrable : tableau preuve fichier:ligne,
correctif proposé et matrice de tests, sans qualifier d’exploit non reproduit.
```

### jwt-keyring-audience — JWT, audience, clés et backend fichier
**Status:** done
**Complexity:** complex
**Export:** oui

Couvrir `S04`–`S07` et `S19` : `aud=restconf` absent du contrôle, `kid` non lu,
sélection par algorithme au lieu de `<ALG>:<kid>`, `RC_ISS_MAX` limité à 31,
`keyctl_read()` avec retour supérieur au tampon, traversée du backend fichier et
clé HMAC non effacée. Livrable : matrice de tests JWT/clés et correctifs d’authentification
à valider sur keyring Linux et backend test/CI.


**Fait (2027-01-02, gates locaux verts) :** `aud` requis par le checker et
vérifié après signature (chaîne `restconf` ou tableau la contenant) ; `iss`/`kid`
lus avant vérification pour la sélection uniquement, `kid` borné à
`[A-Za-z0-9_-]{1,64}`, description keyring `<ALG>:<kid>`, `RC_ISS_MAX` porté à
4095 ; `keyctl_read` borné (refus si retour > tampon, buffer effacé) ; backend
fichier `<dir>/<hex(iss)>/<ALG>_<kid>` (fin de la traversée de chemin) ;
effacement des buffers clé/hex. Tests : 8 cas ajoutés dans `test/test_auth.c`
(27/27), producteurs migrés (datastores, with-defaults, integration, e2e, fuzz).

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert JWT/OAuth et keyring Linux. Lecture seule, aucun build/test.
Contexte : RESTCONF derrière proxy TLS ; profil HMAC local documenté comme dérogation.
Le code exige actuellement iss/sub/exp, ne lit pas kid et recherche la description
RESTCONF_JWT_ALG ; le backend fichier utilise iss brut. Lis src/auth.c et
doc/jwt-profile.md, RFC 9068 §§2/4, RFC 8725 §§3.8–3.11, RFC 7515 §4.1.4 et
RFC 6750 §§2–3. Alias S04–S07/S19. Question : quelles validations, bornages et tests
sont nécessaires pour aud, kid, rotation, issuers longs, keyctl_read > tampon,
traversée et effacement des clés ? Livrable : constats avec lignes, correctifs et
oracles 401/sélection de clé, sans présenter la dérogation HMAC comme conformité.
```

### nacm-notifications — NACM, recovery et notifications par abonné
**Status:** done
**Complexity:** complex
**Export:** oui

Couvrir `S03`, `S18`, `S20`, `S21`, `S24`, `B19` et `B36` : absence de filtrage NACM
par abonné SSE, mapping direct de `sub` et recovery, erreurs de drain ignorées,
mapping PUT incorrect mais latent, contrôles délégués à sysrepo, existence checks
filtrés et defaults matérialisés après filtrage. Livrable : matrice lecture/écriture/
RPC/action/notification avec utilisateurs non recovery et tests d’autorisation.


**Fait (2027-01-02, gates locaux verts) :** lectures — `sr_get_data()` ne filtre
pas NACM (vérifié dans les sources sysrepo : seuls les diffs d'édition et les
entrées RPC y sont contrôlés) ; `rc_router_filter_tree()` applique
`rc_nacm_filter_data_read()` après chaque fetch, arbre entièrement filtré →
404 silencieux, puis **re-filtrage après matérialisation des defaults** (B36).
Existence checks (B19) : PATCH et POST jugent l'existence sur l'arbre filtré ;
PUT s'appuie déjà sur `SR_ERR_NOT_FOUND` sysrepo, pas sur la non-vacuité.
Notifications (S03) : chaque abonné SSE reçoit une session RUNNING dédiée
liée à son `sub` JWT ; le fanout distribue une copie filtrée par abonné,
fail-closed (erreur de filtre ou arbre vide = événement droppé pour cet
abonné seulement), session stoppée à `on_close`. Mapping (S21) : enum en
flags binaires, `PUT(data)` = `CREATE|UPDATE`, PUT/PATCH/DELETE sur une
cible operation → `NONE`. Gardes (S18) : `sub` vide et sessions NULL rejetés
par les wrappers `set_user`/`check_operation`/`filter_data_read` ; le mapping
direct `sub` → utilisateur NACM reste le choix propriétaire (2026-12-16),
documenté dans `nacm.h`. Drains (S20) : échecs de drain change/NACM/
notification journalisés en stderr au lieu d'être avalés. Écritures :
enforcement du diff par sysrepo sur la session à utilisateur NACM (vérifié
`sysrepo.c:4632`) ; RPC/actions : `rc_nacm_check_operation()` déjà câblé.
Tests : mapping corrigé + gardes + intégration `set_user`/filtre dans
`test/test_nacm.c`. Gates : 213/213, ctest 2/2, format, complexité 0,
couches, doxygen, gcc16, e2e 11/11. Résidus : pas de test SSE
multi-utilisateurs avec règles NACM installées (harnes routeur absent —
couverture dynamique des règles à compléter en e2e) ; la découverte
`/operations` et la liste des streams ne sont pas filtrées par
utilisateur (métadonnées de schéma, pas de données).

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert NACM RFC 8341 et sysrepo 5.5.2. Lecture seule, aucun build/test.
Contexte : JWT sub est passé à sr_nacm_set_user ; SSE expose un fanout sans utilisateur
par abonné ; NACM utilise NO_THREAD et le drain est fait en tête de requête. Lis
src/nacm.c, src/store.c, src/router.c et le rapport audit-janvier-2027. Alias
S03/S18/S20/S21/S24/B19/B36. RFC 8341 §§3.2–3.4 et RFC 8639 §§2.1/2.7.
Question : vérifie les chemins lecture/édition/RPC/action/notification, recovery,
defaults après filtrage et exceptions des abonnements. Livrable : matrice avec preuves
fichier:ligne, risques statiques/conditionnels et tests non-root, sans présumer que
le filtrage de lecture autorise les écritures.
```

### http-resource-deployment — Budgets, authentification et exposition
**Status:** done
**Complexity:** complex
**Export:** oui

Couvrir `S08`–`S10`, `S13`, `S14`, `S17` et `S22`–`S23` : corps non authentifié non
borné, absence de budget global, blocage des écritures NACM, authentification tardive,
h2c potentiellement exposé, socket Unix, signaux fatals ignorés, clients lents et
double validation JWT. Livrable : budgets, ordre d’authentification et tests de
résistance aux clients lents/exposition.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert sécurité HTTP/2 et durcissement de service C. Lecture seule.
Contexte : h2c est derrière un proxy TLS mais le bind accepte des adresses arbitraires ;
les corps ont une limite par stream et pas de budget global. Lis src/http.c,
src/router.c, src/config.c et packaging/restconf.conf. Alias S08–S10/S13/S14/S17/S22/S23.
RFC 8040 §§2.1–2.5/7.1/12, RFC 6750 §1 et RFC 9113 §6.9.2. Question : quels budgets,
quel ordre d’authentification, quelle isolation loopback/socket Unix et quels tests
anti-DoS sont requis ? Livrable : constats avec lignes et plan de tests, en distinguant
risque de déploiement conditionnel et faille de code.
```

**Fait (2027-01-02, gates locaux verts) :** budgets (S08) — borne
globale d'assemblage `RC_HTTP_GLOBAL_BODY_BUDGET` (4 Mio, configurable
`global_body_budget`, plafond dur même sous la borne par stream, 413),
comptée dans `rc_on_data_chunk` et restituée par `rc_stream_free_body`
à chaque libération ; le gate pré-corps rejette désormais GET/HEAD/
OPTIONS sans validation (corps jamais assemblé, routes publiques
comprises). Authentification tardive (S10) — `rc_router_flux_get`,
`rc_router_mutation` (via `rc_router_mutation_precheck`/`_resolve`) et
`rc_router_sse_open` authentifient avant tout jugement
chemin/query/schéma/datastore : 401 uniforme, jamais d'oracle
400/404/405 ; le 405 stream-path a été déplacé derrière l'auth.
Exposition (S13) — `rc_http_bind_is_local()` (résolution getaddrinfo,
toutes les adresses doivent être loopback, échec fermé) ; les binds
TCP non-loopback sont refusés sauf opt-in explicite
`--allow-non-loopback` / `allow-non-loopback` (config) ; `main()` zéro
sa `rc_http_config_t` (un champ non initialisé avait désactivé le
sweep — trouvé par les tests). Socket Unix (S14) — contrôle de
longueur avant `socket()`, `unlink` d'un socket stale uniquement s'il
est un socket appartenant à l'euid, `chmod(0660)` fatal (fail-closed).
Signaux (S17) — les signaux fatals synchrones (SIGSEGV, SIGABRT, …)
gardent leur action par défaut ; seuls les autres catchables sont
ignorés, SIGHUP/SIGINT/SIGQUIT/SIGTERM restent sur le signalfd.
Clients lents (S22) — plafond de 64 lectures par round de service,
deadline d'écriture absolue de 5 s (plus de réarmement par EAGAIN),
sweep des streams incomplets plus vieux que le timeout idle
(configurable `idle_timeout_s`, défaut 30 s). NACM (S09) — pas de
changement de code : `SR_SUBSCR_NO_THREAD` est imposé par sysrepo
pour `sr_nacm_init` et documenté dans `nacm.h` (un thread NACM
dédié dépasserait le plafond de 2 threads) ; le drain est un poll
non-bloquant en tête de `rc_router_handle`. Double validation JWT
(S23) — le gate ne valide plus que les méthodes à corps ; la
re-validation du handler reste volontaire (le gate est consultatif :
expiration/révocation entre les deux ne doit pas être fiée).
Tests : `Http/bind_is_local`, `serve_global_body_budget_413`,
`serve_idle_connection_swept`, `serve_unix_refuses_regular_file`,
`block_signals_keeps_fatal_default` (fork), `Config/allow_non_loopback_*`,
gate bodyless, `Integration/unauthenticated_requests_always_401`.
Gates : 222/222, ctest 2/2, format, complexité 0, couches, doxygen,
gcc16, e2e 11/11. Résidus : `rc_http_bind_is_local` résout le nom de
l'hôte à chaque démarrage (pas de TOCTOU entre résolution et bind
dans `rc_listen_tcp`, qui re-résout — un résolveur hostile pourrait
rebalder ; déploiement proxy assumé) ; le plafond de lectures par
round n'a pas de test de charge dédié.

### gate-integrity — Intégrité des gates de test
**Status:** done
**Complexity:** complex
**Export:** oui

Couvrir `T01`–`T04` et `T21` : pipeline fuzz masquant le statut, leaks désactivés,
CTest pouvant réussir sans tests, gates statiques non bloquants et AFL sans détection
des hangs. Livrable : gates fail-closed avec codes de sortie, nombre de tests/skips,
`pipefail`, LSan et timeouts.

**Fait (2027-01-02, gates locaux verts) :** `scripts/fuzz.sh` — sortie capturée
dans un fichier, code de sortie du harness propagé (plus de pipe `| tail`),
`-timeout=10` (hang = échec avec reproducer), LSan activé, `pkg-config` en
échec dur, garde d'empreinte des flags sur le cache d'objets, refus d'un corpus
vide ou d'un binaire absent. `scripts/afl-fuzz.sh` — détection des hangs
(`out/hangs/`, AFL++ sort 0 malgré un hang), code de sortie `afl-fuzz`
propagé, corpus vide refusé, `DICTS` par défaut. CTest — `TIMEOUT 600` sur
`restconf-test` ; CI : `test -x restconf-test` + `ctest --no-tests=error`
(dans `tests` et `sanitize`), smoke exigeant 401 au lieu de « non-000 ».
Statiques — cppcheck `--error-exitcode=1` (prouvé : même finding, 0 sans,
1 avec) ; clang-tidy en `-warnings-as-errors='*'` avec `.clang-tidy` en
liste opt-in (bugprone/clang-analyzer/portability/cert), `insecureAPI.*`,
`cert-err33-c` et les macros feature-test exclus avec justification, et les
20 diagnostics restants corrigés dans le code (réordonnancement de
paramètres, casts de widening, terminateurs NUL explicites). LSan activé
en CI : tous les leaks observés provenaient des libs pré-compilées
(libyang `lyd_*`/`lyht_*`, libjwt `jwt_encode_str`) — suppressions limitées
à ces sites dans `test/leaks_suppressions.txt` (lignes `leak:` nues,
`detect_leaks` dans `LSAN_OPTIONS`) ; la fuite de test trouvée
(`Userord::stage_then_reroot_preserves_meta`) et l'assertion du test
signaux sous ASan (handlers d'instrumentation acceptés) ont été corrigées.
`scripts/layer-check.sh` refuse un passe vide, `coverage.sh` durci,
`test_packaging.sh` ne saute plus si `dpkg-deb` disparaît. Gates : 222/222
Release et ASan+LSan, ctest 2/2, format, complexité 0, couches, doxygen,
gcc16, e2e 11/11, `fuzz.sh bind` et `afl-fuzz.sh bind` propres. Résidus :
`Store::set_orig_*` flake sous charge de suite (vert isolé, préexistant) ;
les suppressions LSan masquent une chaîne libyang allouée et non libérée
par notre code — les fuzzers et la relecture portent ce cas.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert CI et fuzzing. Lecture seule, aucun build/test. Lis scripts/fuzz.sh,
scripts/afl-fuzz.sh, .github/workflows/ci.yml, CMakeLists.txt et scripts/layer-check.sh.
Alias T01–T04/T21. Question : pour chaque job, quel code de sortie peut produire un vert
malgré zéro test, skip, crash, hang, leak ou échec d’outil ? Livrable : tableau
job → preuve fichier:ligne → code de sortie → correction fail-closed. Ne pas exécuter
les gates et ne pas prétendre qu’ils sont verts.
```

### supply-chain-deployment — Supply chain et deployment
**Status:** done
**Complexity:** complex
**Export:** oui

Couvrir `T05`–`T11` et `T18` : tags mutables et actions non épinglées, bootstrap
destructeur, `eval` dans setup.sh, DESTDIR ne confinant pas sysrepo, paquet de
production incomplet, gate e2e destructeur/exposé, systemd incompatible et clés de
test non ignorées. Livrable : checklist de deployment isolé et corrections de scripts/
packaging à valider dans une VM ou un conteneur.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert supply chain et packaging Linux. Lecture seule, aucun build/test ni
modification du système. Lis scripts/bootstrap.sh, scripts/setup.sh, scripts/e2e-gate.sh,
CMakeLists.txt, packaging/ et .github/workflows/ci.yml. Alias T05–T11/T18.
Question : quels risques de commande, de modification de l’hôte, de secrets et de
paquet non autonome ? Livrable : checklist DESTDIR/conteneur, dépendances et systemd,
avec références exactes et aucun test destructeur sur l’hôte.
```

**Fait (2027-01-02, gates locaux verts) :** supply chain (T05) — actions
CI épinglées par SHA (checkout v7, cache v6), dépendances bootstrap
vérifiées contre des SHA de commit après clone (les tags restent le
mécanisme de clone, le SHA est autoritaire), `lizard==1.26.1` épinglé,
plages bornées dans `test/e2e/requirements.txt`. Bootstrap (T06) — le
`rm -rf` du repo/SHM est confiné au préfixe dev canonicalisé
`build-ext/install`, override explicite `RESTCONF_BOOTSTRAP_ALLOW_WIPE=1`.
setup.sh (T07) — réécrit sans `eval` : invocations en tableaux
d'arguments, parsing pipe-par-champ de `sysrepoctl -l`, validation des
spécifications/permissions/owners ; vérifié en réinstallant un module
désinstallé. DESTDIR (T08) — `cmake --install` saute la provisioning
sous `DESTDIR` (avertissement) et setup.sh refuse `DESTDIR` : sysrepoctl
écrit dans le repo réel, jamais confinable par le staging. Paquet (T09)
— `make-deb.sh` exige `KEYRING=ON`, sanitizers/coverage OFF et liaison
`libkeyutils` ; `Depends` ajoute `sysrepo` et `libkeyutils1` ; postinst
échoue bruyamment si `sysrepoctl` est absent. e2e (T10) — arrêt du
plugind limité aux PIDs apparus au démarrage (plus de `pkill` global),
proxy HAProxy lié à `127.0.0.1`, clé de test à `0600`, client httpx
vérifiant le CA éphémère fourni par le gate. Systemd (T11) — unité
rendue à l'installation depuis `packaging/systemd/restconf.service.in`
avec les chemins effectifs (préfixe `--install` inclus), make-deb
rend le même modèle en `/usr`. Clés de test (T18) — `test-keys/` dans
`.gitignore`. Gates : 222/222 + ctest 2/2 (dont packaging avec build
production et refus du build test-only), format, complexité, couches,
doxygen, gcc16, e2e 11/11, bootstrap complet OK. Résidus : pas de
signature GPG des dépôts clonés (SHA seulement) ; `pip install lizard`
sans hash. Le groupe est archivé (tous les points done).

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Audit | Les alias S/B/T sont-ils des slugs roadmap ? | Non : ce sont des alias historiques du rapport ; les slugs des points ci-dessus sont les identifiants de travail. |
