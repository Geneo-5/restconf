# Boucle unique `epoll` et zéro thread sysrepo — contraintes et atteignabilité

**Statut :** analyse documentaire du 2027-01-02 (sources sysrepo **v5.5.2**,
tag GitHub exact). Aucun build, test, sanitizer ou fuzz n'a été exécuté :
toutes les conclusions « à valider » restent des inférences statiques.

Sources externes consultées (non versionnées dans le dépôt, `build-ext/`
absent) : `https://github.com/sysrepo/sysrepo/archive/refs/tags/v5.5.2.tar.gz`.
Les références `src/...:ligne` ci-dessous désignent cette arborescence.

## Verdict

1. **Atteignable, mais seulement dans un profil restreint** : aucune
   souscription de changements active pendant son propre `sr_apply_changes()`,
   lectures operational en push + `SR_OPER_NO_SUBS`, toute souscription
   conservée en `SR_SUBSCR_NO_THREAD` avec event pipes drains entre les appels
   bloquants, écritures NACM / RPC synchrones / notifications `wait` gérés
   externe ou évités, et **aucune API YANG-Push / subscribed-notifications /
   replay** (elles créent des threads indépendamment de `SR_SUBSCR_NO_THREAD`).
2. **Non atteignable avec le profil complet actuel sans refonte** : suivi des
   changements RUNNING avec apply dans le même thread, écritures NACM
   dynamiques depuis le même processus, RPC synchrone, replay de notifications,
   YANG-Push.
3. La boucle HTTP actuelle n'est **pas `epoll`** : `poll()` à
   `src/http.c:1537`. L'objectif impose donc aussi la migration de la boucle,
   pas seulement un changement des souscriptions.
4. L'ancien modèle « 1 thread principal + 1 worker sysrepo » d'`AGENTS.md` est
   **supersédé** par l'objectif propriétaire ; le code actuel
   (`src/store.c:1086-1089`) ne l'implémente pas encore.

## État actuel du code (constats statiques)

| Élément | État | Référence |
|---|---|---|
| Boucle HTTP | `poll(pfds, npfds, RC_HTTP_POLL_MS)`, pas d'`epoll` dans `src/` | `src/http.c:1519-1560` |
| Changements RUNNING | `SR_SUBSCR_PASSIVE \| SR_SUBSCR_DONE_ONLY`, **sans** `SR_SUBSCR_NO_THREAD` → 1 worker sysrepo | `src/store.c:1078-1089` |
| Drain des changements | anneau SPSC, callback applicatif en tête de `rc_router_handle` | `src/store.c:1159-1165`, `src/router.c:4076-4084` |
| Notifications | `SR_SUBSCR_NO_THREAD`, drain par `sr_subscription_process_events` | `src/store.c:1229-1234`, `src/store.c:1310-1318` |
| NACM | `sr_nacm_init(..., SR_SUBSCR_NO_THREAD, ...)` | `src/nacm.c:62-75` |
| Operational | `sr_get_data(..., oper_flags, ...)` ; `RC_OPER_NO_SUBS` **non exposé** | `src/store.c:141-153`, `src/store.h:32-36` |
| Push operational | session `caps_session` retenue ; ancienne session arrêtée avant création de la nouvelle | `src/store.c:241-277` |

## Matrice des API sysrepo v5.5.2

Légende « même thread » = souscription `NO_THREAD` dont le drain ne peut avoir
lieu que dans la boucle principale, bloquée pendant l'appel sysrepo synchrone.

