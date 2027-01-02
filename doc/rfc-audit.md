# Audit architecture & cohérence RFC

**Date :** 2026-12-18
**Mise à jour documentaire :** 2027-01-01 UTC

> **État courant :** ce document conserve l’audit initial daté. Les corrections
> d’état au HEAD `e31b698` sont signalées dans les lignes concernées ; le rapport
> statique complet est archivé dans [audit-janvier-2027](roadmap/archive/audit-janvier-2027.md).
> Aucun build ou test n’a été exécuté pour cette mise à jour.

**Périmètre :** relecture documentaire et architecturale uniquement. Aucun code ni test n’a été modifié.

**Sources normatives :** textes du RFC Editor et pages d’errata listées en fin de document. Les numéros de sections sont ceux des textes de référence, pas des résumés.

## Décision de cible

Sur la demande initiale du propriétaire du 2026-12-18, la roadmap visait **toutes les options des RFC retenus pour ce serveur**, y compris les fonctions marquées `OPTIONAL`, `MAY` ou `SHOULD` dans les RFC. Les arbitrages interactifs ci-dessous précisent les périmètres et dérogations actés. Une option non implémentée ne doit pas être présentée comme une exemption acceptable : elle reste un point ouvert ou une dérogation explicite, avec des étapes et, lorsqu’un choix d’architecture est nécessaire, un blocage explicite.

Les options propres à un autre rôle (par exemple l’émetteur OAuth ou un binding NETCONF distinct) sont inventoriées comme décisions de périmètre. Elles ne sont pas silencieusement omises ; tant qu’elles ne sont pas tranchées, la cible exhaustive ne peut pas être déclarée atteinte.

**Arbitrages des 2026-12-18 et 2026-12-27 :** proxy TLS comme frontière du service ; profil JWT local HMAC/keyring partagé ; `aud` attendu `restconf` ; clé sélectionnée par `iss` + `kid`, rotation toutes les 5 minutes et expiration keyring à 10 minutes ; datastores gérés par sysrepo ; profils RESTCONF de notifications complets ; aucun endpoint NETCONF co-localisé. La matrice d’erreurs RFC est retenue. Ces choix sont des décisions de périmètre ou des dérogations explicites, pas des implémentations ; la cible exhaustive n’est pas atteinte.

## Conclusion

La documentation ne permet pas de revendiquer une cible **FULL RFC 8040 + RFC 8527 + profils associés** en l’état. Les principaux écarts sont le transport h2c sans TLS dans le processus, le routage des RPC et des actions, plusieurs règles de requête/réponse, les validateurs, les erreurs, la couverture des datastores et des modules YANG, le NACM, les notifications/YANG-Push, le profil JWT et RFC 10099.

Les choix du propriétaire sont conservés comme **état actuel**, mais la cible « toutes les options » les rend à réexaminer lorsqu’ils empêchent une option d’être implémentée. Un choix d’architecture ou de déploiement n’est pas présenté comme une conformité RFC quand le texte impose un autre comportement. Les points dépendant d’une décision sont marqués **INTERPRÉTATION** ou **BLOQUÉ** ; les contradictions documentaires ou les exigences explicites sont marquées **ÉCART**.

## Tableau des constats

Les lignes décrivent l’état initial relu ou les résidus encore ouverts. Les
corrections documentaires de cette passe sont indiquées dans l’action ; les
points d’implémentation restent à traiter dans la roadmap.

