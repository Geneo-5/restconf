# Roadmap — format et règles

La roadmap est découpée en **groupes** (`groups/NN-nom.md`). Chaque groupe contient des **points** numérotés `RM-NN.M`. Un groupe terminé est **archivé** (déplacé dans `archive/`) pour que les fichiers actifs restent petits.

## Structure

```
doc/roadmap/
├── README.md          ← ce fichier (format + index)
├── groups/            ← groupes actifs
│   └── NN-nom.md
└── archive/           ← groupes terminés (lecture seule)
```

## Format d'un groupe

```markdown
# RM-NN — Titre du groupe

**Status:** active | archived
**Created:** YYYY-MM-DD
**Archived:** YYYY-MM-DD | —

## Items

### RM-NN.M — Titre du point
**Status:** todo | in_progress | blocked | done
**Complexity:** simple | complex | ambiguous
**Export:** oui | non

Description du point.

```export
Prompt auto-contenu pour un autre agent (contexte + question + ce qu'on attend en retour).
```

**Q&A**

| Date | De | Question | Réponse |
|---|---|---|---|
```

- **Complexity** : `simple` (exécution directe), `complex` (beaucoup de travail, mais bien défini), `ambiguous` (décision ou information manquante — ne pas attaquer seul).
- **Export** : `oui` si le point a un bloc `export` — c'est lui qu'on colle à un autre agent/modèle.
- Le bloc `export` doit être **auto-contenu** : l'agent destinataire ne doit rien deviner sur le contexte (projet, RFCs, contraintes, livrable attendu).
- La section **Q&A** enregistre chaque échange : date, origine (qui a posé la question / qui a répondu), question, réponse synthétisée. Garder les réponses courtes ; pointer vers les fichiers/commits pour le détail.

## Règles

1. **Découpage** : un groupe ne doit pas grossir indéfiniment — si un groupe dépasse ~10 points ou mélange des sujets, le scinder en deux (nouveau `NN`, points déplacés, index mis à jour).
2. **Archive** : quand tous les points d'un groupe sont `done` (ou explicitement `wontfix`), passer `Status: archived`, renseigner `Archived:`, déplacer le fichier dans `archive/`, mettre à jour l'index ci-dessous. Ne jamais supprimer un groupe archivé.
3. **Blocage** : un point `ambiguous` ou `complex` qu'on ne maîtrise pas ne s'attaque pas seul — on exporte (bloc `export`), on attend la réponse, on la consigne dans **Q&A**, puis on attaque.
4. **Index** : l'index ci-dessous est la seule vue globale ; il se met à jour à chaque création, archivage ou scindement de groupe.

## Index

Groupes archivés : RM-01 (Squelette & build, archivé le 2026-12-16).

| Groupe | Sujet | Statut | Points |
|---|---|---|---|
| RM-02 | Profil JWT & validation | active | bloqué (décision utilisateur) |
| RM-03 | RFC 8040 cœur | active | todo |
| RM-04 | sysrepo & RFC 8527 | active | todo |
| RM-05 | NACM & JWT→utilisateur | active | bloqué (décision utilisateur) |
| RM-06 | ANSSI traceability & déploiement | active | todo |
| RM-07 | Stratégie de tests | active | todo |
| RM-08 | Abstractions & CI | active | 1/3 done |
