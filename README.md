<p align="center">
  <a href="https://trackspin.app/?utm_source=github&utm_medium=referral&utm_campaign=readme"><img src=".github/images/banner.jpg" alt="Trackspin" width="100%"></a>
</p>

<h1 align="center">Trackspin OBS plugin</h1>

<p align="center">
  <b>Show the song you're playing on your OBS stream:</b> title, artist, cover and progress.<br>
  Free, no account, no keys. Windows 10 and 11, OBS Studio 31.1 or newer.
</p>

<p align="center">
  <a href="https://apps.microsoft.com/detail/9ND2QC0J6T09?cid=github_readme"><img alt="Get it from the Microsoft Store" src="https://img.shields.io/badge/Microsoft_Store-Get_Trackspin-0078D4?style=for-the-badge&logo=microsoft&logoColor=white"></a>
</p>

<p align="center">
  <a href="https://github.com/mikefn/trackspin-obs-plugin/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/mikefn/trackspin-obs-plugin?label=release&color=f05a28"></a>
  <img alt="Windows 10 and 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-0078D4?logo=windows&logoColor=white">
  <img alt="OBS Studio 31.1+" src="https://img.shields.io/badge/OBS_Studio-31.1%2B-302E31?logo=obsstudio&logoColor=white">
  <a href="LICENSE"><img alt="License GPL-2.0-or-later" src="https://img.shields.io/badge/license-GPL--2.0--or--later-blue"></a>
</p>

<p align="center">
  <a href="https://trackspin.app/?utm_source=github&utm_medium=referral&utm_campaign=readme">Website</a> ·
  <a href="https://trackspin.app/guide?utm_source=github&utm_medium=referral&utm_campaign=readme">Setup guide</a> ·
  <a href="https://trackspin.app/extension?utm_source=github&utm_medium=referral&utm_campaign=readme">Browser extension</a> ·
  <a href="https://trackspin.app/help?utm_source=github&utm_medium=referral&utm_campaign=readme">Help</a> ·
  <a href="https://obsproject.com/forum/resources/trackspin.2934/">OBS forum</a> ·
  <a href="README.ru.md">Русский</a>
</p>

![A stream with the Trackspin card in the corner](.github/images/stream.jpg)