| ID | Constat initial ou résidu | Référence RFC exacte | Qualification et action |
|---|---|---|---|
| `transport-h2c` | Le serveur parle uniquement h2c ; le TLS est délégué au proxy, sans contrat de confiance, validation de certificat ou authentification client documenté. | RFC 8040 §2.1 (**MUST** TLS et **MUST NOT** RESTCONF sur HTTP sans TLS), §2.2 (HTTPS/X.509v3), §§2.3–2.5 (validation, identités serveur/client) ; RFC 6750 §1 (TLS) et §2.1 (en-tête `Authorization: Bearer`, pas TLS) ; RFC 8650 §3.1 ; RFC 8639 §7 (authentification mutuelle du transport). | **PROFIL ACTÉ + VÉRIFICATIONS.** Le propriétaire a choisi le proxy TLS comme frontière du service et le h2c interne non exposé directement. Le h2c seul n’est pas conforme ; le contrat du proxy (HTTPS, validation des certificats, identité client et absence d’exposition directe) reste à documenter et vérifier. Ne pas ajouter de TLS au processus sans nouvelle décision. |
| `rpc-uri` | Dans l’audit initial, la roadmap présentait un POST RPC sur `/ds/ietf-datastores:operational` et un gabarit d’action `/ds/<datastore>/<action>` trop affirmé. Au HEAD courant, `/operations/<operation>` est routé ; la forme `/ds` pour les actions reste à qualifier. | RFC 8040 §3.3.2, §3.6 et §4.4.2 ; RFC 8527 §3.1–§3.2 ; RFC 8342 §6.2. | **ÉCART.** RPC : `POST {+restconf}/operations/<operation>`. Action RFC 8040 : `POST {+restconf}/data/<data-resource-identifier>/<action>`. RFC 8342 §6.2 impose que le nœud de l’action existe dans operational. RFC 8527 limite les actions à operational et reprend les opérations de `/data`, mais ne donne pas explicitement le gabarit `/ds/<datastore>/<action>` : toute URI dérivée `/ds/...` doit être marquée comme interprétation à vérifier, pas inventée. |
| `root-auth` | Dans l’audit initial, la découverte et la ressource API étaient décrites comme servies sans authentification. | RFC 8040 §2.5 (authentification des ressources protégées) ; RFC 8341 §3.2.3 (GET/HEAD → `read`). | **DÉCISION ACTÉE + CHEMIN AUTH-ONLY IMPLÉMENTÉ.** `/.well-known/host-meta` est public ; `/restconf` et ses sous-ressources sont protégés par JWT. Sans token : 401 + `WWW-Authenticate: Bearer` sans `error`. Les sous-ressources `operations` et `yang-library-version` héritent de la protection ; aucune règle NACM de données n’est appliquée à la ressource API elle-même. Au HEAD courant, l’API `/restconf` appelle `rc_router_auth_only()` avant sa construction (`src/router.c:3781-3797`) et le challenge Bearer est posé par `src/router.c:1815-1847`. Certains chemins valident encore l’URI ou la query avant l’authentification : le 401 n’est pas uniforme sur toutes les erreurs. |
| `api-query` | Au HEAD courant, `depth` et `fields` sont acceptés et appliqués sur l’API et `/operations` ; les autres paramètres sont rejetés. | RFC 8040 §4.8.2 (`depth`) et §4.8.3 (`fields`) autorisent ces paramètres sur API/datastore/data ; §4.2 pour HEAD. | **ÉCART DOCUMENTAIRE.** Il faut une matrice méthode × ressource × paramètre. La matrice complète et les cas de troncature/validation des queries restent à documenter (`src/router.c:701-724`). |
| `insert-point` | `insert`/`point` sont à implémenter ; sysrepo peut déplacer l’instance pendant PUT replace si aucun `yang:insert` n’est fourni. | RFC 8040 §4.4.1, §4.5, §4.8.5–§4.8.6 ; erratum EID 6277 pour §4.8.5. | **DÉCISION ACTÉE + SONDE REQUISE.** Le serveur MUST supporter ces paramètres pour POST datastore/data et PUT data, seulement pour listes/leaf-lists `ordered-by user`. PUT sur une instance existante sans `insert` doit préserver sa place : stager `yang:insert=after` avec le prédécesseur actuel comme ancre, ou `first` si elle est en tête. Sonder une modification concurrente entre lecture de l’ordre courant et `sr_apply_changes`. |
| `method-contract` | Les contrats POST/PUT/PATCH/DELETE sont incomplètement décrits. | RFC 8040 §4.4.1 (exactement une instance, 409 `resource-denied` si existe), §4.5 (corps obligatoire, clés et leaf-list), §4.6.1 (clés et leaf-list), §4.7 (une seule instance pour DELETE). | **ÉCART DOCUMENTAIRE.** Ajouter ces cas à la roadmap et à la matrice d’erreurs, sans les confondre avec les choix de politique d’erreur du projet. |
| `location-post` | `Location` est décrit comme le chemin de la requête et peut être omis s’il ne tient pas dans le buffer. | RFC 8040 §4.4.1 et §5.1 : `Location` identifie la ressource enfant créée et est obligatoire après un POST de création réussi. | **ÉCART.** Pour POST, la cible est le parent ; il faut construire l’URI de l’enfant créé. Le statut 201, le corps vide et `Location` ne sont pas optionnels. Le 409 `resource-denied` d’une ressource existante doit aussi être couvert. |
| `etag-conditional` | L’ETag est décrit comme un compteur par datastore, sans distinction de représentation ; Last-Modified n’est pas maintenu. | RFC 8040 §3.4.1.2 (ETag unique opaque, configuration seulement, différente par représentation), §3.4.1.1 et §3.5.1 (timestamps) ; RFC 9110 §§13.1–13.2 (préconditions, remplace RFC 7232). | **ÉCART + CONTRAT ACTÉ.** ETag par représentation, avec priorité If-Match, If-Unmodified-Since, If-None-Match, If-Modified-Since. If-None-Match échoue → 304 pour GET/HEAD, 412 sinon ; If-Match échoue → 412. Last-Modified est optionnel ; sans l’en-tête, ignorer If-Modified-Since et If-Unmodified-Since. |
| `error-contract` | Une politique de corps d’erreur incomplète est présentée comme la politique RFC ; la table §7 du texte de base ne contient pas tous les tags après errata. | RFC 8040 §5.4 et §7.1 (corps SHOULD pour 4xx sauf 403 ; MAY pour 5xx), §7 (table error-tag → statut), §3.6.3 (erreurs RPC/action) ; erratum EID 7311 ajoute `missing-element` → 400. | **ÉCART.** 401 n’est pas l’exception de 403. Les erreurs RPC/action ont leurs propres règles. Conserver une politique d’informations génériques est possible, mais elle doit être explicitée comme politique de sécurité et non comme dispense des exigences RFC. |
| `atomicity` | La roadmap présente les éditions comme atomiques « tout ou rien » sans preuve sysrepo. | RFC 8040 §1.4 et §4 (mapping vers NETCONF) ; RFC 6241 §7.2 (`error-option`) et §8.5 (`rollback-on-error`, capability conditionnelle). | **INTERPRÉTATION + ÉCART DOCUMENTAIRE.** Ne pas déduire l’atomicité d’un `sr_apply_changes` ou d’un edit-config. Vérifier la garantie sysrepo, les capabilities NETCONF réellement utilisées et le comportement en cas d’erreur/rollback. |
| `monitoring` | `ietf-restconf-monitoring` et les capabilities ne sont pas toutes couvertes ; le chemin `/restconf-state/capabilities` est utilisé seul dans certains passages. | RFC 8040 §9 (module MUST implémenter), §9.1 (capabilities obligatoires), §9.2 (streams optionnels si aucun stream) ; chemin qualifié par module illustré en §6.2. | **ÉCART.** Séparer le module et les capabilities obligatoires des streams optionnels du RFC. Vérifier `/data/ietf-restconf-monitoring:restconf-state/...` ; toute équivalence `/ds/...` doit citer RFC 8527 §3.2 et rester une interprétation à vérifier. Dans la cible exhaustive, les streams doivent aussi être traités, pas omis comme option. |
| `schema-library` | La récupération des schemas et l’inventaire complet des modules/submodules ne sont pas des points de roadmap distincts. | RFC 8040 §1.3 et §3.7 (récupération de schema optionnelle, leaf `schema` obligatoire si supportée), §10 et §10.1 (YANG library mandatory pour tous les modules/submodules) ; RFC 8525 §§3–4 pour le modèle NMDA. | **ÉCART DOCUMENTAIRE CORRIGÉ DANS LA ROADMAP.** Les points `schema-resource` et `yang-library-rfc8040` sont ajoutés dans `rfc8040-completeness` ; l’inventaire et l’implémentation restent à faire. La feuille `yang-library-version` ne remplace ni la liste complète des modules ni la bibliothèque NMDA operational. |
| `metadata` | L’encodage des métadonnées RESTCONF et les interactions `default`/`origin`/`immutable` ne sont pas couverts comme un contrat unique. | RFC 8040 §5.3 ; RFC 7952 ; RFC 6243 §6 pour `default` ; RFC 8342 §7 pour `origin` ; RFC 10099 §§4–6 pour `immutable`. | **ÉCART DOCUMENTAIRE CORRIGÉ DANS LA ROADMAP.** Le point `metadata-encoding` est ajouté dans `rfc8040-completeness` : annotations par instance, héritage, top-level, encodages XML/JSON et capabilities, sans code d’encodage maison. Le contrat reste à implémenter et vérifier. |
| `netconf-coexistence` | La coexistence avec NETCONF et les capabilities conditionnelles ne sont pas auditées. | RFC 8040 §1.4 (writable-running/candidate, confirmed commit, startup, locks) ; RFC 6241 §§8.2–8.9 selon les capabilities réellement supportées. | **PÉRIMÈTRE ACTÉ.** Le propriétaire a choisi de ne pas ajouter d’endpoint NETCONF co-localisé. Les exigences conditionnelles de coexistence ne sont donc pas activées dans le profil actuel ; cette exclusion doit rester explicite si une cible exhaustive incluant NETCONF est revendiquée. L’atomicité sysrepo reste à vérifier séparément. |
| `with-origin` | Dans l’audit initial, `with-origin` était décrit comme accepté sur `/data` ou operational avec une règle d’omission trop générale. Au HEAD courant, seul operational est admis ; les datastores dérivés ne sont pas encore implémentés. L’héritage de l’origin et les cas limites restent à vérifier. | RFC 8527 §3.2.2 : uniquement operational ou datastores dérivés de operational, sinon 400 `invalid-value` ; RFC 8342 §5.3.4 et §7 pour origin et héritage. | **ÉCART.** La règle vise operational ou les datastores `/ds` dont l’identité de `<datastore>` dérive de operational ; elle ne s’applique pas à `/data` en soi. L’omission de l’annotation suit l’héritage du parent pour les configuration data nodes, avec origin spécifiée pour les top-level configuration data nodes ; ce n’est pas une égalité générale des valeurs. RFC 8527 §3.2.2 permet aussi l’omission pour un enfant dont l’origine correspond au parent. |
| `with-defaults` | La sémantique operational est dite « identique » au flux générique et le basic-mode est déduit de `wd_flags=0` ; les modes de requête ne sont pas tous couverts. | RFC 8527 §3.2 et §3.2.1 ; RFC 8040 §4.8.9 et §9.1.2 ; RFC 6243 §§2–4 et §6. | **INTERPRÉTATION + ÉCART DOCUMENTAIRE.** Distinguer les valeurs operational (`in use`) du basic-mode générique. Couvrir `report-all`, `trim`, `explicit`, `report-all-tagged`, les métadonnées `default` et les valeurs non supportées (400 `invalid-value`). RFC 8040 ne reporte pas le paramètre NETCONF `also-supported` ; ne pas le confondre avec le basic-mode. |
| `yang-library` | La feuille `yang-library-version` est traitée comme la découverte NMDA complète. | RFC 8527 §2 (révision ≥ 2019-01-04 et découverte via operational) ; RFC 8525 §3 (modules, datastores, schemas et `content-id`) ; RFC 8040 §3.3.3 (simple révision du module). | **ÉCART DOCUMENTAIRE.** Une feuille de révision ne prouve pas l’implémentation du YANG library NMDA. Ajouter la vérification du contenu operational, des datastores/schemas et de `content-id`, en lien avec `yang-library-rfc8040`. |
| `datastore-scope` | Dans l’audit initial, candidate/startup étaient dits « non définis » par RFC 8527 et intended était dit « non implémentable » sans distinguer la limite sysrepo ; `factory-reset` était écarté. | RFC 8527 §3.1 (gabarit générique et autres datastores MAY) ; RFC 8342 §§5.1–5.3 et §7 (identités) ; RFC 8808 §3 (factory-default et factory-reset optionnels). | **PÉRIMÈTRE ACTÉ + RÉSIDUS.** Le propriétaire a choisi de suivre tous les datastores gérés par sysrepo. Intended et les autres datastores RFC absents de sysrepo restent des limites backend à inventorier et à déclarer comme écarts si une cible exhaustive est revendiquée. Pour une ressource en lecture seule **par nature** (ex. intended), la modification suit RFC 8527 §3.2 : 405 `operation-not-supported` ; ne pas généraliser ce 405 à toute ressource en lecture seule. |
| `nacm-enforcement` | Le filtrage NACM est généralisé aux lectures, écritures et RPC avec « confiance pure » à sysrepo ; les contrôles globaux et la session de récupération ne sont pas couverts. | RFC 8341 §3.2.4 et §3.4.5 (omission silencieuse en lecture) ; §3.2.5 (`edit-config` create/update/delete), §3.4.4 (RPC entrants/exécution), §3.4.5 (nœuds de données/actions) ; §§3.3.3–3.3.5 et §§3.4.1–3.4.6. | **ÉCART + INTERPRÉTATION.** Ne pas assimiler filtrage de lecture et autorisation d’écriture. Vérifier sysrepo 5.5.2, les utilisateurs/groupes, `enable-nacm`, `read-default`, `write-default`, `exec-default`, `enable-external-groups`, les quatre types de règles et la session de récupération. Le code des tests conserve une assertion incorrecte `PUT operation→UPDATE` ; RFC 8341 §3.2.3 ne donne pas de mapping pour PUT operation (POST operation→execute). Le code des tests reste à corriger dans le point actif `test-quality`. |
| `notifications` | Au HEAD courant, le stream NETCONF SSE de base et les souscriptions sysrepo existent. Les abonnements dynamiques/configurés RFC 8639/8650, YANG-Push, replay/filtres et le filtrage NACM par abonné ne sont pas terminés. Le nombre de threads que sysrepo crée pour les souscriptions retenues n’a pas été mesuré. | RFC 8040 §6.1–§6.4 ; RFC 5277 §4 ; RFC 8639 §§2.1–2.9 et §7 ; RFC 8650 §§3–3.4 et §9. | **PROFIL ACTÉ + SSE PARTIEL.** Sont retenus : SSE RFC 8040, abonnements dynamiques/configurés RFC 8639/8650 et YANG-Push RFC 8641 ; l’ordre de livraison des profils reste à confirmer. Viser un thread si possible ; un worker sysrepo supplémentaire est permis, sans dépasser deux threads. `SR_SUBSCR_NO_THREAD` sur une souscription `oper get` ne peut pas servir un `sr_get_data()` synchrone : celui-ci attend le callback jusqu’au timeout si la boucle ne traite pas l’événement. Tester ce mode seulement pour des chemins qui ne nécessitent pas cette réponse synchrone. |
| `yang-push` | RFC 8641/YANG-Push et les abonnements aux datastores ne sont pas présents dans la roadmap, alors que RFC 8650 les intègre. | RFC 8641 §§3–5 (périodique/on-change, filtres, encodages, RPC et autorisation) ; RFC 8650 §3 et §3.3, appendice A. | **ÉCART DOCUMENTAIRE CORRIGÉ + TRAVAIL EN COURS.** Le point `yang-push-profile` est ajouté : inventorier la présence/support de `ietf-yang-push`, les modes périodique/on-change, dampening/change-type, filtres, replay, QoS/DSCP, encodages et NACM. Les choix sont clarifiés ; l’implémentation reste à faire. |
| `jwt-rfc9068` | Le code impose HMAC local et ne vérifie pas `aud`/`kid`. Les sous-keyrings provisionnés localement servent de liste d’issuers autorisés ; aucun nom de domaine ni issuer attendu externe n’est disponible sur l’équipement. | RFC 9068 §2.1 (RS256 parmi les algorithmes supportés ; asymétrique RECOMMENDED), §2.2 (`aud`, `iat`, `jti` requis ; `client_id` OPTIONAL), §4 (typ, iss exact, aud, signature, exp et `invalid_token`) ; RFC 6750 §3–§3.1 ; RFC 8725 §§3.8–3.9 (issuer/audience) et §3.11 (explicit typing). | **DÉROGATION ACTÉE + RÉSIDUS.** L’émetteur et RESTCONF sont deux services système du même équipement. La cible est que `iss` choisisse le sous-keyring provisionné et `kid` la clé `<ALG>:<kid>` ; **état actuel** : la sélection utilise `iss` + algorithme et ne lit pas `kid`. `aud=restconf` est l’identifiant logique du destinataire, pas un domaine. Le code ne vérifie pas encore `aud`/`kid`. RS256, `iat`, `jti`, sources de clés standard et options de chiffrement/authentification restent des écarts documentés ; `client_id` est OPTIONAL et son absence n’est pas un écart. |
| `bearer-methods` | Le challenge Bearer est implémenté dans le chemin auth-only (`src/router.c:1815-1847`). Le parseur n’accepte encore qu’un seul espace après `Bearer` (`src/auth.c:410-428`). | RFC 6750 §2.1 (en-tête `Authorization` MUST supporté), §2.2 (corps form-encoded MAY), §2.3 (query MAY mais SHOULD NOT), §3 et §3.1 (`WWW-Authenticate`, `invalid_token`). | **CONTRAT ACTÉ + CHALLENGE IMPLÉMENTÉ, PARSEUR À CORRIGER.** Sans token, 401 + `WWW-Authenticate: Bearer` sans `error`. Token présent mais invalide : `error="invalid_token"`, sans `error_description`. `/auth` relève du service émetteur et documente séparément le refresh OAuth (RFC 6749 §6 ; RFC 7009 pour révocation). Seule la méthode `Authorization: Bearer` est retenue ; form-body/query sont exclus explicitement. |
| `immutability` | RFC 10099 est résumé comme un simple drapeau `immutable`, avec la possibilité d’être exclu ; le datastore `system` de RFC 10016 n’est pas traité. | RFC 10099 §3 (datastores `system`, `intended`, `operational` et `unknown-element` pour datastore invalide), §4.1, §4.2.2 (paramètre sans valeur, 400 `invalid-value` pour valeur inattendue), §§5–8 (nœuds, héritage, NACM), §10.3 ; RFC 10016. | **RÉSIDU BACKEND ACTÉ.** Selon le propriétaire, RFC 10099/10016 ne sont pas supportés par le sysrepo actuel et ne sont pas implémentables. Ils restent un résidu explicite à contrôler à chaque nouvelle version de sysrepo. Ne pas annoncer la capability sans implémentation ; cette exclusion ne rend pas la cible exhaustive conforme. |
| `uri-xpath` | Dans l’audit initial, la conversion URI RESTCONF → XPath libyang était absente de la roadmap. Au HEAD courant, elle existe (`src/store.c`) mais `%00`, les listes longues et la normalisation restent des cas limites ouverts. | RFC 8040 §3.5.3, §3.5.3.1 et §4 ; errata EID 5255 et EID 7866 ; RFC 8342 §6.1 pour les contextes XPath NMDA ; RFC 8341 §3.2.3 et §3.4.5. | **ÉCART DOCUMENTAIRE / ARCHITECTURAL.** Le point `uri-xpath` est présent dans `rfc8040-audit` ; ses étapes restent à implémenter : décodage, `=` et clés multiples, virgules percent-encodées, valeurs canoniques, leaf-list, listes sans clé, contextes operational et erreurs. Ne pas passer le chemin percent-décodé directement à sysrepo en le présentant comme conforme. |
| `yang-references` | La table architecture attribue XML à RFC 7952 et les annotations YANG à RFC 7953 dans d’anciennes formulations. | RFC 7950 (YANG 1.1 et règles XML associées), RFC 7951 (JSON), RFC 7952 (Définition et usage des métadonnées YANG) ; RFC 7953 est « Calendar Availability ». | **ÉCART DOCUMENTAIRE.** Conserver les corrections déjà appliquées ; ne citer RFC 7953 pour rien dans ce projet. `origin` relève de RFC 8342 §7 avec le framework RFC 7952. |
| `doc-state` | Les textes précédents affirmaient qu’un worker sysrepo était démarré automatiquement par les attaches operational change/get ou RPC, sans mesure ni souscription de notifications dans les sources du serveur. | Les constats de thread sont des incohérences documentaires, pas des exigences RFC. | **ÉTAT COURANT à reconsidérer.** Il n’existe pas de `sysrepo_worker.{c,h}` dans le projet, mais la souscription RUNNING utilise une API threadée (`src/store.c:1078-1089`) et les notifications utilisent `SR_SUBSCR_NO_THREAD` (`src/store.c:1229-1234`). Le nombre réel de threads reste à mesurer. La réponse too-big est 400 ; la requête too-big est 413. |

