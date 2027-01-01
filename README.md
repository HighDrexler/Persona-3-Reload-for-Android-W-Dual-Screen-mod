# Persona 3 Reload for Android, with a dual-screen mod

An unofficial Android port of the Switch 2 version of Persona 3 Reload, made for Android and the **AYN Thor**. It runs the game's own code natively with a Vulkan renderer, and turns the bottom screen into a touch companion styled like the game's own menus. The goal is 60 fps.

> **Work in progress** 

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

- An AYN Thor, or another Android 11+ device (the Thor is targeted; playable on single screen handhelds as well. the companion needs a second screen)
- Your own dump of the Switch 2 version of Persona 3 Reload as a `.nup` file (about 23 GB), with update `v262144`
- About 2 GB of extra free space, or about 25 GB if your `.nup` is compressed. No PC is needed to set up the game


## Install

1. Put your `.nup` file anywhere on the device.
2. Install the APK and open it.
3. Tap **Choose game file** and pick your `.nup`. The app prepares everything else from it, including the second screen's art.
4. Press **Play**.

The game is read straight from your `.nup`, so keep the file on the device. Only a compressed `.nup` is unpacked first.

Uninstalling the app deletes your saves, so back up the `save` folder first.

**Updating:** open the app and tap the update button when a new version is out, or install the new APK over the old one. Your saves, settings and prepared game files stay.

## Credits

- [nxnative](https://github.com/seedds/nxnative) by seedds, which this port is built on
- [Persona-3-reload-iOS](https://github.com/huzaifahshahid71-ops/Persona-3-reload-iOS) by huzaifahshahid71-ops

No game files or keys are included, and none will be provided. Persona 3 Reload and its artwork belong to ATLUS and SEGA. This project is not affiliated with ATLUS, SEGA or Nintendo.
