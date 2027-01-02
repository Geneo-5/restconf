# rfc-profiles-audit — Audit NMDA, NACM et profils associés

**Status:** active

**Created:** 2026-12-18

**Archived:** —

Ce groupe regroupe les suites de l’audit `doc/rfc-audit.md` pour RFC 8527, RFC 8342, RFC 8525, RFC 8341, RFC 8639/8650/8641, RFC 8640, RFC 9068, RFC 6750 et RFC 10099/10016. La cible initiale demandait **toutes les options** ; les arbitrages interactifs du 2026-12-18 sont des périmètres ou dérogations explicites, et une option non implémentée reste bloquée ou ouverte, jamais omise silencieusement. Il est documentaire : aucune modification de code ou de test n’est demandée dans la passe courante. Les slugs archivés cités sont historiques ; les enfants actifs comme `test-quality` et `defaults-origin-metadata` portent les travaux ouverts.

## Items

### datastore-profile — Profil des datastores exposés
**Status:** in_progress

**Complexity:** complex

**Export:** oui

**Décision propriétaire du 2026-12-18 :** le périmètre est **tous les datastores
gérés par sysrepo**. Intended est absent de l’énum sysrepo relue : c’est une
limite backend à documenter. Les datastores définis par les RFC mais non gérés
par sysrepo (`intended`, `system`, etc.) restent des résidus explicitement
non couverts si une cible exhaustive est revendiquée.

RFC 8527 §3.1 définit le gabarit `{+restconf}/ds/<datastore>` avec identityref namespace-qualified, rend operational obligatoire et autorise d’autres ressources de datastore. Il ne faut pas écrire que candidate/startup sont catégoriquement « non définis » par le RFC. RFC 8342 §§5.1–5.3 décrivent les datastores et §7 définit leurs identités YANG ; RFC 8808 §3 définit factory-default/factory-reset comme options et §4 définit l’identité `factory-default`. RFC 8527 §3.2 exclut les datastores de configuration dynamiques des opérations génériques et demande une revue propre. RFC 10016 introduit le datastore `system`, utilisé par RFC 10099 §3. La cible initiale les incluait ; le périmètre acté est celui des datastores sysrepo, et les options non gérées — y compris `factory-reset` et `system` lorsqu’elles sont absentes — restent des résidus explicites.

Étapes intermédiaires :

1. Inventorier les datastores réellement disponibles dans sysrepo et leurs identités YANG.
2. Inventorier et couvrir operational, running, candidate, startup, datastores dynamiques et factory-default/factory-reset effectivement gérés par sysrepo ; documenter intended/system et les autres datastores RFC non gérés comme résidus de la cible exhaustive.
3. Documenter la correspondance backend `/data` ↔ operational comme choix d’implémentation à valider, pas comme une équivalence implicite des RFC.
4. Pour un datastore en lecture seule **par nature** (ex. intended), prévoir 405 `operation-not-supported` sur modification (RFC 8527 §3.2), sans généraliser à toute ressource read-only ; revoir séparément les datastores dynamiques exclus de §3.2.
5. Inventorier le datastore `system` et sa dépendance RFC 10016, ainsi que l’inclusion de tous les datastores supportés dans la YANG library.