## Précisions normatives à reprendre dans les points de roadmap

- **RFC 8040 §5.2 :** sans `Accept`, avec un corps de requête, le format d’input
  SHOULD être utilisé ou le serveur MAY choisir ; seule l’absence d’input renvoie
  à la préférence serveur. La formulation « défaut = préférence serveur » est trop
  générale.
- **RFC 8040 §§3.6.1–3.6.2 :** corps RPC/action MUST si un enfant input/output
  est mandatory, MAY sinon, et MUST NOT sans input. §4.8.6 impose 400 si `point`
  est présent sans `insert=before ou after` ; §4.6.1 interdit de supprimer un enfant
  en plain patch.
- **RFC 8040 §7.1/§8 :** les champs optionnels `error-app-tag` et `error-info`
  font partie du contrat, en plus de `error-type`, `error-tag`, `error-path` et
  `error-message`.
- **RFC 8040 §§6.3.1 et 6.4 :** stream NETCONF SHOULD, streams additionnels et
  filtres/replay MAY ; `retry` MAY, `event`/`id` SHOULD NOT, et
  `Last-Event-ID` conditionnel à l’envoi de `id`.
- **Capabilities replay :** §9.1.1/§11.4 définissent `replay:1.0`, alors que
  l’Appendix B.1.3 montre `start-time:1.0` et `stop-time:1.0`. Signaler
  l’ambiguïté du texte RFC ; ne pas créer des capabilities autonomes sur cette
  seule base.
