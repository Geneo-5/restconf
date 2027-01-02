# profile-actions — Tâches simples NMDA, NACM, JWT et Bearer

**Status:** active
**Created:** 2026-12-18
**Archived:** —

Décomposition simple des points parents `nacm-enforcement`, `jwt-rfc9068`,
`immutability-profile` et `bearer-methods`. Les décisions sont actées ; les
vérifications et implémentations restent suivies séparément. Aucune modification
de code ou de test n’est demandée dans la passe courante.

## Items

### nacm-read-write — Vérification NACM lecture et écriture
**Status:** in_progress
**Complexity:** simple
**Export:** non

Vérifier dans sysrepo 5.5.2 la distinction entre omission de lecture RFC 8341
§3.2.4/§3.4.5, rejet d’`edit-config` §3.2.5, exécution RPC §3.4.4 et nœuds/actions
§3.4.5. Ne pas présumer que le filtrage de lecture autorise les écritures.

Références : RFC 8341 §§3.2.4–3.2.5 et §§3.4.3–3.4.5.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | nacm-read-write (RFC 8341 §3.2.4–§3.2.5/§3.4.3–§3.4.5) : quels chemins sysrepo vérifier — omission lecture, rejet edit-config, exécution RPC ? | (Agent 2026-12-27) Lecture : `sr_get_data` (omission, RFC 8341 §3.2.4) ; écriture : `sr_apply_changes` (`access-denied`, §3.2.5) ; RPC/action : `check_operation` puis `sr_rpc_send_tree` (§3.4.4, §3.4.5). Un test négatif par chemin. |

### nacm-globals-recovery — Contrôles globaux et recovery
**Status:** in_progress
**Complexity:** simple
**Export:** non

Documenter et vérifier les utilisateurs/groupes, `enable-nacm`, `read-default`,
`write-default`, `exec-default`, `enable-external-groups`, les quatre types de
règles, les defaults initiaux et la recovery session/premier démarrage. Le JWT
fournit `sub` à la session sysrepo, sans mapping de rôles maison.

Références : RFC 8341 §§3.3.1–3.3.5 et §§3.4.1–3.4.6.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | nacm-globals-recovery (RFC 8341 §3.3.1–§3.3.5/§3.4.1) : quels contrôles globaux vérifier — enable-nacm, read/write/exec-default, recovery session ? | (Agent 2026-12-27) `enable-nacm`, `read-default` (permit), `write-default` (deny), `exec-default` (permit), `enable-external-groups` (RFC 8341 §3.3.4) ; les valeurs entre parenthèses sont les défauts du module. Recovery (§3.3.3) : celle de sysrepo. Avec le mapping actuel `sub` tel quel, un `sub=root` peut viser la recovery si l’émetteur l’autorise ; ce risque doit être testé avec un utilisateur non recovery avant de conclure. |

### jwt-rfc9068-inventory — Inventaire des résidus RFC 9068
**Status:** done
**Complexity:** simple
**Export:** non

Inventaire consigné dans `doc/jwt-profile.md` : RS256 non supporté,
`iat`/`jti` absents (`client_id` est OPTIONAL), `aud=restconf` décidé mais pas encore vérifié
par le code, sous-keyrings provisionnés comme liste locale d’issuers autorisés
sans domaine externe à épingler, `typ`/casse,
leeway, sources issuer/clés, chiffrement et claims d’authentification à couvrir
le cas échéant. Le profil HMAC local ne se présente pas comme conforme à la
cible exhaustive.

Références : RFC 9068 §§2.1–2.2 et §4 ; RFC 8725 §§3.8–3.9 et §3.11.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | jwt-rfc9068-inventory (RFC 9068 §§2.1–2.2/§4) : quels résidus inventorier — RS256, aud/client_id/iat/jti, typ casse, leeway ? | (Agent 2026-12-27) Voir la réponse de jwt-rfc9068 (RFC 9068 §2.1, §2.2, §4 ; RFC 8725 §3.8, §3.9, §3.11). |

### jwt-keyring-issuer — Keyring local et selection d’issuer
**Status:** in_progress
**Complexity:** simple
**Export:** non

Documenter le user keyring HMAC partagé, la sélection candidate cible par `iss`
puis `kid` (`<ALG>:<kid>`), la rotation 5 min/expiration 10 min, le partage avec le
site statique et `aud=restconf`. **État actuel** : la sélection utilise `iss` +
algorithme et ne lit pas `kid` ; `aud` n’est pas validé. Les sous-keyrings provisionnés sont la liste
locale d’issuers autorisés ; aucun nom de domaine d’équipement ou second issuer
attendu n’est configuré. Le contrôle du claim `aud` reste à implémenter.

Références : RFC 9068 §4 ; RFC 8725 §3.8 ; `doc/jwt-profile.md`.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | jwt-keyring-issuer (RFC 9068 §4 + RFC 8725 §3.8) : comment documenter le keyring local — sélection par iss non vérifié, absence de validation aud ? | (Agent 2026-12-27) `iss` non vérifié ne sert qu'à choisir la clé liée à cet émetteur (RFC 8725 §3.8). Le user keyring est lié à l’UID et au user namespace (`user-keyring(7)`). Correction Linux : la limite 32 octets concerne `type`; une description `add_key(2)` peut faire jusqu’à 4096 octets, terminateur NUL compris. (2026-12-27, propriétaire) Clé unique par équipement, renouvelée toutes les 5 min, durée de vie 10 min gérée par le noyau. `kid` dans l’en-tête du token (RFC 7515 §4.1.4), clé sous `<ALG>:<kid>` ; la même clé signe les tokens RESTCONF et ceux du site statique. Le contrôle `aud=restconf` est obligatoire. (Agent 2026-12-27) Borner `kid` avant la recherche (ex. `[A-Za-z0-9_-]{1,64}`, RFC 8725 §3.10), 401 si absent ou inconnu. La durée maximale du token doit rester compatible avec l’expiration de sa clé ; la valeur exacte est à confirmer. |