Références : RFC 8527 §§2, 3.1 et 3.2 ; RFC 8342 §§5.1–5.3, 6.2 et 7 ; RFC 8808 §§3–4 ; RFC 10016 ; RFC 8525 §3.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Aucun build, test, sanitizer, fuzz ou
packaging n’a été exécuté ; ne pas revendiquer de gate vert.
Tu es un architecte NMDA/RESTCONF. Audit en lecture seule, sans modifier de fichier. Le propriétaire a acté que le périmètre est tous les datastores gérés par sysrepo. Le projet veut exposer des ressources /ds/<datastore> avec sysrepo. Lis RFC 8527 §§2/3.1/3.2, RFC 8342 §§5.1–5.3/6.2/7, RFC 8808 §§3–4, RFC 10016 et RFC 8525 §3. Inventorie les datastores sysrepo et leurs identités, traite les datastores dynamiques exclus de §3.2 et documente la correspondance /data avec operational. Sépare clairement le périmètre sysrepo acté des résidus RFC (intended/system notamment) et des limites backend ; ne déduis pas qu’un datastore en lecture seule par nature peut être modifié.
Question : quels datastores et méthodes sont réellement exposés ? Livrable : matrice datastore → identité → méthode → résidu backend, avec preuves et tests à faire.
```


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | datastore-profile (RFC 8527 §3.1/§3.2 + RFC 8342 §5) : quels datastores exposer — operational MUST, running/candidate/startup MAY, factory-default — et comment documenter intended/system comme résidus ? | (Agent 2026-12-27) Exposer operational (MUST), running, candidate, startup (RFC 8527 §3.1), factory-default (RFC 8808 §3, 405 en écriture). `intended` et `system` (RFC 10016) : résidus backend à inventorier ; le 404 et leur absence de la YANG library doivent être confirmés, sans assertion statique. |

### with-origin-defaults — with-origin et with-defaults
**Status:** in_progress

**Complexity:** complex

**Export:** non

RFC 8527 §3.2.2 limite `with-origin` à `{+restconf}/ds/ietf-datastores:operational` ou aux datastores dont l’identité de `<datastore>` dans `/ds/<datastore>` dérive de operational ; la règle ne s’applique pas à `/data` en soi. RFC 8342 §5.3.4 et §7 définissent `origin` pour les configuration data nodes, hors non-presence containers : héritage depuis le parent, origin spécifiée pour les top-level configuration data nodes, `default` seulement sans autre source et repli `unknown` recommandé si la source est incertaine. RFC 8527 §3.2.1 donne une sémantique operational spécifique pour `with-defaults`, différente du basic-mode générique de RFC 8040 §4.8.9 ; le RFC permet de ne pas supporter toutes les valeurs, ce que la cible exhaustive doit traiter explicitement.

Étapes intermédiaires :

1. Corriger la matrice de validité de `with-origin` dans le point actif
   `defaults-origin-metadata` tant que le comportement n’est pas vérifié.
2. Séparer la matrice `with-defaults` pour `/data` et pour operational, avec `report-all`, `trim`, `explicit`, `report-all-tagged`, les valeurs non supportées et la distinction avec `also-supported` NETCONF.
3. Vérifier le mapping libyang, les valeurs supportées, les métadonnées `default` XML/JSON (§5.3–§5.3.2) et les capabilities avant de conserver les statuts `done`.
4. Documenter le basic-mode choisi et son URI RFC 8040 §9.1.2, ainsi que l’héritage `origin` et les cas `default`/`unknown`.

Références : RFC 8527 §§3.2–3.2.2 ; RFC 8342 §5.3.4 et §7 ; RFC 8040 §§3.5.4, 4.8.9, 5.3–5.3.2 et 9.1.2 ; RFC 6243 §§2–4 et §6.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | with-origin-defaults (RFC 8527 §3.2.1/§3.2.2 + RFC 8342 §5.3.4) : quelle matrice retenir — /data vs operational, report-all/trim/explicit/report-all-tagged, origin top-level requis ? | (Agent 2026-12-27) `/data` : basic-mode `explicit` et `with-defaults` selon RFC 8040 §4.8.9 (§9.1.2). operational : RFC 8527 §3.2.1. `with-origin` : état actuel operational seulement ; cible RFC operational + datastores dérivés de operational, sinon 400 (§3.2.2) ; origin requis en top-level, hérité ensuite (RFC 8342 §5.3.4). |

### yang-library-nmda — YANG library NMDA
**Status:** todo

**Complexity:** complex

**Export:** non

La feuille `yang-library-version` de RFC 8040 §3.3.3 indique seulement la révision du module. RFC 8527 §2 impose au moins la révision 2019-01-04 de `ietf-yang-library` et la découverte des datastores/modules via operational. RFC 8525 §3 définit les modulesets, datastore schemas et `content-id`. RFC 8040 §10/§10.1 impose en outre d’identifier tous les modules et submodules utilisés ; la récupération des schemas est traitée dans `schema-resource`.

Étapes intermédiaires :

1. Vérifier la révision du module implémenté et l’inventaire complet des modules/submodules de RFC 8040 §10.
2. Vérifier la présence et le contenu de `/yang-library` dans operational, y compris datastores et schemas, et relier `schema-resource`.
3. Vérifier la mise à jour de `content-id` lors d’un changement de library.
4. Ne pas marquer la découverte NMDA done sur la seule présence de la feuille de version.

Références : RFC 8527 §2 ; RFC 8525 §§1 et 3 ; RFC 8040 §§3.3.3, 3.7, 10 et 10.1.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | yang-library-nmda (RFC 8527 §2 + RFC 8525 §3 + RFC 8040 §10) : quelle découverte retenir — révision 2019-01-04, liste complète modules/submodules, content-id ? | (Agent 2026-12-27) Oui : `ietf-yang-library` ≥ 2019-01-04 dans operational (RFC 8527 §2), modules, submodules, datastores, schemas (RFC 8525 §3) ; `content-id` doit changer avec le contenu. S'appuyer sur les données publiées par sysrepo. |

### nacm-enforcement — Application NACM et mapping identité
**Status:** in_progress

**Complexity:** complex

**Export:** oui

**Décision interactive du 2026-12-18 :** le JWT fournit l’identité `sub` à la
session sysrepo. Sysrepo assure le backend NACM et libyang le traitement des
données YANG, sans mapping de rôles maison. La vérification des contrôles
globaux, des règles et de la recovery session reste un contrôle d’implémentation,
pas une ambiguïté de périmètre.

**Découpage :** `nacm-read-write` et `nacm-globals-recovery` portent les tâches
simples correspondantes.

RFC 8341 §3.2.4 et §3.4.5 prévoient l’omission silencieuse des données non lisibles ; §3.2.5 couvre les écritures `edit-config`, §3.4.4 les RPC entrants/exécution et §3.4.5 les nœuds de données/actions, avec la gestion `access-denied` en §3.4.3. Le « filtrage » ne doit donc pas être généralisé aux écritures/RPC. Pour les nouveaux datastores, §3.2.1 permet un mapping CRUDX spécifique ou réduit, voire l’absence de NACM selon leur spécification. Le mapping `sub` JWT → utilisateur sysrepo est un choix local du propriétaire, pas un mapping défini par RFC 8341 ; les utilisateurs/groupes et les règles sont définis en §3.3.1–§3.3.5. Les cinq contrôles globaux (§3.3.4.1–§3.3.4.5), la session de récupération (§3.3.3) et la règle de premier démarrage sans configuration — aucune écriture hors recovery session (§3.4.1) — doivent être vérifiés.

Étapes intermédiaires :

1. Vérifier dans sysrepo 5.5.2 quel chemin applique réellement les contrôles de lecture, d’édition et d’exécution, et le mapping CRUDX de chaque nouveau datastore (§3.2.1).
2. Séparer les exigences de rejet d’écriture (`edit-config` §3.2.5), d’exécution RPC (§3.4.4) et de nœuds de données/actions (§3.4.5) des omissions de lecture.
3. Documenter la résolution utilisateur/groupes, les cinq contrôles globaux, les quatre types de règles, les defaults initiaux et la session de récupération, y compris l’interdiction d’écrire au premier démarrage sans configuration hors recovery session.
4. Reporter le filtre de notifications aux profils couverts par `notification-profile` (SSE, dynamiques et configurés), avec l’exception de RFC 8341 §3.4.6 et RFC 8639 §2.1/§2.7.
5. Signaler par le slug actif `test-quality` la description erronée du mapping : RFC 8341 §3.2.3 donne PUT data→create+update et PUT datastore→update ; PUT operation n’a pas de mapping (POST operation→execute). Le code source des tests n’est pas modifié dans cette passe ; leur roadmap précise maintenant l’assertion à corriger.

Références : RFC 8341 §§3.2.1–3.2.5, 3.3.1–3.3.5, 3.4.1–3.4.6 ; RFC 8639 §§2.1 et 2.7.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Aucun build, test, sanitizer, fuzz ou
packaging n’a été exécuté ; ne pas revendiquer de gate vert.
Tu es un expert NACM/RFC 8341 et sysrepo. Audit en lecture seule, sans modifier de code. Le propriétaire a acté que le JWT fournit `sub` à la session sysrepo, que sysrepo assure le backend NACM et que libyang traite les données YANG, sans mapping de rôles maison. Lis RFC 8341 §§3.2.1–3.2.5, 3.3.1–3.3.5 et 3.4.1–3.4.6. Vérifie quels contrôles de sysrepo 5.5.2 restent nécessaires pour lectures, éditions `edit-config`, RPC et nœuds/actions, le mapping CRUDX des nouveaux datastores, les cinq contrôles globaux, les quatre types de règles et la recovery session/premier démarrage. Ne confonds pas omission de lecture, rejet d’écriture et exécution RPC et ne présente pas la délégation comme une preuve de conformité.
Question : quels contrôles sysrepo restent à vérifier ? Livrable : matrice lecture/édition/RPC/action/recovery avec utilisateurs non recovery et références sysrepo.
```


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | nacm-enforcement (RFC 8341 §§3.2.1–3.2.5/§3.3/§3.4) : quels contrôles vérifier dans sysrepo — lectures omises, écritures rejetées, RPC exécutées, contrôles globaux, recovery session ? | (Agent 2026-12-27) Chemins déjà audités en source (voir apply-in-flux). Reste des tests négatifs : lecture omise (RFC 8341 §3.2.4), `edit-config` `access-denied` (§3.2.5), RPC (§3.4.4), action (§3.4.5), contrôles globaux (§3.3.4), recovery (§3.3.3), démarrage sans configuration (§3.4.1). |