- **Monitoring `/ds` :** le chemin illustré est sous `/data` (§6.2/Appendix
  B.1.3). Toute équivalence `/ds/...` doit citer RFC 8527 §3.2 et rester une
  interprétation à vérifier, pas une conséquence de §9.1 seul.
- **RFC 8040 §12 :** une opération « not properly authorized » doit produire
  401 MUST, tandis que §§4.3–4.7 prévoient 403 SHOULD ou 404 MAY selon la
  méthode ; cette tension doit être tranchée. §12 recommande aussi de ne pas
  supporter le 0-RTT et demande de limiter la consommation de ressources des
  POST/PUT/PATCH.
- **RFC 8342 §5.3.4/§7 :** `origin` concerne les configuration data nodes hors
  non-presence containers ; `default` seulement sans autre source, `unknown`
  recommandé si la source est incertaine, et origin spécifiée pour les top-level
  configuration data nodes.
- **RFC 8639/8650 :** les abonnements configurés sont optionnels via la feature
  `configured` (§1.3/§2.5), avec un cycle de vie distinct et sans mélange avec
  les opérations dynamiques sur une même subscription. La découverte RFC 8650
  §3.2 utilise les streams d’`ietf-subscribed-notifications` ; les streams de
  monitoring ne sont pas obligatoires.
