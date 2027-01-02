# rfc8040-audit — Audit de cohérence RFC 8040

**Status:** active

**Created:** 2026-12-18

**Archived:** —

Ce groupe consigne les suites de l’audit `doc/rfc-audit.md`. Les arbitrages interactifs du 2026-12-18 sont des périmètres ou dérogations explicites, pas des implémentations RFC. Il ne demande aucune modification de code ou de test dans la passe courante. Les points des groupes archivés `rfc8040-core`, `sysrepo-8527` et `abstractions-ci`
sont des références historiques ; les chantiers actifs `security-remediation`,
`data-integrity`, `protocol-residuals` et les présents points corrigent leur lecture
normative et ajoutent les étapes intermédiaires.

## Items

### transport-profile — Profil TLS et frontière du proxy
**Status:** in_progress

**Complexity:** complex

**Export:** oui

**Décision propriétaire du 2026-12-18 :** le proxy TLS est la frontière du
service RESTCONF ; le h2c interne ne doit pas être exposé directement. Les
vérifications du contrat proxy, des certificats et de l’identité client restent
à faire.

**État historique (2026-12-31, commit 684b3a1)** — `doc/reverse-proxy.md`
documente le profil. Les affirmations de validation `haproxy -c`, de contrôle
packaging et d’exécution e2e ci-dessous sont historiques ; elles doivent être
rejouées et ne sont pas affirmées pour le HEAD courant. Le texte historique
décrit :
contrat et topologie dans `doc/reverse-proxy.md` (§2.1 TLS au proxy,
h2c loopback ou socket unix ; §2.5 certificat client SHOULD non exigé —
dérogation explicite, authentification Bearer MAY et identité NACM =
`sub` du JWT ; §12 0-RTT désactivé et corps borné à 1 Mio par le
serveur), exemple installable `packaging/haproxy/restconf.cfg` validé
par `haproxy -c` (3.4.9) et contrôlé dans `test/test_packaging.sh`.
Bind par défaut `tcp:127.0.0.1:8080` (`packaging/restconf.conf`),
unit systemd `User=restconf` ; topologie réelle exercée par
`scripts/e2e-gate.sh`. Aucun TLS/certificat ajouté au processus.

Le processus écoute en h2c et ne contient volontairement pas de TLS. RFC 8040 §2.1 impose l’intégrité et la confidentialité TLS et interdit RESTCONF sur HTTP sans TLS ; §2.2 exige HTTPS/X.509v3, §§2.3–2.5 traitent la validation du certificat et les identités serveur/client. RFC 6750 §1 impose TLS ; §2.1 définit l’en-tête `Authorization: Bearer`, pas TLS. RFC 8650 §3.1 impose TLS pour les abonnements dynamiques et RFC 8639 §7 demande une authentification mutuelle du transport. RFC 8040 §12 recommande de ne pas supporter le 0-RTT et indique que le serveur SHOULD chercher à limiter la consommation de ressources des POST/PUT/PATCH.

Étapes intermédiaires :

1. Décrire l’endpoint vu par le client RESTCONF et le rôle exact du reverse proxy.
2. Vérifier que le bind h2c n’est pas exposé directement et que le proxy applique HTTPS, l’authentification et le transfert sans altérer les URI.
3. Documenter les options RFC 8040 §2.5 retenues par le profil proxy : certificat client SHOULD si faisable, authentification HTTP MAY sinon, et la manière dont l’identité RESTCONF est dérivée pour NACM ; toute dérogation reste explicite.
4. Documenter les choix RFC 8040 §12 : décision de désactiver le 0-RTT (RECOMMENDED) et limitation SHOULD de la consommation de ressources des POST/PUT/PATCH.
5. Vérifier que le profil de déploiement derrière TLS acté est bien celui décrit par le proxy ; ne pas prétendre à la cible FULL si le h2c est accessible directement ou si le contrat de certificats/identité manque.
6. Ne pas ajouter de certificat ou de TLS au processus sans nouvelle décision du propriétaire.