### jwt-rfc9068 — Cohérence du profil JWT avec RFC 9068
**Status:** in_progress
**Complexity:** complex

**Export:** non

**Décisions propriétaire des 2026-12-18 et 2026-12-27 :** le profil local HMAC symétrique avec user keyring partagé entre les services d’authentification et RESTCONF du même équipement est conservé. Il s’agit d’une dérogation explicite à RFC 9068, pas d’une cible conforme. `aud=restconf` est obligatoire (401 si absent ou différent) et désigne le service destinataire, pas un domaine. `kid` est dans l’en-tête et la clé est décrite `<ALG>:<kid>`. Une clé par équipement tourne toutes les 5 minutes et expire après 10 minutes ; la même clé sert au site statique et à RESTCONF. Le code courant ne vérifie pas encore `aud` ou `kid`. L’équipement n’a pas de nom de domaine connu à épingler : les sous-keyrings provisionnés sont la liste locale d’issuers autorisés ; `iss` choisit le sous-keyring et la clé correspondante doit vérifier la signature. Aucun second issuer attendu/configuré n’est requis.

RFC 9068 §2.1 exige RS256 parmi les algorithmes supportés pour un serveur conforme (l’asymétrique est RECOMMENDED, pas imposé à chaque token) ; §2.2 requiert `aud`, `iat` et `jti` ; `client_id` est OPTIONAL ; §4 exige `typ` `at+jwt` ou `application/at+jwt`, l’issuer attendu exact, l’audience validée, la signature, `exp` et la gestion `invalid_token` via RFC 6750 §3–§3.1. Une petite leeway `exp` est autorisée, donc la tolérance zéro actuelle est un choix strict du propriétaire. La comparaison insensible à la casse du `typ` est une interprétation à documenter. RFC 9068 §4 prévoit aussi AS Metadata (SHOULD) ou OpenID Connect discovery (MAY), le chiffrement le cas échéant et les claims d’authentification.

