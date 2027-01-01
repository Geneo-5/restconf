# Couches d'abstraction & risque de dépendance (cadre EBIOS)

Les couches sont présentes et leurs frontières auditées (point `couches`,
vérifié par `layer-check`). Objectif : limiter le risque lié aux dépendances
(nghttp2, libjwt,
sysrepo, libyang) en isolant chaque choix derrière une interface étroite, pour
pouvoir remplacer une dépendance sans réécrire le serveur. Voir l’audit
[rfc-audit.md](rfc-audit.md), point `doc-state`.

## Cadre EBIOS

EBIOS exprime le risque comme **gravité × probabilité**. Une dépendance
introduit deux risques :

- **Gravité** : si la dépendance casse (CVE, régression, abandon,
  incompatibilité d'ABI), que casse-t-elle ? Une couche d'abstraction confine la
  panne à son interface — le reste du serveur survit ou se remplace.
- **Probabilité** : plus l'interface est étroite, moins on dépend des détails
  internes, donc moins une mise à jour de la dépendance casse notre code.

Conséquence : chaque dépendance externe est isolée derrière une couche avec une
interface minimale, et le reste du code ne voit que cette interface.

## Couches et frontières

```
src/
├── main.c            composition root : câble les couches, ne contient pas de logique
├── http.h / .c       listener + sessions + dispatch (nghttp2)
├── auth.h / .c       validation Bearer → identité (libjwt)
├── encode.h / .c     arbre libyang ↔ JSON/XML (libyang uniquement — UN chemin)
├── nacm.h / .c       identité → utilisateur sysrepo, sr_nacm_* (sysrepo)
├── store.h / .c      cycle de vie sysrepo (connect/start/get/edit/rpc/disconnect)
├── store_internal.h  passerelle interne store→nacm (handle brut, nacm.c seul)
└── router.h / .c     dispatch méthode × URI → handler (logique métier, sans dépendance externe)
```

### http — nghttp2

Interface minimale : écoute sur un socket h2c, livraison d'une requête (méthode,
URI, headers, body) au handler, renvoi d'une réponse (statut, headers, body). Le
reste du code ne voit **jamais** `nghttp2_*`. Remplaçable par h2o, quiche ou un serveur
maison sans toucher au routage. Risque résiduel : la sémantique h2
(multiplexage, flux) reste spécifique — c'est le prix d'un serveur HTTP.

### auth — libjwt

Interface minimale : `auth_validate(token, &identity)` →
`identity { subject, claims… }` ou erreur typée (401/403). Le reste du code ne
voit **jamais** `jwt_*`. Remplaçable par une autre lib JWT ou une vérification
maison (OpenSSL directement) sans toucher à NACM. Risque résiduel : le profil
JWT reste externe (voir jwt-rfc9068) — l'abstraction ne résout pas la décision,
elle la isole.

### encode — libyang (PAS de couche par format)

**Un seul chemin**, sélectionné à l'exécution :

- Sortie : `lyd_print_mem(&str, tree, LYD_XML | LYD_JSON, options)` —
  avec-defaults via `LYD_PRINT_WD_*` (RFC 8040 §4.8.9).
- Entrée : `lyd_parse_data(ctx, parent, in, LYD_XML | LYD_JSON, …)`.

Aucune duplication JSON/XML nulle part ailleurs dans le code. Le format vient du
`Content-Type`/`Accept` de la requête. Risque résiduel : les règles d'encodage YANG sont celles
de libyang — c'est voulu : RFC 7951 pour JSON, RFC 7950 pour YANG et ses
règles XML associées, RFC 7952 pour les métadonnées YANG. RFC 7953 n'est pas
une référence de ce projet.

### nacm — sysrepo