### immutability-backend-control — Contrôle du support sysrepo
**Status:** blocked
**Complexity:** simple
**Export:** non

Consigner que RFC 10099/10016 ne sont pas supportés par le sysrepo actuel selon
le propriétaire et les laisser comme résidu backend. À chaque nouvelle version
de sysrepo, refaire l’inventaire du support sans deviner et ne pas annoncer la
capability sans implémentation.

Références : RFC 10099 §§3, 4.1, 4.2.2 et §10.3 ; RFC 10016.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | immutability-backend-control (RFC 10099/10016) : faut-il refaire l'inventaire à chaque nouvelle version de sysrepo — quelle capability annoncer ? | (Agent 2026-12-27) Oui ; aucune capability (RFC 10099 §10.3). Voir immutability-profile. |

### immutability-rfc-checklist — Checklist RFC 10099 future
**Status:** blocked
**Complexity:** simple
**Export:** non

Si un support futur est disponible, vérifier les datastores `system`, `intended`
et `operational`, le paramètre `with-immutability` sans valeur, les erreurs
`unknown-element` et 400 `invalid-value`, les types de nœuds, l’héritage,
`l’annotation immutable` et les interactions NACM.

Références : RFC 10099 §§3–6, §8 et §10.3 ; RFC 10016.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | immutability-rfc-checklist (RFC 10099 §§3–6/§8/§10.3) : quelle checklist retenir si support futur — datastores, with-immutability, erreurs ? | (Agent 2026-12-27) Datastores `system`/`intended`/`operational` et `unknown-element` sinon (RFC 10099 §3), annotation (§4.1), paramètre sans valeur, 400 `invalid-value` (§4.2.2), types de nœuds et héritage (§5, §6), NACM (§8), capability (§10.3). |

### bearer-401-challenge — Challenge du 401 RESTCONF
**Status:** in_progress
**Complexity:** simple
**Export:** non

Documenter et vérifier le challenge 401 RESTCONF : sans token,
`WWW-Authenticate: Bearer` sans `error` ; token présent mais invalide,
`error="invalid_token"`. Pas d’`error_description` ni de détail cryptographique.
Le corps reste une erreur RFC 8040 générique. **État actuel** : le challenge est
implémenté dans le chemin auth-only (`src/router.c:1815-1847`) ; le parseur
`1*SP` et les validations précoces restent à corriger.

Références : RFC 6750 §§3–3.1 ; RFC 9068 §4 ; RFC 8040 §§5.4 et 7.1.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | bearer-401-challenge (RFC 6750 §§3–3.1 + RFC 9068 §4) : faut-il poser WWW-Authenticate Bearer error=invalid_token sur 401 — quelle politique de fuite ? | (Agent 2026-12-27) `invalid_token` seulement si un token est présent mais invalide ; sans token, pas de code d'erreur (RFC 6750 §3.1). Pas d'`error_description` ; corps `access-denied` générique (RFC 8040 §2.5). |

### bearer-refresh-auth — Refresh token via /auth
**Status:** done
**Complexity:** simple
**Export:** non

`/auth` appartient au service émetteur, hors du serveur RESTCONF. Le refresh est
un flux OAuth 2.0 RFC 6749 §6 ; rotation et révocation sont définies par
l’émetteur (RFC 7009 pour la révocation). Ce flux ne remplace pas le challenge
401 RESTCONF. `Authorization: Bearer` reste l’unique méthode ; form-body et
query sont exclus explicitement comme dérogation à la cible exhaustive RFC 6750.

Références : RFC 6750 §§2.1–2.3 et §§3–3.1 ; `doc/jwt-profile.md`.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | bearer-refresh-auth (RFC 6750 §§2.1–2.3) : quel flux /auth retenir — requête, réponse, rotation, révocation — et comment le documenter séparément ? | (Agent 2026-12-27) `/auth` appartient à l'émetteur, hors du serveur RESTCONF. Documenter dans `doc/jwt-profile.md` comme flux OAuth 2.0 refresh (RFC 6749 §6) ; rotation et révocation définies par l'émetteur (RFC 7009 pour la révocation). |

### jwt-profile-doc — Mise à jour de doc/jwt-profile.md
**Status:** in_progress
**Complexity:** simple
**Export:** non

Mis à jour le 2027-01-01 : `doc/jwt-profile.md` distingue la cible et l’état
actuel. La cible décrit `aud=restconf`, la sélection `iss` + `kid`, la rotation
et le backend fichier hexadécimal ; l’implémentation actuelle ne valide ni `aud`
ni `kid`, utilise `<dir>/<iss>` et a `RC_ISS_MAX=31`. Le claim `nc-id` est extrait
et propagé, avec validation runtime à faire. Les sous-keyrings provisionnés sont
la liste locale d’issuers autorisés.
