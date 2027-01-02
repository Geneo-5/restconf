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

## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | La feuille `yang-library-version` suffit-elle ? | Non. RFC 8040 §10 impose tous les modules/submodules et RFC 8527 §2 exige la découverte NMDA via operational ; `schema-resource` couvre séparément la récupération optionnelle des schemas. |
| 2026-12-18 | Propriétaire | Faut-il un endpoint NETCONF co-localisé ? | Non. Les exigences conditionnelles de coexistence sont non activées dans le profil actuel ; RFC 8640 reste hors périmètre explicite et l’atomicité sysrepo est suivie dans `validator-datastore-contract`. |