**Découpage :** `jwt-rfc9068-inventory` et `jwt-keyring-issuer` portent les tâches
simples correspondantes.

Étapes intermédiaires :

1. Conserver la dérogation HMAC/keyring local actée et la marquer comme non-conformité résiduelle à la cible exhaustive ; ne pas la présenter comme une alternative conforme.
2. Inventorier les écarts RFC 9068 : RS256 non supporté, `iat`/`jti` absents (`client_id` est OPTIONAL), contrôle `aud=restconf` décidé mais pas encore implémenté, `typ`/casse, signature, `exp` et leeway.
3. Documenter que la sélection actuelle par `iss` + algorithme ne lit pas `kid` ;
   la cible est `iss` + `<ALG>:<kid>`. La signature doit valider avec la clé du
   sous-keyring provisionné pour cet issuer. Le provisionnement local constitue la liste d’issuers autorisés sur l’équipement ; il n’y a pas d’issuer attendu DNS distinct. Le user keyring local partagé n’équivaut pas à AS Metadata/OpenID Connect discovery. Couvrir chiffrement et claims d’authentification dans l’inventaire des options non couvertes.
4. Documenter `WWW-Authenticate` et `invalid_token` via RFC 6750 §3–§3.1, et relier les méthodes Bearer à `bearer-methods`.
5. Ne pas changer le code dans cette passe ; toute évolution du profil exige une nouvelle décision du propriétaire.

