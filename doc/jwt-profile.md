# Profil JWT — validation

Décisions propriétaire du 2026-12-16 (Q&A du groupe `jwt-profile`). Émetteur hors scope —
rien ci-dessous ne suppose son implémentation.

> **Arbitrage interactif du 2026-12-18 :** le propriétaire conserve un profil
> local avec HMAC symétrique et des clés dans un **user keyring partagé entre
> les containers** d’authentification et RESTCONF sur la même machine. Ce choix
> est une dérogation explicite à la cible exhaustive RFC 9068/RFC 6750, pas une
> alternative conforme. Les règles ci-dessous décrivent cet état local ; les
> écarts résiduels restent dans `jwt-rfc9068` et `bearer-methods`. Une propriété
> post-quantique ne doit pas être déduite automatiquement du seul choix HMAC.

## Règles

1. **Algorithme** : symétrique, configurable à la compilation (option CMake `RESTCONF_JWT_ALG`,
   défaut `HS256` ; valeurs admises `HS256` | `HS384` | `HS512`). Jamais `alg:none`.
   Encodage libjwt : `jwt_checker_setalgs({choix})` — l'allowlist bloque aussi
   la dégradation `alg:none`. **Décision du 2026-12-18 :** ce profil HMAC local
   est conservé ; RS256 n’est pas supporté par ce profil et la non-conformité
   à RFC 9068 §2.1 reste explicitement documentée.
2. **Clés** : symétriques stockées dans un **user keyring Linux** — jamais de
   fichier de clé en clair. Topologie actée le 2026-12-18 : le keyring est
   partagé entre les deux containers (authentification et RESTCONF) sur la même
   machine ; la racine configurable (défaut `restconf`) contient **un
   sous-keyring par émetteur connu** et la clé vit dans le sous-keyring de
   l’émetteur du token. Nom du sous-keyring = valeur exacte de `iss`, **limitée
   à 31 caractères** (description noyau ≤ 32 octets) ; le provisionnement refuse
   un `iss` plus long. Le contrat de provisionnement doit documenter la source
   de confiance locale, le partage entre containers et la rotation. RFC 9068
   §4 prévoit plutôt AS Metadata (SHOULD) ou OpenID Connect discovery (MAY) ;
   ce keyring local est une dérogation explicite, pas une équivalence.
3. **Sélection** : parse **non vérifié** du claim `iss` du token → sous-keyring
   `<iss>` → lecture de la clé. `iss` absent ou sous-keyring inconnu → 401. La
   sélection ne fait que choisir la clé — elle n’autorise jamais ; la
   vérification libjwt re-vérifie la signature. Elle ne valide pas un issuer
   attendu au sens de RFC 9068 §4 : cette limite fait partie du profil local.
4. **Fraîcheur** : la clé est **relue depuis le keyring à chaque validation**
   (rotation immédiate ; syscall noyau local, coût faible).
5. **Claims requis** : `iss`, `sub`, `exp` (`jwt_checker_require`). `iss` sert
   uniquement à sélectionner la clé ; aucun issuer attendu n’est validé
   indépendamment et `aud` n’est pas requis dans ce profil local. Cette règle
   ne satisfait pas RFC 9068 §2.2/§4 et reste un écart documenté.
   Leeway `exp`/`nbf` : **tolérance 0** (propriétaire, 2026-12-16) — service d'auth
   local dont l'horloge peut ne pas être à jour au démarrage ; on reste strict
   plutôt que de tolérer un token expiré. **Audit :** RFC 9068 §4 autorise une
   petite leeway pour l’horloge ; tolérance zéro est donc un choix strict du
   propriétaire, pas une obligation du RFC.
6. **Identité** : claim `sub` (string), extraite **après** vérification →
   identité pour NACM (mapping JWT→utilisateur : groupe `nacm-8341`, point
   `map-identity` — séparé). `iss` reste disponible pour audit/mapping.
7. **Erreurs RESTCONF** : **état actuel** — 401 uniforme pour tout échec de
   validation (signature, format, taille, claims, sélection de clé), sans détail
   cryptographique ni cause au client, avec un corps RFC 8040 générique. **Décision
   cible actée le 2026-12-18 :** pour un token invalide, la réponse 401 doit aussi
   porter `WWW-Authenticate: Bearer error=invalid_token`, sans fuite d’information
   sensible. Le comportement actuel sans challenge reste à aligner
   (`bearer-methods`). Seule `Authorization: Bearer` est retenue ; form-body et
   query sont exclus explicitement comme dérogation à la cible exhaustive RFC 6750.
   Le refresh token via `/auth` est un flux OAuth distinct, décrit ci-dessous.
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
10. **Lecture** : **libkeyutils** (nouvelle dépendance système —
    `libkeyutils-dev` ; runtime `keyutils`/`libkeyutils1` déjà présents côté dev). Lecture via
    l'API keyutils — pas de spawn de `keyctl`, pas de lecture de fichier.
