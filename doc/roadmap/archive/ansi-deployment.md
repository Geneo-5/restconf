# ansi-deployment — ANSSI traceability & déploiement

**Status:** archived
**Created:** 2026-12-16
**Archived:** 2027-01-01

## Items

### ansi-audit — Audit clause-par-clause ANSSI
**Status:** done
**Complexity:** simple
**Export:** oui

`cmake/ANSSI.cmake` implémente l'intention documentée des recommandations ANSSI
(warnings, stack protector, FORTIFY, PIE, CET, RELRO/NOW, noexecstack,
sanitizers en dev) MAIS ne cite aucune clause numérotée — c'est délibéré. Il
faut consulter le document ANSSI en vigueur et tracer chaque flag/exigence vers
sa clause, ou corriger ce qui manque.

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

**Progress (2026-12-16):** Audit **terminé** — document consulté : Guide ANSSI «
Règles de programmation pour le développement sécurisé de logiciels en langage C
», **ANSSI-PA-073, v1.2, 21/07/2020** (fourni par le propriétaire ; 176 p.,
extrait via pdftotext). Trace clause-par-clause consignée dans
`cmake/ANSSI.cmake` (bloc de traceability en tête) et ci-dessous.

| Exigence (clause v1.2) | Mécanisme | Statut |
|---|---|---|
| RECO 3 — connaître/documenter les options | Message de configure ( compilateur + version + standard + build type ) | couvert |
| RÈGLE 4 — options définies précisément | C11 (`CMAKE_C_STANDARD 11`, extensions OFF), Release par défaut + NDEBUG, `-Werror`, symboles RESTCONF_* | couvert |
| RÈGLE 5 — options de durcissement obligatoires | `-fPIE`/`-pie`, `-fstack-protector-strong` (pile), `_FORTIFY_SOURCE=2` (tas, optimisé), `-Wl,-z,relro -Wl,-z,now` (chargement) ; ASLR = noyau (aucune option) | couvert |
| RÈGLE 7 — compiler sans erreur ni avertissement, options exigeantes | `-Wall -Wextra -Wpedantic` + strict sondé (`-Wconversion -Wduplicated-cond -Wduplicated-branches -Wlogical-op -Wnull-dereference -Wuseless-cast -Wundef -Wwrite-strings`) ; `-Werror` | couvert |
| RECO 8 — options les plus exigeantes ; justification si écart | `-Weverything` écarté (annexe B.1.2 : non systématique) — justification consignée | couvert |
| RÈGLE 9 — production compilée en release | Défaut CMake Release (forcé si non précisé) | couvert |
| Annexe B.2 — durcissement gras | `-Wformat=2` ✓, `-Wformat-security` ✓, `-Wwrite-strings` **ajouté** (manquant avant audit), `-Wstack-protector` → `-fstack-protector-strong` (plus fort) | couvert |
| Annexe B.1 — base | `-Wall -Wextra -pedantic` ✓ (`-std=c11` au lieu de c99/c90 — standard précisé, conforme à la règle 2) | couvert |
| RECO 174 — complexité cyclomatique limitée | lizard ≤ 10 (cible `complexity`, gate) — AvgCCN 5.5 aujourd'hui | couvert |
| RECO 175 — fonction = un traitement, longueur raisonnable | AvgNLOC ~18 ; découpage auth.c ( CCN ≤ 10 ) | couvert |
| Flags non cités par le guide ( conservés, justifiés ) | `-fcf-protection=full` (CET), `-fstack-clash-protection`, `-Wl,-z,noexecstack`, `-Wshadow`, `-Wformat=2` ( gras ✓ cité) | couvert (justifié) |
| Points non vérifiables statiquement | Identité/intégrité des dépendances ( build-ext non signé — à trancher à l'installation ) ; politique de logs/erreurs ; gestion des privilèges ( pas de setuid attendu ) | **ouvert** ( installation ) |

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-16 | Propriétaire | Quand tracer l'audit ANSSI ? | **Maintenant** (pas seulement quand le cœur compile stablement) |

### install-packaging — Installation & packaging
**Status:** done
**Complexity:** complex
**Export:** non

Remplacer le préfixe de dev (`build-ext/install`) par une installation propre : chemins de
déploiement validés par le propriétaire (2026-12-16) — binaire `/usr/sbin`, modules YANG
`/usr/share/yang/modules/restconf`, docs/scripts `/usr/share/restconf`, conf `/etc/restconf/`, données `/var/lib/restconf/` ; paquet **deb
`restconf`** ; systemd **optionnel** ; utilisateur du service = **même que
netconf/sysrepo** (à vérifier dans sysrepo — sysrepo semble ne supporter qu'un
seul user/groupe avec le droit de changer le nom d'utilisateur de session) ;
repo sysrepo = **défaut sysrepo** (shm dans `/dev/shm`) en production, **autre chemin
pour les tests**. Bloqué par ansi-audit pour les choix de durcissement finaux.

**Progress (2026-12-16):** deb → oui ; systemd optionnel ; chemins exacts
validés ( binaire `/usr/sbin`, YANG `/usr/share/yang/modules/restconf`, docs/scripts `/usr/share/restconf`, conf `/etc/restconf/`, données
`/var/lib/restconf/` ). Utilisateur du service — faits vérifiés dans la source
sysrepo 5.5.2 :
- `sr_nacm_set_user()` (chemin NACM retenu) stocke juste le label — **aucune
  vérification de superuser, aucune résolution de mot de passe** → le `sub` du
  JWT passe tel quel, le service n'a PAS besoin d'être le superuser sysrepo pour
  NACM.
- `sr_session_set_user()` exige `geteuid() == SR_SU_UID` (compile-time `SYSREPO_SUPERUSER_UID`,
  **défaut 0 = root**) — **non requis** pour NACM ; à n'utiliser que si
  l'identité d'édition doit changer (hors scope actuel).
- Conséquence : l'utilisateur du service reste configurable (défaut = celui de
  netconf/sysrepo côté intégrateur) mais n'est PAS contraint par NACM ; seul le
  provisionnement (`sysrepoctl`, droits sur le repo) dépend du superuser sysrepo. Chemins
  de déploiement posés via options CMake (`RESTCONF_YANG_MODULE_DIR`, `RESTCONF_DATA_DIR`, `RESTCONF_MODULES_PERMS`, `RESTCONF_MODULES_OWNER/GROUP`,
  `SR_YANG_MODULE_DIR` dérivé, `RESTCONF_SYSREPO_SETUP`) ; `share/restconf/scripts/setup.sh` +
  `common.sh` posés (miroir netopeer2, installation des modules via `sysrepoctl`
  à l'install) ; binaire en `CMAKE_INSTALL_SBINDIR`. deb/systemd en suspens.

**Progress (2027-01-01):** deb + systemd livrés. Options CMake
`RESTCONF_SYSCONFDIR` (`etc/restconf`, absolu `/etc/restconf` pour un
préfixe `/usr`) et `RESTCONF_STATE_DIR` (`/var/lib/restconf`) ; conf
par défaut `packaging/restconf.conf` installée, répertoire d'état créé
à l'install (DESTDIR-aware), unité `packaging/systemd/restconf.service`
installée en copie partagée et dans le répertoire systemd si
`RESTCONF_INSTALL_SYSTEMD=ON`. `scripts/make-deb.sh` assemble le deb
avec dpkg-deb (pas de debhelper) depuis un build
`RESTCONF_SYSREPO_SETUP=OFF` + chemins absolus ; postinst : utilisateur
système `restconf`, état `/var/lib/restconf`, provisioning sysrepo en
root, unité jamais activée. Test CTest `packaging`
(`test/test_packaging.sh`) : layout DESTDIR `/usr`, `systemd-analyze
verify --root`, contenu du deb, postinst/conffiles.


**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | install-packaging : quel utilisateur de service retenir — même que netconf/sysrepo — et faut-il un paquet deb + systemd optionnel ? | (Agent 2026-12-27) Paquet deb et systemd optionnel (déjà actés). Utilisateur configurable, par défaut celui de sysrepo, jamais root ; avec un user keyring, son UID doit être celui qui provisionne les clés (keyrings(7), à vérifier en container). |

### reverse-proxy — Reverse proxy & déploiement
**Status:** done
**Complexity:** simple
**Export:** non

Documentation de la topologie : reverse proxy terminant HTTPS (HTTP/1.1, h2 ou
h3) devant le serveur h2c. Pas de TLS dans le processus. **Haproxy** installé —
proxy retenu (2026-12-16). Bloqué par install-packaging.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-18 | Audit | reverse-proxy : quelle topologie haproxy retenir — quel contrat (HTTPS terminal, transfert sans altérer les URI) et faut-il documenter le profil ? | (Agent 2026-12-27) Oui, documenter : HAProxy termine TLS (RFC 8040 §2.1), backend `proto h2` sur loopback ou socket unix, 0-RTT désactivé (§12), `Authorization` transmis, URI non normalisées (`%2C`, `%2F`, §3.5.3), taille de corps bornée (§12). |

**Progress (2027-01-01):** profil livré. `doc/reverse-proxy.md`
(contrat RFC 8040 §2.1/§12/§3.5.3, topologie, anti-patterns) et
exemple installable `packaging/haproxy/restconf.cfg` (frontend
`ssl crt … alpn h2,http/1.1`, backend `proto h2` loopback 127.0.0.1:8080
ou socket unix, `timeout tunnel 1h`, aucun `early-data` ni
normalisation d'URI, `Authorization` intact, borne de corps = 1 Mio
du serveur). `haproxy -c` validé sur les deux variantes (HAProxy
3.4.9). Installé dans `${RESTCONF_DATA_DIR}/haproxy/` ; contrôlé
dans `test/test_packaging.sh` (présence, contrat, `haproxy -c` si
l'outil est présent).