Références : RFC 9068 §§2.1–2.2, 3 et 4 ; RFC 6750 §§1, 2.1–2.3 et 3–3.1 ; RFC 8725 §§3.8–3.9 (issuer/audience) et §3.11 (explicit typing).

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | jwt-rfc9068 (RFC 9068 §§2.1–2.2/§4) : quels résidus inventorier — RS256, claims requis, typ casse, leeway, sources issuer/clés — et comment documenter la dérogation ? | (Agent 2026-12-27) Résidus : RS256 (RFC 9068 §2.1), `aud`, `client_id`, `iat`, `jti` (§2.2), issuer attendu et `aud` non validés, sources de clés (§4). Casse de `typ` et leeway 0 : choix locaux. Dérogation : tableau déjà présent dans `doc/jwt-profile.md`. Recommandation : valider `iss` attendu et `aud` (RFC 8725 §3.8, §3.9), sous réserve de décision du propriétaire. (2026-12-27, propriétaire) `aud=restconf` obligatoire, 401 sinon ; le contrôle est à implémenter et documenter. La décision sur `iss` est mise à jour par la clarification propriétaire ci-dessous. |
| 2026-12-27 | Roadmap | Faut-il vérifier `iss` contre une valeur attendue après la sélection du sous-keyring et la vérification de signature ? | (Propriétaire) Non. Il n’existe pas de nom de domaine d’équipement à épingler ; l’émetteur et RESTCONF sont deux services système du même équipement. Les sous-keyrings provisionnés font office de liste locale d’issuers autorisés ; `iss` choisit le sous-keyring, puis sa clé vérifie la signature. `aud=restconf` reste l’identifiant logique du destinataire, pas un domaine. |

### immutability-profile — RFC 10099 et with-immutability
**Status:** blocked

**Complexity:** complex

**Export:** oui

**Décision interactive du 2026-12-18 :** RFC 10099/10016 ne sont pas
implémentables avec le sysrepo actuel, selon le propriétaire, car ces
fonctionnalités ne sont pas supportées. Elles restent un résidu backend
explicite. Un contrôle de support doit être refait à chaque nouvelle version de
sysrepo ; aucune capability ne doit être annoncée sans implémentation.

**Découpage :** `immutability-backend-control` et `immutability-rfc-checklist`
portent les tâches simples correspondantes.

RFC 10099 ne se limite pas à un drapeau : §3 définit les datastores `system`, `intended` et `operational` (avec `unknown-element` pour un datastore invalide), §4.1 une métadonnée d’instance, §4.2.2 `with-immutability` et sa capability, §§5–6 les types de nœuds et l’héritage, §8 les interactions NACM et §10.3 l’URI de capability. Le paramètre RESTCONF est sans valeur sur les datastores en lecture seule ; une valeur inattendue produit 400 `invalid-value`. RFC 10016 introduit le datastore `system`, absent du profil actuel : la cible exhaustive ne permet pas de simplement exclure cette extension.

Étapes intermédiaires :

1. Consigner l’indisponibilité sysrepo actée et inventorier le datastore `system` ainsi que sa dépendance RFC 10016 comme résidu backend.
2. À chaque nouvelle version de sysrepo, vérifier de nouveau les capacités libyang/sysrepo sans deviner le support.
3. Ne pas annoncer `urn:ietf:params:restconf:capability:with-immutability:1.0` sans implémentation.
4. Documenter tous les types de nœuds, l’héritage, les datastores valides/invalides (`system`/`intended`/`operational`), les erreurs `unknown-element`/400 `invalid-value` et l’ordre NACM.