- **RFC 9068 §§2.1/3/4 :** `at+jwt` ou `application/at+jwt` sont acceptés en
  validation, `at+jwt` est recommandé à l’émetteur et l’exemple utilise
  `at+JWT` ; la casse est une interprétation à documenter. Une petite leeway
  `exp` est autorisée, et les sources issuer/clés peuvent être AS Metadata
  (SHOULD), OpenID Connect discovery (MAY) ou un keyring local explicite.

## Couverture exhaustive des options par profil

Cette table est le contrôle de complétude de la roadmap. « Bloqué » signifie que l’option ou son implémentation reste ouverte ; les périmètres et dérogations actés sont indiqués explicitement et ne sont pas des exclusions silencieuses.

| RFC / profil | Options et contrats à couvrir | Point(s) de roadmap et état |
|---|---|---|
| RFC 8040 §§2.2–2.5 | HTTPS/X.509, validation du certificat, identité serveur, certificat client SHOULD et authentification HTTP MAY | `transport-profile` — **in_progress (proxy TLS acté)** |
| RFC 8040 §3.7 | Récupération des modules YANG et leaf `schema` si supporté | `schema-resource` — **todo** |
| RFC 8040 §§3.8, 6 et 9.2 | Event stream resource, stream NETCONF, streams additionnels, SSE, filtres, replay, encodages/compression | `notification-profile`, `notification-sse-contract` — **in_progress/todo** |
| RFC 8040 §5.3 et RFC 7952 | Métadonnées XML/JSON, `default`, `origin`, `immutable`, héritage et capabilities | `metadata-encoding`, `with-origin-defaults` — **todo/in_progress** |
| RFC 8040 §4.8 et RFC 8527 §3.2 | `content`, `depth`, `fields`, `filter`, `insert`, `point`, `start-time`, `stop-time`, `with-defaults`, `with-origin`, `with-immutability` | `query-matrix`, `edit-target-cardinality`, `with-origin-defaults`, `immutability-profile` — **todo/in_progress/bloqué** |
| RFC 8040 §7 + EID 7311 | Tous les error-tag, `missing-element`, too-big requête/réponse et erreurs RPC/action | `error-contract` — **todo** |
| RFC 8040 §§9–10 et RFC 8525 | Module monitoring, toutes les capabilities, modules-state complet, bibliothèque NMDA et `content-id` | `monitoring-capabilities`, `yang-library-rfc8040`, `yang-library-nmda` — **todo** |
| RFC 8040 §1.4 et RFC 6241 §8 | Coexistence NETCONF, writable-running/candidate/startup, confirmed commit, locks et capabilities conditionnelles | `netconf-coexistence` — **done (périmètre sans endpoint NETCONF acté)** |
| RFC 8527/RFC 8342/RFC 8808 | Périmètre acté : tous les datastores gérés par sysrepo ; résidus explicites pour intended/system et autres datastores RFC non gérés, dont factory-default/factory-reset | `datastore-profile`, `datastore-inventory`, `operation-uri` — **in_progress/in_progress/todo** |
| RFC 8341 §§3.2–3.4 | Mapping des datastores, CRUDX, defaults globaux, groupes externes, règles module/protocol/data/notification, recovery session et notifications | `nacm-enforcement`, `filtered-reads`, `filtered-notifications` — **in_progress/in_progress/bloqué** |
| RFC 8639/RFC 8650/RFC 8641 | Abonnements dynamiques et configurés, YANG-Push périodique/on-change, replay, filtres, QoS, encodages et état des subscriptions | `notification-profile`, `yang-push-profile` — **in_progress** |
| RFC 8640 | Binding NETCONF des abonnements, distinct du binding RESTCONF | `netconf-binding-scope` — **done, hors périmètre acté** |
| RFC 9068/RFC 6750/RFC 8725 | RS256, `iat`/`jti` (`client_id` OPTIONAL), confiance locale de l’issuer, audience `restconf`, typ/casse, signature/exp, chiffrement et claims d’authentification le cas échéant, Bearer et challenges | `jwt-rfc9068`, `bearer-methods`, `transport-profile` — **in_progress/in_progress/in_progress** |
| RFC 10099/RFC 10016 | `immutable`, `with-immutability`, datastores `system`/`intended`/`operational`, héritage et NACM | `immutability-profile`, `datastore-profile` — **bloqué/in_progress** |
| RFC 9110/RFC 6241 | Préconditions HTTP, error-option et rollback-on-error selon les capabilities supportées | `conditional-metadata`, `validator-datastore-contract`, `netconf-coexistence` — **todo/todo/done (périmètre acté)** |

