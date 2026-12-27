# Profil JWT — validation

Décisions du propriétaire consignées dans les groupes `jwt-profile` et
`profile-actions`. Le service d’authentification/émetteur est hors du serveur
RESTCONF ; les contrats d’émission et de provisionnement sont décrits ici pour
que les deux côtés s’alignent.

> **Arbitrages du 2026-12-18 et du 2026-12-27 :** le propriétaire conserve un profil
> local avec HMAC symétrique et des clés dans un **user keyring partagé entre
> les containers** d’authentification et RESTCONF sur la même machine. Ce choix
> est une dérogation explicite à la cible exhaustive RFC 9068/RFC 6750, pas une
> alternative conforme. `aud` doit identifier `restconf` ; l’absence ou toute
> autre audience produit 401. Les règles ci-dessous séparent cette cible décidée
> de l’implémentation actuelle, qui ne vérifie pas encore `aud` ni `kid`. Une
> propriété post-quantique ne doit pas être déduite automatiquement du seul choix
> HMAC.

## Règles

1. **Algorithme** : symétrique, configurable à la compilation (option CMake `RESTCONF_JWT_ALG`,
   défaut `HS256` ; valeurs admises `HS256` | `HS384` | `HS512`). Jamais `alg:none`.
   Encodage libjwt : `jwt_checker_setalgs({choix})` — l'allowlist bloque aussi
   la dégradation `alg:none`. **Décision du 2026-12-18 :** ce profil HMAC local
   est conservé ; RS256 n’est pas supporté par ce profil et la non-conformité
   à RFC 9068 §2.1 reste explicitement documentée.
2. **Clés** : symétriques stockées dans un **user keyring Linux** — jamais de
   fichier de clé en clair en production. La racine configurable (défaut
   `restconf`) contient un sous-keyring par issuer. Le `iss` exact sélectionne
   ce sous-keyring. La même clé d’équipement sert à signer les access tokens
   RESTCONF et ceux du site statique ; l’audience empêche qu’un token destiné au
   site soit accepté par RESTCONF.
3. **Sélection** : le serveur lit `iss` et l’en-tête protégé `kid` avant la
   vérification pour sélectionner seulement une clé candidate : sous-keyring
   `<iss>`, puis clé de type noyau `user` dont la description est
   `<ALG>:<kid>`. Ces champs non vérifiés n’autorisent jamais une requête ; la
   signature est ensuite validée par libjwt. `kid` doit être borné avant la
   recherche (format recommandé `[A-Za-z0-9_-]{1,64}`) ; `kid` absent, inconnu
   ou invalide → 401. Les sous-keyrings provisionnés constituent la liste
   locale des issuers autorisés : aucun nom de domaine ni seconde valeur
   d’issuer attendue n’est configuré. Le service d’authentification et
   RESTCONF sont deux services système du même équipement ; la clé du
   sous-keyring correspondant à `iss` doit vérifier la signature. Un issuer
   sans sous-keyring provisionné échoue à la sélection et reçoit 401.
4. **Rotation et fraîcheur** : une clé par équipement est renouvelée toutes
   les 5 minutes et expire après 10 minutes dans le keyring. Les deux générations
   coexistent pendant leur recouvrement ; chaque `kid` identifie une génération
   distincte. La clé candidate est **relue à chaque validation**. L’émetteur doit
   donner aux tokens une durée de vie qui ne dépasse pas celle de la clé qui les
   a signés ; le plafond précis de durée de token reste à confirmer.
5. **Claims requis** : `iss`, `sub`, `exp` et `aud`. L’audience attendue est
   `restconf` : elle doit être présente et identifier ce serveur de ressources,
   sinon 401. Cette décision du 2026-12-27 est prise pour RFC 9068 §4 et RFC
   8725 §3.9 ; **le code actuel n’effectue pas encore le contrôle `aud`**. Les
   claims `client_id`, `iat` et `jti` restent absents du profil local et sont
   des écarts à RFC 9068 §2.2.
   Leeway `exp`/`nbf` : **tolérance 0** (propriétaire, 2026-12-16) — service d'auth
   local dont l'horloge peut ne pas être à jour au démarrage ; on reste strict
   plutôt que de tolérer un token expiré. **Audit :** RFC 9068 §4 autorise une
   petite leeway pour l’horloge ; tolérance zéro est donc un choix strict du
   propriétaire, pas une obligation du RFC.
