![ViceTV : YouTube et Twitch directement dans GTA VI, mod créé par xolde](images/banniere.png)

# ViceTV

**YouTube et Twitch directement dans GTA VI**, sur le téléphone de ton personnage, sur les télés du jeu, en plein écran ou dans un coin pendant que tu joues.

Mod créé par **xolde**. Mode histoire uniquement.

## [⬇️ Télécharger la dernière version](../../releases/latest)

## Ce que le mod apporte

- **Une vraie appli sur le téléphone**, avec son icône à côté des autres.
- **YouTube** : recherche, propositions et vidéos par thème.
- **Twitch** : directs, recherche de chaînes, rediffusions et clips, même quand la chaîne est hors ligne.
- **Les télés du jeu** : l'image s'affiche dans l'écran même de la télé.
- **5 façons de regarder** : téléphone, paysage, plein écran, télé, ou coin de l'écran.
- Favoris, vidéo suivante, volume, et qualité de 360p à 1080p.
- Tout se fait au clavier ou à la manette, en français.

<img src="images/reglages.png" alt="La page Réglages de ViceTV sur le téléphone" width="260">

## Installation

1. Ferme le jeu.
2. Télécharge le zip, puis clic droit et **Extraire tout**.
3. Double-clique sur **Installer.bat**. Il trouve ton jeu, copie le mod et te propose d'ajouter ViceHook s'il te manque.
4. Lance le jeu et appuie sur **F5**.

Il te faut GTA VI version **1.0.2.1**, [ViceHook](https://github.com/0x000NULL/vicehook) 0.29.2 ou plus récent (inclus dans le zip) et Windows 10 ou 11. Le mod a été testé avec VODKA 0.9.1.

## Les touches

| Action | Clavier | Manette |
|---|---|---|
| Ouvrir l'appli | F5 | icône ViceTV du téléphone |
| Pause, appli fermée | F5 deux fois | LB + RB |
| Quitter la vidéo, appli fermée | F5 gardée 1 s | LB + RB gardées 1 s |
| Plein écran / paysage | F | Y |
| Valider / revenir | Entrée / Retour | A / B |
| Changer d'onglet | Tab | LB / RB |

Devant une télé du jeu, appuie sur **F5** pour y mettre ViceTV. Avec le mod Homestead, change simplement de chaîne.

## Est-ce que c'est sûr ?

- **Le code est public** : tout ce que fait le mod se lit dans le dossier [`src`](src).
- **Tu peux vérifier** : en compilant ce code avec `build.sh` et zig 0.17.1, on obtient exactement le `ViceTV.asi` du zip.
- **Aucun compte, aucun mot de passe.** Tes favoris et tes recherches restent sur ton PC.
- **Le mod se connecte à YouTube et à Twitch**, pour les listes, les images et les vidéos. Il n'ouvre un autre site que si tu lui donnes toi-même un lien à lire.
- **L'installateur** copie des fichiers dans le dossier `mods` du jeu. Il est lisible ici : [`installateur/installer.ps1`](installateur/installer.ps1).

Windows ou ton antivirus peuvent afficher un avertissement : les fichiers ne sont pas signés, et un mod s'ajoute au jeu pendant qu'il tourne. Pour vérifier que ton zip est le bon, compare son empreinte :

```powershell
Get-FileHash "ViceTV-2.5-par-xolde.zip"
```

| Fichier | SHA-256 |
|---|---|
| ViceTV-2.5-par-xolde.zip | `9c613f602ad5119ed6ac8814e63fc887d21ad8d56915aa2e8b4cfeac0227a756` |
| ViceTV.asi | `3ca2ee507ef9e53531f9911571861e8d35bf7770f486e008e54c1ff06797f606` |

## Bon à savoir

- Les pubs Twitch passent, et les rediffusions réservées aux abonnés le restent.
- Si YouTube ne marche plus, remplace `ViceTV\tools\yt-dlp.exe` par la [dernière version](https://github.com/yt-dlp/yt-dlp/releases).
- Pour désinstaller : supprime `ViceTV.asi` et le dossier `ViceTV` dans `mods`.
- Un problème ? Ouvre une [issue](../../issues) avec ton fichier `mods\ViceTV\vicetv.log`.

## Compiler

```sh
pip install ziglang==0.17.1
SDK=/chemin/vers/le/SDK/de/ViceHook ./build.sh
```

## Remerciements et licences

Le code de ViceTV est sous licence [MIT](LICENSE). Il s'appuie sur [ViceHook](https://github.com/0x000NULL/vicehook) (0x000NULL), sur la méthode de [VISE](https://github.com/letilav0/VISE) (letilav0) pour l'icône du téléphone, et sur [yt-dlp](https://github.com/yt-dlp/yt-dlp), [FFmpeg](https://ffmpeg.org) (version LGPL de [BtbN](https://github.com/BtbN/FFmpeg-Builds)) et [Deno](https://deno.com), fournis tels quels dans le zip. Leurs licences sont dans [`licences`](licences).

ViceTV est un mod de fan, sans lien avec Rockstar Games, Take-Two, YouTube ou Twitch.
