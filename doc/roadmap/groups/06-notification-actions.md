# notification-actions — Tâches simples de notifications

**Status:** active
**Created:** 2026-12-18
**Archived:** —

Décomposition simple du point parent `notification-profile`. Chaque tâche est
indépendante et ne demande aucune modification de code ou de test dans la passe
courante. Les blocages d’implémentation restent visibles.

## Items

### notification-sse — Streams SSE RFC 8040
**Status:** todo
**Complexity:** simple
**Export:** non

Inventorier le stream NETCONF et les streams additionnels, le leaf `location`,
les URI, les filtres, le replay, `Accept-Encoding`, `retry`, `event`, `id` et
`Last-Event-ID`. Documenter les cas d’activation et les erreurs sans présumer
l’implémentation.

Références : RFC 8040 §§6.1–6.4 et §3.8 ; RFC 5277 §4.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | notification-sse (RFC 8040 §6.1–§6.4 + RFC 5277 §4) : quel profil SSE retenir — NETCONF SHOULD, retry/event/id/Last-Event-ID — et comment annoncer location ? | (Agent 2026-12-27) Stream `NETCONF` d'abord (RFC 8040 §6.3.1, SHOULD) ; `location` publié dans `restconf-state/streams/stream/access` (§6.2, §9.3), URL absolue construite à partir de l'URL externe configurée. `retry` optionnel, pas de `event`/`id` (SHOULD NOT), donc pas de `Last-Event-ID` (§6.4). |

### notification-subscriptions — Abonnements RFC 8639/8650
**Status:** todo
**Complexity:** simple
**Export:** non

Documenter séparément les abonnements dynamiques et configurés : establish,
modify, delete, kill, URI d’activation, GET/SSE, cycle de vie, feature
`configured`, receivers et erreurs. Relire les errata RFC 8650 EID 6367/6379 et
ne pas mélanger les opérations dynamiques et configurées sur une même
subscription.

Références : RFC 8639 §§1.3, 2.1–2.9 et §7 ; RFC 8650 §§3–3.4 et §9.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | notification-subscriptions (RFC 8639/8650 §§3–3.4) : quels abonnements retenir — dynamiques et configurés — et comment documenter establish/modify/delete/kill ? | (Agent 2026-12-27) Les deux (acté). `establish-`, `modify-`, `delete-`, `kill-subscription` : RPC POST sur `/operations` (RFC 8639 §2.4, RFC 8650 §3.1), puis GET SSE sur l'`uri` retournée (§3.4). `configured` : créés par configuration, jamais modifiés par ces RPC (RFC 8639 §2.5). Erreurs : RFC 8650 §3.3. |

### notification-yang-push — YANG-Push RFC 8641
**Status:** todo
**Complexity:** simple
**Export:** non

Inventorier le module `ietf-yang-push` sans présumer sa présence, puis documenter
les modes périodique et on-change, anchor-time, dampening-period, change-type,
filtres, replay, encodages, QoS/DSCP, receivers, NACM et cycles de vie.

Références : RFC 8641 §§3–5 ; RFC 8650 §3 et §3.3 ; RFC 8341 §3.4.6.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | notification-yang-push (RFC 8641 §§3–5) : quels modes retenir — périodique et on-change — et comment documenter filtres/dampening/QoS ? | (Agent 2026-12-27) Voir la réponse de yang-push-profile (RFC 8641 §§3–5). Préalable : vérifier que `ietf-yang-push` est installable et pris en charge par sysrepo 5.5.2. |
