# rfc8040-completeness — Ressources, YANG library et coexistence RFC 8040

**Status:** active

**Created:** 2026-12-18

**Archived:** —

Ce groupe complète les points de `rfc8040-audit` pour les ressources et les
contraintes de RFC 8040 qui n’étaient pas couverts par la seule roadmap cœur.
La cible initiale demandait **toutes les options RFC** ; les arbitrages
interactifs du 2026-12-18 sont des périmètres ou dérogations explicites. Une
option non implémentée reste un point ouvert ou bloqué, pas une exemption
silencieuse. Passe documentaire uniquement :
aucune modification de code ou de test.

## Items

### schema-resource — Récupération des modules YANG
**Status:** todo

**Complexity:** complex

**Export:** non

RFC 8040 §1.3 et §3.7 permettent optionnellement la récupération des modules
YANG utilisés. Si ce support est retenu, le leaf `schema` MUST être présent dans
l’entrée `module` associée de la YANG library (RFC 7895 dans le texte RFC 8040,
à relire avec le modèle RFC 8525 utilisé pour NMDA). L’URL du schema n’a pas de
structure imposée et sa récupération utilise `Accept: application/yang`.

Étapes intermédiaires :

1. Inventorier les modules, leurs révisions et les entrées `modules-state/module`.
2. Définir le leaf `schema`, l’URL, le media type, l’authentification et le
   filtrage NACM, sans inventer une capability URI non définie par §3.7.
3. Vérifier que le schema servi correspond exactement au module/révision annoncé.
4. Couvrir cette option dans la cible exhaustive ou bloquer explicitement son
   absence ; ne pas la confondre avec la feuille `yang-library-version`.

Références : RFC 8040 §§1.3 et 3.7 ; RFC 8525 §§3–4 ; RFC 8527 §2.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | schema-resource (RFC 8040 §3.7 + RFC 8525) : faut-il servir les modules YANG — leaf schema, URL, media type application/yang — ou bloquer explicitement ? | (Agent 2026-12-27) Oui (cible exhaustive) : leaf `schema` dans l'entrée de la YANG library, GET avec `Accept: application/yang` (RFC 8040 §3.7), authentifié et soumis à NACM, URL propre au serveur (ex. `/yang/<module>@<rev>`). À faire après yang-library-rfc8040. |

### yang-library-rfc8040 — Bibliothèque YANG complète
**Status:** todo

**Complexity:** complex

**Export:** non

RFC 8040 §1.3 et §10 imposent l’implémentation de `ietf-yang-library` et
l’identification de **tous** les modules et submodules utilisés par le serveur ;
§10.1 précise la liste `modules-state/module`. La feuille `yang-library-version`
de §3.3.3 ne contient que la révision du module. RFC 8525 fournit le modèle
NMDA ultérieur, avec datastores/schemas et `content-id`.

Étapes intermédiaires :

1. Inventorier tous les modules/submodules, leurs révisions, features et
   deviations effectivement utilisés.
2. Vérifier l’exposition de la liste complète et sa cohérence avec les ressources
   `/data` et `/ds`, sans se limiter à la feuille de version.
3. Vérifier la mise à jour de `content-id` lors d’un changement de library et la
   découverte NMDA operational.
4. Relier cette bibliothèque à `schema-resource` et `yang-library-nmda`.

Références : RFC 8040 §§1.3, 3.3.3, 10 et 10.1 ; RFC 8525 §§3–4 ; RFC 8527 §2.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | yang-library-rfc8040 (RFC 8040 §10/§10.1 + RFC 8525) : quelle liste exposer — tous les modules/submodules — et comment vérifier content-id ? | (Agent 2026-12-27) Tous les modules et submodules, révisions, features, deviations (RFC 8040 §10, §10.1 ; RFC 8525 §3). Test : relever `content-id`, installer un module, vérifier qu'il change. |

### metadata-encoding — Métadonnées RESTCONF
**Status:** todo

**Complexity:** complex

**Export:** non

