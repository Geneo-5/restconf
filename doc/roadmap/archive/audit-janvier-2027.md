# audit-janvier-2027 — Relecture et audit statique du projet

**Status:** archived
**Created:** 2027-01-01
**Archived:** 2027-01-01

Rapport historique d’audit statique en lecture seule du HEAD
`34c714b9997f6e685abebef48839895821ca8dec`, daté du 2027-01-01 UTC. Le HEAD de
travail au moment de la passe documentaire est `e31b698fca7341324e6114693a36cbdeb4713b82`
sur `muse/h2c` ; le commit suivant ne modifie que de la documentation. Les références
de lignes et les constats doivent être révalidés sur ce HEAD avant une reprise code.
Le terme « CRT-C » est compris comme **CERT-C**.

**Limite importante :** aucun build, test, sanitizer ou gate n’a été exécuté pendant
cette passe ; les dépendances de build étaient absentes. Les constats ci-dessous sont
donc des constats statiques dans le code, pas des exploits dynamiquement reproduits.
Les points dépendant de sysrepo, libyang, nghttp2, keyring ou du déploiement sont
marqués **à vérifier**. Les dérogations déjà documentées par le propriétaire sont
distinguées des écarts non justifiés. Les points sont `done` uniquement pour la
consignation de l’audit : les corrections et reproductions restent dans les groupes
actifs `security-remediation`, `data-integrity`, `protocol-residuals`,
`test-strategy`, `documentation-reconciliation` et `self-audit`.

> **Réorganisation 2027-01-01 :** ce rapport est une synthèse historique archivée. Les
> chantiers actifs sont décomposés dans `security-remediation`, `data-integrity`,
> `protocol-residuals`, `test-strategy`, `documentation-reconciliation` et
> `self-audit` ; ne pas traiter les alias S/B/T comme des slugs roadmap.

## Items

### audit-securite — Failles de sécurité et exposition
**Status:** done
**Complexity:** complex
**Export:** non

Constats statiques, avec gravité indicative et références. Une reproduction dynamique
est nécessaire avant de qualifier un impact d’exploit.

