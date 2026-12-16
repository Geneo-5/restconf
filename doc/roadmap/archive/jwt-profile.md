# jwt-profile — Profil JWT & validation

**Status:** archived
**Created:** 2026-12-16
**Archived:** 2026-12-16

## Items

### define-profile — Définir le profil JWT
**Status:** done
**Complexity:** ambiguous
**Export:** oui

Profil à définir AVANT d'écrire le code de validation : allowlist d'algorithmes (ex. RS256/ES256 uniquement — jamais `none` ni HS256 sans clé partagée maîtrisée), source de clés (chemins, rotation), claims requis (`iss`, `sub`, `exp`, `aud` ?), et mapping claims → identité NACM (groupe nacm-8341, point map-identity). Le serveur qui émet les JWT est hors scope — on ne peut pas deviner le profil.

```export
Tu es un expert sécurité qui aide à définir le profil de validation JWT d'un serveur RESTCONF en C.

Contexte :
- Serveur RESTCONF (RFC 8040) en C, h2c uniquement (TLS terminé par un reverse proxy en amont).
- Validation via libjwt 3.8.0 (WITH_JSON_C=ON, backend OpenSSL).
- L'émetteur des JWT est HORS scope ; on ne connaît pas son implémentation.
- Contrainte ANSSI : défense en profondeur, allowlist stricte, pas de signature non vérifiée, pas de claim optionnel non contrôlé.
- Modèle de threads : 2 threads max — le thread serveur valide ; pas de thread dédié à la crypto.

Question : proposer un profil de validation concret — allowlist d'algorithmes, claims requis, vérifications (iss/aud/exp/nbf/iat), gestion des erreurs (401 vs 403), et la structure de sortie (identité extraite → pour NACM). Justifier chaque choix par rapport aux recommandations ANSSI et à libjwt.

Livrable attendu : une liste de règles numérotée que je peux encoder directement en C, + les points qui restent à trancher par l'utilisateur (source de clés, émetteur, mapping claims→utilisateur).
```

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-16 | Propriétaire | Algorithmes / source / claims / erreurs ? | Clé symétrique dans un keyring Linux ; claims `iss`+`sub`+`exp` requis, identité = `sub` ; 401 uniforme pour tout échec |
| 2026-12-16 | Propriétaire | Topologie / sélection / lecture / fraîcheur ? | Racine + un sous-keyring par émetteur ; sélection par `iss` ; lecture via libkeyutils ; relecture à chaque validation |
| 2026-12-16 | Propriétaire | Nommage / algorithme ? | Racine configurable (défaut `restconf`) ; sous-keyring = `iss` ≤ 31 car. (sinon refus au provisionnement) ; algo configurable à la compilation, défaut HS256 |
| 2026-12-16 | Propriétaire | Pin `typ` ? | `at+jwt` (RFC 9068 — access token) ; appliqué via `jwt_checker_expect_typ` |
| 2026-12-16 | Propriétaire | Leeway ? | Tolérance 0 — service d'auth local, horloge potentiellement pas à jour au démarrage ; rester strict |

### implement-validation — Implémenter la validation
**Status:** done
**Complexity:** complex
**Export:** non

Débloqué par define-profile (profil défini le 2026-12-16 — doc/jwt-profile.md). Code dans la couche `auth` (voir doc/abstractions.md) : parsing Bearer, vérification, extraction d'identité. Détection pkg-config de `libkeyutils` (`libkeyutils.pc`) à brancher ici — ne pas casser le configure tant que le consommateur n'existe pas.
