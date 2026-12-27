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
| 2026-12-18 | Audit | nacm-read-write (RFC 8341 §3.2.4–§3.2.5/§3.4.3–§3.4.5) : quels chemins sysrepo vérifier — omission lecture, rejet edit-config, exécution RPC ? | En attente — à répondre par un autre agent. |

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
| 2026-12-18 | Audit | nacm-globals-recovery (RFC 8341 §3.3.1–§3.3.5/§3.4.1) : quels contrôles globaux vérifier — enable-nacm, read/write/exec-default, recovery session ? | En attente — à répondre par un autre agent. |

### jwt-rfc9068-inventory — Inventaire des résidus RFC 9068
**Status:** blocked
**Complexity:** simple
**Export:** non

Inventorier les résidus du profil local : RS256 non supporté, claims
`aud`/`client_id`/`iat`/`jti` manquants, iss/aud non validés, valeurs et casse de
`typ`, leeway, sources issuer/clés, chiffrement et claims d’authentification le
cas échéant. Ne pas présenter le profil local comme conforme.

Références : RFC 9068 §§2.1–2.2 et §4 ; RFC 8725 §§3.8–3.9 et §3.11.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | jwt-rfc9068-inventory (RFC 9068 §§2.1–2.2/§4) : quels résidus inventorier — RS256, aud/client_id/iat/jti, typ casse, leeway ? | En attente — à répondre par un autre agent. |

### jwt-keyring-issuer — Keyring local et selection d’issuer
**Status:** blocked
**Complexity:** simple
**Export:** non

Documenter le user keyring HMAC partagé entre les containers, la sélection par
`iss` non vérifié pour choisir seulement la clé, l’absence de validation
indépendante de l’issuer attendu et l’absence de validation `aud`. Le keyring
local est une dérogation explicite à RFC 9068.

Références : RFC 9068 §4 ; RFC 8725 §3.8 ; `doc/jwt-profile.md`.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | jwt-keyring-issuer (RFC 9068 §4 + RFC 8725 §3.8) : comment documenter le keyring local — sélection par iss non vérifié, absence de validation aud ? | En attente — à répondre par un autre agent. |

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
| 2026-12-18 | Audit | immutability-backend-control (RFC 10099/10016) : faut-il refaire l'inventaire à chaque nouvelle version de sysrepo — quelle capability annoncer ? | En attente — à répondre par un autre agent. |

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
| 2026-12-18 | Audit | immutability-rfc-checklist (RFC 10099 §§3–6/§8/§10.3) : quelle checklist retenir si support futur — datastores, with-immutability, erreurs ? | En attente — à répondre par un autre agent. |

### bearer-401-challenge — Challenge du 401 RESTCONF
**Status:** in_progress
**Complexity:** simple
**Export:** non

Documenter et vérifier qu’un token invalide produit une réponse 401 RESTCONF avec
corps RFC 8040 et en-tête `WWW-Authenticate: Bearer error=invalid_token`, sans
fuite d’information sensible. Le comportement actuel sans challenge reste à
aligner.

Références : RFC 6750 §§3–3.1 ; RFC 9068 §4 ; RFC 8040 §§5.4 et 7.1.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | bearer-401-challenge (RFC 6750 §§3–3.1 + RFC 9068 §4) : faut-il poser WWW-Authenticate Bearer error=invalid_token sur 401 — quelle politique de fuite ? | En attente — à répondre par un autre agent. |

### bearer-refresh-auth — Refresh token via /auth
**Status:** in_progress
**Complexity:** simple
**Export:** non

Documenter séparément le flux de refresh token via `/auth` : requête, réponse,
rotation et révocation restent à préciser par l’intégrateur ou l’émetteur. Ce
flux ne dispense pas du challenge du 401. `Authorization: Bearer` reste l’unique
méthode ; form-body et query sont exclus explicitement comme dérogation RFC 6750.

Références : RFC 6750 §§2.1–2.3 et §§3–3.1 ; `doc/jwt-profile.md`.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | bearer-refresh-auth (RFC 6750 §§2.1–2.3) : quel flux /auth retenir — requête, réponse, rotation, révocation — et comment le documenter séparément ? | En attente — à répondre par un autre agent. |