| ID | Gravité | Constat et scénario | Preuves | Références |
|---|---|---|---|---|
| S01 | Critique | **UAF du provider de réponse HTTP/2.** Le provider pointe vers `s->mem_body`; les slots `ready && !streaming` sont libérés après `rc_flush()` sans attendre EOF ou `on_stream_close`. Une réponse supérieure à la fenêtre HTTP/2 par défaut (65535 octets), un `RST_STREAM` ou un flush en erreur peut laisser `rc_mem_read()` lire un slot libéré/réutilisé. | `src/http.c:588-605`, `src/http.c:671-673`, `src/http.c:787-795`, `src/http.c:967-972` | CWE-416; CERT-C MEM30-C; RFC 9113 §6.9.2 |
| S02 | Critique | **Double free à la fermeture SSE.** HTTP appelle `on_close(user)` puis libère `provider->user`; le callback du routeur libère déjà `sub`. Fermer le stream ou la connexion sur une notification SSE peut provoquer une double libération. | `src/http.c:278-285`; `src/router.c:210-221`, `src/router.c:344-358`; contrat `src/http.h:61-62` | CWE-415, CWE-416; CERT-C MEM31-C; RFC 8040 §6 |
| S03 | Critique | **Notifications SSE sans filtrage NACM par abonné.** L’ouverture authentifie puis libère l’identité; aucun utilisateur NACM n’est associé au subscriber. La session sysrepo de notification n’appelle pas `sr_nacm_set_user()` et le fanout diffuse le même arbre à tous. Les routes spéciales non qualifiées passent en outre par `rc_router_auth_only`, contrairement à la forme qualifiée. | `src/router.c:59-69`, `src/router.c:227-266`, `src/router.c:3936-3951`, `src/router.c:3985-4004`; `src/store.c:1288-1299` | CWE-862, CWE-200; RFC 8341 §§3.4.5–3.4.6; RFC 8040 §6 |
| S04 | Élevée | **Audience JWT non validée.** Seuls `iss`, `sub` et `exp` sont exigés; aucun contrôle de `aud=restconf`. Un token signé pour un autre service peut être accepté si la sélection de clé réussit. | `src/auth.c:329-350`; `src/router.c:1905`; résidu documenté dans `doc/jwt-profile.md` | CWE-345, CWE-287; RFC 9068 §4; RFC 8725 §3.9 |
| S05 | Élevée | **Sélection de clé et `kid` non conformes.** `kid` n’est jamais lu; le keyring cherche une description égale à l’algorithme au lieu de `<ALG>:<kid>`. `RC_ISS_MAX` vaut 31 alors que le profil documente 4095 octets pour `iss`. La rotation/révocation par génération n’est pas implémentée. | `src/auth.c:40`, `src/auth.c:168-188`, `src/auth.c:261-295`, `src/auth.c:431-440`; `doc/jwt-profile.md` | CWE-20, CWE-345; RFC 7515 §4.1.4; RFC 8725 §§3.8–3.10 |
| S06 | Élevée, conditionnelle | **Over-read potentiel avec `keyctl_read()`.** Le backend keyring accepte `n > 0` sans vérifier `n <= cap`; si `keyctl_read()` retourne la taille totale du payload pour un buffer trop petit, cette longueur est passée à `jwks_create_fromkey()` sur le tampon stack. | `src/auth.c:169-194`, `src/auth.c:444-505`; tampon `RC_KEY_MAX = 512` (`src/auth.c:41`) | CWE-125; contrat `keyctl_read` à confirmer avec la version installée |
| S07 | Élevée si backend fichier | **Traversée de chemin dans le backend fichier de clés.** Le chemin est construit avec `iss` brut; `../` peut sortir du répertoire de clés. Le backend est prévu pour les tests, mais peut être compilé en production avec le keyring désactivé. | `src/auth.c:261-295`; `doc/jwt-profile.md:185-194`; `test/test_auth.c:35-54` | CWE-22, CWE-73 |
| S08 | Élevée | **Corps non authentifié non borné et absence de budget global.** Pour un token absent/invalide, le corps peut être lu puis jeté sans contrôle de taille. Les routes publiques `OPTIONS` et `host-meta` assemblent jusqu’à 1 Mio par stream; 64 connexions × 16 streams peuvent atteindre environ 1 Gio sans budget global. | `src/router.c:1856-1881`, `src/router.c:1864-1869`, `src/router.c:4043-4050`; `src/http.h:22`, `src/http.h:87-92`; `src/http.c:496-529` | CWE-400, CWE-770; RFC 8040 §12 |
| S09 | Élevée | **Écritures NACM pouvant bloquer toute la boucle.** NACM utilise `SR_SUBSCR_NO_THREAD`; `sr_apply_changes()` est synchrone et le drain n’a lieu qu’au début d’une requête. Une écriture RESTCONF vers `ietf-netconf-acm` peut attendre le timeout de callback et bloquer les autres connexions. | `src/nacm.c:60-75`; `src/router.c:2393-2400`, `src/router.c:4083-4088`; caveat `src/nacm.h:66-73` | CWE-400; RFC 8341 §3.2.5 |
| S10 | Moyenne | **Authentification tardive / oracle de schéma.** GET, mutations, queries RPC et HEAD SSE valident le chemin, la query ou le schéma avant l’authentification. Sans token, des réponses 400/404/405 peuvent précéder le 401 et révéler modules, chemins ou RPC. | `src/router.c:2260-2286`, `src/router.c:3295-3297`, `src/router.c:3395-3407`, `src/router.c:3468-3503`, `src/router.c:3943-3947`, `src/router.c:4057-4062` | CWE-200, CWE-204, CWE-862; RFC 8040 §7.1; RFC 6750 §2.1 |
| S11 | Moyenne | **URI avec `%00`.** Le décodage écrit un octet NUL puis les identifiants sont validés comme des chaînes C. `mtu%00junk` peut ainsi être interprété comme `mtu`; `rc_store_uri_point()` accepte aussi une chaîne tronquée. | `src/store.c:365-399`, `src/store.c:421-439`, `src/store.c:719-750`, `src/store.c:926-944` | CWE-20; RFC 8040 §3.5.3; RFC 3986 |
| S12 | Moyenne | **Troncature silencieuse des query strings.** `snprintf()` remplit des buffers de 256 octets sans vérifier le dépassement; le suffixe n’est plus validé. Un préfixe valide peut être accepté avec des paramètres ignorés. | `src/router.c:703-724`; appelants `src/router.c:2244`, `3460`, `3721`, `3786`, `3910` | CWE-20; CERT-C STR31-C; RFC 8040 §4.8; RFC 3986 |
| S13 | Moyenne, déploiement | **h2c potentiellement exposé.** Le bind par défaut est loopback, mais la configuration accepte une adresse arbitraire sans garde-fou. Une exposition directe expose h2c et les JWT en clair. | `packaging/restconf.conf`; `src/config.c:25-45`; `src/main.c:97-190` | CWE-319; RFC 8040 §§2.1–2.5; RFC 6750 §1; **à vérifier selon le déploiement** |
| S14 | Moyenne, local | **Socket Unix dangereux.** `access()`/`stat()` puis `unlink()` ne sont pas atomiques et ne vérifient pas le propriétaire; `chmod(0660)` est best-effort; un chemin trop long après `socket()` retourne sans fermer le fd. | `src/http.c:1222-1241`, `src/http.c:1255-1256` | CWE-59, CWE-362, CWE-367, CWE-732, CWE-772 |
| S15 | Moyenne | **Préconditions HTTP appliquées aux streams SSE.** Un GET SSE peut recevoir 304 avec le provider conservé, ou 412 avec corps et stream simultanément; le retour de `nghttp2_submit_response2()` est ignoré. | `src/router.c:1692-1738`, `src/router.c:3935-3980`; `src/http.c:724-745`, `src/http.c:896-915` | CWE-400, CWE-772; RFC 9110 §13.2.2; RFC 8040 §6 |
| S16 | Moyenne | **Fuites et rétention de ressources HTTP/SSE.** À l’arrêt, `free(conns)` est appelé sans `rc_conn_teardown()` pour les connexions actives; le sweep idle ignore les connexions streaming. `rc_flush()` est ignoré dans le pump. | `src/http.c:1474-1500`, `src/http.c:1567-1611` | CWE-400, CWE-772 |
| S17 | Moyenne | **Signaux fatals ignorés.** `rc_ignore_other_signals()` positionne `SIG_IGN` pour tous les signaux catchables non gérés, notamment `SIGSEGV`, `SIGBUS` et `SIGABRT`. Une erreur mémoire ou une assertion peut ainsi ne pas produire l’arrêt attendu. | `src/http.c:1280-1312` | CWE-755; comportement plateforme à vérifier |
| S18 | Conditionnelle | **Mapping direct de `sub` vers l’utilisateur NACM.** Une chaîne `sub` vide est acceptée et `sub` est passé tel quel à `sr_nacm_set_user()`. Si un émetteur peut asserter `sub=root`, un JWT peut obtenir les privilèges de recovery. Les tests e2e utilisent effectivement `SUBJECT = "root"`. | `src/auth.c:379-406`; `src/router.c:1905`; `test/e2e/conftest.py:34-38` | CWE-269, CWE-862; RFC 8341 §3.3.3; **choix local à documenter/reconsidérer, exploitation non démontrée** |
| S19 | Faible, conditionnelle | **Clé HMAC non effacée.** Les tampons stack/hex contenant la clé ne sont pas cleanse. | `src/auth.c:169-194`, `src/auth.c:261-295`, `src/auth.c:487-505` | CWE-312; impact conditionnel à une divulgation mémoire ou un core dump |
| S20 | Moyenne | **Erreurs de drain ignorées.** Les erreurs de drain NACM, notifications et changements sont converties en `(void)`; le serveur peut continuer avec des règles NACM ou des ETags obsolètes. | `src/router.c:289-295`, `src/router.c:4080-4088` | CWE-703, CWE-754 |
| S21 | Moyenne, latent | **Mapping NACM incorrect.** `PUT(data)` est mappé seulement à `CREATE` au lieu de create+update; les mappings `PUT(operation)` et `DELETE(operation)` ne correspondent pas à la table RFC. La fonction pure n’est pas appelée par le routeur, donc l’impact runtime reste à établir. Les tests entérinent le mapping. | `src/nacm.c:26-55`; `test/test_nacm.c:55-85` | CWE-863; RFC 8341 §3.2.3 |
| S22 | Moyenne | **Boucle HTTP monopolisable par un client.** La lecture part jusqu’à `EAGAIN` et le deadline d’écriture de 5000 ms est réinitialisé à chaque `EAGAIN`; un expéditeur continu ou un client lent peut ainsi monopoliser la boucle principale. | `src/http.c:817-849`, `src/http.c:1003-1040` | CWE-400, CWE-770; RFC 8040 §12 |
| S23 | Faible à moyenne | **Validation JWT dupliquée.** Le gate de corps et le handler peuvent tous deux valider le JWT, amplifiant le coût CPU/keyring sur les requêtes authentifiées. | `src/router.c:1856-1881` et `rc_router_flux_begin()` | CWE-400; optimisation à mesurer |
| S24 | Conditionnelle | **Contrôles NACM délégués au backend.** Les lectures délèguent le filtrage à `sr_get_data()` et les fonctions maison `rc_nacm_filter_data_read()`/`rc_nacm_map_op()` ne sont pas appelées par le routeur; la conformité effective des lectures, diffs et RPC doit être vérifiée dans sysrepo. | `src/store.c:141-170`; `src/nacm.c:26-56`; `src/router.c:3319-3326` | CWE-862; RFC 8341 §§3.2.3–3.2.5, §§3.4.1–3.4.6; **à vérifier** |