Références : RFC 10099 §§3, 4.1, 4.2.2, 5–6, 8 et 10.3 ; RFC 10016.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Aucun build, test, sanitizer, fuzz ou
packaging n’a été exécuté ; ne pas revendiquer de gate vert.
Tu es un architecte RESTCONF/NMDA et un expert RFC 10099/10016. Audit en lecture seule, sans modifier de fichier. Le propriétaire a acté que RFC 10099/10016 ne sont pas implémentables avec le sysrepo actuel, car non supportés ; ils restent un résidu backend à contrôler à chaque nouvelle version de sysrepo. Lis RFC 10099 §§3, 4.1, 4.2.2, 5–6, 8 et 10.3 ainsi que RFC 10016. Explique les datastores valides (system, intended, operational), le paramètre with-immutability sans valeur, les erreurs unknown-element et 400 invalid-value, les types de nœuds, l’héritage, l’annotation immutable et les interactions NACM. Ne propose pas d’annoncer la capability sans implémentation et ne présente pas le résidu comme conforme.
Question : quel inventaire et quelle capability sont justifiés par le backend ? Livrable : checklist RFC 10099/10016 avec statut à chaque version sysrepo.
```


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | immutability-profile (RFC 10099 §§3–6/§8/§10.3 + RFC 10016) : faut-il refaire l'inventaire à chaque nouvelle version de sysrepo — quelle capability annoncer ? | (Agent 2026-12-27) Oui, à chaque changement de version sysrepo/libyang. Aucune capability tant que non implémenté (RFC 10099 §10.3) ; `with-immutability` reçu → 400 `invalid-value`. |

### yang-references — Numéros RFC YANG
**Status:** done

**Complexity:** simple

**Export:** non

Les formulations initiales qui attribuaient XML à RFC 7952 et les annotations
YANG à RFC 7953 ont été corrigées dans `doc/architecture.md`,
`doc/abstractions.md` et `yang/README.md`. RFC 7950 définit YANG 1.1 et les
règles XML associées, RFC 7951 le JSON et RFC 7952 la définition et l’usage des
métadonnées YANG. RFC 7953 est « Calendar Availability » et n’est pas une
référence normative du projet.

Contrôles effectués :

1. Titres et rôles corrigés dans les documents actifs.
2. `origin` conservé comme annotation RFC 8342 §7 avec le framework RFC 7952,
   et `default` selon RFC 6243.
3. Aucune référence RFC 7953 normative ne doit subsister hors archive.

### bearer-methods — Méthodes Bearer et challenge HTTP
**Status:** in_progress

**Complexity:** complex

**Export:** oui

**Décisions propriétaire/roadmap des 2026-12-18 et 2026-12-27 :** sans token,
la réponse 401 porte `WWW-Authenticate: Bearer` sans `error` ; pour un token
présent mais invalide, le challenge inclut `error="invalid_token"`, sans
`error_description`. `/auth` relève de l’émetteur et est documenté comme flux
OAuth distinct. Seule
`Authorization: Bearer` est retenue ; form-body et query sont exclus explicitement
du profil, donc la cible exhaustive RFC 6750 n’est pas revendiquée.

**Découpage :** `bearer-401-challenge` et `bearer-refresh-auth` portent les tâches
simples correspondantes.

Le serveur pose `WWW-Authenticate` dans le chemin auth-only (`src/router.c:1815-1847`) ; le parseur n’accepte encore qu’un seul espace après `Bearer` (`src/auth.c:410-428`). RFC 6750 §2.1 impose le
support de l’en-tête `Authorization` ; §2.2 permet le corps form-encoded sous
conditions et §2.3 permet la query, mais la query SHOULD NOT être utilisée
sauf impossibilité d’utiliser les autres méthodes. RFC 6750 §3 impose
`WWW-Authenticate` lorsque les credentials sont absents ou ne permettent pas
d’accéder à la ressource, et §3.1 définit `invalid_token`. RFC 9068 §4 renvoie
aussi à ces erreurs. TLS est imposée par RFC 6750 §1, pas par §2.1.

Étapes intermédiaires :

1. Inventorier les chemins d’authentification et documenter le challenge
   `Bearer`, les paramètres `error`/`error_description` et l’absence de fuite.
2. Conserver `Authorization: Bearer` comme unique méthode et documenter l’exclusion
   explicite de form-body/query comme dérogation à la cible exhaustive RFC 6750.
3. Relier le challenge différencié et `invalid_token` à `jwt-rfc9068` et
   `error-contract`, documenter que `/auth` appartient à l’émetteur, et relier
   TLS/identité client à `transport-profile`.

Références : RFC 6750 §§1, 2.1–2.3 et 3–3.1 ; RFC 9068 §4 ; RFC 8040 §2.5.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Aucun build, test, sanitizer, fuzz ou
packaging n’a été exécuté ; ne pas revendiquer de gate vert.
Tu es un expert OAuth/Bearer et RESTCONF. Audit en lecture seule, sans modifier de fichier. Le contrat est : sans token `WWW-Authenticate: Bearer` sans `error`, et avec token invalide `error="invalid_token"` (la chaîne actuelle contient `Bearer, error=...`) ; `Authorization: Bearer` est la seule méthode et le refresh via `/auth` est un flux OAuth distinct. Form-body et query sont exclus explicitement : la cible exhaustive RFC 6750 n’est pas revendiquée. Lis RFC 6750 §§1/2.1–2.3/3–3.1, RFC 9068 §4 et RFC 8040 §2.5. Vérifie la cohérence du challenge, de l’absence de fuite, du refresh `/auth` et de TLS sans confondre 401 RESTCONF et refresh token. Ne modifie aucun fichier.
Question : quels chemins émettent le bon challenge et quelle grammaire faut-il corriger ? Livrable : tableau chemin → header exact → test, avec exception sans token.
```


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | bearer-methods (RFC 6750 §§2.1–2.3/§3 + RFC 9068 §4) : quel challenge retenir — WWW-Authenticate Bearer error=invalid_token — et comment documenter l'exclusion form-body/query ? | (Agent 2026-12-27) Token invalide : 401 + `WWW-Authenticate: Bearer error="invalid_token"`. Sans token : challenge sans `error` (RFC 6750 §3.1, SHOULD NOT). Exclusion du form-body (§2.2, MAY) et de la query (§2.3, SHOULD NOT) : conforme à RFC 6750 pour le serveur, seul `Authorization` (§2.1) étant obligatoire ; la qualification de dérogation ne vaut que pour la cible « toutes options ». |