11. **Horloge** : `exp` vérifié par libjwt contre l'horloge système du processus
    ; pas de source d'horloge externe. Le service d'auth est local et son
    horloge peut ne pas être à jour au démarrage — d'où la tolérance 0 (règle 5)
    plutôt qu'un leeway qui accepterait des tokens expirés.
12. **Pas de TLS ici** : le profil ne porte que sur la validation ; le transport
    reste h2c derrière le reverse proxy.

## Audit RFC 9068 — 2026-12-18

Le pin `typ = at+jwt` ne suffit pas à faire du profil local un profil RFC 9068
conforme. Le propriétaire a acté la dérogation HMAC/keyring local le
2026-12-18 ; les écarts suivants restent donc des résidus documentés, pas des
choix encore à faire :

| Sujet | Profil actuel | Référence et conséquence |
|---|---|---|
| Algorithmes | HS256/HS384/HS512 uniquement | RFC 9068 §2.1 exige RS256 parmi les algorithmes supportés pour un serveur conforme ; l’asymétrique est RECOMMENDED, pas imposé à chaque token. |
| Claims | `iss`, `sub`, `exp` requis ; `aud` non requis | RFC 9068 §2.2 requiert aussi `aud`, `client_id`, `iat` et `jti`. |
| Émetteur et clés | Sélection par `iss` non vérifié pour choisir la clé ; user keyring local partagé entre containers, sans validation d’issuer attendu | RFC 9068 §4 exige que l’issuer attendu corresponde exactement à `iss` ; §4 prévoit AS Metadata SHOULD ou OpenID Connect discovery MAY. Le keyring local est la dérogation actée ; RFC 8725 §3.8 rappelle aussi de lier les clés à l’issuer. |
| Audience | Pas de validation `aud` | RFC 9068 §4 exige de valider que `aud` contient l’identifiant attendu du serveur de ressources ; RFC 8725 §3.9 traite aussi la validation de l’audience. |
| `typ` | Comparaison insensible à la casse et tolérance du préfixe `application/` | RFC 9068 §4 accepte `at+jwt` ou `application/at+jwt` ; §2.1 recommande `at+jwt` à l’émetteur et l’exemple §3 utilise `at+JWT`. La casse est une interprétation à documenter, pas une violation automatique. |
| Leeway `exp` | Tolérance 0 | RFC 9068 §4 autorise une petite leeway ; le choix strict du propriétaire est documenté, pas présenté comme une obligation RFC. |
| Chiffrement et claims d’authentification | Non documentés | RFC 9068 §4 couvre le déchiffrement si le chiffrement a été négocié et les claims d’authentification §2.2.1–§2.2.3 le cas échéant ; ils doivent être inclus dans l’inventaire des options. |
| Méthodes Bearer | `Authorization: Bearer` seul est retenu ; form-body et query sont exclus explicitement | RFC 6750 §§2.2–2.3 permettent ces méthodes sous conditions, mais leur exclusion est une dérogation actée à la cible exhaustive ; voir `bearer-methods`. |
| Erreurs | 401 uniforme actuellement, sans challenge ; cible actée avec `invalid_token` | RFC 9068 §4 renvoie à RFC 6750 §3–§3.1 pour `invalid_token` et `WWW-Authenticate` ; RFC 8040 §7.1 exclut 403, pas 401, pour le corps d’erreur SHOULD. L’implémentation du challenge reste à vérifier. |

Le profil local HMAC/keyring est conservé par décision du propriétaire, mais
il ne couvre pas la cible **toutes les options** de RFC 9068/RFC 6750 :
algorithmes, claims, iss/aud, sources issuer/clés, chiffrement et claims
d’authentification le cas échéant restent des résidus. Form-body/query sont exclus
explicitement ; le challenge et le refresh `/auth` sont des travaux à réaliser ou
documenter. Toute revendication de conformité exhaustive doit mentionner ces
dérogations. Cette passe ne modifie pas le code ni les décisions de provisionnement.

## Structure de sortie

Après vérification réussie, la couche `auth` expose :

- `sub` (string) — identité, alimente NACM ;
- `iss` (string) — disponible pour audit et mapping ;
- `alg` — disponible pour audit.

Tout échec → 401 sans donnée extraite. **État actuel :** le 401 uniforme ne
documente pas encore le challenge. **Décision cible :** pour `invalid_token`,
ajouter `WWW-Authenticate: Bearer error=invalid_token` selon RFC 6750/9068 ;
le refresh token via `/auth` reste un flux distinct (`bearer-methods`).

## Refresh token `/auth` — flux distinct

**Décision interactive du 2026-12-18 :** en cas de token invalide, le client
utilise son refresh token sur `/auth`. Ce flux OAuth est distinct de la réponse
401 RESTCONF et ne dispense pas du challenge `WWW-Authenticate`. Le contrat exact
de `/auth` (requête, réponse, rotation et révocation) reste à documenter par
l’intégrateur ou l’émetteur ; aucune modification de code n’est faite ici. Aucune
exigence ANSSI web supplémentaire n’est intégrée sans document et version précis.