Références à relire : RFC 8040 §§2.1–2.5 et §12 ; RFC 6750 §§1, 2.1 et 3–3.1 ; RFC 8650 §3.1 ; RFC 8639 §7.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Aucun build, test, sanitizer, fuzz ou
packaging n’a été exécuté ; ne pas revendiquer de gate vert.
Tu es un architecte RESTCONF/HTTP. Audit en lecture seule, sans modifier le code. Le propriétaire a acté le proxy TLS comme frontière du service et le h2c interne non exposé directement ; le processus ne contient pas de TLS. Lis RFC 8040 §§2.1–2.5 et §12, RFC 6750 §§1/2.1/3–3.1, RFC 8650 §3.1 et RFC 8639 §7. Vérifie les conditions minimales du proxy, la validation des certificats, les options d’authentification client, le 0-RTT et la limitation des ressources. Distingue RFC 6750 §1 (TLS) de §2.1 (en-tête Bearer). Ne propose pas d’ajouter TLS au processus sans nouvelle décision et ne présente pas le h2c seul comme conforme.
Question : quel contrat de deployment est minimal pour le proxy ? Livrable : checklist certificat/identité/0-RTT/budgets avec preuves de configuration et tests à faire.
```


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | transport-profile (RFC 8040 §§2.1–2.5/§12) : quel contrat proxy faut-il retenir — certificat client SHOULD, identité dérivée, 0-RTT désactivé, limitation POST/PUT/PATCH ? | (Agent 2026-12-27) TLS au proxy (RFC 8040 §2.1), h2c en loopback ou socket unix. Certificat client non exigé : authentification Bearer (§2.5, MAY), dérogation au SHOULD ; identité NACM = `sub` du JWT. 0-RTT désactivé (§12, RECOMMENDED). Limite de corps et de connexions au proxy et au serveur (§12, SHOULD). |

### operation-uri — Distinction RPC, actions et datastores
**Status:** in_progress

**Fait (2026-12-31)** — matrice implémentée : `POST {+restconf}/operations/<module:rpc>` (§3.6), `POST {+restconf}/data/<data-resource-identifier>/<action>` et `POST {+restconf}/ds/ietf-datastores:operational/<data-resource-identifier>/<action>` (RFC 8527 §3.2, actions operational uniquement — les actions `/ds/ietf-datastores:operational/...` sont aussi routées ; leur forme
normative reste à qualifier). L'URI, pas le corps, nomme l'opération : `rc_store_xpath_is_operation` (store) route vers `rc_router_operation_flux`, qui ancre le corps `{"<module>:input": …}` (§3.6.1) via `rc_encode_parse_operation` (`lyd_parse_op` `LYD_TYPE_RPC_RESTCONF`) ; corps absent → nœud vide (`rc_encode_new_operation`) ; sortie vide → 204 (§3.6.2). Query rejetée (400). Tests : `EncodeTree::parse_operation_*` (RPC + action sous instance de liste, forme enveloppée rejetée, opération inconnue distinguée) et e2e oven (insert-food → state, remove-food sans corps → 204, xfail supprimé). Le nœud d'action doit exister dans operational (RFC 8342 §6.2) — vérifié par la résolution du schéma.

**Complexity:** complex

**Export:** non

L’audit initial associait un POST RPC à `/ds/ietf-datastores:operational` ; au HEAD
courant, `/operations/<operation>` est routé. RFC 8040 §3.6 et §4.4.2 définissent
`POST {+restconf}/operations/<operation>` pour un RPC et
`POST {+restconf}/data/<data-resource-identifier>/<action>` pour une action. RFC 8342 §6.2 impose en outre que le nœud de l’action existe dans operational. RFC 8527 §3.1 limite les actions à operational et §3.2 reprend les opérations de `/data`, mais ne donne pas explicitement le gabarit `/ds/<datastore>/<action>` : toute URI dérivée sous `/ds` doit être marquée comme interprétation à vérifier, pas comme une URI RFC 8040 établie.

Étapes intermédiaires :

1. Inventorier les RPC et actions des modules implémentés.
2. Établir la matrice URI : `/operations/<rpc>` et `/data/<data-resource-identifier>/<action>`. Pour `/ds`, vérifier explicitement la dérivation des opérations RFC 8527 §3.2 et l’existence du nœud action dans operational ; ne pas inventer `/ds/<datastore>/<action>`.
3. Corriger la roadmap et les statuts actifs `edit-target-cardinality` et
   `http-method-contract` en conséquence ; ne pas rouvrir les archives.
4. Documenter les statuts 200/204 des opérations, les corps input/output de §3.6.1–§3.6.2 et les erreurs §3.6.3.

Références : RFC 8040 §§3.3.2, 3.6, 3.6.1–3.6.3 et 4.4.2 ; RFC 8527 §§3.1–3.2 ; RFC 8342 §§6.1–6.2.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | operation-uri (RFC 8040 §3.6/§4.4.2 + RFC 8342 §6.2) : quelle matrice URI retenir — /operations/<rpc> et /data/<rd>/<action> — et comment traiter /ds ? | (Agent 2026-12-27) RPC : `POST {+restconf}/operations/<rpc>` ; action : `POST {+restconf}/data/<ressource>/<action>` (RFC 8040 §3.6, §4.4.2). Sous `/ds`, le routeur accepte aussi les actions operational, mais la forme normative reste à qualifier (RFC 8527 §3.1–§3.2) ; le nœud doit exister dans operational (RFC 8342 §6.2). |

### query-matrix — Matrice des paramètres de requête
**Status:** todo

**Complexity:** complex

**Export:** non

Le rejet global d’une query sur l’API est trop large : RFC 8040 §4.8.2 autorise `depth` sur API/datastore/data et §4.8.3 autorise `fields` sur les mêmes ressources ; HEAD suit la récupération (§4.2). À l’inverse, `insert`/`point` sont des paramètres d’édition que le serveur MUST supporter pour POST datastore/data et PUT data (§4.8.5–§4.8.6, §4.4.1, §4.5), pas des paramètres de notification ni des paramètres obligatoires dans chaque requête. La matrice doit aussi couvrir `with-immutability` (RFC 10099 §4.2.2) et les errata EID 6277 pour le défaut `insert`.

Étapes intermédiaires :

1. Construire la matrice méthode × type de ressource × paramètre, y compris HEAD.
2. Pour chaque paramètre, noter support, capability URI, valeur par défaut et erreur 400 `invalid-value`.
3. Séparer `content`, `depth`, `fields`, `with-defaults`, `filter`, `insert`, `point`, `start-time`, `stop-time`, `with-origin` et `with-immutability`, avec leurs capabilities et leurs erreurs.
4. Réviser les points actifs `http-method-contract`, `uri-query-parsing`,
   `edit-target-cardinality`, `defaults-origin-metadata` et `immutability-profile`
   sans changer le code dans cette passe.

Références : RFC 8040 §§4.2, 4.8–4.8.9 et §9.1.1 ; RFC 8527 §3.2.2 ; RFC 10099 §4.2.2 ; RFC 8040 EID 6277.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | query-matrix (RFC 8040 §4.8–§4.8.9) : quelle matrice méthode×ressource×paramètre faut-il retenir — content/depth/fields/with-defaults/filter/insert/point/start-time/stop-time/with-origin/with-immutability ? | (Agent 2026-12-27) Voir la matrice active `query-matrix` (RFC 8040 §4.8, RFC 8527 §3.2.2). `with-immutability` : non supporté (RFC 10099 §4.2.2), donc 400 `invalid-value` et aucune capability. |

### method-response-contract — Contrats des méthodes et Location
**Status:** todo

**Complexity:** complex

**Export:** non

Les points actifs `http-method-contract` et `edit-target-cardinality` ne couvrent pas encore tous les contrats. RFC 8040 §4.4.1 exige exactement une instance pour POST, 201 + corps vide + `Location` identifiant l’enfant créé, et 409 `resource-denied` si elle existe. §4.5 impose un corps PUT et impose les règles de clés/leaf-list ; §4.6.1 impose les mêmes règles pour PATCH et interdit de supprimer un enfant en plain patch. §4.7 impose une seule instance pour DELETE sur liste/leaf-list. Pour RPC/actions, §3.6.1 impose un corps si un input enfant est mandatory, le permet sinon et l’interdit sans input ; §3.6.2 impose une réponse si un output enfant est mandatory et la permet sinon.

Étapes intermédiaires :

1. Corriger la construction de `Location` pour POST : la requête vise le parent, pas l’enfant créé.
2. Ne pas omettre `Location` parce qu’il dépasse une borne de header ; traiter ce cas comme une erreur bornée explicitement documentée.
3. Ajouter les contrats POST/PUT/PATCH/DELETE, les statuts d’opération 200/204, les corps RPC input/output et l’interdiction de suppression en plain patch à la matrice.
4. Couvrir le 400 de §4.8.6 lorsque `point` est présent sans `insert=before` ou `after`.
5. Réviser les statuts `done` tant que ces cas ne sont pas vérifiés.

Références : RFC 8040 §§3.6.1–3.6.2, 4.4.1, 4.4.2, 4.5, 4.6, 4.6.1, 4.7, 4.8.6 et §5.1.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | method-response-contract (RFC 8040 §4.4.1/§4.5/§4.6/§4.7/§3.6) : quel contrat faut-il retenir — Location enfant, 409 resource-denied, clés corps≡URI, corps RPC input/output ? | (Agent 2026-12-27) Oui. POST : une instance, 201 + `Location`, 409 `resource-denied` (RFC 8040 §4.4.1). PUT/PATCH : clés identiques (§4.5, §4.6.1). DELETE : une seule instance, 204 (§4.7). RPC/action : input obligatoire si un enfant est mandatory, interdit sans input ; 200 avec output, sinon 204 (§3.6.1, §3.6.2, §4.4.2). |

### conditional-metadata — ETag, Last-Modified et préconditions
**Status:** todo

**Complexity:** complex

**Export:** non

Le compteur `dsname-seq` ne documente pas l’ETag différent requis pour chaque représentation. RFC 8040 §3.4.1.2 impose aussi que l’ETag du datastore ne change que pour les données de configuration. Les timestamps sont traités en §3.4.1.1 et §3.5.1 ; les préconditions HTTP sont maintenant dans RFC 9110 §§13.1–13.2 (RFC 7232 obsolétée).

Étapes intermédiaires :

1. Définir les validateurs par ressource et par représentation XML/JSON.
2. Distinguer les règles de configuration et non-configuration, et le cas co-located NETCONF/running.
3. Documenter dans la roadmap l’évaluation If-Match, If-Unmodified-Since, If-None-Match et If-Modified-Since dans l’ordre RFC 9110 §13.2.2, puis la faire implémenter dans une passe autorisée.
4. Ne pas appliquer un 304 générique aux méthodes autres que GET/HEAD ; documenter le cas 412 et la politique Last-Modified.

Références : RFC 8040 §§3.4.1.1–3.4.1.3, 3.5.1–3.5.2, 4.3 et 5.5 ; RFC 9110 §§8.8 et 13.1–13.2 (remplace RFC 7232).


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | conditional-metadata (RFC 8040 §3.4.1.2/§5.5 + RFC 7232) : quelle politique de validateurs retenir — ETag par représentation, If-None-Match→304 GET/HEAD seulement, 412 sinon ? | (Agent 2026-12-27) Oui : ETag par représentation (RFC 8040 §3.5.2), ordre et codes de RFC 9110 §13.2.2 (RFC 7232 obsolétée). `Last-Modified` optionnel (§3.5.1) : ne pas l'émettre est acceptable ; sans lui, ignorer If-Modified-Since et If-Unmodified-Since (RFC 9110 §13.1.3, §13.1.4). |
| 2027-01-02 | Audit | Correction des citations de la ligne précédente | La phrase « each representation … requires a different entity-tag » est en **RFC 8040 §3.4.1.2**, pas §3.5.2 (qui traite de l'ETag par ressource de configuration et de son repli). Pour `Last-Modified` : MAY avec repli sur le timestamp du datastore pour les ressources de configuration (§3.5.1), mais **SHOULD** pour le datastore top-level (§3.4.1.1) → l'omission doit être actée comme écart explicite, pas présentée comme conforme littérale. Voir `doc/etag-strategies.md`. |

### error-contract — Corps d’erreur et table complète
**Status:** todo

**Complexity:** complex

**Export:** non

**Décision propriétaire du 2026-12-18 :** la matrice d’erreurs et de validateurs RFC est retenue, avec 401 pour l’authentification et 403/404 pour l’autorisation selon la méthode. Le challenge `invalid_token` et le refresh `/auth` sont traités séparément dans `bearer-methods`.

Une politique historique « 401 sans corps » ne correspond pas à RFC 8040 §7.1 : l’exception concerne 403, et les 4xx autres sont SHOULD avec un corps ; §5.4 rend les corps 5xx MAY. Les champs optionnels `error-app-tag` et `error-info` de §7.1/§8 doivent aussi être couverts. Les erreurs RPC/action sont régies par §3.6.3. La table §7 doit être reprise complètement, y compris `missing-element` → 400 ajouté par EID 7311 et les correspondances contextuelles des méthodes. RFC 8040 §12 dit qu’une opération « not properly authorized » doit produire 401 MUST, alors que §§4.3–4.7 prévoient 403 SHOULD ou 404 MAY selon la méthode : cette tension doit être explicitée et tranchée, pas résumée par un mapping unique.

Étapes intermédiaires :

1. Séparer échec d’authentification, refus d’autorisation et erreurs serveur, en explicitant la tension entre RFC 8040 §12 (401 MUST) et les 403 SHOULD/404 MAY des §§4.3–4.7.
2. Reprendre la table RFC 8040 §7 avec EID 7311 et les cas spécifiques GET/POST/PUT/PATCH/DELETE/RPC.
3. Couvrir tous les champs de §7.1/§8, y compris `error-app-tag` et `error-info` optionnels, sans divulguer de données NACM.
4. Définir une politique générique anti-fuite compatible avec RFC 8341 §3.4.3, sans supprimer les error-tag requis.
5. Réviser les points actifs `error-contract` et `validator-datastore-contract`,
   ainsi que la règle 7 de `doc/jwt-profile.md`.

Références : RFC 8040 §§2.5, 3.6.3, 4.3–4.7, 5.4, 7, 7.1, 8 et 12 + EID 7311 ; RFC 8341 §3.4.3.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | error-contract (RFC 8040 §7/§7.1/§8 + EID 7311) : quelle politique retenir — 401 authentification, 403/404 autorisation, tension §12 vs §§4.3–4.7 ? | (Agent 2026-12-27) 401 pour l'authentification (RFC 8040 §2.5). Refus d'autorisation : suivre la méthode. GET/HEAD : 401 SHOULD ou 404 MAY (§4.3), le 403 n'y est pas prévu (correction) ; retenir 404. POST/PUT/PATCH/DELETE/RPC : 403 (§4.4–§4.7). Table §7 + `missing-element` 400 (EID 7311). Écart au §12 à documenter. |

### monitoring-capabilities — Module de monitoring et capabilities
**Status:** todo

**Complexity:** complex

**Export:** non

RFC 8040 §9 impose le module `ietf-restconf-monitoring` ; §9.1 impose le conteneur `capabilities` et la capability `defaults`. Seuls `streams` sont optionnels dans le RFC (§9.2), mais ils restent dans la cible exhaustive. Le chemin illustré est `/data/ietf-restconf-monitoring:restconf-state/capabilities` (§6.2 et Appendix B.1.3), pas `/restconf-state/capabilities` seul. Une équivalence `/ds/...` n’est pas établie par §9.1 seul : si RFC 8527 §3.2 est invoqué, la citer explicitement et la marquer comme interprétation à vérifier. Les capabilities sont `defaults`, `depth`, `fields`, `filter`, `replay` et `with-defaults` (§9.1.1/§11.4), plus `with-operational-defaults`/`with-origin` (RFC 8527) et `with-immutability` (RFC 10099). L’Appendix B.1.3 montre aussi `start-time:1.0` et `stop-time:1.0`, alors que §9.1.1/§11.4 définissent `replay:1.0` : signaler cette ambiguïté du texte RFC, sans créer deux capabilities autonomes sur cette seule base.

Étapes intermédiaires :

1. Vérifier l’installation et l’exposition du module de monitoring.
2. Vérifier que chaque capability annoncée correspond à une fonctionnalité réellement supportée.
3. Distinguer `defaults:1.0?basic-mode=...`, `depth`, `fields`, `filter`, `replay`, `with-defaults`, les capabilities operational RFC 8527 et `with-immutability` RFC 10099 ; ne pas déduire des URI `start-time`/`stop-time` autonomes de l’exemple Appendix B.1.3.
4. Ne pas déduire le basic-mode d’une valeur libyang sans vérifier RFC 6243 et le comportement réel.
5. Relier l’inventaire des capabilities à `schema-resource` et `yang-library-rfc8040`, et aux streams de `notification-profile`.

Références : RFC 8040 §§5.1, 6.2, 9–9.3, 11.4 et Appendix B.1.3 ; RFC 6243 §§2–4 ; RFC 8527 §§3.2.1–3.2.2 ; RFC 10099 §4.2.2.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | monitoring-capabilities (RFC 8040 §9/§11.4 + Appendix B.1.3) : quelles capabilities annoncer — defaults MUST, depth/fields/filter/replay/with-defaults — et comment traiter start-time/stop-time ? | (Agent 2026-12-27) `defaults` obligatoire (RFC 8040 §9.1.2) ; les autres seulement si implémentées (§9.1.1, §11.4). `replay` couvre `start-time`/`stop-time` : ne pas suivre l'exemple Appendix B.1.3. |

### notification-profile — Notifications, abonnements et YANG-Push
**Status:** in_progress

**Complexity:** complex

**Export:** non

**Décision propriétaire du 2026-12-18 :** les profils RESTCONF complets sont
retenus (SSE, dynamiques, configurés et YANG-Push) ; aucun endpoint NETCONF
co-localisé n’est retenu, donc RFC 8640 est hors périmètre explicite.

**Découpage :** `notification-sse`, `notification-subscriptions` et
`notification-yang-push` portent les tâches simples correspondantes.

Les notifications RFC 8040 sont optionnelles dans le RFC (§6.1), mais elles sont dans la cible exhaustive. Les streams utilisent la liste de streams et le leaf `location`, puis SSE (§6.2–§6.4), avec le modèle RFC 5277 §4. Le stream NETCONF est SHOULD (§6.3.1), les streams additionnels et `filter`/`start-time`/`stop-time` sont MAY ; la compression `Accept-Encoding` est également prévue en §6.3. Pour SSE, `retry` est MAY, `event`/`id` SHOULD NOT, et `Last-Event-ID` n’est requis que si le serveur envoie `id` (§6.4).

Le module `ietf-restconf-subscribed-notifications@2019-11-17` appartient au binding RESTCONF RFC 8650 : les RPC sont des POST, une URI d’abonnement est retournée puis un GET/SSE commence (§3 et §3.4). RFC 8639 distingue les abonnements dynamiques des abonnements **configurés**, optionnels via la feature `configured` (§1.3 et §2.5), avec des cycles de vie et des opérations qui ne se mélangent pas sur une même subscription. RFC 8650 §3.2 fait la découverte via les streams d’`ietf-subscribed-notifications` ; les streams de monitoring RFC 8040 ne sont pas obligatoires. RFC 8641/YANG-Push ajoute les abonnements aux datastores (`yang-push-profile`). RFC 8640 est un binding NETCONF distinct (`netconf-binding-scope`).

Étapes intermédiaires :

1. Inventorier tous les profils et features YANG à couvrir : SSE, dynamiques, configurés, YANG-Push, replay, filtres, encodages, QoS/DSCP et options de configured subscriptions ; ne pas en choisir un au détriment des autres sans décision contraire explicite.
2. Documenter SSE : stream NETCONF et streams additionnels, `location`, URI, replay/filtres, `Accept-Encoding`, `retry`, `event`/`id` et `Last-Event-ID`.
3. Documenter les abonnements dynamiques : establish/modify/delete/kill, URI et GET d’activation, cycle de vie, erreurs et errata RFC 8650 EID 6367/6379.
4. Documenter les abonnements configurés : feature `configured`, persistance, receivers, modification par configuration, source-interface/VRF/QoS et absence de mélange avec les opérations dynamiques sur une même subscription.
5. Relier YANG-Push à `yang-push-profile` et le binding NETCONF à `netconf-binding-scope`.
6. Décrire l’autorisation NACM selon RFC 8341 §3.4.6 et RFC 8639 §2.1/§2.7, ainsi que l’authentification mutuelle et le heartbeat TLS de RFC 8639 §7/RFC 8650 §3.1.
7. Appliquer le modèle acté : viser un thread si possible ; un worker sysrepo
   supplémentaire est autorisé, sans dépasser deux. Un callback `oper get` sous
   `SR_SUBSCR_NO_THREAD` ne peut pas répondre à un `sr_get_data()` synchrone si
   la boucle ne traite pas l’événement pendant l’appel : ce chemin reste bloqué
   jusqu’au timeout. Ne retenir l’event pipe dans le thread principal que pour
   les abonnements qui ne créent pas ce cycle d’attente.

Références : RFC 8040 §§6.1–6.4 ; RFC 5277 §4 ; RFC 8639 §§1.3, 2.1–2.9 et §7 ; RFC 8650 §§3–3.4 et §9 + EID 6367/6379 ; RFC 8641 §§3–5 ; RFC 8640 §§1–5 ; RFC 8341 §3.4.6.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | notification-profile (RFC 8040 §6 + RFC 5277 §4 + RFC 8639/8650/8641) : quel profil complet retenir — SSE, dynamiques, configurés, YANG-Push — et comment appliquer le modèle de threads ? | (Agent 2026-12-27) Tous les profils actés (SSE, RFC 8650, RFC 8639 `configured`, RFC 8641), livrés dans cet ordre : SSE, dynamiques, YANG-Push, configurés. Le mode `SR_SUBSCR_NO_THREAD` est à sonder selon le type de callback. (2026-12-27, propriétaire) Un `oper get` sans worker peut bloquer `sr_get_data()` synchrone jusqu’au timeout si la boucle n’exécute pas le callback ; ne pas retenir ce mode pour ce chemin. |

### uri-xpath — Conversion URI RESTCONF vers XPath
**Status:** in_progress

**Complexity:** complex

**Export:** non

La documentation signale que les lectures avec clés de liste sont cassées parce que le chemin percent-décodé est transmis directement. RFC 8040 §3.5.3, §3.5.3.1 et §4 définissent l’encodage et la conversion interne en instance identifier YANG ; les errata EID 5255 (clés multiples avec `=`) et EID 7866 (RFC 3986 §§2.1, 2.2 et 2.5) doivent être appliqués. RFC 8342 §6.1 définit les contextes XPath NMDA, notamment operational pour les notifications et RPC/actions ; RFC 8341 §3.2.3 et §3.4.5 définissent l’application NACM.

Étapes intermédiaires :

1. Analyser les segments RESTCONF sans confondre virgules de clés et virgules percent-encodées, et appliquer EID 5255 pour les clés multiples.
2. Produire les prédicats XPath libyang pour clés multiples et leaf-list, avec les valeurs canoniques et les encodages corrigés par EID 7866.
3. Gérer les listes non-configuration sans clé, les contextes operational de RFC 8342 §6.1 et les erreurs de chemin.
4. Conserver ce point dans la roadmap d’implémentation et vérifier la cohérence avec NACM.

Références : RFC 8040 §§3.5.3–3.5.3.1 et §4 + EID 5255/7866 ; RFC 8342 §6.1 ; RFC 8341 §§3.2.3 et 3.4.5 ; RFC 7951 §6.8 pour les identityref lorsque applicable.

**Fait (2026-12-18)** — conversion implémentée dans `src/store.c`
(`rc_store_uri_to_xpath` + helpers) et câblée dans le routeur (lectures flux et
mutations, avant `sr_get_data`/`sr_edit_batch`). Politique consignée : split
brut sur `/` ; premier `=` brut par segment ; décodage strict (séquence `%`
tronquée ou non hexadécimale rejetée ; capacité dépassée rejetée) ; ABNF sur
identifiants et modules ; règle « XML » insensible à la casse ; résolution
tolérante (boucle sur les modules implémentés pour un top-level non préfixé,
premier match ; `lys_find_child` sinon) ; instances : liste → tous les
composants du key doivent être encodés (nombre de valeurs = nombre de clés, noms
de clés du schéma en child order, repli = feuilles LYS_KEY) ; leaf-list → une
seule valeur ; autre nœud → rejet ; quoting `'` puis `"` puis rejet ; contrôles
bruts (< 0x20) sur TOUS les octets décodés rejetés. Erreurs → 400 invalid-value
côté routeur. Sondes jetables : `/tmp/rc-uri-harness/harness` (22 cas : chemins
imbriqués, quotes, contrôles, clés multiples, rejets attendus). NB : lectures
operational renvoient 404 sur le repo de dev vide — préexistant, consigné, non
causé par la conversion.