### audit-bugs — Bugs mémoire, HTTP, édition et datastores
**Status:** done
**Complexity:** complex
**Export:** non

Les bugs ci-dessous sont des constats statiques. Les effets exacts de `sr_edit_batch()`,
de libyang ou de nghttp2 doivent être confirmés par des tests ciblés lorsqu’ils sont
dépendants du backend.

| ID | Constat | Preuves | Références |
|---|---|---|---|
| B01 | **Fuite de l’arbre libyang sur échec de pré-vol.** Si `rc_router_edit_preflight()` échoue, la fonction retourne sans libérer `*tree`; l’appelant ne libère que après l’apply. | `src/router.c:3077-3104`, `src/router.c:3139-3144` | CWE-401; CERT-C MEM31-C |
| B02 | **Perte du pointeur initial sur `realloc`.** `*sels_io = realloc(*sels_io, ...)` écrase l’ancien pointeur en cas d’échec. | `src/encode.c:1992-2006` | CWE-401; CERT-C MEM31-C |
| B03 | **PUT ne lie pas le corps à `yang_path`.** Pour les éditions non DELETE, `yang_path` est ignoré; pour PUT, `defop="replace"` est utilisé; le re-root n’a lieu que pour une arborescence nested. Un PUT sur `/temperature` avec le corps `{"oven:oven":{"temperature":42}}` peut remplacer tout `oven:oven` et supprimer ses frères. | `src/router.c:2380-2394`, `src/router.c:2704`, `src/router.c:3003-3005`; `test/e2e/test_e2e_oven.py:57-66` | CWE-20, CWE-862; RFC 8040 §§4.4.1, 4.5 |
| B04 | **Corps multi-racines et prédicats non validés.** `rc_encode_find_target()` ignore les prédicats; le patch n’examine que la racine; le parsing ne rejette pas `tree->next`. Un test attend explicitement qu’un prédicat soit ignoré. | `src/encode.c:391-555`, `src/encode.c:979-1014`; `src/router.c:2350-2374`; `test/test_encode_tree.c:531-549` | CWE-20, CWE-639; RFC 8040 §§4.4.1, 4.5, 4.6.1 |
| B05 | **Cardinalité POST/DELETE non contrôlée.** POST ne vérifie pas qu’il y a exactement une instance; DELETE contourne la pré-vol et supprime sans comptage d’instances. | `src/encode.c:1213-1234`; `src/router.c:3072-3088`, `src/router.c:3460-3503` | RFC 8040 §§4.4.1, 4.7; rejet backend éventuel à vérifier |
| B06 | **Contrat RPC input/output non validé.** Un corps RPC vide est accepté sans examiner les enfants input obligatoires; absence de sortie ou sortie vide produit 204 sans vérifier les outputs obligatoires. | `src/router.c:3190-3275` | RFC 8040 §§3.6.1–3.6.2, §4.4.2 |
| B07 | **Action imbriquée : parent au lieu du nœud action.** `rc_encode_parse_operation()` retourne la racine parent; cette racine est passée à NACM et à l’exécution sysrepo. Pour une action sous une liste, le contrôle peut viser le parent. | `src/encode.c:275-290`, `src/encode.c:320-341`; `src/router.c:3304`, `src/router.c:3319-3335` | RFC 8342 §6.2; RFC 8341 §§3.4.4–3.4.5; **à vérifier dynamiquement** |
| B08 | **Validateurs, verrous et bump hardcodés à `RUNNING`.** Ces chemins sont utilisés même pour candidate/startup. Un PUT candidate peut recevoir 412 à cause de l’ETag running, être bloqué par un verrou running ou incrémenter le mauvais ETag. | `src/router.c:2416-2419`, `src/router.c:2659-2680`, `src/router.c:3061-3070` | CWE-20, CWE-703, CWE-367 |
| B09 | **ETag par représentation incorrect.** L’ETag ne dépend que du datastore, de la version et du format JSON/XML; `depth`, `fields`, `with-defaults`, `content` et `with-origin` ne sont pas inclus. Seule la souscription RUNNING existe; les changements operational ne mettent pas à jour les validateurs. | `src/router.c:166-177`, `src/router.c:1252-1266`, `src/router.c:1979-1997` | RFC 8040 §3.4.1.2; RFC 9110 §13.2.2 |
| B10 | **Lost update possible via drain/ring ETag.** Le ring n’est drained qu’au début de la requête; un événement arrivant après le drain ou droppé quand la file de 256 éléments est pleine peut laisser une version obsolète accepter un ancien `If-Match`. | `src/router.c:4076-4088`; `src/store.c:1025-1028` | CWE-367 |
| B11 | **Normalisation et parsing des ETags défectueux.** `memmove(..., n-2)` ne copie pas le NUL et duplique le dernier caractère des tags quotés; `strtok_r()` coupe les virgules dans les tags quotés et des buffers de 64 octets tronquent les items. | `src/router.c:1300-1312`, `src/router.c:1365-1375` | Bug de normalisation/préconditions; bypass non affirmé sans reproduction |
| B12 | **HTTP-date invalide acceptée.** Des dates calendaires impossibles comme 31 février sont acceptées, le weekday n’est pas vérifié et les années `<1970` sont rejetées. | `src/router.c:1495-1533` | RFC 9110 §§5.6.7, 13.1.3 |
| B13 | **Listes à plus de 8 clés.** `rc_uri_list_keys()` s’arrête à `max` sans détecter le dépassement; l’émission compare au nombre de clés déjà tronqué. Une URI avec 8 valeurs pour une liste à 9 clés peut produire un XPath incomplet au lieu d’être rejetée. | `src/store.c:517-531`, `src/store.c:682-713` | CWE-20, CWE-639; RFC 8040 §3.5.3 |
| B14 | **Guillemets XPath.** Les valeurs contenant à la fois guillemet simple et guillemet double sont refusées dans un chemin, mais l’encodeur peut choisir un guillemet sans rejeter ce cas et produire une ancre XPath invalide. | `src/store.c:446-470`; `src/encode.c:2414-2421` | RFC 8040 §3.5.3 |
| B15 | **Normalisation URI ambiguë.** Les segments vides et doubles `/` sont ignorés; un nom top-level non préfixé résout le premier module implémenté sans rejeter l’ambiguïté. | `src/store.c:495-510`, `src/store.c:867-885` | CWE-20; risque de divergence proxy/serveur |
| B16 | **Defaults YANG absents mal gérés.** `SR_ERR_NOT_FOUND` devient 404 avant matérialisation du défaut; `eff_wd` est calculé avant `rc_encode_materialize_leaf_default()` et les erreurs de matérialisation sont ignorées. | `src/router.c:2015-2024`, `src/router.c:2111-2122` | RFC 8040 §3.5.4 |
| B17 | **Remplacement operational non atomique.** `rc_store_push_oper()` arrête l’ancien `caps_session` avant de créer/appliquer le nouveau push; en cas d’échec, l’ancien état operational est perdu et `caps_session` reste `NULL`. Le push utilise `sr_edit_batch()`/`sr_apply_changes()` plutôt que `sr_push_oper_data()`, dont le contrat sysrepo reste à confronter. | `src/store.c:241-278` | CWE-703; contredit le contrat « atomic » de `src/store.h:111-118` |
| B18 | **Vérification de verrou fail-open.** `rc_router_edit_refuse_locked()` continue si `rc_store_running_locked()` retourne `-1`. | `src/router.c:3061-3070`; `src/store.c:1337-1348` | CWE-703 |
| B19 | **Existence checks filtrés par NACM.** Les checks POST/PUT utilisent des lectures filtrées; une ressource existante masquée peut être traitée comme absente. | `src/router.c:2552-2564`, `src/router.c:2597-2617` | RFC 8341 §3.2.5; RFC 9110 §13.2.2; **à vérifier** |
| B20 | **Négociation des médias non conforme.** `strstr(item, "q=")` et `strtod(..., NULL)` ne valident pas complètement les paramètres; `q=0` peut sélectionner JSON au lieu de refuser la représentation; la priorité wildcard/spécifique est incorrecte et des suffixes après espace sont acceptés. | `src/encode.c:28-44`, `src/encode.c:65-80`, `src/encode.c:135-174` | RFC 9110 §12.5.1; RFC 8040 §5.2; CWE-20 |
| B21 | **Accept SSE standard rejeté.** `Accept: text/event-stream` ou `Accept: */*` reçoit 406 parce que la négociation utilise le sélecteur yang-data puis exige XML. | `src/router.c:3906-3932`; `src/encode.c:91-145` | RFC 8040 §§6.3.1, 6.4 |
| B22 | **Copie superficielle des notifications.** `lyd_dup_single(..., options=0)` sans `LYD_DUP_RECURSIVE` peut perdre les enfants avant fanout/SSE. | `src/store.c:1222`; `src/encode.c:1386` | CWE-20, CWE-682 |
| B23 | **XML SSE construit à la main.** L’enveloppe `<notification>/<eventTime>` est assemblée manuellement, contredisant la règle « UN chemin d’encodage via libyang — jamais de code JSON/XML maison ». | `src/encode.c:1512-1527`, `src/encode.c:1533-1573`; `doc/abstractions.md` | Violation d’abstraction; validité XML à vérifier avec libyang |
| B24 | **URI de monitoring incorrecte.** Le chemin codé en dur `/data/restconf-state/streams...` n’utilise pas le nom de module complet attendu `/data/ietf-restconf-monitoring:restconf-state/...`. | `src/router.c:199-206`, `src/router.c:3995-4002`, `src/router.c:4017-4018`; `yang/ietf-restconf-monitoring@2017-01-26.yang:44-150` | RFC 8040 §§6.2, 9.2; convention AGENTS.md |
| B25 | **URL externe et `Location`.** Avec l’exemple documenté `external-url = "https://proxy.example.com/restconf"`, la concaténation produit `/restconf/restconf/data/...`. Les URL longues sont tronquées silencieusement, les erreurs de `rc_router_cat()` sont ignorées et un `Location` POST de plus de 1023 octets est omis. | `src/router.c:198-207`, `src/router.c:2424-2426`; `src/main.c:175-177`; `packaging/restconf.conf:8-10` | RFC 8040 §§4.4.1, 5.1, 6.2; CWE-20 |
| B26 | **Cache-Control absent sur certaines erreurs.** Les réponses uniformes 400/413/500 générées par la couche HTTP contournent `rc_router_finish()` et n’ajoutent pas `Cache-Control: no-cache`. | `src/http.c:803-809`, `src/http.c:876-911`, `src/http.c:931-938`; `src/router.c:1692-1735` | RFC 8040 §5.5 (« every response ») |
| B27 | **Content-Length automatique sur 204/304.** La couche HTTP ajoute `content-length: 0` quand aucun header n’est fourni, y compris pour 204 et 304. | `src/http.c:774-799` | RFC 9110 §8.6 |
| B28 | **HEAD incorrect.** `HEAD /.well-known/host-meta` ne suit pas la route GET; les erreurs 401 d’auth-only appellent le routeur avec `is_head=0`, donc le corps n’est pas supprimé par HTTP. | `src/router.c:1829-1845`, `src/router.c:4040-4055`; `src/http.c:748-800` | RFC 8040 §§3.1, 4.2 |
| B29 | **OPTIONS uniforme.** Toute URI reçoit le même `Allow` et le même `Accept-Patch`, y compris pour des ressources en lecture seule ou inconnues. | `src/router.c:1154-1163`, `src/router.c:4045-4049` | RFC 8040 §4.1 |
| B30 | **`Location` non garanti.** POST peut retourner 201 sans `Location` si la référence dépasse `RC_HTTP_VALUE_MAX`; la création PUT ne pose pas ce header. | `src/router.c:2416-2431` | RFC 8040 §§4.4.1, 5.1; RFC 9110 §15.4 |
| B31 | **Validation des query incomplète.** Les valeurs vides `with-defaults=` et `fields=` sont traitées comme absentes; `fields` est validé sans décodage percent; la ressource streams ignore sa query. | `src/router.c:797-810`, `src/router.c:848-860`, `src/router.c:918-936`, `src/router.c:3847-3885`; `src/encode.c:1805-1813` | RFC 8040 §§4.8.3, 4.8.9, §6.2; RFC 3986; erratum EID 7866 |
| B32 | **Validation de configuration incohérente.** `rc_load_config()` ignore un `external-url` de mauvais type parce que `rc_config_string()` ne distingue pas absent et mauvais type; une URL trop longue après un bind valide ne réinitialise pas `out->bind`; en CLI elle est tronquée au lieu d’être rejetée. | `src/config.c:14-46`; `src/config.h:14-21`; `src/main.c:175-178` | CWE-20; contrat de `src/config.h` non respecté |
| B33 | **État et ownership incohérents.** `rc_stop_requested` n’est pas réinitialisé à l’entrée de `rc_http_serve()`; le contrat de `resp.body` dans `src/http.h` dit que HTTP le libère après flush alors que `src/http.c` le libère immédiatement après submit. | `src/http.c:915-917`, `src/http.c:1558-1567`; `src/http.h:75-77` | Bugs fonctionnels/ownership; à aligner |
| B34 | **startup ouvert en écriture.** Le routeur autorise et les tests exercent des PUT directs sur `startup`, alors que ce datastore est réservé aux données persistées dans le profil NMDA/RFC 8342. | `src/router.c:2160-2185`; `test/test_datastores.c:145-167`, `test/test_datastores.c:181-208` | RFC 8342 §5.1.1; RFC 8527 §§3.1–3.2; **écart à justifier ou corriger** |
| B35 | **Publication monitoring best-effort.** Les erreurs de contexte, construction ou push sont seulement loggées et le serveur continue; le prétendu remplacement atomique de l’architecture est faux selon B17. | `src/router.c:434-475`; `src/main.c:181-187`; `doc/architecture.md:174-180` | RFC 8040 §§9, 9.1; module et capabilities obligatoires non garantis |
| B36 | **Defaults matérialisés après le filtrage NACM.** `rc_encode_materialize_leaf_default()` peut ajouter des leaves implicites avec `lyd_new_implicit_tree()` sans second filtre NACM; un default refusé pour l’utilisateur peut être réintroduit. | `src/router.c:2111-2122`; `src/encode.c:650-692` | RFC 8341 §§3.2.4, 3.4.5; CWE-862; **à vérifier dynamiquement** |
| B37 | **Table des erreurs incomplète.** `rc_encode_error_tag` ne couvre qu’un sous-ensemble des statuts; les tags non résolus peuvent aboutir à une réponse statut-only. | `src/encode.c:1754-1779`; `src/router.c:1790-1800` | RFC 8040 §§7, 7.1; erratum EID 7311 |
| B38 | **Construction du resource streams à vérifier.** `rc_encode_streams_add_netconf()` peut créer deux fois la clé `name`; sans `external-url`, l’URI du stream est aussi relative au lieu d’une URI absolue. | `src/encode.c:1325-1335`; `src/router.c:198-207` | RFC 8040 §6.2; type YANG `inet:uri`; **à vérifier avec libyang** |