Interface minimale : `nacm_apply(session, identity)` câble `sr_nacm_init` /
`sr_nacm_set_user` / `sr_nacm_check_operation` / `sr_nacm_filter_data_read`. Le reste du code ne voit
**jamais** `sr_nacm_*`. Le passage de `sub` est un choix local du propriétaire ;
la résolution des utilisateurs/groupes et les contrôles restent à auditer
(`nacm-enforcement`) : `edit-config` §3.2.5, RPC entrants/exécution §3.4.4,
nœuds de données/actions §3.4.5, et les cinq contrôles globaux §3.3.4.
`nacm` utilise `rc_store_session_raw()` comme passerelle interne vers le handle
sysrepo opaque possédé par `store`. La déclaration vit dans `src/store_internal.h`,
hors de l'en-tête public `store.h` : seul `nacm.c` (et les tests unitaires) peut
l'inclure — le routeur, `http`, `auth` et `encode` ne voient pas le handle
sysrepo brut. La cible `layer-check` (`scripts/layer-check.sh`, en CI dans le
job `static`) fait échouer le build si un symbole externe sort de sa couche ou
si cette passerelle fuit. Vérification (point `couches`, 2026-12-31) : aucun
`nghttp2_*`/`jwt_*`/`sr_*`/`sr_nacm_*` hors de sa couche dans le code — seules
des mentions dans les commentaires. `store` utilise aussi `ly_ctx_*`/`lyd_dup_single`
pour la résolution d'URI et la copie de notifications : l'encodage (print/parse)
reste l'affaire unique d'`encode`, mais l'accès au schéma fait partie de la
responsabilité sysrepo de `store`.

### store — sysrepo

Interface minimale : `store_connect/disconnect`, `store_session_start(ds)`, `store_get_subtree(path)`, `store_edit_batch(tree)`, `store_rpc(op, input)`. Le reste du code ne voit
**jamais** `sr_*`. Remplaçable si sysrepo devait être remplacé (gros chantier, mais
contenu).

### router — dispatch et orchestration

Dispatch méthode × URI → handler, statuts, en-têtes et corps d'erreur. Le routeur
appelle les interfaces `auth`, `nacm`, `store` et `encode` : il n'est pas une
couche sans dépendances, mais il ne doit pas appeler directement `nghttp2_*`,
`jwt_*`, `sr_*` ou `lyd_*`. Vérifié par `layer-check` (point `couches`) : le
routeur n'inclut aucun en-tête externe et n'appelle aucun symbole externe.

## Modèle de threads (objectif 1, maximum 2)

Le serveur tourne en **1 thread principal + 1 worker sysrepo** : la boucle
`poll` de `http` fait l'acceptation, le dispatch, la validation JWT,
l'application NACM et les réponses. Aucun `pthread_create` dans le code —
le worker est créé par sysrepo. La preuve est testée
(`ThreadModel::router_init_spawns_one_sysrepo_worker` compte
`/proc/self/task` avant/après `rc_router_new()` : croissance d'exactement
1, joinée à `rc_router_free()`). La contrainte n'est pas « no thread »
mais **« no lock »** entre les deux threads.

Contraintes sysrepo vérifiées dans les sources (`build-ext/src/sysrepo`,
v5.5.2) et la doc (`doc/subs.dox`, `src/sysrepo_types.h`, `src/sysrepo.c`) :

- `SR_SUBSCR_NO_THREAD` : « events can occur but they are not being
  handled so they can time out … unless processed manually » — un
  `DONE_ONLY` non drainé fait attendre chaque `sr_apply_changes()` le
  timeout de callback de 5 s (`SR_CHANGE_CB_TIMEOUT`) et renvoie
  `SR_ERR_OK_CALLBACK_FAILED` (16) après l'écriture, parce que la
  seule boucle capable de drainer est bloquée dans l'apply. C'est
  exactement le bug corrigé ici.
- Une structure de souscription = un seul thread (`sr_subscr_new` :
  un `pthread_create` par structure, tous les modules partagent la
  même structure ; `sr_unsubscribe` fait `pthread_join`). Un worker
  par souscription, pas par module.
- `sr_nacm_init` rejette tout drapeau autre que `SR_SUBSCR_NO_THREAD`
  et le propage à ses deux souscriptions internes (module-change
  `ietf-netconf-acm` + oper get `sysrepo-monitoring`). NACM ne peut
  donc pas avoir de worker propre.
- `oper get` (pull) exige d'être activement drainé pendant que les
  données opérationnelles sont demandées — impossible dans la boucle
  unique ; d'où la priorité oper push ci-dessous.