## Contrat de provisionnement (à documenter, non automatisé)

Le serveur **lit** le user keyring ; il ne crée rien. Le contrat doit identifier
la source de confiance locale, le partage du keyring entre les containers
d’authentification et RESTCONF, ainsi que la rotation. Le choix du keyring local
est acté ; AS Metadata (SHOULD) et OpenID Connect discovery (MAY) restent les
mécanismes de RFC 9068 §4 non implémentés dans ce profil. Pour une cible RFC
9068 complète, RS256 imposerait de revoir les clés symétriques actuelles ; aucune
modification de code n’est faite ici.

Provisionnement attendu (par
l’intégrateur, hors processus) :

- **Racine** : keyring nommé = valeur de `RESTCONF_JWT_KEYRING_ROOT` (défaut
  `restconf`), provisionnée dans le **user keyring partagé** des containers
  d’authentification et RESTCONF ; le serveur la cherche là par nom
  (`keyctl_search(KEY_SPEC_USER_KEYRING, "keyring", <racine>, 0)`).
- **Sous-keyring** : un par émetteur connu ; nom = valeur exacte de `iss`, **≤ 31
  caractères** (description noyau ≤ 32 octets ; sinon refus au provisionnement).
- **Clé** : dans le sous-keyring ; type noyau **`user`** (type `key` indisponible
  sur le noyau cible — « Required key not available » ; correction consignée le
  2026-12-16) ; description = **ALG majuscule** (ex. `HS256` — valeur de `RESTCONF_JWT_ALG`) ;
  contenu = **octets bruts** de la clé symétrique.
- **Rotation** : relecture à chaque validation (règle 4) — aucune action côté
  serveur.

## Backend fichier (test/CI uniquement)

Option CMake `RESTCONF_JWT_KEYRING=OFF` (défaut **ON** — production) sélectionne
un backend fichier **réservé aux tests/CI** — jamais pour la production. Quand
il est sélectionné : libkeyutils n'est ni requis ni lié ; le configure émet un
avertissement explicite.

- **Format** : répertoire (option CMake `RESTCONF_JWT_FILE_KEY_DIR`, défaut `test-keys`) contenant **un fichier
  par émetteur**, nommé exactement par la valeur de `iss` (même contrainte que
  le keyring : ≤ 31 caractères) ; contenu = clé symétrique **en hexadécimal**
  (majuscules/minuscules admises, saut de ligne terminal toléré), décodé borné à
  512 octets.
- **Sélection** : identique au keyring — parse **non vérifié** de `iss` →
  fichier `<dir>/<iss>` → décodage hex → même vérification libjwt. `iss` absent
  ou fichier inconnu → 401.
- **Fraîcheur** : relue à chaque validation (identique au keyring).
- **Provisionnement en CI** : écrire les fichiers (script de test, hors
  processus) ; permissions attendues : lisibles par le processus de test
  uniquement.
- Le keyring reste le seul backend de production ; le backend fichier n'est
  sélectionnable qu'à la compilation (pas de commutateur runtime).

## Écarts résiduels de la dérogation actée

- Alignement RFC 9068/RFC 6750 non réalisé : RS256 supporté, `aud`/`client_id`/`iat`/`jti`,
  iss/aud, valeurs et casse de `typ`, leeway, source issuer/clés, chiffrement et
  claims d’authentification le cas échéant. Form-body/query sont exclus comme
  dérogation actée ; le challenge et le refresh `/auth` restent à implémenter ou
  documenter (**non-conformité résiduelle**, `jwt-rfc9068`, `bearer-methods`).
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

### Proposition : claim propriétaire `nc-id`

Un claim propriétaire **`nc-id`** portant un **uint32**, numéro **unique
séquentiel** par session d'édition, remplacé par **0 en cas d'absence** :

- **Type** : nombre JSON (entier) — libjwt lit les nombres via
  `jwt_claim_get` avec `JWT_VALUE_INT` (`jwt_long_t` = `long long`) ;
- **Sémantique** : identifiant de session d'édition — un numéro **unique
  séquentiel** par session (ou par token — à trancher côté émetteur), jamais
  réutilisé tant que les événements associés existent ;
- **Absence** : si le claim est absent du token, le serveur RESTCONF pousse
  **NCID = 0** (comportement actuel — aucun session NETCONF n'existe) ;
- **Consommation côté RESTCONF** (à implémenter — hors scope de cette
  documentation) : extraire `nc-id` après vérification (même chemin que `sub`),
  le passer à `rc_store_session_set_orig` au lieu de 0.

### Ce que l'émetteur doit faire

1. Mint un claim propriétaire `nc-id` dans chaque access token, portant un
   uint32 **unique séquentiel** (ex. compteur atomique par processus d'auth,
   ou identifiant de session d'édition côté émetteur).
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