### audit-rfc — Matrice de conformité et écarts à valider
**Status:** done
**Complexity:** complex
**Export:** non

Légende : **écart** = non-conformité statique non justifiée; **dérogation actée** =
choix documenté par le propriétaire mais résidu à suivre; **partiel** = implémentation
incomplète; **à vérifier** = comportement dépendant du backend ou du déploiement.

| RFC / profil | Statut | Écarts et réserves | Références principales |
|---|---|---|---|
| RFC 8040 §§2.1–2.5, §12 — transport | Dérogation actée + à vérifier | h2c sans TLS dans le processus est acté derrière un proxy. L’exposition non-loopback, l’absence de garde-fou et les contrats certificat/identité du proxy ne sont pas prouvés. La limitation de consommation des ressources est insuffisante. | S08, S13; `packaging/haproxy/restconf.cfg`; RFC 6750 §1 |
| RFC 8040 §§3.1, 4.1–4.8 — ressources et méthodes | Écart | HEAD host-meta, OPTIONS uniforme, cardinalité POST/DELETE, `Location` non garanti, query tronquée, validation incomplète et plain patch/insert/point partiels. | B05, B28–B31; S12 |
| RFC 8040 §3.4.1 — validateurs | Écart | ETag ne dépend pas de la représentation complète, validateurs/verrous/bump utilisent running pour tous les datastores, et le ring peut laisser une version obsolète. | B08–B11 |
| RFC 8040 §§3.5.3–3.5.4 — URI et defaults | Écart | `%00`, listes à plus de 8 clés, guillemets XPath, normalisation ambiguë et defaults absents. | S11; B13–B16 |
| RFC 8040 §§3.6, 4.4.2 — RPC/actions | Partiel + à vérifier | Input/output obligatoires non validés; racine parent au lieu de l’action pour une action imbriquée. | B06–B07 |
| RFC 8040 §§6.1–6.4 — notifications | Partiel + écart | SSE partiel, Accept standard rejeté, préconditions inapplicables aux streams, absence de filtrage NACM. Les abonnements dynamiques/configurés, YANG-Push, replay, filtres et QoS de RFC 8639/8650/8641 ne sont pas implémentés. | S03, S15; B21–B23 |
| RFC 8040 §§9, 9.1, 9.2 — monitoring | Partiel + écart | Publication best-effort, URI non qualifiée, ressource API incomplète (`modules-state`, schemas et bibliothèque NMDA non complets). | B24–B25, B35; `src/encode.c:1250-1270` |
| RFC 8040 §§5.5, 7, 7.1 et erratum EID 7311 — erreurs | Partiel + écart | Corps/tag d’erreur partiel; réponses uniformes sans `Cache-Control`; documentation erronée sur le corps 401. | B26; incohérences documentaires ci-dessous |
| RFC 8527 §§3.1–3.2 — NMDA/datastores | Écart + à vérifier | `startup` est ouvert en écriture; la correspondance `/data` ↔ operational et les méthodes autorisées doivent être validées; `with-origin`/`with-defaults` operational sont annoncés mais leur sortie réelle n’est pas démontrée. | B34; `src/router.c:2140-2200` |
| RFC 8341 §§3.2–3.4 — NACM | Écart + à vérifier | Mapping PUT incorrect (latent), SSE sans filtre, mapping direct de `sub` conditionnel, contrôles globaux/recovery/groupes externes et tests non-root non prouvés. | S03, S18, S21; B19 |
| RFC 9068 §2 et §4 ; RFC 8725 — JWT | Dérogation actée + écart | `aud`, `kid` non implémentés; RS256 absent; `iat`/`jti` absents de la liste des claims requis. HMAC/keyring local est une dérogation documentée, pas une conformité RFC 9068 exhaustive. `client_id` est OPTIONAL dans RFC 9068 §2.2, contrairement à ce que certaines notes documentaires laissent entendre. | S04–S07; `doc/jwt-profile.md` |
| RFC 6750 §§1–3 — Bearer | Écart d’interopérabilité | Le parseur accepte exactement un espace après `Bearer`, alors que la grammaire utilise `1*SP`; les formes form-body/query sont exclues explicitement par le profil. | `src/auth.c:410-428`; `doc/jwt-profile.md` |
| RFC 7515 §4.1.4 ; RFC 8725 §§3.8–3.11 — signatures/clés | Écart | `kid`, rotation, sélection `<ALG>:<kid>` et issuers longs ne suivent pas le profil documenté. | S05–S07 |
| RFC 9110 §§5.6.7, 8.6, 12.5.1, 13.1–13.2, 15.4 — HTTP | Écart | HTTP-date, Content-Length sur 204/304, Accept, ETag/préconditions et `Location` présentent les écarts listés. | B09–B12, B20, B26–B30 |
| RFC 9113 §6.9.2 — HTTP/2 | Écart mémoire | Cycle de vie du provider incompatible avec flow control, EOF et `RST_STREAM`. | S01, S15 |
| RFC 8525 §3 — YANG library/NMDA | Partiel | Inventaire `modules-state`, schemas et bibliothèque NMDA incomplet; `intended`, `system` et autres datastores non supportés sont des résidus backend à documenter. | B35; matrice ci-dessus |
| RFC 6241 §§7.2, 8.5 — atomicité | À vérifier | `sr_apply_changes()` + `sr_discard_changes()` ne prouvent pas le rollback requis par le contrat. | `src/router.c:2393-2400`; tests de rollback absents |
| RFC 8342 §§5.1.1, 6.2, 7 — actions/startup/origin | Écart + à vérifier | startup en écriture; action imbriquée; encodage origin et métadonnées partiellement couverts. | B07, B34–B35 |
| RFC 7952, RFC 10099, RFC 10016 — encodages/métadonnées | Partiel | `default`, `origin`, `immutable` et encodages associés sont partiellement couverts; ne pas revendiquer une couverture exhaustive. | `doc/rfc-audit.md`; code d’encodage |
| RFC 8040 §9 et RFC 8650 §§3–3.4 — provenance YANG | À vérifier | `yang/README.md` affirme une provenance verbatim, mais l’inventaire installé et les imports des dépendances ne sont pas prouvés par le dépôt seul. | `yang/README.md`; `scripts/common.sh`; dépendances absentes |