### doc-state — Réalignements documentaires
**Status:** in_progress

**Complexity:** simple

**Export:** non

Les incohérences initiales sont documentées, mais le point reste `in_progress`
tant que les réserves runtime ne sont pas vérifiées. Au HEAD courant, il n’existe
pas de `sysrepo_worker.{c,h}` dans le projet, mais la souscription RUNNING utilise
une API threadée (`src/store.c:1078-1089`) et les notifications utilisent
`SR_SUBSCR_NO_THREAD` (`src/store.c:1229-1234`). Le SSE de base existe ;
le nombre réel de threads reste à mesurer. Le modèle vise un thread si possible,
avec un maximum de deux ; le callback `oper get` sans worker peut bloquer
`sr_get_data()` synchrone jusqu’au timeout. Aucun commentaire de code n’est
modifié dans cette passe documentaire.

**État courant (2027-01-01)** : corps par défaut 1 MiB, réponse too-big 400 et
requête too-big 413, plain-patch partiel, modèle de threads et couches documentés
avec leurs réserves. Les références historiques à des groupes numérotés sont
remplacées par les slugs dans les documents actifs.

## Q&A

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | Quels points bloquent une cible FULL toutes options ? | Transport TLS/identités, URI des opérations, matrice des requêtes/réponses, validateurs, erreurs, ressources YANG, monitoring, notifications/YANG-Push et conversion URI→XPath ; les décisions de profil sont listées dans `doc/rfc-audit.md`. |
| 2026-12-18 | Propriétaire | Quels arbitrages ont été actés ? | Proxy TLS avec h2c interne non exposé ; profil JWT local HMAC/user keyring partagé comme dérogation explicite ; datastores limités à ceux gérés par sysrepo ; profils RESTCONF de notifications complets ; pas d’endpoint NETCONF ; objectif un thread si possible avec oper push et maximum deux threads sans nouvelle décision ; matrice d’erreurs RFC. |