## Arbitrages actés et résidus

Les arbitrages interactifs du 2026-12-18 sont actés :

1. **Transport :** proxy TLS comme frontière du service, h2c interne non exposé directement ; le contrat de certificats, d’identité client et d’authentification reste à vérifier.
2. **JWT local :** HMAC symétrique et user keyring partagé entre les deux containers sont conservés. `aud=restconf` est obligatoire (décision 2026-12-27), ainsi que `kid` dans l’en-tête et une clé décrite `<ALG>:<kid>`. Clé renouvelée toutes les 5 minutes, expiration keyring à 10 minutes ; la même clé sert au site statique et à RESTCONF. Le contrôle `aud` et la sélection `kid` ne sont pas encore implémentés. Sans token, challenge sans erreur ; token invalide, `error="invalid_token"`. `/auth` appartient à l’émetteur ; form-body/query sont exclus explicitement.
3. **Datastores :** suivi de tous les datastores gérés par sysrepo ; intended, system et les autres datastores RFC absents de sysrepo restent des résidus à inventorier.
4. **Notifications :** profils RESTCONF complets retenus ; aucun endpoint NETCONF co-localisé, donc RFC 8640 est hors périmètre explicite.
5. **Threads :** viser un thread si possible avec oper push sysrepo ; un worker sysrepo supplémentaire à la souscription est autorisé, sans dépasser deux threads. `SR_SUBSCR_NO_THREAD` sur `oper get` peut bloquer un `sr_get_data()` synchrone jusqu’au timeout si la boucle n’exécute pas le callback ; ce mode ne peut donc pas servir ce chemin synchrone.
6. **NETCONF et erreurs :** pas d’endpoint co-localisé ; atomicité sysrepo à vérifier. La matrice d’erreurs et de validateurs RFC est retenue.