| API / usage | Thread créé ? | Effet d'un abonné `NO_THREAD` dans le même thread | Contournement | Preuve |
|---|---|---|---|---|
| `sr_module_change_subscribe` (CHANGE/DONE) | 1 `pthread_create` **par structure de souscription** si `NO_THREAD` absent | `sr_apply_changes()` attend la publication des événements jusqu'à `SR_CHANGE_CB_TIMEOUT` (5 s) ; en `DONE_ONLY`, un timeout après écriture produit `SR_ERR_OK_CALLBACK_FAILED` | Ne pas avoir d'abonné actif pendant son propre apply, ou drain externe ; `PASSIVE` ne suffit pas (pas d'auto-exclusion d'origine) | `src/sysrepo.c:6790-6804` ; `src/common.h:119-132` ; `src/shm_sub.c:1715-1718`, `1910-1942` ; `src/shm_sub.c:1023-1088`, `1148-1187` |
| `sr_oper_get_subscribe` (pull operational) | idem | `sr_get_data()` publie l'événement oper get puis **attend** jusqu'à `SR_OPER_CB_TIMEOUT` (5 s) ; personne ne draine → timeout | Push operational + `SR_OPER_NO_SUBS` (`0x04`) : retourne les données stockées **avant** les callbacks pull ; NACM appliqué ensuite | `src/sysrepo_types.h:313` ; `src/modinfo.c:1516-1533`, `3407-3449` ; `src/shm_sub.c:2369-2393` ; `src/sysrepo.c:3672-3741` |
| `sr_notif_subscribe` / `_tree` | `NO_THREAD` possible | Les événements ne sont traités que par `sr_subscription_process_events` ; une notification **envoyée avec `wait=1`** attend les callbacks jusqu'à `SR_NOTIF_CB_TIMEOUT` (2 s) et peut expirer | `wait=0` puis drain de l'event pipe, ou abonnés externes | `src/sysrepo.c:6089-6197`, `8383-8508` ; `src/shm_sub.c:3237-3276` |
| `sr_rpc_send_tree` (client RPC) | — | Publie la RPC et **attend une réponse** ; un abonné RPC `NO_THREAD` dans le même thread bloque jusqu'à `SR_RPC_CB_TIMEOUT` (2 s) | RPC externe/asynchrone ; le projet appelle `sr_rpc_send_tree` (`src/store.c:192`) sans souscription RPC → comportement à vérifier | `src/sysrepo.c:7888-7899` |
| `sr_nacm_init` | Accepte **uniquement `0` ou `SR_SUBSCR_NO_THREAD`** (autres bits rejetés, `nacm.c:1070`) : **`opts=0` est accepté et crée un contexte threadé + worker** ; `NO_THREAD` impose le drain manuel | Crée une souscription module-change `DONE_ONLY \| ENABLED` sur `ietf-netconf-acm` + une oper get `sysrepo-monitoring` ; le callback initial est exécuté **synchrone­ment pendant la souscription** ; un `sr_apply_changes()` **sur `ietf-netconf-acm`** depuis le même processus attend le callback que seul le drain peut produire | Écritures NACM depuis un **autre processus** (caveat connu) ; `sr_nacm_glob_stats_subscribe()` exige **un autre contexte** et ses callbacks font un `sr_get_data()` imbriqué → incompatible mono-thread | `src/utils/nacm.c:1063-1101` (contrôle ligne 1070), `1105-1129`, `137-193`, `198-240` ; `src/sysrepo.c:6901-6924`, `6714-6735` |
| `sr_session_notif_buffer` (replay) | **crée un thread de buffering** | Non appelé automatiquement par `sr_session_start` ; non appelé par le projet | À exclure du profil zéro thread (replay non supportée) | `src/sysrepo.c:998-1018` |
| YANG-Push / subscribed-notifications | **threads utilitaires** : timer (`pthread_create`), synchronisation (`pthread_create`), dispatch de notifications | `sub_no_thread` ne couvre que les souscriptions module-change sous-jacentes, **pas** ces threads | Incompatible avec « zéro thread sysrepo » sans refonte ; à exclure du profil | `src/utils/sn_common.c:712-732`, `1262` ; `src/utils/sn_yang_push.c:147-176`, `805-822` |
| `sr_get_event_pipe` | — | FIFO créée avec `sr_mkfifo`, ouverte `O_RDWR \| O_NONBLOCK` ; documenté pour `select()`/`poll()` (« ou similaire »), **`epoll` non explicitement documenté** | Enregistrer le descripteur dans `epoll` : inférence compatible sous Linux, **à valider dynamiquement** | `src/sysrepo.c:6777-6788`, `6078-6085` ; `src/sysrepo.h:1460-1484` |
| `sr_unsubscribe` | joint le thread **seulement si `thread_running`** | En `epoll`, il faut **retirer le descripteur de l'event pipe avant** `sr_unsubscribe` (sinon descripteur fermé sous un enregistrement époll) | Ordre de démontage à respecter | `src/sysrepo.c:6522-6578` |
| Timeouts globaux | — | `SR_SHMEXT_SUB_LOCK_TIMEOUT=15000`, `SR_CHANGE_CB_TIMEOUT=5000`, `SR_OPER_CB_TIMEOUT=5000`, `SR_RPC_CB_TIMEOUT=2000`, `SR_NOTIF_CB_TIMEOUT=2000` : toute attente synchrone **bloque la boucle unique entière** (head-of-line blocking) | Ne jamais faire d'appel bloquant avec abonné local non drainé | `src/common.h:119-132` |
| Stop de session avec push operational | — | `_sr_session_stop` appelle `_sr_discard_oper_changes(...)` si `oper_push_mod_count` non nul → les données operational push sont **supprimées à l'arrêt de session** | `rc_store_push_oper` arrête l'ancienne session avant d'en créer une nouvelle (`src/store.c:249-276`) malgré le commentaire « replace it atomically » : **en cas d'échec, l'ancien état operational est perdu** (bug, point roadmap dédié) | `src/sysrepo.c:888-913` |

