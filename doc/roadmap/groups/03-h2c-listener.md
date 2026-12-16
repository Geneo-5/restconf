# RM-03 — Listener h2c & RFC 8040

**Status:** active
**Created:** 2026-12-16
**Archived:** —

## Items

### RM-03.1 — Listener nghttp2
**Status:** todo
**Complexity:** complex
**Export:** non

Boucle d'acceptation sur un socket h2c (pas de TLS dans le processus), session nghttp2 par connexion, gestion des streams. Le reverse proxy garantit l'HTTPS en amont — le serveur ne fait JAMAIS de TLS.

### RM-03.2 — Routage RFC 8040
**Status:** todo
**Complexity:** complex
**Export:** non

Endpoints minimum : `GET /restconf` (index), `GET /restconf/data` (running), `GET /restconf/data/<chemin>`, `POST /restconf/data` (edit-config), `GET /restconf/operations` ? — à cadrer contre RFC 8040 exact. Contenu : YANG-encodé (JSON ou XML selon `Accept`), codes d'erreur RFC 8040 (4xx/5xx avec corps structuré).

### RM-03.3 — Contenu & encodage
**Status:** todo
**Complexity:** complex
**Export:** non

Sérialisation des données depuis sysrepo vers le format attendu par le client (JSON principalement ; XML si requis). Bloqué par RM-04.