6. **Identité** : claim `sub` (string), extraite **après** vérification →
   identité pour NACM (mapping JWT→utilisateur : groupe `nacm-8341`, point
   `map-identity` — séparé). `iss` reste disponible pour audit/mapping.
7. **Erreurs RESTCONF** : 401 pour l’authentification. Sans token, renvoyer
   `WWW-Authenticate: Bearer` sans paramètre `error` ; si un token fourni est
   invalide, ajouter `error="invalid_token"`. Ne pas envoyer
   `error_description` ni une cause cryptographique au client. Un refus NACM
   suit séparément le contrat de la méthode. **État actuel :** le serveur ne
   pose pas encore le challenge. Seule `Authorization: Bearer` est retenue ;
   form-body et query sont exclus explicitement du profil.
8. **Taille** : `jwt_checker_setmaxsize` borné — défaut 16384 octets,
   configurable. Le défaut libjwt (1 MiB) est trop large pour un profil
   RESTCONF.
9. **typ** : **pin `typ` = `at+jwt`** (propriétaire, 2026-12-16 — access token, RFC
   9068). Appliqué via `jwt_checker_expect_typ(checker, "at+jwt")` — comparaison
   insensible à la casse, tolère le préfixe `application/` ; c'est la défense
   standard contre la confusion inter-JWT (RFC 8725 §3.11).
   **Audit :** RFC 9068 §4 accepte explicitement `at+jwt` ou
   `application/at+jwt`, tandis que §2.1 recommande `at+jwt` pour l’émetteur et
   l’exemple §3 utilise `at+JWT`. La comparaison insensible à la casse est donc
   une interprétation à documenter, pas une violation automatique ; RFC 6838
   seul ne suffit pas comme référence de validation du préfixe.
10. **Lecture** : **libkeyutils** (dépendance système —
    `libkeyutils-dev` ; runtime `keyutils`/`libkeyutils1` déjà présents côté dev). Lecture via
    l'API keyutils — pas de spawn de `keyctl`, pas de lecture de fichier.
11. **Horloge** : `exp` vérifié par libjwt contre l'horloge système du processus
    ; pas de source d'horloge externe. Le service d'auth est local et son
    horloge peut ne pas être à jour au démarrage — d'où la tolérance 0 (règle 5)
    plutôt qu'un leeway qui accepterait des tokens expirés.
12. **Pas de TLS ici** : le profil ne porte que sur la validation ; le transport
    reste h2c derrière le reverse proxy.

## Audit RFC 9068 — 2026-12-18

Le pin `typ = at+jwt` et la décision `aud=restconf` ne suffisent pas à faire du
profil local un profil RFC 9068 conforme. Le propriétaire a acté la dérogation
HMAC/keyring local le 2026-12-18 ; les écarts suivants restent documentés :