### yang-push-profile — Abonnements aux datastores YANG-Push
**Status:** in_progress

**Complexity:** complex

**Export:** oui

RFC 8650 intègre les abonnements aux datastores via RFC 8641 ; l’inventaire
initial ne couvrait pas YANG-Push, et le point `yang-push-profile` est maintenant
ajouté. RFC 8641 §§3–5 définit les subscriptions périodiques
et on-change, les filtres de sélection, dampening-period/change-type, les
encodages, les RPC et l’autorisation des receivers. RFC 8639 distingue aussi les
abonnements configurés (feature `configured`) des dynamiques. La présence du
module `ietf-restconf-subscribed-notifications` ne prouve pas la présence ou le
support d’`ietf-yang-push`.

Étapes intermédiaires :

1. Inventorier les modules YANG et toutes les features RFC 8639/RFC 8641, sans
   présumer que `ietf-yang-push` est installé.
2. Documenter les modes périodique/on-change, anchor-time, dampening-period,
   change-type, filters, replay et les cycles de vie dynamique/configuré.
3. Couvrir les encodages, QoS/DSCP, receiver authorization, NACM et les erreurs
   RESTCONF de RFC 8650 §3.3 avec ses errata.
4. Appliquer le modèle acté le 2026-12-18 : viser un thread si possible avec
   les oper push sysrepo ; sysrepo peut créer un thread supplémentaire à la
   souscription si RPC/change/oper get l’exige, sans dépasser deux threads sans
   nouvelle décision. Vérifier le nombre réel de threads, la file bornée et les
   risques de blocage de l’API client sysrepo synchrone.