**Points explicitement à vérifier dynamiquement avant de conclure :** sémantique exacte de
`/data`, URI d’action sous `/ds`, `with-defaults`/`with-origin` operational, filtrage NACM
des lectures et écritures avec un utilisateur non recovery, claims JWT dupliqués et
comportement de `typ`/leeway/issuer dans libjwt 3.8.0, réutilisation de
`sub->subscription` pour plusieurs modules, nombre réel de workers sysrepo, validité des
URI relatives/absolues SSE et absence de corps sur 304. Les textes des errata EID
5255/6277/7311/7866 et EID 6367/6379 ne sont pas fournis dans le dépôt ; leurs citations
doivent être confrontées aux pages RFC Editor.

### audit-doc — Incohérences entre documentation et sources
**Status:** done
**Complexity:** complex
**Export:** non

| Documentation / source | Incohérence constatée |
|---|---|
| `doc/architecture.md` | Décrit des headers copiés alors que `src/http.c` utilise des `nghttp2_rcbuf` ref-counted; dit que le corps pré-auth est encore assemblé alors que `drop_body` est implémenté; nie l’existence de souscriptions de notifications alors que `src/store.c`, `src/router.c` et SSE existent; parle encore de l’ancien flux RPC `/ds` alors que `/operations` est implémenté. |
| `doc/rfc-audit.md` | `root-auth` dit que `/restconf` est servi sans authentification alors que `src/router.c:3781-3797` authentifie d’abord; le challenge Bearer est dit en attente alors que `src/router.c:1815-1823` l’implémente. |
| `doc/jwt-profile.md` | Challenge dit en attente alors qu’il est implémenté; backend fichier décrit comme `hex(iss)` + `<ALG>_<kid>` alors que le code utilise `iss` brut et seulement `RESTCONF_JWT_ALG`; NCID décrit comme hardcodé à 0 alors que `id->nc_id` est transmis via `rc_store_session_set_orig()`; la liste des claims requis dans `src/auth.h` ne contient pas `aud`; `client_id` est présenté comme requis alors que RFC 9068 §2.2 le classe OPTIONAL. |
| `README.md` | Présente intégration, e2e et fuzzing comme restant à réaliser alors que `test/e2e/`, la CI e2e et `fuzz/` existent. |
| Groupe `nacm-8341` | `filtered-reads` est `done` mais son texte dit `in_progress`; `apply-in-flux` est `done` et affirme que la table est exacte alors que le mapping PUT du code est incorrect; `filtered-notifications` est `blocked` alors que SSE est exposé; les lignes 120-123 disent 401 sans corps alors que RFC 8040 §7.1 et le code incluent 401 (l’exception est 403). |
| Groupe `profile-actions` | `bearer-401-challenge` est `in_progress` et la documentation dit en attente alors que le code existe. |
| Groupe `notification-actions` | `notification-sse` est `todo` alors qu’une implémentation SSE partielle existe. |
| `doc/coverage-2027-01-01.md` | Mentionne un RPC `xfail(strict)` alors que le `test/e2e/test_e2e_oven.py` actuel n’en a plus; le rapport est antérieur au HEAD et ne doit pas être présenté comme une mesure actuelle. |
| `doc/abstractions.md` | Affirme « aucun JSON/XML maison », contredit par l’enveloppe SSE manuelle de `src/encode.c`. |
| `src/main.c:10-12`, `src/router.c:24-29` | Les commentaires disent que edit/RPC et erreurs structurées ne sont pas câblés et que toute query de mutation est rejetée, alors que les flux existent et que `insert`/`point` sont acceptés par `rc_router_edit_query_allowed()`. |
| `AGENTS.md` | Mentionne des tests unitaires cmocka alors que CMake et la CI utilisent Criterion (`CMakeLists.txt:241-249`; `.github/workflows/ci.yml`). |
| `doc/dependencies.md`, `test/test_integration.c` | Affirment que les exemples/plugins sysrepo sont désactivés alors que `scripts/bootstrap.sh:71-75` active `ENABLE_EXAMPLES` et `ENABLE_SYSREPO_PLUGIND`, et que le gate e2e en dépend. |
| Archives de roadmap | Se contredisent sur NO_THREAD/worker, `nc-id`, exposition des datastores et `operation-uri` (marqué `done` alors que le texte demande encore des corrections). |
| `doc/architecture.md:174-180`, `src/store.h:111-118` | Affirment un remplacement operational atomique alors que `src/store.c:241-278` arrête l’ancien push avant de valider le nouveau. |
| `src/router.h:9-12` | Promet un 401 uniforme alors que les chemins/queries/datastores sont validés avant `rc_router_flux_begin()`. |
| `packaging/restconf.conf`, `doc/reverse-proxy.md` | L’exemple `external-url` avec `/restconf` est incompatible avec la concaténation `external_url + root` du routeur (duplication du préfixe). |
| `packaging/systemd/restconf.service`, options CMake | L’unité code en dur `/usr/sbin/restconf`, `/etc/restconf` et `/var/lib/restconf` alors que CMake permet de changer ces chemins; `ReadWritePaths` ne couvre pas les chemins sysrepo nécessaires. |

