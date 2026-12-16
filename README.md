# Persona 3 Reload for Android, with a dual-screen mod

An unofficial Android port of the Switch 2 version of Persona 3 Reload, made for the **AYN Thor**. It runs the game's own code natively with a Vulkan renderer, and turns the bottom screen into a touch companion styled like the game's own menus. The goal is 60 fps.

> **Work in progress: not playable yet, and no download yet.** The app builds, but the full game has not run on a device. The source and APK will be posted here once it does.

## The second screen

| Home | Map | Persona |
|:---:|:---:|:---:|
| ![Home screen: party stats, a small map and the equipped Persona](docs/screens/home.jpg) | ![Map of the current Tartarus floor](docs/screens/map.jpg) | ![Persona screen with a 3D Jack Frost](docs/screens/persona.jpg) |
| **Stats** | **Start menu** | **Social Links** |
| ![Party portraits with HP and SP](docs/screens/stats.jpg) | ![Start menu](docs/screens/start.jpg) | ![Social Link list with ranks](docs/screens/social-link.jpg) |

*PC previews with sample data.*

- **In Tartarus:** party stats, a live floor map, your Personas in 3D, healing items and skills
- **Around town:** the start menu and your Social Links
- All art and fonts are read from your own copy of the game

## What you need

- An AYN Thor, or another Android 11+ device with a Snapdragon 8 Gen 2 class chip and Vulkan 1.3 (only the Thor is targeted; the companion needs a second screen)
- Your own dump of the Switch 2 version of Persona 3 Reload, update `v262144`
- A PC to prepare the game files, and about 25 GB free on the device

## Install

*These steps are for the first release.*

1. Install the APK and open it once, so it creates its folder. Then close it.
2. On your PC, use the included tools to make these files from your dump:

   | File | What it is |
   |---|---|
   | `RomFS.img` | Game data (about 23 GB) |
   | `mod/` | Converted game code |
   | `gpu/shaders.vks` | Converted shaders |
   | `companion.pack` | Second-screen art (optional; without it the bottom screen is off) |

3. Copy them over USB to `Android/data/com.nxnative.p3r/files/`.
4. Open the app. It lists anything that is missing. When everything is there, press **Play**.

Uninstalling the app deletes your saves, so back up the `save` folder first.

## Credits

- [nxnative](https://github.com/seedds/nxnative) by seedds, which this port is built on
- [Persona-3-reload-iOS](https://github.com/huzaifahshahid71-ops/Persona-3-reload-iOS) by huzaifahshahid71-ops

No game files or keys are included, and none will be provided. Persona 3 Reload and its artwork belong to ATLUS and SEGA. This project is not affiliated with ATLUS, SEGA or Nintendo.