Références : RFC 8641 §§3–5 ; RFC 8650 §3, §3.3 et appendice A ; RFC 8639
§§1.3, 2.4–2.9 et §7 ; RFC 8341 §3.4.6.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Aucun build, test, sanitizer, fuzz ou
packaging n’a été exécuté ; ne pas revendiquer de gate vert.
Tu es un architecte YANG-Push/RESTCONF. Audit en lecture seule. La cible demande toutes les options et le projet ne documente pas encore RFC 8641. Lis RFC 8641 §§3–5, RFC 8650 §3/§3.3/appendice A, RFC 8639 §§1.3/2.4–2.9/7 et RFC 8341 §3.4.6. Inventorie les modules/features, les modes périodique et on-change, filtres, replay, encodages, QoS, receivers, abonnements configurés/dynamiques, NACM et les décisions de threads. Ne présume pas que ietf-yang-push est installé et ne modifie aucun fichier.
Question : quel profil YANG-Push est supporté par sysrepo et quel ordre de livraison retenir ? Livrable : inventaire module/features/modes/filtres/NACM/threads avec dépendances.
```


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | yang-push-profile (RFC 8641 §§3–5 + RFC 8650 §3) : quels modes retenir — périodique et on-change — et comment documenter filtres/dampening/QoS ? | (Agent 2026-12-27) Les deux : périodique (`period`, `anchor-time`) puis on-change (`dampening-period`, `change-type`) (RFC 8641 §§3–5). Filtres subtree/XPath et QoS (RFC 8639 §2) documentés par feature YANG, annoncée seulement si implémentée. |

### netconf-binding-scope — Binding NETCONF RFC 8640
**Status:** done

**Complexity:** simple

**Export:** non

**Décision propriétaire du 2026-12-18 :** aucun endpoint NETCONF co-localisé
n’est retenu. RFC 8640 définit le binding NETCONF des abonnements RFC 8639 et
de YANG-Push RFC 8641 ; ce n’est pas le binding RESTCONF RFC 8650. RFC 8640 est
donc hors périmètre explicite du profil actuel. Cette décision de périmètre ne
signifie pas que RFC 8640 est implémenté : une cible exhaustive incluant ce
binding resterait non atteinte.

Étapes intermédiaires :

1. Consigner l’absence d’endpoint NETCONF co-localisé et le lien avec
   `netconf-coexistence`.
2. Ne pas annoncer de conformité RFC 8640 ; documenter cette exclusion comme une
   limite de la cible exhaustive.
3. Rouvrir ce point si un endpoint NETCONF/SSH est ajouté, avec un chantier
   distinct pour transport, authentification, XML, streams/datastores, erreurs
   et threads.

Références : RFC 8640 §§1, 3–5, 7 et 8 ; RFC 8639 §7 ; RFC 6241.

## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Propriétaire | Quel profil JWT retenir ? | Profil local HMAC avec user keyring partagé entre les containers d’authentification et RESTCONF. Dérogation explicite à RFC 9068 ; les algorithmes, claims, iss/aud et validations manquants restent documentés comme non-conformités résiduelles. |
| 2026-12-18 | Propriétaire | Quel périmètre pour les datastores et NETCONF ? | Tous les datastores gérés par sysrepo ; intended et les autres datastores RFC non gérés sont des résidus backend. Pas d’endpoint NETCONF co-localisé ; RFC 8640 est hors périmètre explicite. |
| 2026-12-18 | Propriétaire | Quel modèle de threads viser ? | Un thread si possible avec oper push sysrepo ; un thread sysrepo supplémentaire à la souscription est autorisé si RPC/change/oper get l’exige, sans dépasser deux threads sans nouvelle décision. |
| 2026-12-18 | Audit | RFC 7953 doit-il rester cité pour les annotations ? | Non. RFC 7952 est le framework de métadonnées ; RFC 7953 est sans rapport avec le projet. |
| 2026-12-18 | Audit | Les abonnements configurés et YANG-Push peuvent-ils rester exclus ? | Non dans la cible exhaustive : ils sont dans `notification-profile`/`yang-push-profile`, bloqués par les modules, le transport et le modèle de threads. |
| 2026-12-18 | Audit | La tolérance `typ` et la tolérance zéro `exp` sont-elles des obligations RFC ? | Non : la casse de `typ` est une interprétation à documenter et la tolérance zéro `exp` est un choix strict du propriétaire, tandis que RFC 9068 autorise une petite leeway. |
| 2026-12-18 | Propriétaire | Comment le JWT et sysrepo participent-ils au NACM ? | Le JWT fournit `sub` à la session sysrepo ; sysrepo assure le backend NACM et libyang le traitement YANG, sans mapping de rôles maison. La vérification des contrôles reste à faire. |
| 2026-12-18 | Propriétaire | RFC 10099/10016 sont-ils implémentables ? | Non avec le sysrepo actuel selon le propriétaire, car non supportés. Ils restent un résidu backend à contrôler à chaque nouvelle version de sysrepo. |
| 2026-12-18 | Propriétaire | Quel contrat pour le 401 et le refresh token ? | 401 RESTCONF avec challenge RFC 6750 `invalid_token`, et refresh token via `/auth` documenté séparément. `Authorization: Bearer` seul est retenu ; form-body/query sont une dérogation explicite. |
