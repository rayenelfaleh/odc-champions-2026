# Contribuer au repo

**En bref :** ce repo est la base commune des équipes. L'objectif est la ligue **Légende** ; chaque trouvaille utile sur le chemin va ici, dans **son propre petit fichier**. Depuis le 28 nov 2026 le repo est **privé** : on peut aussi y partager le **code de nos bots d'entraînement**.

## Avant tout : l'accès

1. Envoie ton pseudo GitHub au coach.
2. Accepte l'invitation reçue par e-mail (ou sur <https://github.com/jodouma/odc-champions-2026/invitations>). Sans ça, tous les liens du repo affichent une erreur 404.
3. Tu as alors le droit d'écrire dans le repo : **plus besoin de fork**. On passe quand même toujours par une branche et une pull request.

## Ajouter une trouvaille (2 minutes, sans rien installer)

1. Ouvre le dossier `trouvailles/` du jeu, par exemple [`fiches/tron-battle/trouvailles/`](fiches/tron-battle/trouvailles/).
2. Clique sur **Add file → Create new file**.
3. Nomme le fichier `AAAA-MM-JJ-sujet-court.md`, par exemple `2026-11-28-piege-murs.md`.
4. Colle le contenu de [`fiches/_modele-trouvaille.md`](fiches/_modele-trouvaille.md) et remplis-le.
5. Clique sur **Commit changes**, choisis **Create a new branch for this commit and start a pull request**, puis **Propose changes** et **Create pull request**. Ne choisis pas « Commit directly to the main branch ». Le coach relit et valide.

Un exemple rempli : [`2026-11-27-budget-temps.md`](fiches/tron-battle/trouvailles/2026-11-27-budget-temps.md).

## Partager le code d'un bot d'entraînement

Ton bot est mieux classé que celui du repo ou du coach sur un jeu d'entraînement ? Partage-le, pour que tout le monde reparte du meilleur.

1. Crée ton dossier : `bots/<jeu>/<ton-pseudo>/` (exemple : `bots/mad-pod-racing/monpseudo/`).
2. Mets-y ton fichier (`bot.cpp` ou `bot.py`) et un `NOTES.md` de 5 lignes : ligue, rang, date et heure UTC du relevé, ce que fait le bot, ce qui reste faible.
3. Branche, pull request, comme pour une trouvaille. Un dossier par personne : jamais de conflit.
4. Tu améliores le bot d'un autre ? Copie-le dans **ton** dossier, cite-le dans `NOTES.md`, et donne ton résultat (parties, rang).

Règles pour le code :

- **Jeux d'entraînement seulement.** Voir [`bots/README.md`](bots/README.md).
- **Rien pendant une épreuve officielle** (3, 9 et 10 décembre) : ni code, ni prompt, ni astuce sur le jeu du jour. Le règlement interdit le partage entre équipes.
- Pas de jeton ni de mot de passe dans le code.

## Pourquoi un fichier par trouvaille

Deux personnes peuvent contribuer au même jeu, à la même ligue, le même jour : chacune écrit dans **son** fichier, donc git n'a jamais de conflit à résoudre.

| Situation | Quoi faire |
|---|---|
| Quelqu'un a déjà écrit **la même trouvaille** | N'en crée pas une seconde : ajoute une ligne dans sa section « Confirmé par » (date, ligue, ton chiffre). Deux essais qui disent pareil, c'est une preuve plus forte. |
| Ta trouvaille **contredit** une autre | Écris la tienne quand même, avec ta ligue, ta date et ta preuve. Le coach tranche, ou la note « à vérifier ». |
| Deux fichiers ont **le même nom** | Ajoute ton pseudo à la fin : `2026-11-28-piege-murs-pseudo.md`. |
| Tu veux **corriger** la trouvaille d'un autre | Propose la correction dans une pull request, avec ta preuve. |

## Où mettre quoi

| Tu as trouvé… | Ça va dans… |
|---|---|
| Une astuce, un piège ou une mesure sur **un jeu précis** | un nouveau fichier dans `fiches/<jeu>/trouvailles/` |
| Un changement de **ligue ou de rang** | la fiche du jeu, `fiches/<jeu>/README.md` : la ligne « Où on en est » (avec date et heure) et une ligne dans « Le chemin » |
| Une règle valable pour **tous les jeux** | [`docs/bonnes-pratiques.md`](docs/bonnes-pratiques.md), tableau « Erreur → correction → règle » |
| Un **nouveau jeu** d'entraînement | un nouveau dossier `fiches/<jeu>/` : copie [`fiches/_modele.md`](fiches/_modele.md) en `README.md` et crée `trouvailles/` |
| Ton **pseudo CodinGame** | [`docs/jouer-ensemble.md`](docs/jouer-ensemble.md), section « Nos pseudos » |
| Un outil ou un squelette **générique** | [`starters/`](starters/), [`templates/`](templates/) ou [`arena/`](arena/) |
| Le **code de ton bot** d'entraînement | `bots/<jeu>/<ton-pseudo>/`, avec un `NOTES.md` |

Les fiches des jeux sont le **résumé** : le coach y reporte régulièrement les meilleures trouvailles. Tu n'as pas besoin d'y toucher pour partager une astuce.

## Ce qu'une bonne trouvaille contient

- **La ligue et la date** : une astuce de Bois ne vaut pas toujours en Argent.
- **Erreur → correction → règle** : ce qui s'est mal passé, ce que tu as changé, ce qu'on retient.
- **Une preuve chiffrée** : « 14 victoires sur 20 contre la version précédente ». Un chiffre sans source ne compte pas.
- **Des mots simples** : un débutant doit comprendre.

## Avec git, si tu préfères

Une branche par contribution, jamais de push direct sur `main` :

```bash
git checkout -b trouvaille-tron-murs
```

```bash
git add fiches/tron-battle/trouvailles/2026-11-28-piege-murs.md
```

```bash
git commit -m "fiches: Tron Battle, piège des murs en Bronze"
```

```bash
git push origin trouvaille-tron-murs
```

Puis ouvre une pull request sur GitHub.

Pour que ton e-mail personnel n'apparaisse pas dans l'historique, utilise l'adresse « noreply » de GitHub (Settings → Emails → *Keep my email addresses private*) :

```bash
git config user.email "TON_ID+ton-pseudo@users.noreply.github.com"
```

## Ce qu'on ne met jamais ici

Ce repo est **privé**, réservé aux membres invités. Ne partage ni son contenu ni des captures en dehors de l'équipe.

- ❌ **Rien pendant une épreuve officielle** : ni code, ni prompt, ni astuce sur le jeu du jour. Le règlement interdit le partage de code entre équipes.
- ❌ Pas de noms complets, d'e-mails, de numéros de téléphone, de notes ou de rangs de classe. Un pseudo suffit.
- ❌ Pas de jeton, de mot de passe ou de lien de connexion.
- ❌ Pas de documents de l'organisateur.

## Avant de valider

- [ ] Un fichier à moi, bien nommé, dans le bon dossier `trouvailles/` ?
- [ ] La ligue, la date et la preuve y sont ?
- [ ] J'ai vérifié que la trouvaille n'existe pas déjà ?
- [ ] Rien de privé, et rien qui vienne d'une épreuve officielle ?