RFC 8040 §5.3 impose la prise en charge des métadonnées : attributs XML et
encodage JSON selon RFC 7952. Le mode `report-all-tagged` de §4.8.9 exige un
attribut `default` pour les nœuds par défaut (§5.3–§5.3.2). Les annotations
`origin` (RFC 8342 §7) et `immutable` (RFC 10099 §§4–6) ont leurs propres règles
d’héritage et de top-level ; elles ne doivent pas être encodées maison.

Étapes intermédiaires :

1. Construire la matrice annotation × type de nœud × instance × datastore.
2. Couvrir `default`, `origin` et `immutable`, leurs héritages, les top-level
   configuration data nodes et les exceptions non-presence containers.
3. Vérifier les encodages XML/JSON, les capabilities et le filtrage NACM.
4. Relier les paramètres `with-defaults`, `with-origin` et `with-immutability`
   à `with-origin-defaults` et `immutability-profile`.

Références : RFC 8040 §§4.8.9 et 5.3–5.3.2 ; RFC 7952 ; RFC 6243 §6 ;
RFC 8342 §§5.3.4 et 7 ; RFC 10099 §§4–6.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | metadata-encoding (RFC 8040 §5.3 + RFC 7952 + RFC 6243 §6) : quelle matrice annotation retenir — default/origin/immutable, héritage, top-level ? | (Agent 2026-12-27) `default` : attribut XML / métadonnée JSON, avec `report-all-tagged` (RFC 8040 §5.3, RFC 6243 §6, RFC 7952). `origin` : requis en top-level de configuration, hérité sinon (RFC 8342 §5.3.4), sous `with-origin` seulement. `immutable` : non supporté (RFC 10099). Tout encodage passe par libyang. |

### netconf-coexistence — Coexistence et capabilities NETCONF
**Status:** done

**Complexity:** simple

**Export:** non

**Décision propriétaire du 2026-12-18 :** aucun serveur NETCONF co-localisé
n’est retenu. RFC 8040 §1.4 définit donc des comportements **conditionnels** qui
ne sont pas activés dans le profil actuel : edits dans running si writable-running,
commit automatique immédiat si candidate, échec 409 `in-use` pendant un confirmed
commit avec `persist-id`, mise à jour de startup si supportée et rejet 409 `in-use`
en présence d’un lock. RFC 6241 §§8.2–8.9 définit les capabilities associées,
dont `rollback-on-error` en §8.5. Cette exclusion ne dispense pas de vérifier
l’atomicité sysrepo dans `validator-datastore-contract` et ne permet pas de revendiquer une
cible exhaustive incluant NETCONF.

Étapes intermédiaires :

1. Consigner l’absence d’endpoint NETCONF co-localisé et les capabilities
   conditionnelles non activées.
2. Ne pas déduire l’atomicité d’un `sr_apply_changes` ; vérifier cette garantie
   séparément dans `validator-datastore-contract` selon RFC 6241 §§7.2 et 8.5.
3. Rouvrir ce point si un endpoint NETCONF est ajouté, avec writable-running,
   candidate/startup, confirmed commit, locks et rollback-on-error selon
   RFC 6241 §§7.2 et 8.2–8.9.

Références : RFC 8040 §§1.4 et 4 ; RFC 6241 §§7.2 et 8.2–8.9.

### etag-sans-thread — Validateurs sans souscription aux changements
**Status:** blocked

**Complexity:** ambiguous

**Export:** oui

But : calculer ETag et Last-Modified à la demande, sans thread abonné aux
événements `change` de chaque module. Contrainte du propriétaire : le plugin
de datastore JSON n'est pas garanti, la lecture du `mtime` des fichiers est
donc exclue. Versions : sysrepo 5.5.2. Complète `conditional-metadata`.

Solutions :

1. `sysrepo-monitoring`
   (`/sysrepo-monitoring:sysrepo-state/module/datastore/last-modified`) :
   hacher les dates de tous les modules avec `sr_get_content_id()` pour
   l'ETag du datastore, prendre la plus récente pour Last-Modified. Pour
   candidate, inclure les entrées running et candidate.
2. `sr_get_data()` avec `SR_GET_WITH_LAST_MODIF` : métadonnée
   `sysrepo:last-modif` sur les nœuds racine, lue par `lyd_find_meta()`.
3. Hachage du contenu sérialisé par libyang (`lyd_print_mem()`, format et
   options fixes). Indépendant de tout horodatage.