| Sujet | Profil actuel | Référence et conséquence |
|---|---|---|
| Algorithmes | HS256/HS384/HS512 uniquement | RFC 9068 §2.1 exige RS256 parmi les algorithmes supportés pour un serveur conforme ; l’asymétrique est RECOMMENDED, pas imposé à chaque token. |
| Claims | Cible décidée : `iss`, `sub`, `exp`, `aud`; `aud` doit identifier `restconf`. Implémentation actuelle : ne contrôle pas encore `aud`. `client_id`, `iat`, `jti` restent absents. | RFC 9068 §2.2 requiert ces claims ; §4 demande la validation de `aud` ; RFC 8725 §3.9 traite la validation de l’audience. |
| Émetteur et clés | `iss` sert à choisir le sous-keyring local provisionné, puis `kid` la clé ; la signature doit valider avec cette clé. Les sous-keyrings provisionnés sont la liste locale d’issuers autorisés. Aucun domaine ou issuer attendu distinct n’est configuré : l’émetteur et RESTCONF sont deux services système du même équipement. | RFC 9068 §4 exige l’issuer exact attendu et prévoit AS Metadata SHOULD ou OpenID Connect discovery MAY. Le profil local lie l’issuer aux clés par le provisionnement du sous-keyring, sans domaine externe ; c’est la source de confiance locale. RFC 8725 §3.8 rappelle de lier les clés à l’issuer. |
| Audience | Décision cible `aud=restconf`; il s’agit de l’identifiant logique du service RESTCONF, pas d’un nom de domaine. Le contrôle est absent du code actuel. | RFC 9068 §4 exige de valider que `aud` contient l’identifiant attendu du serveur de ressources ; RFC 8725 §3.9 traite aussi la validation de l’audience. |
| Rotation de clés | Clé unique par équipement, nouvel identifiant `kid` toutes les 5 min, expiration keyring à 10 min ; l’émetteur et le serveur statique partagent la clé. | `kid` identifie la clé (RFC 7515 §4.1.4) ; le serveur doit conserver les anciennes clés jusqu’à leur expiration pour terminer le recouvrement de rotation. |
| `typ` | Comparaison insensible à la casse et tolérance du préfixe `application/` | RFC 9068 §4 accepte `at+jwt` ou `application/at+jwt` ; §2.1 recommande `at+jwt` à l’émetteur et l’exemple §3 utilise `at+JWT`. La casse est une interprétation à documenter, pas une violation automatique. |
| Leeway `exp` | Tolérance 0 | RFC 9068 §4 autorise une petite leeway ; le choix strict du propriétaire est documenté, pas présenté comme une obligation RFC. |
| Chiffrement et claims d’authentification | Non documentés | RFC 9068 §4 couvre le déchiffrement si le chiffrement a été négocié et les claims d’authentification §2.2.1–§2.2.3 le cas échéant ; ils doivent être inclus dans l’inventaire des options. |
| Méthodes Bearer | `Authorization: Bearer` seul est retenu ; form-body et query sont exclus explicitement | RFC 6750 §§2.2–2.3 permettent ces méthodes sous conditions, mais leur exclusion est une dérogation actée à la cible exhaustive ; voir `bearer-methods`. |
| Erreurs | Sans token : challenge sans `error`; token invalide : `error="invalid_token"`. Implémentation du challenge en attente. | RFC 9068 §4 renvoie à RFC 6750 §3–§3.1 ; RFC 6750 §3.1 indique de ne pas inclure un code d’erreur quand aucun token n’a été fourni. RFC 8040 §7.1 exclut 403, pas 401, du corps d’erreur SHOULD. |

Le profil local HMAC/keyring est conservé par décision du propriétaire, mais
il ne couvre pas la cible **toutes les options** de RFC 9068/RFC 6750 : RS256,
`client_id`/`iat`/`jti`, les sources de clés standard, le chiffrement et les
claims d’authentification le cas échéant restent des résidus. Le contrôle
`aud=restconf` est décidé mais non implémenté. Form-body/query sont exclus
explicitement ; le challenge reste à implémenter. Le refresh `/auth` appartient
à l’émetteur et est documenté séparément. Toute revendication de conformité
exhaustive doit mentionner ces dérogations.

## Structure de sortie

Après vérification réussie, la couche `auth` expose :

- `sub` (string) — identité, alimente NACM ;
- `iss` (string) — disponible pour audit et mapping ;
- `alg` — disponible pour audit.

Tout échec d’authentification → 401 sans donnée extraite. Sans token, le
challenge est `WWW-Authenticate: Bearer` ; un token présent mais invalide ajoute
`error="invalid_token"`, sans `error_description`. **État actuel :** le serveur
ne pose pas encore ce challenge (`bearer-401-challenge`). Le refresh token via
`/auth` appartient au service d’authentification et reste un flux OAuth distinct.

## Refresh token `/auth` — flux distinct

`/auth` appartient à l’émetteur, hors du serveur RESTCONF. Le client peut y
utiliser un refresh token selon le flux OAuth 2.0 de RFC 6749 §6 ; la rotation et
la révocation sont définies par l’émetteur (RFC 7009 pour la révocation). Ce flux
ne remplace pas le challenge du 401 RESTCONF. Le serveur RESTCONF ne définit ni
la requête ni la réponse de `/auth`.

## Contrat de provisionnement (à documenter, non automatisé)

Le serveur **lit** le user keyring ; il ne crée rien. Le provisionnement doit
partager le keyring avec les containers d’authentification et RESTCONF, fournir
les clés et conserver l’ancienne génération pendant le recouvrement. Le choix du
keyring local est acté ; AS Metadata (SHOULD) et OpenID Connect discovery (MAY)
restent les mécanismes de RFC 9068 §4 non implémentés dans ce profil. Pour une
cible RFC 9068 complète, RS256 imposerait de revoir les clés symétriques
actuelles.

