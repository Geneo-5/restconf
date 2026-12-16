# ansi-deployment — ANSSI traceability & déploiement

**Status:** active
**Created:** 2026-12-16
**Archived:** —

## Items

### ansi-audit — Audit clause-par-clause ANSSI
**Status:** todo
**Complexity:** ambiguous
**Export:** oui

`cmake/ANSSI.cmake` implémente l'intention documentée des recommandations ANSSI (warnings, stack protector, FORTIFY, PIE, CET, RELRO/NOW, noexecstack, sanitizers en dev) MAIS ne cite aucune clause numérotée — c'est délibéré. Il faut consulter le document ANSSI en vigueur et tracer chaque flag/exigence vers sa clause, ou corriger ce qui manque.

```export
Tu es un expert des recommandations ANSSI de développement sécurisé en C qui audite un module de durcissement CMake.

Contexte :
- Projet : serveur RESTCONF en C (h2c, sysrepo, libyang 6, libjwt), visé pour un usage réseau.
- Module existant : cmake/ANSSI.cmake — warnings (-Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wformat-security + strict probé : -Wconversion -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference -Wuseless-cast -Wundef), -fstack-protector-strong, _FORTIFY_SOURCE=2 (optimisé), -fPIE/-pie, -fcf-protection=full, -fstack-clash-protection, -Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack, -Werror (optionnel), ASan/UBSan (optionnel, dev).
- Modèle de threads : 2 max — pas de risque de race à auditer au-delà de ces deux threads, mais vérifier que rien n'introduit de partage implicite non synchronisé.
- Aucune clause numérotée n'est citée volontairement.

Question : (1) lister les exigences du document ANSSI en vigueur pertinentes pour un service réseau en C et tracer chacune vers le flag/mécanisme existant ou identifier ce qui manque ; (2) signaler les flags existants qui ne relèvent PAS des recommandations (à retirer ou justifier) ; (3) proposer la forme du commentaire de traceability à coller dans cmake/ANSSI.cmake.

Livrable attendu : tableau exigence ANSSI ↔ mécanisme ↔ statut (couvert / partiel / manquant) + liste des ajouts recommandés. Ne cite QUE des clauses que tu peux vérifier dans le document ; sinon marque « à vérifier ».
```

**Progress (2026-12-16):** Audit amorcé mais **bloqué par l'environnement** : le document ANSSI en vigueur n'est pas récupérable depuis cet environnement (ssi.gouv.fr renvoie du vide / 404 sur les PDF, anssi.fr timeout) — aucune clause numérotée ne peut être vérifiée ni citée. Inventaire des flags de `cmake/ANSSI.cmake` (vérifiable dans le dépôt) tracé ci-dessous, chacun marqué « pratique de durcissement — clause à vérifier » :

| Flag / mécanisme | Intention | Statut |
|---|---|---|
| `-Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wformat-security` | Warnings de base | couvert (pratique — clause à vérifier) |
| `-Wconversion -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference -Wuseless-cast -Wundef` (sondé, strict) | Warnings stricts | couvert (pratique — clause à vérifier) |
| `_FORTIFY_SOURCE=2` (optimisé uniquement) | Vérification à l'exécution des copies | couvert (pratique — clause à vérifier) |
| `-fstack-protector-strong` | Protection pile | couvert (pratique — clause à vérifier) |
| `-fPIE` / `-pie` | Exécutable position-indépendant | couvert (pratique — clause à vérifier) |
| `-fcf-protection=full` | Contrôle de flux (CET) | couvert (pratique — clause à vérifier) |
| `-fstack-clash-protection` | Protection clash de pile | couvert (pratique — clause à vérifier) |
| `-Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack` | Liage durci | couvert (pratique — clause à vérifier) |
| `-Werror` (optionnel) | Build strict | couvert (pratique — clause à vérifier) |
| ASan/UBSan (dev uniquement) | Tests | couvert (pratique — clause à vérifier) |

