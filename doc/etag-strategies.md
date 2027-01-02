# Stratégies ETag / Last-Modified — comparaison RAM/CPU et recommandation

**Statut :** analyse documentaire du 2027-01-02. Sources : RFC 8040, RFC 9110,
RFC 8527 (textes intégraux), sysrepo **v5.5.2**, libyang (API d'impression).
Aucun build/test exécuté ; les coûts sont des ordres de grandeur, à mesurer.
Complète le point `etag-sans-thread` de la roadmap.

> **Décision propriétaire du 2027-01-02 (entérinée) :** stratégie **S6**
> retenue — hachage **SHA-256** (algorithme déjà embarqué pour le JWT)
> calculé **pendant la sérialisation** via le callback `lyd_print_clb()` dans
> le buffer de réponse. Repli : hachage du buffer produit par `lyd_print_mem()`
> (S5) si `lyd_print_clb` est absent de la version libyang embarquée.
> Points (a) et (f) de la section 7 entérinés. Restent en attente : (c)
> politique `Last-Modified`, (d) validation dynamique du verrou `If-Match`,
> (e) tension NACM/configuration.

## 1. Exigences RFC exactes

RFC 8040 :

- **§3.4.1.2 (Entity-Tag)** : le serveur MUST maintenir un ETag opaque unique
  pour la ressource datastore et MUST le retourner sur une requête de lecture.
  L'ETag de la ressource top-level `{+restconf}/data` **n'est affecté que par les
  données de configuration et MUST NOT être mis à jour pour les données
  non-configuration**. « Each representation (e.g., XML vs. JSON) requires a
  different entity-tag. » Si co-localisé NETCONF, l'ETag doit représenter
  `running`.
- **§3.4.1.3 (Update Procedure)** : tout changement de configuration met à jour
  timestamp/ETag de la ressource, de ses ancêtres et du datastore.
- **§3.4.1.1 (Timestamp)** : le serveur SHOULD maintenir un last-modified pour
  la ressource datastore, affecté uniquement par la configuration.
- **§3.5.1 (Timestamp, data resource)** : pour les ressources de
  **configuration**, le serveur MAY maintenir un last-modified ; s'il est
  maintenu, il MUST être mis à jour à chaque alteration ; **sinon le timestamp
  du datastore est utilisé**. Uniquement configuration, pas non-configuration.
- **§3.5.2 (Entity-Tag, data resource)** : pour les ressources de
  **configuration**, le serveur SHOULD maintenir un ETag de ressource, mis à
  jour à chaque alteration ; **sinon l'ETag du datastore est utilisé**.
  Uniquement configuration, pas non-configuration. Pour les ressources
  **operational (state)**, RFC 8040 n'impose pas de règle ETag spécifique :
  c'est un choix serveur, régi par RFC 9110.
- **§3.4** : le subtree `{+restconf}/data` représente le datastore, une
  collection de nœuds de **configuration et de state**.

RFC 9110 :

- **§8.8.1 / §8.8.3** : un validateur **fort** doit changer dès que la
  représentation observable change ; un hash collision-résistant du contenu est
  une technique admise. Si deux représentations différentes partagent le même
  tag, il ne peut pas être présenté comme fort : il faut le marquer `W/` et ne
  **pas** l'utiliser pour `If-Match`.
- **§13.1** : les préconditions comparent les validateurs courants de la
  **représentation sélectionnée** ; `If-Match` utilise la comparaison **forte**.
- **§13.2.2** : ordre d'évaluation `If-Match` → `If-Unmodified-Since` →
  `If-None-Match` → `If-Modified-Since` ; 304 pour GET/HEAD, 412 pour les autres
  méthodes lorsque pertinent. Les préconditions de date sont ignorées si aucune
  date de modification n'est disponible (§13.1.3/§13.1.4).

RFC 8527 **§§3.2.1–3.2.2** : `with-defaults` operational est optionnel ;
`with-origin` n'est valide que sur operational ou un datastore dérivé
d'operational. Ces sections ne définissent **pas** de règle ETag operational :
ne pas en déduire une sémantique sans texte supplémentaire.

Conséquence pratique : un ETag doit changer **quand la représentation retournée
change**, y compris selon `depth`, `fields`, `content`, `with-defaults`,
`with-origin`, l'encodage XML/JSON et la vue filtrée NACM de l'utilisateur.

## 2. Constats sur l'implémentation actuelle (bugs statiques)

| # | Constat | Référence |
|---|---|---|
| B1 | `/data` utilise le compteur **operational** (`RC_FLUX_DATA` et
  `RC_FLUX_DS_OPERATIONAL` mappés tous deux à `RC_DS_OPERATIONAL`), mais seul
  `RC_DS_RUNNING` est incrémenté → l'ETag de `/data` peut rester **obsolète** | `src/router.c:2142-2148`, `159-162`, `2296-2299` |
| B2 | Le compteur global ne couvre pas les changements externes des **autres**
  datastores ; l'édition réussie incrémente **toujours** `RC_DS_RUNNING`, même
  pour candidate/startup ; les **préconditions d'édition et la sonde de verrou
  sont toujours sur RUNNING** aussi | `src/router.c:2419`, `2659-2682`,
  `3061-3069`, `3108-3155` (points roadmap `edit-preconditions-datastore`,
  `lock-probe-fail-open`) |
| B3 | Le suffixe de l'ETag ne distingue que JSON/XML, pas `depth`, `fields`,
  `content`, `with-defaults`, `with-origin` → même tag pour des représentations
  différentes | `src/router.c:2656-2681` |
| B4 | Le compteur partagé entre utilisateurs NACM peut produire le **même ETag**
  pour des représentations filtrées différentes → violation de la comparaison
  forte RFC 9110 §13.1 | `src/router.c:74-83`, `121-151` |
| B5 | La file SPSC peut dropper des événements et laisser les validateurs
  obsolètes ; le routeur utilise ces ETag pour les préconditions **sans
  consulter `rc_store_change_dropped()`** | `src/store.c:1000-1055`,
  `1159-1165`, `src/router.c:4076-4082` |
| B6 | `Last-Modified` est maintenu par datastore mais seulement bumpé pour
  RUNNING ; §3.5.1 l'exige aussi pour les ressources de configuration | `src/router.c:83`, `145-152` |

## 3. Correction d'une erreur documentée

La solution 1 du point `etag-sans-thread` proposait de « hacher les dates avec
`sr_get_content_id()` ». **C'est incorrect pour détecter un changement de
données** :

- `sr_get_content_id()` retourne `sr_yang_ctx.content_id`
  (`src/sysrepo.c:523-545`) ;
- ce content ID est construit avec `ly_ctx_get_modules_hash`
  (`src/common.c:6271-6275`) : il concerne le **module set YANG** (bibliothèque
  de schemas), **pas** une version des données du datastore.

`sr_get_content_id()` reste utile pour suivre les **changements de schéma**, pas
les changements de données.

Autre limite vérifiée : `data_version_cb` du plugin de datastore est optionnel,
limité à RUNNING et doit fournir une version strictement croissante
(`src/plugins_datastore.h:272-307`) ; le plugin JSON l'a à `NULL` et utilise le
`mtime` filesystem (`src/plugins/ds_json.c:861-880`, `920-934`). Les
`last_modif_cb` peuvent retourner `0` (date inconnue) et
`SR_GET_WITH_LAST_MODIF` est **refusé sur operational**
(`src/sysrepo.c:3613-3668`, `3680-3681`). Ces mécanismes ne peuvent donc pas
être la source unique d'un validateur.

Précisions supplémentaires (sysrepo v5.5.2) :

- `SR_GET_WITH_LAST_MODIF` est le nom exact, valeur `0x020000`, de
  `sr_get_flag_t` (`src/sysrepo_types.h:332-338`) ; `sr_get_data()` le refuse sur
  `SR_DS_OPERATIONAL` et refuse les flags `SR_OPER_*` sur les autres datastores
  (`src/sysrepo.c:3680-3682`). Les métadonnées `sysrepo:last-modif` sont ajoutées
  **après** filtrage NACM et pruning (`src/sysrepo.c:3710-3739`).
- Le leaf monitoring `/sysrepo-monitoring:sysrepo-state/module/datastore/last-modified`
  n'est créé que si `mtime.tv_sec > 0` (`src/modinfo.c:1831-1839`) : il faut gérer
  son **absence**, pas seulement une date nulle. La boucle `ds < SR_DS_COUNT` ne
  couvre pas `SR_DS_FACTORY_DEFAULT` dans cette implémentation.
- Pour retirer uniquement `sysrepo:last-modif` avant encodage, vérifier l'API de
  suppression exacte (p. ex. `lyd_free_meta_single()`), sans supprimer les
  métadonnées `origin`/`default` utiles à la représentation.

## 4. Inventaire des stratégies

| # | Stratégie | Détection des changements externes | RAM additionnelle | CPU | Verdict |
|---|---|---|---|---|---|
| S1 | Compteurs en mémoire + souscription aux changements (statu quo) | Oui, via worker sysrepo | Faible (5 compteurs + file SPSC 256) | Faible | Écartée par l'objectif zéro thread ; bugs B1-B5 |
| S2 | `sysrepo-monitoring` `last-modified` + `sr_get_content_id()` | Oui (dates plugin) | Élevée : construit tout l'arbre de monitoring avant filtrage NACM | Élevée à chaque requête | **Invalide comme version de données** (`sr_get_content_id` = hash du module set) ; dates plugin-dépendantes, 0 possible |
| S3 | `sr_get_data(..., SR_GET_WITH_LAST_MODIF, ...)` | Oui (dates plugin) | Moyenne (arbre + métadonnées) | Moyenne | Refusé sur operational ; date 0 possible ; ne renvoie rien si ressource absente/supprimée ; à retirer avant encodage |
| S4 | `data_version_cb` du plugin | Oui (si plugin le fournit) | Faible | Faible | **Écartée comme source unique** : optionnel, RUNNING only, `NULL` sur plugin JSON |
| S5 | Hachage à la demande de la **représentation sérialisée après filtrage NACM** | N'a pas besoin de détection : le tag est recalculé sur le contenu courant | Faible/nulle si hachage du buffer de réponse déjà produit (passe O(n)) ; O(taille) si sérialisation dédiée | O(taille du corps) par requête ; If-Match : + lecture + sérialisation | **Recommandée pour les ressources** : seule approche qui garantit nativement tag = corps retourné, par utilisateur et par paramètre de requête |
| S6 | Hachage **streaming** pendant l'encodage via le callback d'impression libyang `lyd_print_clb` | idem S5 | Nulle (pas de buffer supplémentaire) | O(taille), fusionné à l'encodage | **Retenue par le propriétaire (2027-01-02)** avec SHA-256 ; `lyd_print_clb` existe dans libyang (`src/printer_data.h:208`) — **présence/signature à confirmer sur la version exacte embarquée**, repli S5 sinon |
| S7 | Cache ETag borné par (datastore, vue NACM, représentation, query) avec invalidation | Nécessite une source d'invalidation (souscription ou revalidation) | Bornée (LRU) | Faible sur hit | Possible **uniquement** avec invalidation prouvée ; sans souscription, un cache sans revalidation peut produire des **304/412 faux** |
| S8 | Hybride : dates plugin en fast-path, repli sur hachage | Mixte | Moyenne | Variable | Non recommandé : la fast-path reste plugin-dépendante et non monotone ; complexifie sans gain prouvé |

## 5. Recommandation par type de ressource

Principe directeur : **hasher la projection de données qui détermine l'ETag**,
après filtrage NACM, dans le format de la représentation, avec **SHA-256**
(décision propriétaire du 2027-01-02, RFC 9110 §8.8.1/§8.8.3), calculé pendant
la sérialisation via `lyd_print_clb()`. FNV-1a 64, déjà utilisé pour les
ressources statiques (`src/router.c:1200-1222`), n'est pas retenu pour
`If-Match`.

**Tension NACM / configuration (décision propriétaire requise)** : un hash
**après** filtrage NACM ne change pas lorsqu'une modification de configuration
est invisible pour l'utilisateur, alors que §3.4.1/§3.4.1.3 dit que toute
modification de configuration met à jour l'ETag du datastore. Hasher une vue
**non filtrée** peut en revanche divulguer l'existence ou le changement de
données refusées (oracle via `If-Match`). Deux options à trancher avec des
tests non-root : (a) vue filtrée — pas de fuite mais écart possible à
§3.4.1.3 ; (b) génération configuration non filtrée — conforme à la règle de
mise à jour mais risque de fuite. Voir point 7 ci-dessous.

| Ressource | Règle RFC | ETag recommandé | Coût |
|---|---|---|---|
| `/ds/running` et autres datastores de **configuration** (`/ds/candidate`, `/ds/startup` si supportés) | §3.4.1.2 + §3.5.2 : tout le contenu est configuration → hasher la représentation entière est conforme | S5/S6 : hachage de la sérialisation filtrée NACM, par encodage et paramètres de requête | O(taille) par requête ; If-Match : + lecture/sérialisation |
| `/data` top-level | §3.4.1.2 : ETag affecté **uniquement** par la configuration, MUST NOT changer pour le state | Hachage d'une **vue configuration seule** (`SR_OPER_NO_STATE` côté ETag), pas du corps operational combiné | Lecture + sérialisation de la vue config à chaque requête (ou cache invalidé, S7) |
| Ressource de **configuration** sous `/data` | §3.5.2 : MUST NOT être mis à jour pour les changements non-configuration ; la représentation `/data` peut inclure des descendants state | Hachage de la **projection configuration** du nœud, pas du corps complet si celui-ci contient du state | Comme `/data` |
| Ressource **operational** (`/ds/operational`, nœuds state) | RFC 8040 ne fixe pas de règle ETag (choix serveur) ; RFC 9110 §13.1 si préconditions | Hachage de la représentation complète filtrée NACM | O(taille) par requête |
| Ressources API statiques | HTTP classique | Hachage du corps (FNV1a actuel, `src/router.c:1212-1223`) — acceptable, mais un hash plus résistant aux collisions est préférable pour `If-Match` | Négligeable |

**Last-Modified** : pour les ressources de configuration, §3.5.1 est un MAY
**avec repli sur le timestamp du datastore** si non maintenu ; pour le datastore
top-level, §3.4.1.1 est un **SHOULD**. Option la plus simple : **ne pas émettre
`Last-Modified`** et s'appuyer sur l'ETag — mais pour le datastore top-level,
cette omission est un **écart au SHOULD de §3.4.1.1 qu'il faut acter
explicitement** (décision propriétaire), pas une conformité littérale. Sans
date émise, RFC 9110 §13.1.3/§13.1.4 ignore If-Modified-Since et
If-Unmodified-Since. Maintenir un timestamp correct exige la même détection de
changements externes que l'ETag ; ne pas le maintenir à moitié (bug B6).

**If-Match sur écriture** : il faut la représentation **courante** du client.
Procédure recommandée (l'ordre du verrou est important, sinon fenêtre TOCTOU) :

```
sr_lock(session, module_ou_NULL, timeout)   # avant la lecture
  -> lecture + sérialisation + hachage de la même vue NACM
  -> évaluation des préconditions RFC 9110
  -> edit / apply
  -> sr_unlock(session, module_ou_NULL)     # sur tous les chemins
```

Prototypes sysrepo v5.5.2 (`src/sysrepo.h:1400-1428`) :
`int sr_lock(sr_session_ctx_t *, const char *module_name, uint32_t timeout_ms)`
et `int sr_unlock(sr_session_ctx_t *, const char *module_name)`. Un timeout `0`
n'attend pas ; un timeout non nul peut bloquer la boucle unique. Les échecs
de verrou doivent être **fail-closed**. Coût CPU/RAM O(taille) par écriture
conditionnée.

**HEAD** : doit retourner les mêmes en-têtes que GET → le hachage impose de
produire (ou de cacher) la représentation ; à noter dans le coût.

## 6. Tableau RAM / CPU synthétique

| Approche | RAM additionnelle | CPU par GET | CPU par If-Match (écriture) | Corrections RFC | Threads requis |
|---|---|---|---|---|---|
| S1 compteurs + worker | Faible | Faible | Faible | Non (B1-B5) | **1 worker** |
| S2 monitoring + content_id | Élevée | Élevée | Élevée | Non (content_id ≠ données) | possible sans worker mais invalide |
| S3 last-modif metadata | Moyenne | Moyenne | Moyenne | Partiel (operational exclu) | possible sans worker mais plugin-dépendant |
| **S5 hachage de la représentation** | **Faible/nulle** (buffer existant) | **O(taille), 1 passe** | O(taille) + lecture/sérialisation | **Oui** (par vue/représentation) | **Aucun** |
| S6 hachage streaming `lyd_print_clb` | Nulle | O(taille) fusionné | O(taille) + lecture | Oui | Aucun |
| S7 cache + invalidation | Bornée | Faible sur hit | Faible sur hit | Oui **si invalidation prouvée** | Soit worker, soit revalidation à chaque requête (alors S5) |

## 7. Points à valider / décision propriétaire

1. **Entériné (2027-01-02) : S6** — SHA-256 via `lyd_print_clb()`. Reste à
   confirmer la présence/signature de `lyd_print_clb` sur la version libyang
   exacte embarquée ; repli S5 (hachage du buffer `lyd_print_mem`) sinon.
2. Décider du sort de `Last-Modified` : omission (écart au SHOULD §3.4.1.1 à
   acter explicitement pour le datastore top-level) vs maintenance complète.
3. Pour `/data` et les ressources de configuration sous `/data`, valider la
   projection « configuration seule » (`SR_OPER_NO_STATE` côté ETag) et son coût.
4. Atomicité de `If-Match` : `sr_lock()` **avant** la lecture/hash (sinon
   TOCTOU), `sr_unlock()` sur tous les chemins, échecs fail-closed — test
   dynamique requis sous contention.
5. Si un cache S7 est souhaité : définir la source d'invalidation (retour à une
   souscription `NO_THREAD` avec event pipe, ou revalidation systématique).
6. **Tension NACM/configuration** : trancher entre hash de la vue filtrée (pas
   de fuite, écart possible à §3.4.1.3) et génération configuration non filtrée
   (conforme à la mise à jour, risque de divulgation via `If-Match`). Tests
   **non-root** obligatoires.
7. **Entériné (2027-01-02) : SHA-256** pour les validateurs forts. Si deux
   représentations partageaient un tag, il devrait être `W/` et inutilisable
   pour `If-Match` (RFC 9110 §8.8.3).
8. Tests : ETag stable sans changement ; changement à chaque modification
   (propre et externe) ; distinction XML/JSON et paramètres de requête ; vues
   NACM différentes → tags différents ; `/data` inchangé par une modification
   operational uniquement ; 304/412 corrects (RFC 9110 §13.2.2) ; reproduction
   des bugs de parsing des préconditions (point roadmap
   `preconditions-parsing`).