Ces décisions ne closent pas les implémentations restantes. Elles interdisent seulement de présenter les choix locaux comme une conformité RFC exhaustive.

## Roadmap associée

Les étapes intermédiaires, les slugs stables et les blocs d’export pour un agent codeur sont dans :

- groupe `security-remediation` pour les chantiers P0 de sécurité, mémoire et deployment ;
- groupe `data-integrity` pour l’intégrité des données et les contrats P1 ;
- groupe `test-strategy` pour la pyramide de tests et les gates ;
- groupe `protocol-residuals` pour les notifications, le monitoring et les contrats résiduels ;
- groupe `rfc8040-audit`, `rfc-profiles-audit` et `rfc8040-completeness` pour les audits RFC ;
- groupe `notification-actions` pour les tâches simples de notifications ;
- groupe `profile-actions` pour les tâches simples NMDA, NACM, JWT et Bearer ;
- groupe `documentation-reconciliation` pour l’état courant versus historique ;
- groupe `self-audit` pour le protocole d’auto-audit des agents.

Ces groupes sont des ajouts d’audit. Ils n’autorisent pas une modification de code ou de tests dans la présente passe. Les points `blocked` restent des implémentations ou résidus ouverts ; les périmètres et dérogations actés sont listés dans « Arbitrages actés et résidus » et ne sont pas des exclusions silencieuses.

## Errata et renvois à conserver

