# ci-keyring-option — CI : keyring optionnel, repli fichier

**Status:** archived
**Created:** 2026-12-16
**Archived:** 2026-12-16

## Items

### keyring-option — Keyring optionnel + repli fichier
**Status:** done
**Complexity:** complex
**Export:** oui

Le CI ne peut pas utiliser les keyring (dépendants d'un noyau compatible). Le CI doit devenir installable : une option désactive le fonctionnement keyring et passe par un **système de fichiers partagé** entre le serveur d'auth et notre service. Le keyring (et sa lib) devient une **option CMake**.

```export
Tu es un expert de l'authentification JWT pour un service réseau en C qui doit tourner à la fois en CI (sans keyring noyau) et en production (keyring noyau).

Contexte :
- Serveur RESTCONF (h2c, sysrepo, libyang 6, libjwt), profil JWT consigné dans doc/jwt-profile.md (racine + sous-keyring par émetteur, sélection par iss non vérifié, typ at+jwt, tolérance 0, claims iss+sub+exp requis, identité = sub, 401 uniforme, maxsize 16384).
- Implémentation actuelle (commité) : keyring noyau obligatoire via libkeyutils ; sélection maison par iss ; vérification libjwt.
- Nouvelle contrainte (propriétaire, groupe ci-keyring-option) : le CI ne peut pas utiliser les keyring → repli fichier requis ; le keyring (et sa lib) devient une option CMake.
- Modèle de threads : 2 max ; couche auth ; ANSSI ; CCN ≤ 10.

Question : proposer le repli fichier concret — format (un fichier par émetteur ? un fichier unique ? JSON ? octets bruts ?), chemin (ex. /etc/restconf/keys/ ou /var/lib/restconf/keys/), permissions/propriétaire attendus, atomicité de provisionnement, sélection compile-time vs runtime, et ce qui arrive au mode keyring (reste-t-il le défaut ?). Justifier chaque choix.

Livrable attendu : contrat de repli fichier numéroté que je peux encoder en C + points restant à trancher par l'utilisateur.
```

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2026-12-16 | Propriétaire | Pourquoi un repli fichier ? | CI incapable d'utiliser les keyring (dépendants du noyau) ; CI installable ; keyring + lib = option CMake |
| 2026-12-16 | Propriétaire | Comment tester cette partie en CI ? | **Mock** de la partie keyring pour tester dans le CI |
| 2026-12-16 | Propriétaire | Comment mocker la partie keyring ? | Backend fichier **test-only** (option CMake `RESTCONF_JWT_KEYRING=OFF`) |
| 2026-12-16 | Propriétaire | Le repli fichier reste-t-il une fonctionnalité de production ? | **Réservé au test/CI** — le keyring reste le seul backend de production |