| Souscription | API | Thread | Vidange |
|---|---|---|---|
| NACM | `sr_nacm_init` (n'accepte que `NO_THREAD`) | — | `rc_nacm_process_events` en tête de `rc_router_handle` |
| Changements RUNNING (ETag) | `sr_module_change_subscribe` (`PASSIVE \| DONE_ONLY`) | **1 worker sysrepo** | callback enqueue dans un anneau SPSC borné 256 sans mutex ; `rc_store_process_change_events` en tête de `rc_router_handle` |
| Notifications NETCONF | `sr_notif_subscribe_tree` (`NO_THREAD`) | — | `rc_store_process_notif_events` via le hook `pump` de `http` à chaque tour de `poll` |

L'état opérationnel est poussé, jamais lu par `oper get` synchrone :
`rc_store_push_oper` retient une session OPERATIONAL et `sr_push_oper_data`
alimente le monitoring. Un `oper get` sous `SR_SUBSCR_NO_THREAD` serait
bloqué jusqu'au timeout (la boucle attendrait l'appel `sr_get_data()` qui
attend le callback) — il imposerait un worker sysrepo, donc un second
thread, et resterait hors de portée tant que les profils qui l'exigent
(dynamiques/configurés, YANG-Push) ne sont pas livrés. L'anneau SPSC
borné de 256 éléments entre le worker de changements et la boucle
principale existe : plein, l'événement est droppé et compté
(`rc_store_change_dropped`) — la fraîcheur des ETags dégrade, jamais la
correction des données. Tout troisième thread exige une décision
explicite du propriétaire.

## Matrice risque → atténuation (revue EBIOS, point `ebios-review`)

Échelles 1–4. **Gravité** (sans abstraction) : 1 = dégradé mineur,
2 = fonctionnalité perdue, 3 = auth ou backend indisponible, 4 = serveur
inutilisable. **Probabilité** : 1 = rare (API stable), 2 = possible (releases
régulières), 3 = probable (API en mouvement, ruptures connues), 4 = fréquente.
Score = gravité × probabilité ; ≥ 9 exige une atténuation structurelle, pas
une simple surveillance.

| Dépendance | Gravité | Probabilité | Score | Atténuation |
|---|---:|---:|---:|---|
| sysrepo (backend) | 4 | 3 | **12** | couche `store` ; sessions isolées ; `sr_*` confiné ; API documentée ; pas de worker (voir § Modèle de threads) |
| libyang (encodage) | 4 | 3 | **12** | couche `encode` ; UN seul chemin (`lyd_print_mem`/`lyd_parse_data`) ; aucun JSON/XML maison |
| nghttp2 (transport h2c) | 4 | 2 | **8** | couche `http` ; aucun `nghttp2_*` hors couche ; `poll` unique |
| libjwt (auth) | 4 | 2 | **8** | couche `auth` ; profil JWT isolé (`doc/jwt-profile.md`) ; échec uniforme 401 |
| OpenSSL (crypto, via libjwt) | 3 | 2 | **6** | derrière libjwt, jamais appelé directement ; ≥ 3.0 imposé par CMake ; mises à jour système (paquet) |
| libkeyutils (keyring) | 3 | 1 | **3** | couche `auth` ; backend fichier réservé aux tests (`RESTCONF_JWT_KEYRING=OFF`) ; keyring par équipement + `kid` |
| libconfig (fichier de config) | 2 | 1 | **2** | couche `config` ; `--bind`/`--config`/`--help` inchangés ; clés inconnues ignorées |
| json-c (imposé ffrouting) | 2 | 1 | **2** | non remplaçable volontairement ; usage confiné ; documenté |
| pcre2 / xxhash (indirects via libyang/sysrepo) | 1 | 1 | **1** | aucune API touchée directement ; versions figées par `scripts/bootstrap.sh` |

Dépendances vérifiées contre `CMakeLists.txt` : `pkg_check_modules` pour
json-c, libconfig, openssl ≥ 3.0 et libkeyutils (keyring uniquement) ;
`find_package` pour libyang, sysrepo, nghttp2, libjwt et Threads. pcre2 et
xxhash sont des dépendances transitives de libyang/sysrepo, installées en
système pour le bootstrap. Revue complète avant le premier déploiement
(groupe `ansi-deployment`) : re-valider les versions d'OpenSSL et les
CVE des bibliothèques liées à cette date.

## Ce qui n'est PAS isolé

- **json-c** : imposé par ffrouting — ne pas contourner, ne pas remplacer.
- **Le profil JWT** et le **mapping JWT→utilisateur NACM** : décisions métier,
  pas des dépendances. Le passage de `sub` est décidé ; `aud=restconf` est
  également décidé mais son contrôle reste à implémenter. La cohérence RFC 9068
  et la résolution NACM restent à suivre (`jwt-rfc9068`, `nacm-enforcement`).
- **sysrepo lui-même** : c'est le backend ; l'abstraction confine mais ne
  supprime pas la dépendance. Remplacement = chantier majeur, à documenter si
  jamais engagé.
