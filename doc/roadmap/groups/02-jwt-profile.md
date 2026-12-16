# RM-02 — Profil JWT & validation

**Status:** active
**Created:** 2026-12-16
**Archived:** —

## Items

### RM-02.1 — Définir le profil JWT
**Status:** blocked
**Complexity:** ambiguous
**Export:** oui

Profil à définir AVANT d'écrire le code de validation : allowlist d'algorithmes (ex. RS256/ES256 uniquement — jamais `none` ni HS256 sans clé partagée maîtrisée), source de clés (chemins, rotation), claims requis (`iss`, `sub`, `exp`, `aud` ?), et mapping claims → identité NACM (voir RM-05). Le serveur qui émet les JWT est hors scope — on ne peut pas deviner le profil.

```export
Tu es un expert sécurité qui aide à définir le profil de validation JWT d'un serveur RESTCONF en C.

Contexte :
- Serveur RESTCONF (RFC 8040) en C, h2c uniquement (TLS terminé par un reverse proxy en amont).
- Validation via libjwt 3.8.0 (WITH_JSON_C=ON, backend OpenSSL).
- L'émetteur des JWT est HORS scope ; on ne connaît pas son implémentation.
- Contrainte ANSSI : défense en profondeur, allowlist stricte, pas de signature non vérifiée, pas de claim optionnel non contrôlé.

Question : proposer un profil de validation concret — allowlist d'algorithmes, claims requis, vérifications (iss/aud/exp/nbf/iat), gestion des erreurs (401 vs 403), et la structure de sortie (identité extraite → pour NACM). Justifier chaque choix par rapport aux recommandations ANSSI et à libjwt.

Livrable attendu : une liste de règles numérotée que je peux encoder directement en C, + les points qui restent à trancher par l'utilisateur (source de clés, émetteur, mapping claims→utilisateur).
```

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| — | — | — | En attente de décision utilisateur |

### RM-02.2 — Implémenter la validation
**Status:** todo
**Complexity:** complex
**Export:** non

Bloqué par RM-02.1. Code dans `src/jwt.c` (à créer) : parsing Bearer, vérification, extraction d'identité. Ne pas commencer avant le profil.
