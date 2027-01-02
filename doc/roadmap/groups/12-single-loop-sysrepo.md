# single-loop-sysrepo — Boucle unique `epoll` et zéro thread sysrepo

**Status:** active

**Created:** 2027-01-02

**Archived:** —

Objectif propriétaire (2027-01-02) : un serveur RESTCONF avec **une seule
boucle `epoll` et aucun thread créé par sysrepo**. Cet objectif **supersède**
le modèle « 1 thread principal + 1 worker sysrepo » décrit dans `AGENTS.md`
(qui décrit l'état actuel du code, pas la cible).

Analyse de référence : **`doc/single-loop-sysrepo.md`** (matrice API → thread
→ blocage → contournement → preuve, sysrepo v5.5.2) et
**`doc/etag-strategies.md`** (remplacement de la stratégie ETag).

Verdict : atteignable **uniquement dans un profil restreint** (pas de
souscription de changements active pendant son propre apply, operational en
push + `SR_OPER_NO_SUBS`, souscriptions `NO_THREAD` drainées entre les appels
bloquants, NACM/RPC/notifications `wait` externes ou évités, **aucune
API YANG-Push / subscribed-notifications / replay**). Le profil complet
actuel n'est pas atteignable sans refonte.

Passe documentaire uniquement : aucune modification de code dans cette passe.
Aucun build/test exécuté ; les points de validation dynamique restent ouverts.

## Items

### single-loop-profile — Verdict et profil minimal de boucle unique
**Status:** in_progress

**Complexity:** complex

**Export:** non

Consigner le verdict et le profil minimal dans `doc/single-loop-sysrepo.md` :
conditions nécessaires (points 1-7 du document), ce qui reste impossible sans
refonte, et la matrice de validation dynamique D1-D7. Mettre à jour le
document au fil des validations.

Références : `doc/single-loop-sysrepo.md` ; sysrepo v5.5.2
`src/sysrepo.c:6790-6804`, `src/sysrepo_types.h:313`, `399-404`.

### epoll-event-pipe — Migrer la boucle `poll()` vers `epoll`
**Status:** todo

**Complexity:** complex

**Export:** non

La boucle HTTP utilise `poll()` (`src/http.c:1537`) : l'objectif impose la
migration, pas seulement un changement des souscriptions. Enregistrer les event
pipes des souscriptions `SR_SUBSCR_NO_THREAD` (`sr_get_event_pipe`,
`src/sysrepo.h:1460-1469`) dans `epoll`. **Réserve** : sysrepo documente
`select()`/`poll()` (« ou similaire »), pas `epoll` explicitement ; la FIFO est
ouverte `O_RDWR | O_NONBLOCK` (`src/sysrepo.c:6777-6788`). Validation
dynamique D1 obligatoire. Au démontage, retirer le descripteur de `epoll`
**avant** `sr_unsubscribe` (le descripteur est fermé par la désinscription,
`src/sysrepo.c:6522-6578`). Programmer le prochain réveil avec `wake_up_in`
retourné par `sr_subscription_process_events`.

### oper-no-subs-push — Operational en push + `SR_OPER_NO_SUBS`
**Status:** todo

**Complexity:** complex

**Export:** non

Exposer `SR_OPER_NO_SUBS` (`0x04`) dans `src/store.h` (seuls
`RC_OPER_DEFAULT`, `RC_OPER_NO_STATE`, `RC_OPER_NO_CONFIG`,
`RC_OPER_WITH_ORIGIN` sont exposés aujourd'hui) et l'utiliser pour les lectures
operational : sysrepo retourne les données **stockées (push)** sans appeler les
callbacks pull (`src/modinfo.c:1516-1533`), NACM appliqué ensuite
(`src/modinfo.c:3407-3449`). Sans cela, `sr_get_data()` attend
`SR_OPER_CB_TIMEOUT` (5 s) auprès d'un abonné pull local non drainé
(`src/shm_sub.c:2369-2393`). Validation dynamique D2. Liez avec
`oper-push-atomicity`.

### change-subscription-removal — Supprimer la souscription RUNNING et son worker
**Status:** todo

**Complexity:** complex

**Export:** non

Retirer `rc_store_subscribe_running_changes()` (`src/store.c:1078-1089`,
`SR_SUBSCR_PASSIVE | SR_SUBSCR_DONE_ONLY` sans `NO_THREAD` → 1 worker) et
l'anneau SPSC associé, **une fois la stratégie ETag remplaçante entérinée**
(dépendance : point `etag-sans-thread`). Adapter `test_etag.c`,
`ThreadModel::router_init_spawns_one_sysrepo_worker`, `AGENTS.md`,
`doc/architecture.md`, `doc/abstractions.md`. Ne pas retirer la souscription
avant d'avoir un validateur sans thread fonctionnel.

### nacm-write-isolation — Écritures NACM depuis le même processus
**Status:** blocked

**Complexity:** ambiguous

**Export:** oui

`sr_nacm_init` n'accepte que `0` ou `SR_SUBSCR_NO_THREAD` (les autres bits
sont rejetés, `src/utils/nacm.c:1070`) : **`opts=0` crée un worker** ; le
projet utilise `NO_THREAD`. Il crée une souscription
module-change `DONE_ONLY | ENABLED` sur `ietf-netconf-acm` + une oper get
`sysrepo-monitoring` (`src/utils/nacm.c:1063-1101`), avec callback initial
synchrone pendant la souscription. Un
`sr_apply_changes()` **sur `ietf-netconf-acm`** depuis le même processus attend
le callback que seule la boucle principale pourrait drainer pendant l'apply :
et écritures NACM bloquées jusqu'au timeout. Caveat connu, à confirmer (D4).
Question au propriétaire : les écritures NACM doivent-elles rester possibles
depuis le processus RESTCONF, et dans quel profil ? Si oui, quelle refonte
(autre processus, autre mécanisme) ?

```export
Contexte : projet /Users/melanie/Documents/restconf, branche muse/h2c, date
2027-01-02 UTC. Serveur RESTCONF en C, sysrepo 5.5.2, NACM (RFC 8341).
Objectif : une seule boucle epoll, zéro thread sysrepo. Constat statique :
sr_nacm_init n'accepte que 0 ou SR_SUBSCR_NO_THREAD (opts=0 crée un worker,
src/utils/nacm.c:1070 dans sysrepo v5.5.2) et souscrit DONE_ONLY|ENABLED sur
ietf-netconf-acm + oper get sysrepo-monitoring, avec callback initial
synchrone ; un sr_apply_changes() sur ietf-netconf-acm depuis le
même processus attend le callback que seule la boucle principale drainerait
pendant l'apply (timeout SR_CHANGE_CB_TIMEOUT=5000, src/common.h:119-132).
Lis doc/single-loop-sysrepo.md section « Matrice des API ». Question :
les écritures NACM (RFC 8341) doivent-elles rester possibles depuis le
processus RESTCONF dans le profil zéro thread ? Si oui, quelle architecture
cible (processus séparé, autre mécanisme) ? Si non, le profile doit-il
l'interdire explicitement ? Aucune modification de code. Livrable attendu :
décision du propriétaire avec périmètre exact des écritures autorisées.
```

### rpc-notif-wait-profile — RPC synchrone et notifications `wait`
**Status:** todo

**Complexity:** complex

**Export:** non

Profil cible : pas de RPC synchrone vers un abonné local (`sr_rpc_send_tree`
publie et attend une réponse, `src/sysrepo.c:7888-7899`, timeout
`SR_RPC_CB_TIMEOUT=2000`) et pas de notification envoyée avec `wait=1` vers un
abonné `NO_THREAD` local (`src/sysrepo.c:8383-8508`, `SR_NOTIF_CB_TIMEOUT=2000`).
Contournements : `wait=0` + drain de l'event pipe, ou abonnés externes.
Vérifier le comportement actuel de l'appel `sr_rpc_send_tree` (`src/store.c:192`)
en l'absence de souscription RPC locale (D6).

### yang-push-thread-exclusion — Exclure YANG-Push / replay du profil zéro thread
**Status:** blocked

**Complexity:** ambiguous

**Export:** oui

Les API YANG-Push / subscribed-notifications créent des threads **indépendamment**
de `SR_SUBSCR_NO_THREAD` : timer (`src/utils/sn_common.c:712-732`), synchronisation
(`src/utils/sn_yang_push.c:147-176`), dispatch de notifications
(`src/utils/sn_common.c:1262`) ; `sub_no_thread` ne couvre que les souscriptions
module-change sous-jacentes (`src/utils/sn_yang_push.c:805-822`).
`sr_session_notif_buffer` crée un thread de buffering pour la replay
(`src/sysrepo.c:998-1018`). Conflit à arbitrer avec les points
`notification-yang-push` et `notification-thread-budget` : le profil zéro
thread les exclut-il explicitement ?

```export
Contexte : projet /Users/melanie/Documents/restconf, branche muse/h2c, date
2027-01-02 UTC. Serveur RESTCONF en C, sysrepo 5.5.2. Objectif propriétaire :
une seule boucle epoll, zéro thread sysrepo. Constat statique (sysrepo v5.5.2) :
YANG-Push / subscribed-notifications créent des threads utilitaires
indépendants de SR_SUBSCR_NO_THREAD — timer (src/utils/sn_common.c:712-732),
synchronisation (src/utils/sn_yang_push.c:147-176), dispatch
(src/utils/sn_common.c:1262) ; sr_session_notif_buffer crée un thread de
buffering pour la replay (src/sysrepo.c:998-1018). La roadmap contient des
points notification-yang-push et notification-thread-budget. Lis
doc/single-loop-sysrepo.md. Question : le profil zéro thread exclut-il
explicitement YANG-Push, subscribed-notifications et la replay de
notifications, ou faut-il une refonte de ces API pour les conserver ?
Aucune modification de code. Livrable attendu : décision du propriétaire
(exclusion explicite du profil, ou refonte demandée avec périmètre).
```

### oper-push-atomicity — Push operational non atomique
**Status:** todo

**Complexity:** complex

**Export:** non

Bug statique : `_sr_session_stop` supprime les données operational push si
`oper_push_mod_count` est non nul (`src/sysrepo.c:888-913`), et
`rc_store_push_oper` arrête l'ancienne session `caps_session` **avant** de
créer/appliquer la nouvelle (`src/store.c:249-276`), malgré le commentaire
« replace it atomically ». En cas d'échec, l'ancien état operational est
perdu. Concevoir un remplacement sans perte (ordre de création/apply/arrêt,
conflits entre deux sessions push sur le même datastore) et couvrir par un
test d'intégration. À faire avant de s'appuyer sur le push operational pour
`oper-no-subs-push`.

Précisions (revue 2027-01-02) : l'édition actuelle utilise `"merge"`
(`src/store.c:261`), alors que le remplacement complet documenté utilise
`"replace"` et, pour les cas avancés, `sr_get_oper_changes()`, des modifications
libyang et `discard-items` (`doc/push_oper_data.dox:29-50`). Le push ne supprime
pas tous les blocages : la validation operational peut demander des oper get
pull pour le même module (`doc/subs.dox:118-123`). **Décision propriétaire**
requise : mécanisme de remplacement (même session / mécanisme avancé) ou
acceptation d'une perte temporaire de l'ancien état en cas d'échec.

### single-loop-dynamic-validation — Matrice de validation dynamique D1-D7
**Status:** todo

**Complexity:** complex

**Export:** non

Exécuter la matrice D1-D7 de `doc/single-loop-sysrepo.md` dès que
l'environnement de build sera disponible : event pipe dans `epoll`,
`SR_OPER_NO_SUBS` sur push, timeout d'apply avec abonné `DONE_ONLY` local,
écritures NACM même/autre processus, notifications `wait`, `sr_rpc_send_tree`
sans abonné local, comptage réel des threads (`/proc/self/task`). Ne pas
marquer le profil « validé » sans ces résultats.

### zero-thread-scope — Périmètre du « zéro thread »
**Status:** blocked

**Complexity:** ambiguous

**Export:** oui

« Zéro thread créé par sysrepo » doit-il signifier **uniquement le processus
`restconf`**, ou **tout le déploiement** (plugins et daemons compris) ?
`sysrepo-plugind` et `sysrepo-notifd` sont des exécutables séparés avec leurs
propres threads ; le setup de dev active `ENABLE_SYSREPO_PLUGIND=ON`
(`scripts/bootstrap.sh:71-75`) et la gate e2e démarre `sysrepo-plugind`
(`scripts/e2e-gate.sh:96-97`). Ces threads ne sont pas implicites de
`sr_connect()`, mais ils faussent toute affirmation de « zéro thread système ».

```export
Contexte : projet /Users/melanie/Documents/restconf, branche muse/h2c, date
2027-01-02 UTC. Objectif propriétaire : une seule boucle epoll, zéro thread
sysrepo. Constat : sysrepo-plugind et sysrepo-notifd sont des exécutables
séparés avec leurs propres threads (src/notifd_dispatch.c:718,
src/notifd_control.c:395, src/srpd_rotation.c:364 dans sysrepo v5.5.2) ;
scripts/bootstrap.sh:71-75 active ENABLE_SYSREPO_PLUGIND=ON et
scripts/e2e-gate.sh:96-97 démarre sysrepo-plugind. Lis
doc/single-loop-sysrepo.md. Question : l'objectif « zéro thread créé par
sysrepo » vise-t-il uniquement le processus restconf, ou tout le déploiement
(plugins/daemons compris) ? Aucune modification de code. Livrable attendu :
tests de validation (comptage /proc/<pid>/task par processus).
```

## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-02 | Audit | Corrections de la revue sysrepo (3e sous-agent) ? | `sr_nacm_init` accepte aussi `opts=0` (qui crée un worker) — formulations corrigées dans `AGENTS.md`, `doc/abstractions.md`, `doc/single-loop-sysrepo.md` et ce groupe. Drapeau `NO_THREAD` lié au **contexte** de souscription (tous les contextes doivent l'avoir dès le premier appel) ; push operational ne supprime pas tous les blocages (validation, RPC, notifications) ; `wait=0` valide contre operational et stocke le replay synchrone ; nouveau point `zero-thread-scope`. |
| 2027-01-02 | Propriétaire | Objectif : une seule boucle epoll, aucun thread sysrepo ; quelles contraintes supplémentaires et quel verdict ? | Analyse livrée (`doc/single-loop-sysrepo.md`) : atteignable seulement en profil restreint ; contraintes supplémentaires documentées (NACM, RPC, notifications wait, replay, YANG-Push, oper poll/wake_up_in, push operational non atomique, event pipe epoll non documenté). Décisions en attente sur NACM et YANG-Push → points bloqués. |
| 2027-01-02 | Agent | Quelle stratégie ETag retenir pour supprimer le worker ? | Recommandation dans `doc/etag-strategies.md` : hachage de la représentation filtrée NACM (S5/S6), vue configuration seule pour `/data` ; décisions (a)-(d) renvoyées au point `etag-sans-thread`. |
