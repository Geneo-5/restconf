# RM-04 — Intégration sysrepo & sessions

**Status:** active
**Created:** 2026-12-16
**Archived:** —

## Items

### RM-04.1 — Cycle de vie session
**Status:** todo
**Complexity:** complex
**Export:** non

`sr_connect` → `sr_session_start` → lecture (`sr_get_subtree`) / édition (`sr_edit_batch`) → commit → `sr_disconnect`. Gérer candidate/running selon RFC 8527 (NMDA datastores). Voir `sysrepo/netconf_acm.h` pour les points d'ancrage NACM.

### RM-04.2 — YANG & contexte
**Status:** todo
**Complexity:** complex
**Export:** non

`sr_acquire_context` pour le contexte libyang ; validation des opérations contre les modules installés (`share/yang/modules/sysrepo` sous le préfixe). Bloqué par RM-04.1.

### RM-04.3 — Erreurs & atomicité
**Status:** todo
**Complexity:** complex
**Export:** non

Propager les erreurs sysrepo vers des réponses RFC 8040 structurées ; garantir l'atomicité des edit-config (tout ou rien). Bloqué par RM-04.1.
