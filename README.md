![ViceTV: YouTube and Twitch right inside GTA VI, mod made by xolde](images/banner.png)

# ViceTV

**English** · [Français](README.fr.md)

**YouTube and Twitch right inside GTA VI**, on your character's phone, on the TVs in the game, in full screen or in a corner while you play.

Mod made by **xolde**. Story mode only.

## [⬇️ Download the latest version](../../releases/latest)

## What it adds

- **A real app on the phone**, with its icon next to the others.
- **YouTube**: search, suggestions and videos by theme.
- **Twitch**: live streams, channel search, replays and clips, even when the channel is offline.
- **The TVs in the game**: the picture shows in the TV screen itself.
- **5 ways to watch**: phone, landscape, full screen, TV, or a corner of the screen.
- The phone works as a **remote**: the TV only shows the video, and you can move it from one to the other without restarting it.
- **Radio mode**: sound only, phone put away, to drive with it.
- **Resume, history and playlists**: long videos resume where you left them, videos play one after the other, and YouTube playlists open in the app.
- Favourites, volume, and quality from 360p to 1080p.
- Keyboard or controller, in **12 languages**: English, French, Spanish, German, Portuguese, Italian, Polish, Russian, Turkish, Chinese, Japanese and Korean.
- **Light**: a 32 MB download, and nothing runs in the background when you are not using it.

<img src="images/settings.png" alt="The ViceTV settings page on the phone" width="260">

## New in 3.9

- New setting: TV format. Leave it on Auto, or choose Full, Bottom, Top, Center, 4:3 or 21:9 if the picture does not fit a TV
- Better Auto: ViceTV now checks each TV one by one, because two TVs of the same model can show the picture differently
- Fixed: on some TVs the picture was still in the wrong format in 3.8

## New in 3.8

Sorry for this second update on the same day! 3.8 is only here to fix a bug.

- Fixed: on some TVs the picture was stretched and its top was cut off. It now shows whole, in the right format
- The first time you use a type of TV ViceTV does not know yet, it shows colours for a second or two to measure the screen. This is normal, and happens once per type of TV

## New in 3.7

- Fixed: the very large wall TV that stayed black now shows the picture, and it fills the screen
- Fixed: a video could go to a TV on the floor below or above. ViceTV now takes the TV you are looking at, or the nearest one on your floor
- Fixed: some TVs went off by themselves a few seconds after the video started
- New setting: turn off the LB + RB controller shortcut (pause and quit) if it gets in your way

## New in 3.6

- Lighter: less processor and memory used while a video plays, above all on the TVs and in 1080p
- Fixed: with two copies of ViceTV in the game, F5 opened a second window instead of pausing. Only one copy runs now, and the installer sets the extra one aside
- With VISE: ViceTV now tells you when the original ViceHook is missing, and the installer puts it back

## New in 3.5

- Auto volume: every video, song and stream plays at about the same level (you can turn it off in the Settings)
- Radio mode: the next song starts right away, without the 5-second countdown

## New in 3.4

- In a car, Y only gets you out, even with the app open
- Hold B to go back to the current video; opening ViceTV from the phone takes you straight to it
- No more freeze of about a second when your save loads
- Smoother YouTube playlists, and less work for the game while a video plays on the phone

## New in 3.3

- 10 new languages: Spanish, German, Portuguese, Italian, Polish, Russian, Turkish, Chinese, Japanese and Korean
- English is now the default language; choose yours in the installer or in the Settings
- Suggested videos, Twitch streams and the on-screen keyboard follow your language

## New in 3.2

- Radio mode: keep only the sound, put the phone away and drive
- The quality setting now applies to the video that is playing, without starting it over
- YouTube videos at 60 frames per second are no longer stuck at 480p
- Smoother playback when the game keeps your processor busy

## New in 3.1

- Fixed: the brightness of some TVs no longer jumps while you watch
- The game's own programme can no longer change the light of the TV you are using; it comes back when you leave

## New in 3.0

- English version: choose your language in the installer or in the Settings
- The picture now sits inside the TVs that do not change channel too, and fits the size of each TV by itself
- The phone works as a remote, with a button to move the video between TV and phone
- Long videos resume where you left them, with a history
- Autoplay and YouTube playlists
- Hold right or left to skip faster and faster, press Y to go back to the current video
- Faster video start
- Four times smaller: 32 MB instead of 127 MB, and nothing runs in the background when you are not using it
- The app tells you when a new version is out

