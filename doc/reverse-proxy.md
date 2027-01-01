# Reverse proxy — topologie et profil HAProxy

Le serveur **ne fait pas de TLS** : il parle h2c (HTTP/2 cleartext) et
le HTTPS est terminé par un reverse proxy devant lui. Ce document est le
contrat de ce proxy. Proxy retenu : **HAProxy** (décision 2026-12-16).
L'exemple installable est `packaging/haproxy/restconf.cfg` (installé
dans `${RESTCONF_DATA_DIR}/haproxy/`) ; l'e2e (`scripts/e2e-gate.sh`)
exerce déjà la même topologie : pytest → HAProxy (TLS, h2) → h2c.

## Topologie

```
client --HTTPS (h2 ou HTTP/1.1, ALPN)--> HAProxy --h2c--> restconf
                                              (TLS terminé ici)
```

- Côté client : frontend `ssl crt <combined.pem> alpn h2,http/1.1`
  (h2 prioritaire, HTTP/1.1 en repli).
- Côté serveur : backend `proto h2`, sur **loopback uniquement**
  (`server rc 127.0.0.1:8080 proto h2`, bind par défaut
  `tcp:127.0.0.1:8080`) ou, préférentiellement si proxy et serveur
  tournent sous des utilisateurs différents, **socket unix**
  (`server rc unix@/var/run/restconf.sock proto h2`, bind
  `unix:/var/run/restconf.sock`, groupe = groupe du proxy, mode 0660).
  Le h2c n'est jamais exposé directement.

## Contrat (RFC 8040)

| Exigence | Référence | Mise en œuvre HAProxy |
|---|---|---|
| TLS terminé par le proxy ; serveur en clair | §2.1 | `bind ... ssl crt` côté client, `proto h2` côté backend ; aucun certificat/clé dans le processus restconf. |
| 0-RTT désactivé | §12 | Ne jamais ajouter `early-data` au `bind` (désactivé par défaut dans HAProxy). |
| `Authorization` transmis tel quel | auth JWT (doc/jwt-profile.md) | Aucun `http-request set-header`/`del-header` sur `Authorization` ; pas de terminaison d'authentification au proxy. |
| URI non normalisées (`%2C`, `%2F` préservés) | §3.5.3 | Aucune directive de normalisation : pas de `http-request normalize-uri`, pas de `http-request set-path`, pas de décodage `%XX` dans le chemin. HAProxy transmet l'URI telle quelle par défaut. |
| Taille de corps bornée | §12 | Le serveur est l'autorité : `RC_HTTP_MAX_BODY` = 1 Mio (`src/http.h`), au-delà 413. Le proxy ne doit imposer **aucune** borne inférieure ni tronquer : pas de `http-request deny` sur `content-length`, corps en streaming. `timeout tunnel` long (1 h) pour les flux HTTP/2 multiplexés et les SSE ; `timeout client`/`server` de 30 s pour le reste. |
| `Location` publiques correctes | §6.2 | `external-url` de la conf serveur (`packaging/restconf.conf`), ex. `https://proxy.example.com/restconf` ; le proxy ne réécrit pas les réponses. |

## Vérification

```sh
haproxy -c -f /path/to/restconf.cfg   # syntaxe (validé localement, HAProxy 3.4.9)
scripts/e2e-gate.sh                    # topologie réelle : TLS -> h2c, auth, CRUD
```

L'exemple livré est contrôlé dans `test/test_packaging.sh` (présence à
l'install + `haproxy -c` quand l'outil est disponible).

## Anti-patterns

- `early-data` sur le `bind` (0-RTT, interdit §12).
- `http-request normalize-uri` / `set-path` : décode `%2F` et casse les
  identifiants de listes (§3.5.3).
- `http-request set-header Authorization …` ou suppression du header :
  l'authentification JWT se fait dans le serveur, pas au proxy.
- Frontend/backend de même nom : refusé par HAProxy ≥ 3.3
  (`fe_restconf` / `restconf`).
- Exposer le port h2c (TCP ou socket unix accessible) hors du proxy.
- Borne de corps plus stricte que 1 Mio au proxy : les refus doivent
  venir du serveur (413), pas d'un rejet opaque du proxy.
