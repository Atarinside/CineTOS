# CinéTOS 2.1

(c) 2026-2027 - [Atarinside.com](https://www.atarinside.com). Sous licence GNU GPL v2 ou ultérieure.

*English version: [README.md](README.md)*

CinéTOS lit vos films sur un Atari ST, STE, Mega STE, TT ou Falcon, avec le son. Les films restent sur votre ordinateur ou
votre NAS, dans leur format habituel (MKV, MP4, AVI...). Un petit serveur les convertit en direct, et l'Atari les reçoit par
un **CosmosEx** ou une carte réseau **NetUSBee**. Rien à préparer : on choisit un film dans la liste, il démarre quelques
secondes plus tard.

<p align="center">
<img src="screenshots/film-falcon.png" width="49%" alt="Film en 256 couleurs sur un Falcon">
<img src="screenshots/bar-tt.png" width="49%" alt="Film et barre de contrôles sur un TT">
</p>
<p align="center">
<img src="screenshots/list-ste.png" width="49%" alt="Liste des films sur un STE">
<img src="screenshots/settings-ste.png" width="49%" alt="Réglages de l'image sur un STE">
</p>
<p align="center"><i>Falcon en 256 couleurs, TT et STE avec 16 couleurs par bande de 16 lignes (émulateur). Film : Big Buck Bunny,
(c) 2008 Blender Foundation, <a href="https://peach.blender.org">peach.blender.org</a>, CC BY 3.0.</i></p>

- **Aucune conversion à l'avance**, aucun fichier en plus sur vos disques : tout se fait pendant la lecture.
- **Barre de contrôles à la souris** : curseur de temps, sauts, pause, image par image, volume.
- **Réglages de l'image** pendant le film : lumière, contraste, saturation, teinte.
- **Sous-titres** inclus dans le film : texte ou images, piste choisie d'une touche.
- **La liste montre une image** et une courte description de chaque film. Les longs titres défilent.
- **Six langues** : français, anglais, allemand, espagnol, italien, portugais. Un simple fichier texte suffit pour en ajouter.
- **STinG n'est pas nécessaire** avec une carte réseau.

## Ce qu'il faut

**Côté Atari**

- Un ST, STE, Mega STE, TT030 ou Falcon030 avec un écran couleur et au moins 1 Mo de mémoire. Plus il y a de mémoire, plus la
  réserve d'images est longue.
- Une de ces deux liaisons avec votre réseau :
  - un **CosmosEx** sur le port ACSI. Son Raspberry Pi doit avoir ffmpeg dans `/usr/local/bin/ffmpeg` :
    [voir ici](https://github.com/Atarinside/CosmosEx-Media-Player/blob/main/LISEZMOI.md), un ffmpeg prêt à l'emploi y est
    fourni ;
  - une carte **NetUSBee** (ou compatible EtherNEC) sur le port cartouche. C'est la seule solution sur Falcon.

**Côté serveur**

- N'importe quel ordinateur ou NAS avec Docker, sur le même réseau. Trois cœurs de processeur sont conseillés pour les films
  en 4K.

### Modes d'image

F1 dans la liste change de mode. Seuls ceux que votre Atari sait afficher sont proposés. Images par seconde, selon la machine :

| Atari | Branchement | 16 couleurs | 16 couleurs par bande | 256 couleurs |
|---|---|:---:|:---:|:---:|
| ST | CosmosEx | **12,5** ou 25 | – | – |
| ST | NetUSBee | **12,5** | – | – |
| STE, Mega STE | CosmosEx | 12,5 ou 25 | 12,5 ou **25** | – |
| STE, Mega STE | NetUSBee | 12,5 | **12,5** | – |
| TT | CosmosEx | 12,5 ou 25 | 12,5 ou **25** | 12,5 |
| TT | NetUSBee | 12,5 ou 25 | **12,5** | 12,5 |
| Falcon | NetUSBee | 12,5 ou 25 | – | **12,5** |

- **En gras** : le mode utilisé la première fois.
- **16 couleurs par bande** : les 16 couleurs changent toutes les 16 lignes, l'image entière en montre donc beaucoup plus.

### Ce qui a été testé

Sur de vraies machines : Mega STE et TT030 avec un CosmosEx, Falcon030 avec une NetUSBee. Sur émulateur seulement : ST et STE.
La version 2.1 a été essayée sur ces trois machines, dans tous leurs modes d'image, sans coupure.

## Installation

### 1. Le serveur

Le serveur est un conteneur Docker. Il se place sur n'importe quelle machine qui sait en faire tourner un et qui voit vos films :
PC, NAS (Synology, Unraid, QNAP, TrueNAS...), mini-PC ou serveur.

**1. Récupérer les fichiers** : bouton vert *Code > Download ZIP* en haut de cette page, ou
`git clone https://github.com/Atarinside/CineTOS`.

**2. Indiquer le dossier des films** dans `docker-compose.yml`, à la place de `/path/to/your/films` :

| Système | Exemple |
|---|---|
| PC Linux | `/home/moi/films` |
| PC Windows | `D:/Films` |
| Mac | `/Users/moi/Movies` |
| NAS Synology | `/volume1/video` |

**3. Lancer le conteneur** :

- **PC ou serveur Linux, Windows, Mac** : installer Docker (sous Windows et Mac : Docker Desktop), puis, dans le dossier de
  CinéTOS :

  ```
  docker compose up -d --build
  ```

- **NAS Synology** (DSM 7.2 ou plus récent, modèle compatible avec Container Manager) : copier le dossier sur le NAS, puis
  *Container Manager > Projet > Créer*, choisir ce dossier et le `docker-compose.yml` qui s'y trouve.
- **Unraid** : copier le dossier dans `/mnt/user/appdata/cinetos` et lancer `unraid/install.sh`. Les réglages sont ensuite dans
  la page Docker. Ici, `docker-compose.yml` ne sert pas : le dossier des films se choisit dans cette page.
- **Autre système** : la même commande `docker compose`, ou son outil pour les fichiers Compose.

**4. Vérifier** : ouvrir `http://adresse-du-serveur:8321/`. La page dit combien de films et de dossiers ont été trouvés, sans
compter ce qui est dans les sous-dossiers. Si elle affiche 0 film et 0 dossier, le chemin est faux, ou le conteneur n'a pas le
droit de lire le dossier : enlever le `#` de la ligne `user:` dans `docker-compose.yml` et y mettre
le numéro du compte qui peut le lire. Sous Windows, autoriser aussi le port 8321 dans le pare-feu.

Essayé sous Unraid et sous Linux. Pas encore essayé sous Windows, Mac ou Synology : vos retours sont les bienvenus.

Le dossier des films est ouvert en lecture seule : CinéTOS ne modifie jamais vos fichiers. Il n'y a ni mot de passe ni
chiffrement : **garder le serveur sur le réseau de la maison**, ne pas ouvrir son port sur la box.

### 2. L'Atari

1. Copier `CINETOS.TOS`, `CINETOS.INF` et le dossier `LANG` (dans `bin/`, ou à la page
   [Releases](https://github.com/Atarinside/CineTOS/releases)) dans le même dossier, sur un lecteur où l'on peut écrire.
2. Dans `CINETOS.INF`, écrire l'adresse du serveur sur la première ligne, par exemple `192.168.1.10:8321`. En chiffres, pas un
   nom.
3. Lancer `CINETOS.TOS`. Il cherche un CosmosEx, puis une carte réseau.

## Touches

| Dans la liste | |
|---|---|
| Flèches | choisir un film, changer de page |
| Une lettre ou un chiffre | aller au premier film qui commence ainsi |
| Return | lire |
| F2 | reprendre où on s'était arrêté |
| F1 | mode d'image |
| F10 | langue |
| Help | aide |
| Esc | quitter |

| Pendant le film | |
|---|---|
| Souris | barre de contrôles : boutons, et curseur de temps à faire glisser |
| Espace | pause |
| Gauche, droite | 1 minute ; en pause, une image |
| Haut, bas | 10 minutes |
| Return, Esc | sauter tout de suite, ou annuler. Plusieurs sauts de suite s'ajoutent |
| + - | volume |
| F3 F4 | son plus tôt, plus tard |
| F5 F6 | lumière |
| R | réglages de l'image. Flèches pour régler, Z pour la RAZ, Return pour finir |
| S | piste de sous-titres suivante, puis aucune |
| I | informations |
| H, Help | aide ; le film reprend ensuite |
| Esc | retour à la liste |

Les réglages sont enregistrés dans `CINETOS.INF` en quittant. Deux lignes peuvent être ajoutées à la main, pour une carte
réseau : `IP=192.168.1.50` donne une adresse fixe à l'Atari au lieu du DHCP, et `B=300` impose le débit en Ko/s au lieu de le
mesurer. Essayer une valeur plus basse si le film saccade.

## Réglages du serveur

Ils sont dans `docker-compose.yml` (sur Unraid : dans la page Docker). Après un changement, relancer la même commande ou le projet.

| Variable | Au départ | |
|---|---|---|
| `AUDIO` | `original` | langues par ordre de préférence, par exemple `fr` ou `en,fr` ; `original` : la piste par défaut du film |
| `SUBTITLES` | `forced` | au départ : `forced` (seulement les passages en langue étrangère), `full` (complets) ou `none` (aucun), dans la langue du TOS |
| `MAX_FILMS` | 3 | nombre d'Atari qui lisent en même temps |
| `BUFFER_MB` | 24 | film converti d'avance, par Atari |
| `THREADS` | 4 | fils de décodage par film |

**Image d'un film dans la liste** : une image rangée avec le film (même nom, ou `poster`, `folder`, `cover`, `affiche`...), puis
le dossier `/posters`, puis l'image incluse dans le fichier, sinon une image tirée du film.

## Ajouter une langue

Copier `LANG\ENGLISH.LNG` sous un autre nom (8 lettres majuscules au plus) et traduire ce qui suit chaque `=`. La langue
apparaît avec F10. Rien à recompiler, ni sur l'Atari ni sur le serveur. Une ligne absente s'affiche en anglais. Si vous nous
l'envoyez, nous l'ajouterons ici. Les traductions autres que le français et l'anglais n'ont pas encore été relues par des
personnes dont c'est la langue : les corrections sont les bienvenues.

## En cas de problème

- *Le serveur ne répond pas* : vérifier l'adresse dans `CINETOS.INF`, et l'ouvrir dans un navigateur.
- *Le film ne s'ouvre pas* (CosmosEx) : ffmpeg manque sur le CosmosEx, voir plus haut.
- *STinG utilise la carte réseau* : démarrer l'Atari sans STinG.
- CosmosEx Remote est mis en pause pendant le film, et reprend ensuite.
- Après une erreur, les détails sont dans `CINETOS.LOG`, à côté du programme. Merci de le joindre à votre message.

## Comment ça marche

L'Atari en fait très peu : il lit, pose les morceaux de 16x8 points qui ont changé, et joue le son (par DMA, ou par la puce YM2149 sur ST). Le serveur fait le
reste : pour chaque image, il calcule les meilleures palettes pour la machine qui a demandé le film, et n'envoie jamais plus que
ce que l'Atari peut afficher à temps. Voir [DEVELOPER.md](DEVELOPER.md), [docs/FORMAT.md](docs/FORMAT.md) et
[docs/PROTOCOL.md](docs/PROTOCOL.md) (en anglais).

## Merci

- **David Ascenso**, pour [ST Video](https://github.com/DDRCREW-PROG/STVideo) (GPL v2 ou ultérieure) : le lecteur de CinéTOS est
  parti du sien, et plusieurs de ses routines y sont encore.
- **[Jookie](https://www.atari-forum.com/memberlist.php?mode=viewprofile&u=677)**, pour le CosmosEx, et **[Thomas Bernard (nanard)](https://www.atari-forum.com/memberlist.php?mode=viewprofile&u=24844)**, pour son module de lecture audio, par lequel passent les films.
- **Haltero / Abstract**, pour [XNETFTP](https://github.com/Haltero-Abstract/XNETFTP) (MIT) : l'accès à la carte NetUSBee en vient.
- **Paulo Simoes**, pour la table des niveaux du YM2149 (2012), distribuée avec Hatari (GPL v2 ou ultérieure).
- **Red Hat**, pour Liberation Sans (SIL OFL 1.1), utilisée pour les sous-titres.
- L'équipe de **Hatari**, sans qui rien n'aurait pu être essayé.
