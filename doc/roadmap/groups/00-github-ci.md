# CI — Stratégie de CI

**Status:** active
**Created:** 2026-12-16
**Archived:** —

Le CI ne peux pas utiliser les keyring pour passer les tests car les keyring fonction avec le kernel compatible.
Le CI devient donc installable. Pour cela une faut une option qui désactive le fonctionnement avec keyring pour passer
par un système de fichier partagé entre le server auth et notre service. Le keyring (et sa lib) devient une option cmake.