### audit-tests — Tests, CI, scripts et supply chain
**Status:** done
**Complexity:** complex
**Export:** non

| ID | Constat | Preuves | Références |
|---|---|---|---|
| T01 | **Le gate fuzzing masque les crashes.** `run_harness()` exécute le fuzzer dans un pipeline avec `tail -3`; sans `pipefail`, le code de sortie du fuzzer est masqué par celui de `tail`. | `scripts/fuzz.sh:21`, `scripts/fuzz.sh:87-90` | CWE-252, CWE-754 |
| T02 | **Sanitizer CI désactive les leaks.** `ASAN_OPTIONS` impose `detect_leaks=0`; les fuites identifiées ne sont pas couvertes par ce gate. | `.github/workflows/ci.yml:219-240` | CWE-772; ne pas prétendre à une couverture leak |
| T03 | **CTest et jobs peuvent réussir sans tests effectifs.** Les appels `ctest` n’utilisent pas `--no-tests=error`; la création des tests dépend de Criterion/dpkg-deb; plusieurs tests sont sautés si sysrepo est absent; la CI ne se déclenche pas sur `pull_request`. | `.github/workflows/ci.yml:6-9`, `:105`, `:231`; `CMakeLists.txt:247-295`; `scripts/gcc16-build.sh:53`; `scripts/coverage.sh:35` | CWE-754 |
| T04 | **Gates statiques potentiellement non bloquants.** `cppcheck` n’a pas `--error-exitcode` et `clang-tidy` n’a pas `--warnings-as-errors`; la CI format utilise `src/*.c test/*.c` et exclut les headers alors que la cible CMake les inclut. | `CMakeLists.txt`, `.github/workflows/ci.yml` | CWE-754 |
| T05 | **Supply chain non vérifiable.** Dépendances clonées par tags mutables sans commit/signature, `pip install lizard` non épinglé, actions GitHub par tags plutôt que SHA, dépendances Python avec bornes basses. | `scripts/bootstrap.sh:13-25`, `:90-93`; `.github/workflows/ci.yml`; `test/e2e/requirements.txt` | CWE-494, CWE-829 |
| T06 | **Bootstrap destructeur.** Chaque exécution supprime `$PREFIX/sysrepo-repo` et `$PREFIX/shm`, contredisant le contrat d’idempotence et pouvant effacer l’état de dev. | `scripts/bootstrap.sh:58-61`; `doc/dependencies.md:84-86` | Perte de données de dev; chemins non canonicalisés avant `rm -rf` |
| T07 | **Injection potentielle dans `setup.sh`.** Des commandes sont construites avec `eval` à partir de chemins/options non protégés; des valeurs contrôlées par l’intégrateur peuvent injecter des commandes, souvent en root. | `scripts/setup.sh:26-45`, `:52-65`, `:128-145` | CWE-78 |
| T08 | **`DESTDIR` ne isole pas la provisioning sysrepo.** CMake exécute le script staged avec `$ENV{DESTDIR}`, mais `setup.sh` ne préfixe que les chemins sources et appelle `sysrepoctl` sans confiner sa cible. | `CMakeLists.txt:201-236`; `scripts/setup.sh:18-19`, `:128-145` | CWE-73; risque de modification du sysrepo réel de l’hôte |
| T09 | **Paquet de production potentiellement incomplet.** Le test packaging configure `RESTCONF_JWT_KEYRING=OFF`; `make-deb.sh` ne vérifie ni keyring ni options sanitize/coverage. Le fichier `control` ne déclare pas `libkeyutils`/l’outil `sysrepoctl`; le postinst ignore la provisioning si l’outil est absent. | `test/test_packaging.sh:30-36`; `scripts/make-deb.sh:35-49`; `packaging/debian/control:7`; `packaging/debian/postinst:20-29` | CWE-798, CWE-754; **à vérifier sur un système propre** |
| T10 | **Gate e2e destructeur et exposé.** `cleanup()` fait `pkill -x sysrepo-plugind` globalement; le proxy écoute sur `*:$PROXY_PORT`; une clé JWT publique et le recovery user `root` sont utilisés; TLS e2e utilise `verify=False`. | `scripts/e2e-gate.sh:36-39`, `:62-70`, `:92-145`; `test/e2e/conftest.py:34-38` | CWE-798; risque de disruption et d’accès privilégié sur un runner partagé |
| T11 | **Unité systemd incompatible avec les options d’installation.** Chemins codés en dur et `ProtectSystem=strict` avec seulement `/var/lib/restconf` en écriture; les chemins sysrepo ne sont pas inclus. | `packaging/systemd/restconf.service:10`, `:17-18`; `CMakeLists.txt:62-79`, `:185-188` | Échec de démarrage ou éditions en lecture seule selon déploiement |
| T12 | **Validation de configuration incohérente.** Mauvais type `external-url` ignoré, URL longue tronquée, erreurs non réinitialisées. | `src/config.c:14-46`; `src/main.c:175-178`; `test/test_config.c:133-142` | CWE-20 |
| T13 | **Gate de couches faux vert possible.** `scripts/layer-check.sh` n’a pas `set -e`, ne transforme pas certains échecs de lecture en erreur et peut réussir sur un `SRC_DIR` invalide; le filtrage des commentaires est incomplet. | `scripts/layer-check.sh:12`, `:17-20`, `:52`, `:66-70` | CWE-754 |
| T14 | **Buffer de test sous-alloué.** `craft()` alloue `strlen(payload)+strlen(extra)+16`, mais le format exige environ 23 octets supplémentaires; certains tests négatifs peuvent réussir par troncature plutôt que par la condition annoncée. | `test/test_auth.c:133-142`, `:350-390` | CWE-20; couverture des cas négatifs invalide |
| T15 | **Mutateur JWT peu représentatif.** `_NOW` fixe les tokens à 1700000000, donc la majorité sont expirés à la date de l’audit; le post-process base64url non strict peut re-signer des signatures invalides. | `fuzz/mutators/auth_mutator.py:38`, `:57-60`, `:113`, `:140-152`; `fuzz/README.md:87-91` | Couverture fuzz insuffisante; RFC 7519 §4.1.4 |
| T16 | **Mesure de couverture non probante.** `scripts/coverage.sh` prend le maximum par fichier entre deux jeux d’objets au lieu de combiner les ensembles de lignes; le rapport est antérieur au HEAD. | `scripts/coverage.sh:64-101`; `doc/coverage-2027-01-01.md:31-36` | CWE-754 |
| T17 | **Tests packaging faibles.** `early-data` est vérifié par présence de texte plutôt que absence d’une directive active; postinst et dépendances ne sont pas exécutés; HAProxy est seulement vérifié si l’outil est présent. | `test/test_packaging.sh:89-102`, `:104-130` | CWE-754 |
| T18 | **Clés de test non ignorées.** `test-keys/` n’est pas dans `.gitignore` alors que les scripts y créent des clés. | `.gitignore`; `scripts/e2e-gate.sh`; `test/test_auth.c` | Risque de commit de secrets de test |
| T19 | **Couverture fonctionnelle insuffisante.** Pas de tests négatifs NACM non-root pour lectures/écritures/RPC, pas de tests SSE multi-utilisateurs, grandes réponses avec flow control/`RST_STREAM`/fermeture SSE, ETag/préconditions, `aud`, `kid`, rotation, traversal ou queries `%00`/longues; les fuzzers ne couvrent pas les callbacks nghttp2 réels ni la fermeture SSE. | `test/test_integration.c:105-110`; `test/e2e/conftest.py`; `test/test_http.c`; `test/test_notifications.c`; `test/test_query.c`; `fuzz/fuzz_bind.c:18-30`; `doc/coverage-2027-01-01.md` | Lacunes à combler |
| T20 | **Tests qui entérinent des bugs.** Le test du prédicat attend qu’il soit ignoré; le test NACM attend le mapping PUT incorrect; le test auth utilise le chemin de clé brut au lieu du format documenté. | `test/test_encode_tree.c:531-549`; `test/test_nacm.c:55-85`; `test/test_auth.c:35-54` | CWE-20, CWE-863; corriger les tests avec le code |
| T21 | **AFL ne détecte pas les hangs.** Le script AFL ne vérifie que les crashes, pas les timeouts/hangs. | `scripts/afl-fuzz.sh:144-150` | CWE-400, CWE-754 |
| T22 | **Tests e2e fragiles et état partagé.** Les tests partagent running/candidate et acceptent plusieurs codes d’erreur pour une lecture seule; cela peut laisser passer un RPC sans effet ou une erreur incorrecte. | `test/e2e/test_e2e_oven.py:57-77`, `:88-94`, `:104-142` | CWE-754; isolation et assertions à renforcer |