Précisions importantes :

- **Le drapeau est lié au contexte de souscription, pas à l'appel individuel** :
  `sr_subscr_new()` ne crée le thread que lors de l'**allocation du contexte**
  (`src/sysrepo.c:6878-6886` ; motifs identiques pour les notifications
  `8284-8290` et les oper get `8818-8824`). **Tous les contextes doivent être
  créés avec `NO_THREAD` dès le premier `*_subscribe()`** : un `NO_THREAD`
  ultérieur ne convertit pas un contexte existant, et un contexte créé sans le
  drapeau ne redevient pas sans thread. `SR_SUBSCR_THREAD_SUSPEND` crée quand
  même un thread (suspendu) — incompatible avec le zéro thread.
- **`SR_SUBSCR_NO_THREAD` n'est pas interdit en soi** (`src/sysrepo_types.h:399-404` :
  « no event will be processed » sans traitement manuel). Le problème n'est pas
  la souscription, c'est **l'attente synchrone de l'apply/get dans le même
  thread** pendant que personne ne draine.
- **Pas d'auto-exclusion des propres événements** : les abonnés ne sont pas
  exclus parce qu'ils appartiennent à l'origine de la modification
  (`src/shm_sub.c:1023-1088`, `1148-1187`). `SR_SUBSCR_FILTER_ORIG` est un
  **filtre XPath**, pas un mécanisme d'exclusion. `PASSIVE` ne change pas cela.
- **Une session ne doit pas être partagée concurrently entre threads**
  (`doc/main.dox:145-164`) : sans worker, cette contrainte disparaît ; avec un
  worker résiduel, elle reste applicable.
- **Oper poll** : `sr_subscription_process_events` peut retourner `wake_up_in`
  (prochain événement planifié, cache operational) — la boucle doit alors
  programmer son prochain réveil (`src/sysrepo.h:1478-1484`).
- **Drain** : `sr_subscription_process_events` traite **séquentiellement tous
  les types d'événements d'un contexte** (changements, oper get, oper poll,
  RPC, notifications) — un callback bloquant retarde tous les autres
  (`src/sysrepo.c:6128-6182`). Les callbacks ne doivent **ni faire d'appel
  sysrepo bloquant, ni modifier les souscriptions du même module** (deadlock,
  `src/sysrepo_types.h:531-537`). Le drain NACM en tête de `rc_router_handle`
  ne suffit pas pour un oper get déclenché plus tard dans la même requête.
- **Timeouts** : le timeout est mesuré **par callback** — plusieurs abonnés
  peuvent faire dépasser largement 5 s à un seul `sr_apply_changes()`
  (`src/sysrepo.h:1261-1266`). Le `DONE` est publié **après le commit** : un
  timeout peut survenir après stockage des données, **sans rollback supposé**
  (`src/shm_sub.c:1935-1942`).
- **Verrous de données** : les getters retournent un `sr_data_t` qui conserve un
  `CONTEXT READ LOCK` jusqu'à `sr_release_data()` (`src/sysrepo.h:971-1009`,
  `1035`) — ordre de libération à respecter avant un drain ou un appel bloquant.
- **Flags operational** : seule `SR_OPER_NO_SUBS` garantit l'absence de
  callbacks pull. `SR_OPER_NO_POLL_CACHED`, `SR_OPER_NO_RUN_CACHED`,
  `SR_OPER_NO_STATE`/`NO_CONFIG` ne la garantissent pas
  (`src/modinfo.c:1554-1557`, `1587-1595`). Le **push operational n'élimine pas
  tous les blocages** : la validation operational, le push lui-même, l'envoi
  RPC/action et la validation des notifications peuvent aussi demander des
  oper get (`doc/subs.dox:118-123`).