- **RFC 8040 EID 5255** (§3.5.3) : dans un identificateur de liste à clés multiples, le `=` après le nom de la liste doit être explicité.
- **RFC 8040 EID 6277** (§4.8.5) : le défaut `insert=last` ne s’applique pas de la même façon à un PUT qui remplace une entrée existante ; celle-ci conserve sa position sauf `insert` explicite.
- **RFC 8040 EID 7311** (§7) : ajouter `missing-element` → 400 à la table error-tag/status.
- **RFC 8040 EID 7866** (§3.5.3 et §5.1) : les renvois de percent-encoding au RFC 3986 doivent inclure §§2.1, 2.2 et 2.5.
- Le texte RFC 8040 utilise §9.3 pour le module YANG de monitoring qui contient le leaf-list `capability`, tandis que les obligations d’annonce sont décrites en §9.1, §9.1.1 et §9.1.2. Conserver la distinction entre définition du module et exigences de capability ; ne pas réécrire ces renvois sans note d’errata. La [page d’errata vérifiés](https://www.rfc-editor.org/rfc/inline-errata/rfc8040.html) a été consultée pour cet audit.
- **RFC 8725 §§3.8–3.11 :** §3.8 traite issuer/subject, §3.9 audience et §3.11 l’explicit typing (`typ`). Ne pas attribuer `crit` à §3.11 ; les références du profil JWT distinguent ces sections.
- **RFC 8040 §5.5 :** le texte impose `Cache-Control` dans **chaque réponse** (« every response »), pas uniquement sur GET/HEAD.
- **RFC 8342 §§5.1.1–5.1.2 :** startup est défini en §5.1.1 et candidate en §5.1.2 ; ces renvois doivent être conservés.
- **RFC 8650 EID 6367** : les exemples d’input RPC doivent suivre RFC 8040 §3.6.1 ; **EID 6379** corrige une légende GET dans l’exemple d’abonnement. Ces errata sont à relire dans `notification-profile`/`yang-push-profile`.

## Références RFC Editor

- [RFC 8040 — RESTCONF Protocol](https://www.rfc-editor.org/rfc/rfc8040.txt)
- [RFC 8527 — RESTCONF Extensions to Support the Network Management Datastore Architecture](https://www.rfc-editor.org/rfc/rfc8527.txt)
- [RFC 8342 — Network Management Datastore Architecture](https://www.rfc-editor.org/rfc/rfc8342.txt)
- [RFC 8525 — YANG Library](https://www.rfc-editor.org/rfc/rfc8525.txt)
- [RFC 8341 — Network Configuration Access Control Model](https://www.rfc-editor.org/rfc/rfc8341.txt)
- [RFC 8650 — Dynamic Subscription to YANG Events and Datastores over RESTCONF](https://www.rfc-editor.org/rfc/rfc8650.txt)
- [RFC 8639 — Subscription to YANG Notifications](https://www.rfc-editor.org/rfc/rfc8639.txt)
- [RFC 8641 — Subscription to YANG Notifications for Datastore Updates](https://www.rfc-editor.org/rfc/rfc8641.txt)
- [RFC 8640 — Dynamic Subscription to YANG Events and Datastores over NETCONF](https://www.rfc-editor.org/rfc/rfc8640.txt)
- [RFC 8808 — A YANG Data Model for Factory Default Settings](https://www.rfc-editor.org/rfc/rfc8808.txt)
- [RFC 10099 — YANG Metadata Annotation for the Immutable Flag](https://www.rfc-editor.org/rfc/rfc10099.txt)
- [RFC 10016 — System-Defined Configuration](https://www.rfc-editor.org/rfc/rfc10016.txt)
- [RFC 9068 — JSON Web Token (JWT) Profile for OAuth 2.0 Access Tokens](https://www.rfc-editor.org/rfc/rfc9068.txt)
- [RFC 8725 — JSON Web Token Best Current Practices](https://www.rfc-editor.org/rfc/rfc8725.txt)
- [RFC 6750 — OAuth 2.0 Authorization Framework: Bearer Token Usage](https://www.rfc-editor.org/rfc/rfc6750.txt)
- [RFC 9110 — HTTP Semantics](https://www.rfc-editor.org/rfc/rfc9110.txt)
- [RFC 6241 — Network Configuration Protocol](https://www.rfc-editor.org/rfc/rfc6241.txt)
- [RFC 6243 — With-defaults Capability for NETCONF](https://www.rfc-editor.org/rfc/rfc6243.txt)
- [RFC 7950 — The YANG 1.1 Data Modeling Language](https://www.rfc-editor.org/rfc/rfc7950.txt)
- [RFC 7951 — JSON Encoding of Data Modeled with YANG](https://www.rfc-editor.org/rfc/rfc7951.txt)
- [RFC 7952 — Defining and Using Metadata with YANG](https://www.rfc-editor.org/rfc/rfc7952.txt)
- [RFC 5277 — Network Configuration Protocol (NETCONF) Event Notifications](https://www.rfc-editor.org/rfc/rfc5277.txt)
- [RFC 6415 — Web Host Metadata](https://www.rfc-editor.org/rfc/rfc6415.txt)