### audit-priorites — Priorisation et reproductions attendues
**Status:** done
**Complexity:** complex
**Export:** non

**P0 — sécurité/mémoire :** corriger S01/S02 avant toute exposition; traiter S03, S04,
S05, S06, S07, S08, S09 et S22–S24. Ajouter des tests ASan pour une réponse HTTP/2 supérieure à 65535
octets avec `WINDOW_UPDATE` différé et `RST_STREAM`, et pour la fermeture/RST d’un stream
SSE. Tester deux utilisateurs NACM avec des règles différentes sur le fanout.

**P1 — intégrité des données :** corriger B03/B04/B05/B08/B09/B10/B36 et S11/S12. Ajouter un
e2e PUT sur `/temperature` qui vérifie que les frères de `oven:oven` restent intacts;
tester candidate/startup avec leurs propres validateurs et verrous; tester `%00`, les
queries de plus de 255 octets et les listes à 9 clés.

**P2 — notifications, erreurs et déploiement :** corriger B21–B27, B35 et B37–B38, puis les points T01–T22.
Tester une notification avec enfants complets après duplication/fanout, les erreurs HTTP
uniformes, le contenu 204/304, le packaging sur une installation propre et le démarrage
systemd avec les chemins réels.

**Reproductions dynamiques nécessaires :** UAF/double free sous ASan; effet de
`sr_edit_batch()` sur les siblings; action imbriquée et contrôle NACM; mapping NACM runtime;
rollback RFC 6241; `aud`/`kid`/rotation; keyring avec payload supérieur à 512 octets;
`with-defaults`/`with-origin`; nombre réel de threads et propriété des subscriptions
sysrepo. Ces tests n’ont pas été exécutés dans cette passe.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Audit | Quels constats sont confirmés sans exécution ? | Uniquement les constats statiques cités avec leurs lignes; aucun exploit, build ou gate n’a été exécuté. |
| 2027-01-01 | Audit | Les dérogations documentées sont-elles confondues avec des failles ? | Non : elles sont marquées « dérogation actée » ou « choix local à documenter/reconsidérer » et distinguées des écarts non justifiés. |