Points **manquants à vérifier** (non confirmés, à trancher une fois le document lu) : vérification d'identité/intégrité des dépendances, durcissement du chargement (NX déjà via noexecstack ; RELRO/NOW déjà là), politique de logs/erreurs, gestion des privilèges (pas de setuid attendu — à confirmer). **Forme du commentaire de traceability** à coller dans `cmake/ANSSI.cmake` une fois la trace faite : bloc en tête du fichier listant, par flag, la clause citée + la version du document consultée ; tant que la trace n'est pas faite, le commentaire actuel (intention documentée, aucune clause citée) reste en place et ne doit PAS être élargi.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-16 | Propriétaire | Quand tracer l'audit ANSSI ? | **Maintenant** (pas seulement quand le cœur compile stablement) |
| 2026-12-16 | Agent | Document ANSSI récupérable ? | **Non** depuis cet environnement (ssi.gouv.fr vide/404, anssi.fr timeout) — trace clause-par-clause bloquée ; inventaire des flags consigné ci-dessus avec statut « clause à vérifier » |

### install-packaging — Installation & packaging
**Status:** todo
**Complexity:** complex
**Export:** non

Remplacer le préfixe de dev (`build-ext/install`) par une installation propre : chemins de déploiement validés par le propriétaire (2026-12-16) — binaire `/usr/sbin`, modules YANG `/usr/share/yang/modules/restconf`, docs/scripts `/usr/share/restconf`, conf `/etc/restconf/`, données `/var/lib/restconf/` ; paquet **deb `restconf`** ; systemd **optionnel** ; utilisateur du service = **même que netconf/sysrepo** (à vérifier dans sysrepo — sysrepo semble ne supporter qu'un seul user/groupe avec le droit de changer le nom d'utilisateur de session) ; repo sysrepo = **défaut sysrepo** (shm dans `/dev/shm`) en production, **autre chemin pour les tests**. Bloqué par ansi-audit pour les choix de durcissement finaux.

**Progress (2026-12-16):** deb → oui ; systemd optionnel ; chemins exacts validés ( binaire `/usr/sbin`, YANG `/usr/share/yang/modules/restconf`, docs/scripts `/usr/share/restconf`, conf `/etc/restconf/`, données `/var/lib/restconf/` ). Utilisateur du service — faits vérifiés dans la source sysrepo 5.5.2 :
- `sr_nacm_set_user()` (chemin NACM retenu) stocke juste le label — **aucune vérification de superuser, aucune résolution de mot de passe** → le `sub` du JWT passe tel quel, le service n'a PAS besoin d'être le superuser sysrepo pour NACM.
- `sr_session_set_user()` exige `geteuid() == SR_SU_UID` (compile-time `SYSREPO_SUPERUSER_UID`, **défaut 0 = root**) — **non requis** pour NACM ; à n'utiliser que si l'identité d'édition doit changer (hors scope actuel).
- Conséquence : l'utilisateur du service reste configurable (défaut = celui de netconf/sysrepo côté intégrateur) mais n'est PAS contraint par NACM ; seul le provisionnement (`sysrepoctl`, droits sur le repo) dépend du superuser sysrepo. Chemins de déploiement posés via options CMake (`RESTCONF_YANG_MODULE_DIR`, `RESTCONF_DATA_DIR`, `RESTCONF_MODULES_PERMS`, `RESTCONF_MODULES_OWNER/GROUP`, `SR_YANG_MODULE_DIR` dérivé, `RESTCONF_SYSREPO_SETUP`) ; `share/restconf/scripts/setup.sh` + `common.sh` posés (miroir netopeer2, installation des modules via `sysrepoctl` à l'install) ; binaire en `CMAKE_INSTALL_SBINDIR`. deb/systemd en suspens.

### reverse-proxy — Reverse proxy & déploiement
**Status:** todo
**Complexity:** simple
**Export:** non

Documentation de la topologie : reverse proxy terminant HTTPS (HTTP/1.1, h2 ou h3) devant le serveur h2c. Pas de TLS dans le processus. **Haproxy** installé — proxy retenu (2026-12-16). Bloqué par install-packaging.