> [!NOTE]
> This repository holds the GPL source of `trackspin.dll`, the OBS plugin part of Trackspin. To use Trackspin,
> install it from the [Microsoft Store](https://apps.microsoft.com/detail/9ND2QC0J6T09?cid=github_readme): the plugin needs the
> Trackspin agent, which comes with the app. See [About this repository](#about-this-repository).

## Contents

- [Features](#features)
- [Supported players](#supported-players)
- [Get started](#get-started)
- [How it works](#how-it-works)
- [About this repository](#about-this-repository)
- [Build from source](#build-from-source)
- [Versions](#versions)
- [Support](#support)

## Features

### Works with your player

Trackspin finds the player on your PC by itself, whether it's a desktop app or a music site in the browser. No login
to Spotify or anything else, no developer keys, no account.

![Works with Spotify, Apple Music, Yandex Music, AIMP, foobar2000, YouTube Music, VK Music, SoundCloud, Deezer, TIDAL and more](.github/images/players.jpg)

### Three themes. Make it yours

Compact card, spinning vinyl or a one-line strip. Dark, light, album-color or blurred-cover background,
transparency, outline for dark scenes, bar color, three fonts, round, soft or square corners, shadow. Show or hide
the cover, the artist and the album, add a label above the track like "Now playing".

![Three themes with different backgrounds, corners and shadows](.github/images/themes.jpg)

### Six looks for the holidays

New in 0.4.1: Winter evening, Christmas tree behind glass, Gift in kraft paper, Opening gift box, Big light bulbs and
Snowy fir garland. Lights blink, snow falls, the gift box opens and confetti flies when the track changes. Off by
default.

![Six festive looks of the card](.github/images/festive.jpg)

### The card follows the music

A new song crossfades the cover and slides the text in. On pause the card dims or hides. It can also stay hidden and
show for a few seconds when the track changes, or on a hotkey. Fade, slide-in or pop animation, or none.

![The card on a new song, on pause and only when the track changes](.github/images/alive.jpg)

### And also

- **Hide tracks:** a list of artists and tracks that never get on stream.
- **Status in the source properties:** which players are playing, which one is on the card, and if one isn't shown,
  why (service switched off, browser without the extension, track hidden).
- **Recent tracks** with times and a button that copies the list.
- **Text files and a local API** on `127.0.0.1` for your own widgets and chat bots.
- **Private:** no account and no cloud. Track info never leaves your PC.

## Supported players

| | Players |
|---|---|
| **Streaming services**<br>app or website | Spotify, Apple Music, YouTube Music, TIDAL, Deezer, SoundCloud, Amazon Music, Yandex Music, VK Music |
| **Desktop players** | AIMP, foobar2000, MusicBee, Windows Media Player and other players that show the track in the Windows media controls |
| **Video players** | VLC, PotPlayer, MPC and others, and YouTube videos: off by default, so films don't end up on the card |

Each service can be switched on or off in the source settings.

For music in the browser, the free Trackspin extension tells music sites apart from other tabs, so only music gets on
stream:
[Chrome, Opera, Yandex Browser](https://chromewebstore.google.com/detail/oonhhkobdhdkihohekdlpakhhoplgijj) ·
[Microsoft Edge](https://microsoftedge.microsoft.com/addons/detail/iodhlonldhcbnlkkjbneaiedahibebbl) ·
[Firefox](https://addons.mozilla.org/firefox/addon/trackspin-now-playing/).
Out of the box it reads Spotify, YouTube Music, SoundCloud, Yandex Music and VK Music; Apple Music, Deezer, TIDAL,
Amazon Music, Zvuk and YouTube can be turned on in its settings.

## Get started

1. Install Trackspin from the [Microsoft Store](https://apps.microsoft.com/detail/9ND2QC0J6T09?cid=github_readme) and open it once. It
   adds the plugin to OBS by itself.
2. In OBS, click **+** under **Sources** and choose **Trackspin**.
3. Play music. The card appears on your stream and follows along.

![Ready in three steps](.github/images/setup.jpg)

Full guide: [trackspin.app/guide](https://trackspin.app/guide?utm_source=github&utm_medium=referral&utm_campaign=readme). The Microsoft Store keeps Trackspin up to date; after an
update OBS asks you to restart it when convenient, never during a stream or a recording.

## How it works

```mermaid
flowchart LR
    P["Music player<br>app or website"] -- "Windows media controls<br>or the browser extension" --> A["Trackspin agent<br>(Microsoft Store app)"]
    A -- "card on 127.0.0.1<br>local HTTP" --> S["Trackspin source<br>trackspin.dll (this repo)"]
    S --> O["OBS Studio scene"]
```

The plugin adds the **Trackspin** source type to OBS, shows its settings and starts the Trackspin agent. The agent
reads what is playing and serves the card locally; the source shows it in your scene.

## About this repository

This is the source code of `trackspin.dll`, the OBS Studio plugin of [Trackspin](https://trackspin.app/?utm_source=github&utm_medium=referral&utm_campaign=readme), licensed
under the GNU General Public License, version 2 or later (see [LICENSE](LICENSE)). **It is not the whole app:** the
plugin needs the Trackspin agent, a separate closed-source program that comes with Trackspin. To use Trackspin,
install it from the Microsoft Store.

What is in here:

- `src/`: the plugin: the "Trackspin" source type in OBS, its settings, and the code that starts the Trackspin agent
  and passes the settings to it.
- `data/`: locale files and icons used by the plugin.
- `cmake/`, `CMakeLists.txt`, `CMakePresets.json`, `buildspec.json`, `.github/`: build files based on the
  [OBS plugin template](https://github.com/obsproject/obs-plugintemplate).

The plugin works together with the Trackspin agent (`trackspin-agent.exe`), a separate program that reads what is
playing and serves the card on `127.0.0.1`. The plugin starts it as a separate process and talks to it over local
HTTP; it doesn't link to it. The agent is not part of this repository and is distributed under its own terms with
Trackspin from the Microsoft Store.

## Build from source

Requirements: Visual Studio 2022 with the C++ workload, CMake 3.28+, PowerShell 7.

```powershell
.github/scripts/Build-Windows.ps1 -Target x64 -Configuration RelWithDebInfo
.github/scripts/Package-Windows.ps1 -Target x64 -Configuration RelWithDebInfo
```

The build downloads the OBS Studio sources and prebuilt dependencies listed in `buildspec.json`. The result is in
`release/RelWithDebInfo/trackspin/`.

## Versions

Each release of Trackspin is tagged here with the same version as the plugin it ships (`buildspec.json`). What changed
in each version: [Releases](https://github.com/mikefn/trackspin-obs-plugin/releases).

The v0.2.0 tag was updated in December 2026 to add three missing build scripts. The plugin code is the same.

## Support

Questions and bugs: the [discussion thread on the OBS forum](https://obsproject.com/forum/resources/trackspin.2934/)
or support@trackspin.app.

<sub>Service names belong to their owners. Trackspin is not affiliated with them. Demo tracks and artists in the
pictures are made up.</sub>