## Install

1. Close the game.
2. Download the zip, right-click it and choose **Extract All**.
3. Double-click **Installer.bat**. It asks for your language, finds your game, copies the mod and offers to add ViceHook if you do not have it.
4. Start the game, take out your phone and choose **ViceTV**, or press **F5**.

You need GTA VI version **1.0.2.1**, [ViceHook](https://github.com/0x000NULL/vicehook) 0.29.2 or newer (included in the zip) and Windows 10 or 11. Tested with VODKA 0.9.2.

**You also use VISE?** Keep ViceTV and the original ViceHook in the `mods` folder: VISE's own ViceHook is missing functions ViceTV needs. Your other mods can stay in `plugins` (VISE 0.9.9 or newer).

## Controls

| Action | Keyboard | Controller |
|---|---|---|
| Open the app | F5 | ViceTV icon on the phone |
| Pause, app closed | F5 twice | LB + RB |
| Quit the video, app closed | hold F5 for 1 s | hold LB + RB for 1 s |
| Full screen / landscape | F | Y, on foot |
| Back to the current video | F | hold B |
| Confirm / back | Enter / Backspace | A / B |
| Change tab | Tab | LB / RB |

The LB + RB shortcut can be turned off in the Settings.

In front of a TV in the game, press **F5** to put ViceTV on it. With the Homestead mod, simply change channel.

## Is it safe?

- **The code is public**: everything the mod does can be read in [`src`](src).
- **You can check**: building this code with `build.sh` and zig 0.17.1 gives exactly the `ViceTV.asi` and `vicetv-js.exe` in the zip.
- **No account, no password.** Your favourites, searches and history stay on your PC.
- **The mod connects to YouTube and Twitch** for lists, pictures and videos, and to GitHub to tell you when a new version is out. It never downloads an update by itself. It only opens another site if you give it a link to play.
- **The installer** copies files into the game's `mods` folder. Read it here: [`installateur/installer.ps1`](installateur/installer.ps1).

Windows or your antivirus may show a warning: the files are not signed, and a mod attaches to the game while it runs. To check that you have the right zip, compare its fingerprint:

```powershell
Get-FileHash "ViceTV-3.9-par-xolde.zip"
```

| File | SHA-256 |
|---|---|
| ViceTV-3.9-par-xolde.zip | `17f6caa27578c05a2f5051838dc2daf50369df6553427a845ba0c2b2acf3d99d` |
| ViceTV.asi | `a077622cb23b07ed3bf3213d71bac8b6974b61e830b2d0c7cb1853127295ab83` |

## Good to know

- Twitch ads still play, and subscriber-only replays stay that way.
- If YouTube stops working, download `yt-dlp_win.zip` from the [latest version](https://github.com/yt-dlp/yt-dlp/releases), rename it `yt-dlp.zip` and put it in `ViceTV\tools`, game closed.
- To uninstall: delete `ViceTV.asi` and the `ViceTV` folder in `mods`.
- A problem? Open an [issue](../../issues) with your ViceTV version and the message you see. No need to attach a file; keep `vicetv.log` to yourself, it can contain personal information.

## Build

```sh
pip install ziglang==0.17.1
SDK=/path/to/the/ViceHook/SDK QJS=/path/to/quickjs-0.18.0 MIMALLOC=/path/to/mimalloc-2.2.4 ./build.sh
```

## Thanks and licences

ViceTV's code is under the [MIT](LICENSE) licence. It relies on [ViceHook](https://github.com/0x000NULL/vicehook) (0x000NULL), on the [VISE](https://github.com/letilav0/VISE) method (letilav0) for the phone icon, and on [yt-dlp](https://github.com/yt-dlp/yt-dlp), [FFmpeg](https://ffmpeg.org) with [dav1d](https://code.videolan.org/videolan/dav1d) (light LGPL build, made with [`outils/ffmpeg`](outils/ffmpeg)) and [QuickJS-ng](https://github.com/quickjs-ng/quickjs) with [mimalloc](https://github.com/microsoft/mimalloc). Their licences are in [`licences`](licences).

ViceTV is a fan mod, not linked to Rockstar Games, Take-Two, YouTube or Twitch.
