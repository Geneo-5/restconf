# Couches d'abstraction & risque de dépendance (cadre EBIOS)

Proposition — pas encore implémentée. Objectif : limiter le risque lié aux
dépendances (nghttp2, libjwt, sysrepo, libyang) en isolant chaque choix derrière
une interface étroite, pour pouvoir remplacer une dépendance sans réécrire le
serveur.

## Cadre EBIOS

EBIOS exprime le risque comme **gravité × probabilité**. Une dépendance
introduit deux risques :

- **Gravité** : si la dépendance casse (CVE, régression, abandon,
  incompatibilité d'ABI), que casse-t-elle ? Une couche d'abstraction confine la
  panne à son interface — le reste du serveur survit ou se remplace.
- **Probabilité** : plus l'interface est étroite, moins on dépend des détails
  internes, donc moins une mise à jour de la dépendance casse notre code.

Conséquence : chaque dépendance externe est isolée derrière une couche avec une
interface minimale, et le reste du code ne voit que cette interface.

## Couches proposées

```
src/
├── main.c            composition root : câble les couches, ne contient pas de logique
├── http.h / .c       listener + sessions + dispatch (nghttp2)
├── auth.h / .c       validation Bearer → identité (libjwt)
├── encode.h / .c     arbre libyang ↔ JSON/XML (libyang uniquement — UN chemin)
├── nacm.h / .c       identité → utilisateur sysrepo, sr_nacm_* (sysrepo)
├── store.h / .c      cycle de vie sysrepo (connect/start/get/edit/rpc/disconnect)
└── router.h / .c     dispatch méthode × URI → handler (logique métier, sans dépendance externe)
```

### http — nghttp2

Interface minimale : écoute sur un socket h2c, livraison d'une requête (méthode,
URI, headers, body) au handler, renvoi d'une réponse (statut, headers, body). Le
reste du code ne voit **jamais** `nghttp2_*`. Remplaçable par h2o, quiche ou un serveur
maison sans toucher au routage. Risque résiduel : la sémantique h2
(multiplexage, flux) reste spécifique — c'est le prix d'un serveur HTTP.

### auth — libjwt

Interface minimale : `auth_validate(token, &identity)` →
`identity { subject, claims… }` ou erreur typée (401/403). Le reste du code ne
voit **jamais** `jwt_*`. Remplaçable par une autre lib JWT ou une vérification
maison (OpenSSL directement) sans toucher à NACM. Risque résiduel : le profil
JWT (define-profile) reste externe — l'abstraction ne résout pas la décision,
elle la isole.

### encode — libyang (PAS de couche par format)

**Un seul chemin**, sélectionné à l'exécution :

- Sortie : `lyd_print_mem(&str, tree, LYD_XML | LYD_JSON, options)` —
  avec-defaults via `LYD_PRINT_WD_*` (RFC 8040 §4.8.9).
- Entrée : `lyd_parse_data(ctx, parent, in, LYD_XML | LYD_JSON, …)`.

Aucune duplication JSON/XML nulle part ailleurs dans le code. Le format vient du
`Content-Type`/`Accept` de la requête. Risque résiduel : les règles d'encodage YANG sont celles
de libyang — c'est voulu (elles sont normatives pour RFC 7951/7950).

### nacm — sysrepo

Interface minimale : `nacm_apply(session, identity)` câble `sr_nacm_init` /
`sr_nacm_set_user` / `sr_nacm_check_operation` / `sr_nacm_filter_data_read`. Le reste du code ne voit
**jamais** `sr_nacm_*`. Le mapping identité→utilisateur reste bloqué par
define-profile/map-identity — l'abstraction isole ce point sans le résoudre.

### store — sysrepo

Interface minimale : `store_connect/disconnect`, `store_session_start(ds)`, `store_get_subtree(path)`, `store_edit_batch(tree)`, `store_rpc(op, input)`. Le reste du code ne voit
**jamais** `sr_*`. Remplaçable si sysrepo devait être remplacé (gros chantier, mais
contenu).

### router — aucune dépendance

Dispatch méthode × URI → handler, statuts, en-têtes, corps d'erreur structuré.
Logique métier pure, testable sans socket ni dépendance externe.

## Matrice risque → atténuation

| Dépendance | Gravité sans abstraction | Atténuation | Probabilité ↓ |
|---|---|---|---|
| nghttp2 | panne = tout le serveur | couche `http` ; routage intact | interface étroite ; swap documenté |
| libjwt | panne = auth cassée partout | couche `auth` ; NACM intact | profil isolé ; swap documenté |
| sysrepo | panne = tout le backend | couche `store` ; HTTP intact | sessions isolées ; API documentée |
| libyang | panne = encodage cassé | couche `encode` ; UN chemin | format runtime ; pas de dupliqué |
| json-c | imposé par ffrouting | non remplaçable volontairement | documenté ; pas de contournement |

## Ce qui n'est PAS isolé

- **json-c** : imposé par ffrouting — ne pas contourner, ne pas remplacer.
- **Le profil JWT** et le **mapping JWT→utilisateur NACM** : décisions métier,
  pas des dépendances — isolés mais non résolus (define-profile, map-identity).
- **sysrepo lui-même** : c'est le backend ; l'abstraction confine mais ne
  supprime pas la dépendance. Remplacement = chantier majeur, à documenter si
  jamais engagé.
