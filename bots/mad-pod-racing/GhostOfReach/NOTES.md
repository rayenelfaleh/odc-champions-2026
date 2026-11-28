# mad-pod-racing · GhostOfReach

- **Fichier :** [`bot.cpp`](bot.cpp) · **Langage :** C++ · **Version :** v11
- **Ligue :** Légende · **Rang :** 270 / 2 366, score 36,34, classement à 100 % · relevé API du 28 nov 2026 à 18:30 UTC
- **État :** soumise le 28 nov à 00:14 UTC ; remplacée en ligne le 28 nov à 19:19 UTC par une version plus récente, encore en cours de classement
- **Ce que fait le bot :** Un coureur et un bloqueur : le pod le plus avancé court (vise le checkpoint moins quelques tours de vitesse, tourne tôt vers le suivant), l'autre attend le meilleur pod adverse devant son prochain checkpoint et le percute. Avant un choc, il essaie une dizaine de coups, simule les 4 pods quelques tours et garde la plus grande avance de notre meilleur pod sur le leur. Poussée jusqu'à 200. Coût constant par tour.
- **Ce qui reste faible :** Perd contre les 50 premiers (9 victoires sur ses 20 dernières parties classées). Il court trop lentement : environ 140 tours seul sur 3 tours de piste, contre 95 à 130 pour les meilleurs. Il traite le BOOST comme commun aux deux pods (comme l'énoncé) ; nos parties rejouées indiquent plutôt un BOOST par pod, à vérifier.

Bot écrit avec une IA. Pour l'améliorer : copie-le dans **ton** dossier `bots/mad-pod-racing/<ton-pseudo>/`, note ce que tu changes et ton résultat. Voir [Contribuer](../../../CONTRIBUTING.md).