- **Notification `wait=0`** : ne attend pas les callbacks, mais la notification
  est **validée contre operational** (peut appeler des oper get) et le stockage
  replay est alors **synchrone** (fichier replay, `src/replay.c:166-190`) —
  `wait=0` n'est pas totalement non bloquant. L'apply n'attend pas
  systématiquement les callbacks de notification (l'intérieur
  `netconf-config-change` est envoyé en `wait=0`).
- **Périmètre du « zéro thread »** : à définir — uniquement le processus
  `restconf`, ou tout le déploiement (plugins/daemons `sysrepo-plugind`,
  `sysrepo-notifd` ont leurs propres threads ; le dev active
  `ENABLE_SYSREPO_PLUGIND=ON`, `scripts/bootstrap.sh:71-75`, et la gate e2e
  démarre `sysrepo-plugind`, `scripts/e2e-gate.sh:96-97`). Point roadmap
  `zero-thread-scope`.

## Contraintes supplémentaires hors souscriptions (revue croisée 2027-01-02)

Constats statiques complémentaires, à intégrer au profil cible :

- **La boucle HTTP peut bloquer indépendamment de sysrepo** : `poll` imbriqué
  jusqu'à 5 s sur `EAGAIN` (`src/http.c:817-858`) et handler synchrone
  (`src/http.c:885-946`) → un client lent ou un appel lent bloque **toutes**
  les connexions. Une vraie boucle `epoll` exige aussi des files de sortie non
  bloquantes et des handlers bornés/asynchrones.
- **Aucun enregistrement des event pipes aujourd'hui** : aucun appel à
  `sr_get_event_pipe` dans `src/`. Les notifications sont drainées
  périodiquement via le hook `pump` (`src/router.c:289-297`) et NACM en tête de
  requête (`src/router.c:4083-4087`) ; le `wake_up_in` retourné n'est pas
  exploité par la boucle.
- **`sr_get_data` passe toujours `timeout_ms=0`** (`src/store.c:152`) → timeout
  par défaut sysrepo ; le wrapper ne permet pas d'exposer un timeout borné.
- **Lecture operational racine** : `sr_get_data("/", ...)` peut demander tous
  les modules, dont `sysrepo-monitoring` sur lequel NACM a un oper get
  `NO_THREAD` (`src/router.c:1066-1084`) → chemin de blocage supplémentaire
  même en push, à vérifier (D8).
- **Sonde de verrou fail-open** : `rc_store_running_locked()` peut retourner
  `-1` (`src/store.c:1337-1349`) et le routeur ne refuse que sur résultat `== 1`
  (`src/router.c:3061-3069`) ; `sr_get_lock(module_name=NULL)` ne détecte que le
  verrou datastore entier. Préconditions d'édition et bump toujours sur RUNNING,
  y compris candidate/startup (`src/router.c:2419`, `2659-2682`, `3108-3155`).
  Points roadmap : `lock-probe-fail-open`, `edit-preconditions-datastore`.
- **Anneau SPSC** : le routeur utilise les ETag pour les préconditions sans
  consulter `rc_store_change_dropped()` ; la mention « correctness never depends
  on the ring » (`src/store.c:1000-1001`) est trop affirmative en cas de drop.

## Profil minimal atteignable (condition nécessaire, à valider dynamiquement)

