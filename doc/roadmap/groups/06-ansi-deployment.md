# RM-06 — ANSSI traceability & déploiement

**Status:** active
**Created:** 2026-12-16
**Archived:** —

## Items

### RM-06.1 — Audit clause-par-clause ANSSI
**Status:** todo
**Complexity:** ambiguous
**Export:** oui

`cmake/ANSSI.cmake` implémente l'intention documentée des recommandations ANSSI (warnings, stack protector, FORTIFY, PIE, CET, RELRO/NOW, noexecstack, sanitizers en dev) MAIS ne cite aucune clause numérotée — c'est délibéré. Il faut consulter le document ANSSI en vigueur et tracer chaque flag/exigence vers sa clause, ou corriger ce qui manque.

```export
Tu es un expert des recommandations ANSSI de développement sécurisé en C qui audite un module de durcissement CMake.

Contexte :
- Projet : serveur RESTCONF en C (h2c, sysrepo, libyang 6, libjwt), visé pour un usage réseau.
- Module existant : cmake/ANSSI.cmake — warnings (-Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wformat-security + strict probé : -Wconversion -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference -Wuseless-cast -Wundef), -fstack-protector-strong, _FORTIFY_SOURCE=2 (optimisé), -fPIE/-pie, -fcf-protection=full, -fstack-clash-protection, -Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack, -Werror (optionnel), ASan/UBSan (optionnel, dev).
- Aucune clause numérotée n'est citée volontairement.

Question : (1) lister les exigences du document ANSSI en vigueur pertinentes pour un service réseau en C et tracer chacune vers le flag/mécanisme existant ou identifier ce qui manque ; (2) signaler les flags existants qui ne relèvent PAS des recommandations (à retirer ou justifier) ; (3) proposer la forme du commentaire de traceability à coller dans cmake/ANSSI.cmake.

Livrable attendu : tableau exigence ANSSI ↔ mécanisme ↔ statut (couvert / partiel / manquant) + liste des ajouts recommandés. Ne cite QUE des clauses que tu peux vérifier dans le document ; sinon marque « à vérifier ».
```

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| — | — | — | À lancer |

### RM-06.2 — Installation & packaging
**Status:** todo
**Complexity:** complex
**Export:** non

Remplacer le préfixe de dev (`build-ext/install`) par une installation propre : chemins de déploiement (`/usr`, `/etc/restconf`, `/var/lib/restconf` ?), modules YANG, repo sysrepo, shm — avec droits et structure de service (systemd ?). Bloqué par RM-06.1 pour les choix de durcissement finaux.

### RM-06.3 — Reverse proxy & déploiement
**Status:** todo
**Complexity:** simple
**Export:** non

Documentation de la topologie : reverse proxy (nginx/haproxy/envoy ?) terminant HTTPS (HTTP/1.1, h2 ou h3) devant le serveur h2c. Pas de TLS dans le processus. Bloqué par RM-06.2.