4. Hybride : solution 1 ou 2, repli sur 3 si la date vaut 0 ou n'est pas
   fiable, et 3 pour operational.

Écartées :

- `stat()` sur les fichiers du plugin JSON (dépend du plugin).
- Souscription `SR_SUBSCR_NO_THREAD` : reste une souscription par module, et
  en `DONE_ONLY` chaque `sr_apply_changes()` du serveur attendrait le timeout.
- Statu quo (`rc_store_subscribe_running_changes()` et son worker).

Points de vigilance :

- Les solutions 1 et 2 ne lisent pas le `mtime` elles-mêmes : elles passent
  par `last_modif_cb`, obligatoire pour tout plugin de datastore. Sa valeur
  dépend toutefois du plugin : JSON utilise le `mtime`, MongoDB et Redis
  `CLOCK_REALTIME` (sensible aux sauts d'horloge et à la granularité).
- Le contrat du callback autorise 0 (date inconnue, ou candidate et
  operational sans données) : ne jamais en faire un validateur stable sans
  repli.
- `SR_GET_WITH_LAST_MODIF` est refusé sur operational, précis au module
  seulement, et ne renvoie rien si la ressource est absente ou supprimée.
- Retirer la métadonnée de chaque nœud racine avant l'encodage.
- Inclure `sr_get_content_id()` pour suivre les changements de schéma.
- ETag distinct par représentation (XML/JSON, paramètres de requête ; RFC
  8040 §3.5.2). L'ETag du datastore ne suit que la configuration (§3.4.1.2).
- Hachage après filtrage NACM : l'ETag dépend de l'utilisateur ; `If-Match`
  doit être comparé sur la même vue.
- `If-Match` : prendre `sr_lock()`, vérifier, appliquer, relâcher, et traiter
  l'échec du verrou.
- Coût : la solution 1 construit tout l'arbre de monitoring avant filtrage ;
  la solution 3 lit et sérialise à chaque requête. À mesurer.
- Retrait de la souscription : adapter `test_etag.c`,
  `ThreadModel::router_init_spawns_one_sysrepo_worker` et le modèle de
  threads d'`AGENTS.md`.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Aucun build, test, sanitizer, fuzz ou
packaging n’a été exécuté ; ne pas revendiquer de gate vert.
Projet : serveur RESTCONF en C (RFC 8040/8527), sysrepo 5.5.2, libyang 6,
NACM. Aujourd'hui un worker sysrepo suit les changements de running pour
mettre à jour l'ETag. On veut le supprimer. Le plugin de datastore n'est pas
forcément JSON. Options : (1) last-modified de sysrepo-monitoring ;
(2) SR_GET_WITH_LAST_MODIF ; (3) hachage du contenu via libyang ; (4) hybride
avec repli sur le hachage. Lis RFC 8040 §§3.4.1 et 3.5, RFC 9110 §13 et le
contrat last_modif_cb de plugins_datastore.h. Recommande une option par type
de ressource et par datastore, en traitant date nulle, sauts d'horloge,
NACM, atomicité de If-Match et coût. Aucune modification de code.
Question : quelle solution de validateurs retenons-nous par datastore et représentation ? Livrable : comparaison des options avec repli, coût, NACM et tests de concurrence.
```

## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Propriétaire | Les ETag peuvent-ils s'appuyer sur le `mtime` ? | Non, le plugin JSON n'est pas garanti. |
| 2027-01-01 | Agent | etag-sans-thread : quelle solution retenir ? | En attente. Les solutions 1 et 2 sont indépendantes du plugin par leur API, pas par la qualité de la date. |
| 2026-12-18 | Audit | La feuille `yang-library-version` suffit-elle ? | Non. RFC 8040 §10 impose tous les modules/submodules et RFC 8527 §2 exige la découverte NMDA via operational ; `schema-resource` couvre séparément la récupération optionnelle des schemas. |
| 2026-12-18 | Propriétaire | Faut-il un endpoint NETCONF co-localisé ? | Non. Les exigences conditionnelles de coexistence sont non activées dans le profil actuel ; RFC 8640 reste hors périmètre explicite et l’atomicité sysrepo est suivie dans `validator-datastore-contract`. |
