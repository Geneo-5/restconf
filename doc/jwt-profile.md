# Profil JWT — validation

Décisions propriétaire du 2026-12-16 (Q&A du groupe `jwt-profile`). Émetteur hors scope —
rien ci-dessous ne suppose son implémentation.

## Règles

1. **Algorithme** : symétrique, configurable à la compilation (option CMake `RESTCONF_JWT_ALG`,
   défaut `HS256` ; valeurs admises `HS256` | `HS384` | `HS512`). Jamais `alg:none`.
   Encodage libjwt : `jwt_checker_setalgs({choix})` — l'allowlist bloque aussi
   la dégradation `alg:none`.
2. **Clés** : symétriques stockées dans un **keyring Linux** — jamais de fichier
   de clé en clair, jamais de clé dans le processus au repos. Topologie :
   keyring racine (nom configurable, défaut `restconf`) contenant **un sous-keyring par
   émetteur connu** ; la clé vit dans le sous-keyring de l'émetteur du token.
   Nom du sous-keyring = valeur exacte de `iss`, **limitée à 31 caractères**
   (description noyau ≤ 32 octets) ; le provisionnement refuse un `iss` plus
   long.
3. **Sélection** : parse **non vérifié** du claim `iss` du token → sous-keyring
   `<iss>` → lecture de la clé. `iss` absent ou sous-keyring inconnu → 401. La
   sélection ne fait que choisir la clé — elle n'autorise jamais ; la
   vérification libjwt re-vérifie `iss` (pin) et la signature.
4. **Fraîcheur** : la clé est **relue depuis le keyring à chaque validation**
   (rotation immédiate ; syscall noyau local, coût faible).
5. **Claims requis** : `iss`, `sub`, `exp` (`jwt_checker_require`). Pas de pin `iss` (émetteur inconnu
   — pin viendrait d'une config absente) ; pas d'`aud` requis pour l'instant.
   Leeway `exp`/`nbf` : **tolérance 0** (propriétaire, 2026-12-16) — service d'auth
   local dont l'horloge peut ne pas être à jour au démarrage ; on reste strict
   plutôt que de tolérer un token expiré.
6. **Identité** : claim `sub` (string), extraite **après** vérification →
   identité pour NACM (mapping JWT→utilisateur : groupe `nacm-8341`, point
   `map-identity` — séparé). `iss` reste disponible pour audit/mapping.
7. **Erreurs** : **401 uniforme** pour tout échec de validation (signature,
   format, taille, claims, sélection de clé) — jamais de détail cryptographique
   ou de cause au client. Corps structuré RFC 8040 (`<errors>`) sans information
   sensible.
8. **Taille** : `jwt_checker_setmaxsize` borné — défaut 16384 octets,
   configurable. Le défaut libjwt (1 MiB) est trop large pour un profil
   RESTCONF.
9. **typ** : **pin `typ` = `at+jwt`** (propriétaire, 2026-12-16 — access token, RFC
   9068). Appliqué via `jwt_checker_expect_typ(checker, "at+jwt")` — comparaison
   insensible à la casse, tolère le préfixe `application/` (RFC 6838) ; c'est la
   défense standard contre la confusion inter-JWT (RFC 8725 §3.11).
10. **Lecture** : **libkeyutils** (nouvelle dépendance système —
    `libkeyutils-dev` ; runtime `keyutils`/`libkeyutils1` déjà présents côté dev). Lecture via
    l'API keyutils — pas de spawn de `keyctl`, pas de lecture de fichier.
11. **Horloge** : `exp` vérifié par libjwt contre l'horloge système du processus
    ; pas de source d'horloge externe. Le service d'auth est local et son
    horloge peut ne pas être à jour au démarrage — d'où la tolérance 0 (règle 5)
    plutôt qu'un leeway qui accepterait des tokens expirés.
12. **Pas de TLS ici** : le profil ne porte que sur la validation ; le transport
    reste h2c derrière le reverse proxy.

## Structure de sortie

Après vérification réussie, la couche `auth` expose :

- `sub` (string) — identité, alimente NACM ;
- `iss` (string) — disponible pour audit et mapping ;
- `alg` — disponible pour audit.

Tout échec → 401 uniforme, aucune donnée extraite.

## Contrat de provisionnement (à documenter, non automatisé)

Le serveur **lit** le keyring ; il ne crée rien. Provisionnement attendu (par
l'intégrateur, hors processus) :

- **Racine** : keyring nommé = valeur de `RESTCONF_JWT_KEYRING_ROOT` (défaut
  `restconf`), provisionnée dans le **keyring utilisateur** du service ; le serveur la
  cherche là par nom (`keyctl_search(KEY_SPEC_USER_KEYRING, "keyring", <racine>, 0)`).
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

## Points ouverts (non tranchés ici)

- Pin `iss` / `aud` requis — dès que l'émetteur est connu.
- Mapping `sub` → utilisateur NACM — **résolu** (propriétaire, 2026-12-16 :
  `sub` passé tel quel à `sr_nacm_set_user` ; groupe `nacm-8341`, point `map-identity`).