Provisionnement attendu (par
l’intégrateur, hors processus) :

- **Racine** : keyring nommé = valeur de `RESTCONF_JWT_KEYRING_ROOT` (défaut
  `restconf`), provisionnée dans le **user keyring partagé** des containers
  d’authentification et RESTCONF ; le serveur la cherche là par nom
  (`keyctl_search(KEY_SPEC_USER_KEYRING, "keyring", <racine>, 0)`).
- **Sous-keyring** : un par émetteur connu ; description = valeur exacte de
  `iss`. Ne pas appliquer l’ancienne limite de 31 caractères : pour `add_key(2)`
  et `keyctl_search(2)`, 32 octets concernent le paramètre `type`, tandis que
  la description est limitée à 4096 octets, terminateur NUL compris. Le
  provisionnement borne donc `iss` à 4095 octets UTF-8 au plus. Sources :
  [add_key(2)](https://man7.org/linux/man-pages/man2/add_key.2.html) et
  [KEYCTL_SEARCH(2)](https://man7.org/linux/man-pages/man2/KEYCTL_SEARCH.2const.html).
- **Clé** : dans le sous-keyring ; type noyau **`user`** (type `key` indisponible
  sur le noyau cible — « Required key not available » ; correction consignée le
  2026-12-16) ; description = `<ALG>:<kid>` (ex. `HS256:device-key-42`) ;
  contenu = **octets bruts** de la clé symétrique. `kid` est distinct à chaque
  génération. Sa valeur est bornée avant toute recherche.
- **Rotation** : une clé par équipement est renouvelée toutes les 5 minutes et
  expire après 10 minutes ; garder les deux générations valides pendant leur
  recouvrement. La même clé sert aux tokens RESTCONF et au site statique. La
  relecture à chaque validation permet de voir immédiatement un provisionnement
  ou une expiration.

## Backend fichier (test/CI uniquement)

Option CMake `RESTCONF_JWT_KEYRING=OFF` (défaut **ON** — production) sélectionne
un backend fichier **réservé aux tests/CI** — jamais pour la production. Quand
il est sélectionné : libkeyutils n'est ni requis ni lié ; le configure émet un
avertissement explicite.

- **Format cible** : répertoire (option CMake `RESTCONF_JWT_FILE_KEY_DIR`,
  défaut `test-keys`) avec un fichier par couple issuer/clé. Le chemin utilise
  l’hexadécimal des octets UTF-8 de `iss`, puis `<ALG>_<kid>` (ex.
  `test-keys/68747470733a2f2f617574682e6578616d706c65/HS256_device-key-42`).
  Chaque fichier contient la clé symétrique **en hexadécimal** (majuscules ou
  minuscules admises, saut de ligne terminal toléré), décodée sur au plus 512
  octets. L’encodage hex évite que `iss` puisse former un chemin arbitraire.
- **Sélection** : identique au keyring — parse non vérifié de `iss` et `kid`,
  lookup du fichier `<dir>/<hex(iss)>/<ALG>_<kid>`, décodage hex, puis même
  vérification libjwt. Issuer/key inconnus, `kid` absent ou malformé → 401.
- **Fraîcheur** : relue à chaque validation (identique au keyring).
- **Provisionnement en CI** : écrire les fichiers (script de test, hors
  processus) ; permissions attendues : lisibles par le processus de test
  uniquement.
- Le keyring reste le seul backend de production ; le backend fichier n'est
  sélectionnable qu'à la compilation (pas de commutateur runtime).

## Écarts résiduels de la dérogation actée

- Alignement RFC 9068/RFC 6750 non réalisé : RS256 non supporté ;
  `client_id`/`iat`/`jti` absents ; aucun domaine ou issuer attendu externe
  n’est configuré, les sous-keyrings provisionnés font office de liste locale
  d’issuers autorisés ;
  contrôle `aud=restconf` décidé mais non implémenté ; leeway 0 ; source locale
  de clés au lieu d’AS Metadata/OpenID discovery ; chiffrement et claims
  d’authentification non couverts le cas échéant. Form-body/query sont exclus
  explicitement ; le challenge reste à implémenter. `/auth` appartient à
  l’émetteur et son contrat n’est pas défini par ce serveur (**résidus**,
  `jwt-rfc9068`, `bearer-methods`).
- Mapping `sub` → utilisateur NACM — **résolu** (propriétaire, 2026-12-16 :
  `sub` passé tel quel à `sr_nacm_set_user` ; groupe `nacm-8341`, point `map-identity`).
## Propagation d'origine — contrat NCID (émetteur)

Contexte : sysrepo propage l'origine des changements aux abonnés de
notifications via `orig_name` + `orig_data` (champs plats de la session, lus par
`modinfo.c:3872/3888` pour construire `changed-by` dans
`ietf-netconf-notifications:netconf-config-change`). Seule exception
comportementale par programme : `netopeer2` — layout packé attendu :

- `orig_name` = `"netopeer2"` (chaîne exacte — comparaison par `strcmp`) ;
- `orig_data` = `[count:u32][size:u32][chunk]...` — exactement **2 chunks** :
  - chunk #1 : `sizeof(uint32_t)` = 4 octets — **NCID** (uint32) ;
  - chunk #2 : `strlen(username) + 1` octets — **username NUL-terminé**.

Lecture côté sysrepo (`modinfo.c:3871-3896`) :

- assertion `((uint32_t *)orig_data)[0] == 2` ;
- `nc_user = ((char *)orig_data) + 16` (après count + size + chunk1 size +
  chunk1) ;
- `session-id = ((uint32_t *)orig_data)[2]` (le NCID du chunk #1).

Consommation : `changed-by/username` = JWT sub ; `changed-by/session-id` =
NCID (affiché tel quel dans la notification). `orig_sid` est automatique (notre
`session->sid`, écrit en tête de l'événement par `shm_sub.c:782-843`) et sert à
la reconstruction côté abonné uniquement.

### Existe-t-il un claim JWT standard pour porter le NCID ?

Non. Les claims standard (RFC 7519) ne portent aucun entier 32 bits de session :

- `jti` — identifiant unique du token, mais **string** (pas uint32) ;
- `sid` — **n'existe pas** dans JWT ;
- `iat`/`nbf`/`exp` — timestamps, pas des identifiants de session ;
- `sub` — l'identité (déjà propagée comme username) ;
- `iss` — l'émetteur.

### Décision propriétaire : claim `nc-id`

Un claim propriétaire **`nc-id`** porte un **uint32 par session d’édition**.
Tous les tokens d’une même session portent le même identifiant ; des sessions
différentes ont des identifiants distincts. La valeur **0** signifie absent.

- **Type** : nombre JSON (entier) — libjwt lit les nombres via
  `jwt_claim_get` avec `JWT_VALUE_INT` (`jwt_long_t` = `long long`) ;
- **Sémantique** : identifiant unique de session d’édition, pas de token. Il
  reste stable pendant la session et n’est pas réutilisé tant que les événements
  associés existent ;
- **Absence** : si le claim est absent du token, le serveur RESTCONF pousse
  **NCID = 0** (comportement actuel — aucun session NETCONF n'existe) ;
- **Consommation côté RESTCONF** (à implémenter — hors scope de cette
  documentation) : extraire `nc-id` après vérification (même chemin que `sub`),
  le passer à `rc_store_session_set_orig` au lieu de 0.

### Ce que l'émetteur doit faire

1. Mint le même claim `nc-id` dans chaque access token associé à une session,
   portant l’identifiant uint32 **unique de cette session** (ex. compteur
   atomique par processus d'auth ou identifiant de session d’édition).
2. Ne PAS réutiliser `jti` — il est string et sémantiquement différent
   (identifiant du token, pas de la session).
3. Si le claim est absent (token émis avant ce contrat), le serveur RESTCONF
   pousse NCID = 0 — comportement toléré, pas une erreur.
4. Ne PAS mettre de secret dans `nc-id` — il est propagé aux abonnés de
   notifications (visible dans `changed-by/session-id`).

### Ce que le serveur RESTCONF fait aujourd'hui

`rc_store_session_set_orig` pousse **NCID = 0** en dur (aucun session NETCONF
n'existe) + JWT sub comme chunk #2. L'extraction de `nc-id` et son passage à
`sr_session_push_orig_data` sont **programmés** (groupe `sysrepo-8527`, point
`session-lifecycle` — à consigner) mais **non implémentés** à ce jour.
