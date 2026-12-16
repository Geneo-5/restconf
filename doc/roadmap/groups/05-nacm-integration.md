# RM-05 — NACM & JWT→utilisateur

**Status:** active
**Created:** 2026-12-16
**Archived:** —

## Items

### RM-05.1 — Mapping identité JWT → utilisateur NACM
**Status:** blocked
**Complexity:** ambiguous
**Export:** oui

 sysrepo applique NACM nativement (`sr_nacm_init/set_user/check_operation/filter_data_read/glob_stats_subscribe/destroy`) mais attend un utilisateur connu côté datastore. Le mapping « claim JWT → utilisateur sysrepo » n'est PAS défini : quel claim porte l'identité, comment sysrepo sait-il que cet utilisateur existe, comment les rôles sont attribués ? Dépend du profil JWT (RM-02.1).

```export
Tu es un expert NACM (RFC 8341) et sysrepo qui aide à définir le mapping identité JWT → utilisateur NACM pour un serveur RESTCONF en C.

Contexte :
- Serveur RESTCONF (RFC 8040 + RFC 8527) en C, h2c, derrière un reverse proxy.
- sysrepo 5.5.2 applique NACM nativement : sr_nacm_init(user, ...), sr_nacm_set_user, sr_nacm_check_operation, sr_nacm_filter_data_read avant chaque lecture, sr_nacm_glob_stats_subscribe pour les notifications.
- L'authentification est un Bearer JWT (libjwt) ; l'émetteur est HORS scope.
- Le profil JWT n'est PAS encore défini (voir RM-02.1) : on ne connaît ni les claims ni la source de clés.

Question : proposer un mapping concret — quel claim porte l'identité, comment sysrepo matérialise cet utilisateur (quel mécanisme : utilisateur déclaré dans le datastore ? groupe ? rôle ?), comment les droits sont obtenus (lecture running / édition candidate / notifications), et comment les lectures sont filtrées (filter_data_read) et les opérations vérifiées (check_operation). Distinguer ce qui est décidable maintenant de ce qui dépend du profil JWT.

Livrable attendu : une liste de règles numérotée + les points à trancher par l'utilisateur (mécanisme d'utilisateur dans sysrepo, source de vérité des rôles, granularité des filtres).
```

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| — | — | — | En attente de décision utilisateur |

### RM-05.2 — Application NACM dans le flux
**Status:** todo
**Complexity:** complex
**Export:** non

Brancher `sr_nacm_*` dans le cycle de vie des requêtes (après JWT, avant lecture/édition). Bloqué par RM-05.1 et RM-02.2.
