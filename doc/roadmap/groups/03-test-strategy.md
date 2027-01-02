# test-strategy — Stratégie de test et gates

**Status:** active
**Created:** 2027-01-01
**Archived:** —

Décomposition du document `doc/testing.md`. Les tests unitaires Criterion, l’intégration,
la gate e2e et les fuzzers locaux existent ; leurs limites et leur isolation doivent être
corrigées avant de revendiquer une couverture ou des gates verts. Aucun test n’a été
exécuté pour cette passe.

## Items

### test-pyramid — Pyramide et isolation des niveaux
**Status:** in_progress
**Complexity:** complex
**Export:** non

Définir et documenter les niveaux unitaire → intégration sysrepo/h2c → e2e HAProxy TLS →
fuzz/sanitizers → packaging conteneur. Chaque niveau doit avoir des fixtures isolées,
an oracle de statut/corps/effet datastore et une preuve d’exécution. Voir `doc/testing.md`.

### unit-oracles — Oracles unitaires et helpers
**Status:** todo
**Complexity:** simple
**Export:** non

Corriger les tests qui entérinent un prédicat ignoré, le mapping NACM PUT, startup
inscriptible et le chemin de clé brut ; corriger le helper `craft()` sous-alloué. Ajouter
les cas JWT `aud`/`kid`, config, media types, URI/query, ETag/date et duplication d’arbres.

### integration-security — Intégration sécurité et concurrence
**Status:** todo
**Complexity:** complex
**Export:** oui

Prévoir repo sysrepo isolé, utilisateurs NACM non recovery, datastores/méthodes, RPC/actions,
PUT préservant les frères, ETag/verrous/ring, réponse > 65535 octets avec flow control,
`RST_STREAM`, clients lents, fermeture SSE, threads et absence de hangs/fuites.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert tests d’intégration C/sysrepo/nghttp2. Lecture seule, aucun build/test.
Contexte : les tests actuels utilisent souvent le recovery user et ne couvrent pas les
callbacks nghttp2 réels. Lis test/test_integration.c, test/test_http.c, test/test_nacm.c
et doc/testing.md. Question : quelle matrice de tests d’intégration couvre S01/S02/S03,
B03–B10, S11/S12 et NACM non-root ? Livrable : cas → couche → oracle → gate → référence,
en distinguant tests unitaires, intégration et e2e.
```

### e2e-isolation — E2E isolé et assertions exactes
**Status:** todo
**Complexity:** complex
**Export:** non

Remplacer le repo/ports/processus partagés par des fixtures uniques, suivre les PID au lieu
de `pkill` global, vérifier les certificats avec une CA de test et éviter `verify=False`.
Ajouter SSE multi-utilisateurs, ETag, DELETE, RPC, JWT, URI, HEAD/OPTIONS, 204/304 et
erreurs de transport avec assertions exactes.

### fuzz-sanitizers — Fuzz, sanitizers et leaks
**Status:** in_progress
**Complexity:** complex
**Export:** oui

Corriger d’abord les codes de sortie, hangs et oracles sémantiques des harnais. Ajouter
HTTP headers/body, URI/fields, configuration, store/XPath et cycle SSE/callbacks nghttp2.
Prévoir libFuzzer court en gate après durcissement, AFL++ en soak et LSan dédié avec
suppressions revues. Ne jamais utiliser de clé de production.

```export
Contexte commun : projet /Users/melanie/Documents/restconf, branche muse/h2c,
HEAD e31b698fca7341324e6114693a36cbdeb4713b82, date 2027-01-01 UTC. Rapport
historique : doc/roadmap/archive/audit-janvier-2027.md, HEAD d’audit
34c714b9997f6e685abebef48839895821ca8dec. Les alias S/B/T ne sont pas des slugs
roadmap. Passe en lecture seule : aucun build, test, sanitizer ou gate.
Tu es un expert fuzzing/libFuzzer/AFL++ et sanitizers. Lecture seule, aucun build/test.
Contexte : scripts/fuzz.sh masque potentiellement le statut via tail, la CI impose
detect_leaks=0 et les harnais ignorent souvent les retours. Lis fuzz/, scripts/fuzz.sh,
scripts/afl-fuzz.sh et .github/workflows/ci.yml. Question : quels oracles, timeouts et
gates sont nécessaires pour crash/hang/leak/artefact non traité ? Livrable : plan de
harnais et gates, sans exécuter ni revendiquer une couverture fuzz actuelle.
```

### packaging-coverage — Packaging et mesure de couverture
**Status:** todo
**Complexity:** complex
**Export:** non

Tester le paquet Release avec keyring de production, `DESTDIR`, postinst, sysrepo, systemd
et HAProxy dans un conteneur/VM jetable. Corriger l’agrégation de couverture avant tout
seuil CI et réexécuter sur un HEAD identifié ; le rapport daté reste historique.

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
| 2027-01-01 | Audit | Une campagne fuzz locale suffit-elle à couvrir les leaks ? | Non : elle doit être une gate avec code de sortie, timeouts et LSan, pas une campagne non branchée. |