1. Boucle unique `epoll` (migration de `poll()`), event pipes des souscriptions
   `NO_THREAD` enregistrés dans `epoll`, drain par
   `sr_subscription_process_events` **entre** les appels bloquants, avec
   programmation du `wake_up_in` retourné. **Tous les contextes de souscription
   doivent être créés avec `NO_THREAD` dès leur premier `*_subscribe()`** (le
   drapeau est lié au contexte, pas à l'appel).
2. **Aucun `sr_module_change_subscribe` actif** pendant un `sr_apply_changes()`
   du même processus. Conséquences :
   - soit **aucune** souscription de changements (ETag/validation par lecture à
     la demande, voir `doc/etag-strategies.md`) ;
   - soit souscription `NO_THREAD` avec apply exclusivement depuis un
     **autre processus** (refonte d'architecture).
3. Operational en **push** (`rc_store_push_oper`) + lectures avec
   `SR_OPER_NO_SUBS` (nouveau flag à exposer dans `src/store.h`) ; pas de
   souscription oper get pull dans le même processus, sauf cache oper poll avec
   `wake_up_in`.
4. **NACM** initialisé en `NO_THREAD` (choix : `opts=0` est accepté mais
   créerait un worker), écritures NACM depuis un autre processus ; écritures
   sur les autres modules validées dynamiquement.
5. **Pas de RPC synchrone** vers un abonné local, **pas de notification avec
   `wait=1`** vers un abonné `NO_THREAD` local.
6. **Aucune API YANG-Push, subscribed-notifications (timers/dispatch),
   `sr_session_notif_buffer` (replay)**.
7. Démontage : retirer les event pipes de `epoll` **avant** `sr_unsubscribe`.
8. Transport non bloquant : files de sortie non bloquantes et handlers bornés,
   pour que la boucle unique ne soit pas bloquée par un client lent
   (contrainte indépendante de sysrepo).
9. Callbacks de drain **courts** : aucun appel sysrepo bloquant, aucune
   modification des souscriptions du même module ; libération des `sr_data_t`
   (`sr_release_data`) avant tout drain ou appel bloquant.

## Ce qui n'est pas atteignable sans refonte

- Suivi temps réel des changements RUNNING **et** apply dans le même
  processus/thread (conflit direct avec le point 2).
- YANG-Push / subscribed-notifications / replay de notifications.
- RPC avec abonné local synchrone.
- Écritures NACM depuis le même processus.

## Validation dynamique requise (environnement de build absent)

| # | Test | Ce qui est vérifié |
|---|---|---|
| D1 | Toutes souscriptions `NO_THREAD`, event pipes dans `epoll` | Le descripteur FIFO est bien pollable par `epoll` sous Linux (non documenté explicitement) |
| D2 | `SR_OPER_NO_SUBS` sur operational push | Les données push sont retournées sans callback pull, NACM toujours appliqué |
| D3 | `sr_apply_changes()` avec abonné `DONE_ONLY` `NO_THREAD` local | Confirme le timeout de 5 s et `SR_ERR_OK_CALLBACK_FAILED` |
| D4 | Écritures NACM depuis le même processus vs autre processus | Confirme le caveat NACM et le périmètre des écritures autorisées |
| D5 | Notifications `wait=1` vs `wait=0` avec abonné local `NO_THREAD` | Confirme l'expiration à 2 s |
| D6 | `sr_rpc_send_tree` sans abonné RPC local | Comportement exact de l'appel actuel (`src/store.c:192`) |
| D7 | Comptage réel des threads (`/proc/self/task`) après init avec le profil minimal | Preuve « zéro thread sysrepo » |
| D8 | Lecture operational racine `sr_get_data("/", ...)` avec NACM `NO_THREAD` | Le chemin racine pull `sysrepo-monitoring` et bloque ou non |
| D9 | Sonde de verrou sous contention + erreur de `sr_get_lock` | Comportement fail-open confirmé ; granularité whole-DS vs par module |
| D10 | Création de contexte avec `NO_THREAD` puis souscription sans le drapeau (et inverse) | Un worker apparaît-il ou persiste-t-il ? (drapeau lié au contexte) |
| D11 | Push operational avec validation nécessitant des oper get pull | Le push bloque-t-il malgré `NO_SUBS` sur les lectures ? |

## Références

- sysrepo v5.5.2 : `src/sysrepo.c`, `src/sysrepo.h`, `src/sysrepo_types.h`,
  `src/common.h`, `src/shm_sub.c`, `src/modinfo.c`, `src/utils/nacm.c`,
  `src/utils/sn_common.c`, `src/utils/sn_yang_push.c`, `doc/subs.dox`,
  `doc/main.dox` (tag `v5.5.2`).
- Projet : `src/http.c`, `src/store.c`, `src/store.h`, `src/nacm.c`,
  `src/router.c`.
- ETag : stratégie décidée le 2027-01-02 (**SHA-256 + `lyd_print_clb`**, repli
  sur le buffer `lyd_print_mem`) — `doc/etag-strategies.md` ; point roadmap
  `etag-sans-thread` (priorité remontée en P1).
