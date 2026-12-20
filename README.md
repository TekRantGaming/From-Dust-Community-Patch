<div align="center">

<img src="docs/images/banner.jpg" alt="From Dust: Community Patch by TRG" width="100%">

### From Dust on PC, fixed for today: controllers, 4K, higher frame rates, upscaling, a sandbox and more.

**Version 1.0.4.** A free, open-source patch for the Steam and Ubisoft Connect versions of From Dust, for Windows, Linux and Steam Deck. Every setting is in the game, under **Help & Options → Community Patch Settings**.

[<img src="https://img.shields.io/badge/Automatic%20setup-Windows-e2b05c?style=for-the-badge&logo=windows&logoColor=white&labelColor=0d0b09" alt="Automatic setup for Windows" height="44">](https://github.com/TekRantGaming/From-Dust-Community-Patch/releases/latest)
&nbsp;
[<img src="https://img.shields.io/badge/Automatic%20setup-Linux%20%26%20Steam%20Deck-e2b05c?style=for-the-badge&logo=linux&logoColor=white&labelColor=0d0b09" alt="Automatic setup for Linux and Steam Deck" height="44">](https://github.com/TekRantGaming/From-Dust-Community-Patch/releases/latest)
&nbsp;
[<img src="https://img.shields.io/badge/Manual%20installation-Windows%20%26%20Linux%20zip-5b7a8c?style=for-the-badge&logo=files&logoColor=white&labelColor=0d0b09" alt="Manual installation zip for Windows and Linux" height="44">](https://github.com/TekRantGaming/From-Dust-Community-Patch/releases/latest)

[![Latest release](https://img.shields.io/github/v/release/TekRantGaming/From-Dust-Community-Patch?style=flat-square&label=release&color=e2b05c&labelColor=0d0b09)](https://github.com/TekRantGaming/From-Dust-Community-Patch/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/TekRantGaming/From-Dust-Community-Patch/total?style=flat-square&color=8a5a1c&labelColor=0d0b09)](https://github.com/TekRantGaming/From-Dust-Community-Patch/releases)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20Steam%20Deck-5b7a8c?style=flat-square&labelColor=0d0b09)
[![License](https://img.shields.io/badge/license-GPL--3.0-5b7a8c?style=flat-square&labelColor=0d0b09)](LICENSE)

<br>

<img src="docs/images/sandbox-volcano.jpg" alt="A volcano erupting through a river in a sandbox map" width="100%">

<img src="docs/images/main-menu.jpg" alt="The main menu with Achievements, and an achievement unlocking" width="49%">
<img src="docs/images/settings-graphics.jpg" alt="Community Patch Settings, Graphics" width="49%">
<img src="docs/images/sandbox-panel.jpg" alt="A sandbox map with the powers panel" width="49%">
<img src="docs/images/keyboard.jpg" alt="The on-screen keyboard on the profile name box" width="49%">
<img src="docs/images/sandbox-overhead.jpg" alt="The river from above, zoomed out further than the game allowed" width="49%">
<img src="docs/images/controls-playstation.jpg" alt="Control settings with a DualSense and PlayStation buttons" width="49%">

<sub>Screenshots taken at 3840 x 2160 with the patch installed, shown at 1920 x 1080. <b>No game files included</b>: you need your own copy of From Dust (Steam or Ubisoft Connect).</sub>

</div>

<br>

## At a glance

| | | |
| :--- | :--- | :--- |
| 🎮 **Controllers that work**: the camera follows the stick, any XInput slot, switches by itself | 🟦 **PlayStation controllers** without Steam Input, with vibration | 🔤 **Xbox Series and PlayStation 5 buttons** everywhere, chosen by the controller you use |
| ⌨️ **On-screen keyboard** for the profile name, so a controller never gets stuck | 🖥️ **4K and above** with menus and HUD at the right size | ⚡ **30 to 120 fps**, with water and terrain at their original speed |
| ✨ **AMD FSR 1 and NVIDIA NIS** upscaling, with sharp menus | 🖼️ **Upscaled textures**: every texture at twice its resolution, built on your PC | 🌊 **Better water**, sharper shadows, the best models at any distance, and **glow and blur** at half or off |
| 🔭 **Field of view** up to 100°, the same view height on wide screens | 🔍 **Zoom out** up to three times further | 🖱️ **Raw mouse input**, a normal pointer, edge panning, a fast camera key |
| 🏝️ **Sandbox mode**: every map with all powers and natural events | 🛠️ **The developers' world editor** (F2) and unlockable maps | ⏭️ **Skip** the logos, videos and cutscenes, also with controller buttons |
| 🔌 **No Ubisoft Connect**: no sign-in, and no installer popup on Steam | 🐧 **Linux and Steam Deck** with an AppImage setup | ⚙️ **Community Patch Settings** in the game, with a line explaining every setting |
| 🪟 **Borderless full screen** with instant Alt+Tab | 📦 **Automatic setup** that finds the game, keeps your settings and uninstalls cleanly | 🧡 **More from TRG Studios**: our other open-source game projects |
| 🏆 **The Xbox 360 achievements**: all 12, with their original icons, a popup and a chime | 🔄 **Updates itself**: the main menu offers each new version and installs it, keeping your settings | |

## What's new in 1.0.4

<div align="center">

<img src="docs/images/achievements.jpg" alt="The Achievements page: three unlocked with their dates, the rest locked" width="98%">
<sub>The Xbox 360 achievements, with their original icons, on their own page in the main menu</sub>

</div>

- **1.0.4: The Windows setup no longer sets off antivirus warnings.** A few antivirus engines that judge programs with machine learning (Trapmine, and sometimes Microsoft Defender's "Wacatac.B!ml") flagged the setup as suspicious, although it does nothing harmful. Test builds showed the cause was how the setup was compiled, not what it does, so it is now built as a 64-bit program with Microsoft's own compiler. VirusTotal: [0 of the engines flag it](https://www.virustotal.com/gui/file/114192997669e67d063a32c478b7b7a4e6ff2bc1f7637ff3934a5f783597f9e3). The setup also no longer looks through other running programs to see whether the game is open; it simply checks whether `From_Dust.exe` is in use.
- **1.0.3: The Xbox 360 achievements.** All twelve (200 G), unlocked by the game's own rules, with a popup and a chime, and an **Achievements** page in the main menu. See [Achievements](#achievements).
- **1.0.3: Updates from inside the game.** When a new version is out, the main menu offers it: **Update now** downloads and installs it (your settings stay), then **Restart the game**. The setups also check, and offer the newest one when they are out of date. See [Updating](#updating).
- **1.0.3: Fixed: grey edges around palm leaves** and other cut-out textures (cactus, clothing, the totem ghost) with **Upscaled textures** on. Textures you already built are fixed by themselves in the background the first time the game starts. Thanks to Steam user Rheinheld for the report.
- **1.0.2: Glow and blur settings now work in every map.** In 1.0.1 they came back in parts of some maps, such as Wildfires.
- **1.0.1: Glow (bloom)** at original, half or off, and **Depth of field blur** on or off, on the Graphics tab. Turn them down if the picture looks soft or hazy.
- **1.0.1: No more Ubisoft Connect installer** popping up before every start on Steam.
- **1.0.1: The mouse pointer** now shows on the Community Patch Settings page.

<div align="center">

## Community Patch Settings

<img src="docs/images/help-options.jpg" alt="Help & Options with the Community Patch Settings entry" width="49%">
<img src="docs/images/settings-graphics.jpg" alt="The Graphics tab" width="49%">
<sub><b>Help & Options → Community Patch Settings</b>, in the main menu and the pause menu &nbsp;·&nbsp; <b>Graphics</b>: borderless full screen, model detail, shadows, water, glow and blur, full-size menus at 4K</sub>

<br><br>

<img src="docs/images/settings-upscaling.jpg" alt="The Upscaling tab" width="49%">
<img src="docs/images/settings-textures.jpg" alt="The Textures tab" width="49%">
<sub><b>Upscaling</b>: AMD FSR 1 or NVIDIA NIS, resolution and sharpness &nbsp;·&nbsp; <b>Textures</b>: build, show or delete the upscaled textures</sub>

<br><br>

<img src="docs/images/settings-frame-rate.jpg" alt="The Frame rate tab" width="49%">
<img src="docs/images/settings-controller.jpg" alt="The Controller tab" width="49%">
<sub><b>Frame rate</b>: 30 to 120 fps, smoother simulation &nbsp;·&nbsp; <b>Controller</b>: slots, PlayStation controllers, vibration, button prompts, on-screen keyboard</sub>

<br><br>

<img src="docs/images/settings-mouse.jpg" alt="The Mouse tab" width="49%">
<img src="docs/images/settings-camera.jpg" alt="The Camera tab" width="49%">
<sub><b>Mouse</b>: pointer, speeds, edge panning, fast camera key &nbsp;·&nbsp; <b>Camera</b>: field of view, view height on wide screens, zoom out</sub>

<br><br>

<img src="docs/images/settings-cutscenes.jpg" alt="The Cutscenes tab" width="49%">
<img src="docs/images/settings-extras.jpg" alt="The Extras tab" width="49%">
<sub><b>Cutscenes</b>: skip keys, videos, cutscenes and logos &nbsp;·&nbsp; <b>Extras</b>: sandbox, world editor, unlocked maps, Ubisoft Connect, log and diagnostics</sub>

</div>

<br>

It works with a controller (D-pad or left stick to choose and change, LB/RB for the tab, A to change, Y for defaults, Menu to apply, B to go back), the keyboard (arrows, Tab, Enter, Esc) and the mouse (click a value: the left half goes back, the right half forward). The line under the list explains the setting you are on.

**Apply** writes `FromDust.CommunityPatch.ini` next to the game, where every setting is also explained. The frame rate, button prompts, vibration and pointer size change at once; the rest when the game next starts, as the line under the list says.

## Getting started

Download from the [**latest release**](https://github.com/TekRantGaming/From-Dust-Community-Patch/releases/latest). There are three files:

| File | For |
| --- | --- |
| `FromDust.CommunityPatch-1.0.4-Automatic-Setup-Windows.exe` | Windows: finds the game and installs the patch |
| `FromDust.CommunityPatch-1.0.4-Automatic-Setup-Linux.AppImage` | Linux and Steam Deck: the same, for Steam under Proton |
| `FromDust.CommunityPatch-1.0.4-Manual-Installation-Windows-Linux.zip` | Everyone: copy the files into the game folder yourself |

### Windows

<img src="docs/images/setup-windows.jpg" alt="The Windows setup" width="60%" align="right">

Run the setup. It finds From Dust in your Steam libraries and in Ubisoft Connect, or you choose the game folder yourself. Then it installs the patch, updates it, or removes it.

- It keeps an existing `FromDust.CommunityPatch.ini`, so your settings stay.
- If another `dinput8.dll` is in the folder, it moves it to `dinput8.dll.backup` and puts it back when you uninstall.
- It can let `From_Dust.exe` use 4 GB of memory, which the upscaled textures need. It keeps `From_Dust.exe.backup` and clears the flag again when you uninstall.
- It asks for administrator rights only when Windows refuses a write, for example in `C:\Program Files (x86)`.
- The setup isn't signed, so Windows SmartScreen may warn you about it. Choose **More info → Run anyway**.
- It needs 64-bit Windows 10 or 11 and Microsoft's Visual C++ runtime, which almost every PC already has from other games. If Windows says `VCRUNTIME140.dll` or `MSVCP140.dll` is missing, install the [Visual C++ Redistributable (x64)](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist) from Microsoft, or use the zip.

<br clear="right">

### Linux and Steam Deck

Make the AppImage executable (right-click → Properties → Permissions, or `chmod +x`) and open it, in Desktop Mode on a Steam Deck. It finds From Dust in Steam (also the Flatpak and Snap Steam) and in Ubisoft Connect under Wine, Lutris, Heroic or Bottles, or you choose the folder. It installs the same files as the Windows setup, keeps your ini, and can set the 4 GB flag in the same way.

The game needs no launch options: Proton loads the patch's `dinput8.dll` by itself. Without a desktop the AppImage works from a terminal: `--detect`, `--install <folder>`, `--uninstall <folder>`. The Windows setup also works under Proton or Wine.

### By hand

Extract the zip, open the `Game files` folder and drag everything in it into the game folder, next to `From_Dust.exe`. `HOW TO INSTALL.txt` in the zip explains each step.

To uninstall by hand, delete `dinput8.dll`, `FromDust.CommunityPatch.*` and the `FromDust.CommunityPatch.textures` and `FromDust.CommunityPatch.cache` folders.

### Updating

At every start the patch asks GitHub whether a newer version is out (nothing is sent but that request). If one is, the main menu shows it with its notes: **Update now** downloads it, checks it and installs it next to the game, keeping your `FromDust.CommunityPatch.ini` (new settings take their defaults); then **Restart the game** starts the new version. **Later** asks again at the next start, and **Skip this version** waits for the one after. It works with a controller, the keyboard and the mouse. `[General] UpdateCheck=0` turns the check off.

The Windows setup and the Linux AppImage also check when they open. If they are older than the latest release, they offer to download the newest setup next to themselves and start it.

### Which version you need

| Version | Status |
| --- | --- |
| Steam | ✅ Supported |
| Ubisoft Connect | ✅ Supported |
| Linux and Steam Deck (Proton) | ✅ Supported |

Tested on Windows 10 and 11 with both of the game's gameplay DLLs, and on Linux (Bazzite on a ROG Ally, Proton Experimental). `From_Dust.exe` SHA-1: `8b9288f81c084853a77b4993a9fd8a968a3198fc` (Ubisoft Connect). The Steam one, `7d279a03701649db0a25f2714d60fa7cc352b0d4`, is the same program with a different signature.

The Steam version has the gameplay DLL of September 2011, from before the mouse camera update of February 2012. The patch gives it the same mouse camera. `RecenterWhileRotating` and `FollowPointerOffField` do not apply there, and `ScreenSpaceCursor=0` or `EdgePushBack=1` keeps its original camera.

## Sandbox

<div align="center">

<img src="docs/images/play-menu.jpg" alt="Play: New story, Challenge mode, Sandbox" width="49%">
<img src="docs/images/sandbox-panel.jpg" alt="The sandbox panel with the Lava actions" width="49%">
<sub><b>Play → Sandbox</b>, then a map &nbsp;·&nbsp; the panel lists the powers and events, and the actions of the selected power</sub>

<br><br>

<img src="docs/images/sandbox-river.jpg" alt="A sandbox map with the panel hidden" width="49%">
<img src="docs/images/sandbox-volcano.jpg" alt="A volcano started from the panel" width="49%">
<sub>Hide the panel with the right stick or F4 &nbsp;·&nbsp; start a volcano, rain, a caldera or a crack at the Breath</sub>

</div>

<br>

Every story map and challenge map, without goals, villagers or totems, with all powers and natural events. Story progress and challenge results are not affected. **Play → Challenge mode** shows the challenges as before.

| Keyboard | Controller | Action |
| --- | --- | --- |
| <kbd>1</kbd> <kbd>2</kbd> <kbd>3</kbd> <kbd>4</kbd> | D-pad up/down to the row, D-pad right | Sand, lava, water, plants |
| <kbd>5</kbd> <kbd>6</kbd> <kbd>7</kbd> | the same | Jellify water, evaporate water, bigger sphere |
| <kbd>8</kbd> <kbd>9</kbd> <kbd>0</kbd> <kbd>-</kbd> | the same | Infinite earth, black hole, caldera, inverse caldera |
| Number pad <kbd>1</kbd> <kbd>2</kbd> <kbd>3</kbd> <kbd>4</kbd> | the same | Rain, volcano, caldera, crack, at the Breath |
| Number pad <kbd>0</kbd> | the same | Stop all events |
| <kbd>T</kbd> | the same | Kind of tree: fire, water, explosive |
| <kbd>Shift</kbd>, <kbd>X</kbd> (tap or hold) | X, B (Square, Circle) (tap or hold) | Actions of the selected matter: mountains, calderas, volcanoes, sources, trees, tsunami |
| <kbd>F4</kbd> | Right stick click | Hide or show the panel |

The game's own D-pad power slots do nothing in a sandbox map, so the D-pad is free for the panel. The panel shows the controller's buttons while a controller is in use. `[Extras] Sandbox=0` removes the entry.

## Controllers

<div align="center">

<img src="docs/images/controls-xbox.jpg" alt="Control settings with an Xbox Series controller" width="49%">
<img src="docs/images/controls-playstation.jpg" alt="Control settings with a DualSense" width="49%">
<sub><b>Xbox Series</b> and <b>PlayStation 5</b> buttons, in the menus, the tooltips and the Control settings picture</sub>

<br><br>

<img src="docs/images/keyboard.jpg" alt="The on-screen keyboard" width="49%">
<img src="docs/images/keyboard-hint.jpg" alt="The profile name box with the keyboard hidden" width="49%">
<sub><b>On-screen keyboard</b> wherever the game asks for text &nbsp;·&nbsp; hidden with B, it leaves a "Y: on-screen keyboard" hint</sub>

</div>

<br>

- **The camera works again**: the cursor and the camera follow the left stick, and the mouse fixes turn themselves off while a controller is in use.
- **Switches by itself** between controller and keyboard and mouse, as soon as either is used (`[Controller] AutoSwitch`).
- **Any XInput slot**: the controller you used last is the one the game reads. A controller plugged in after the game started is found.
- **PlayStation controllers** (DualShock 4, DualSense, DualSense Edge) by USB or Bluetooth without Steam Input, with vibration. With Steam Input on, Steam's virtual controller works like any other.
- **Button prompts** for Xbox Series or PlayStation 5, chosen by the controller in use, or always one of them.
- **Controller buttons skip** videos and cutscenes.
- **On-screen keyboard** for the profile name: it opens by itself when you play with a controller. A: type, X: delete, Y: space, LB: shift, Menu: done, B: hide (`[Controller] OnScreenKeyboard`).

## Graphics

### Upscaling

**Upscaling** tab: the 3D scene is drawn at a lower resolution and enlarged before the menus and HUD, which stay sharp.

| Mode | Scene resolution | At 3840 x 2160 |
| --- | :---: | :---: |
| Native | 100% | 3840 x 2160, sharpening only |
| Quality | 67% | 2560 x 1440 |
| Balanced | 59% | 2256 x 1268 |
| Performance | 50% | 1920 x 1080 |
| Ultra performance | 33% | 1280 x 720 |

- AMD FSR 1 (EASU and RCAS) and NVIDIA Image Scaling are spatial upscalers that run on any Direct3D 9 graphics card. They have no anti-aliasing of their own, and the game has none switched on to turn off.
- DLSS, FSR 2/3, XeSS and frame generation need Direct3D 11 or 12 and motion vectors, which this Direct3D 9 game does not have.
- The resolution needs a restart; the upscaler and the sharpness change at once.
- Textures get a negative mipmap bias while the scene is drawn smaller, as AMD and NVIDIA recommend, so they stay as detailed as at full resolution.

### Upscaled textures

**Textures** tab, **Build upscaled textures**: every 2D texture of the game (293 different ones in `BinPC`) is made twice as large.

- Colour textures, the menus, HUD, fonts and icons go through Real-ESRGAN (realesr-general-x4v3) on the graphics card (Direct3D 11 compute).
- Normal maps, specular maps, masks, ambient occlusion and colour ramps are smoothed only, since a network made for pictures would invent detail in them.
- The results are DDS files in `FromDust.CommunityPatch.textures` next to the game, about 300 MB.
- The build takes 1 to 2 minutes on an RTX 4070 Ti, and much longer on slower cards. It keeps the graphics card and processor busy, so the game slows down until it is done.
- **Pause**, **Resume** and **Cancel** work at any time. What is built stays built, and **Start** goes on from there.
- The textures are shown from the next map loaded. The 23 cube and volume textures (a few animated effects and one sky) keep their size.

The game is a 32-bit program. The larger textures need the 4 GB of address space a "large address aware" exe gets, so `From_Dust.exe` has to carry that flag: the setup sets it for you. The log says whether it does: `[memory] large address aware`. A Steam file check puts back the original exe, without it. Without the flag, the loader stops adding textures when memory runs short.

### And more

- Maximum model detail at all distances (terrain, vegetation, objects, villagers).
- Longer sun shadow distance, sharper shadows (2x, 4x), shadows for small and distant objects.
- Improved water: screen-space reflections, sun highlights, detail ripples, smooth normals, full resolution refraction, and an adjustable shimmer speed.
- The game's soft glow (bloom) at half strength or off, and its depth of field blur off, for a crisper picture.
- Menus and HUD at the right size at 4K and above (the game's Flash player fell back to the movies' authored size above 2880 pixels).
- Borderless full screen with instant Alt+Tab, and high DPI support.

## Achievements

<div align="center">

<img src="docs/images/main-menu.jpg" alt="The main menu with Achievements, and the popup of an achievement being unlocked" width="98%">
<sub>The <b>Achievements</b> entry in the main menu, and the popup when an achievement unlocks</sub>

</div>

<br>

The PC version never had achievements, but the game still keeps track of the twelve from the Xbox 360 version (200 G): its own rules decide when each is earned, as on Xbox. Only the step that reported them to Xbox Live did nothing on PC. The patch catches that moment and unlocks the achievement, with a popup at the bottom of the screen and a chime, in the style of the TRG Launcher's achievement notifications.

| Achievement | G | How to unlock it |
| :--- | ---: | :--- |
| Exhaling | 10 | Create the Breath of the elements. |
| Hell | 10 | Complete the Wildfire territory. |
| The End of Our Journey | 10 | Complete the Movements territory. |
| Sanctuary | 20 | Create a sanctuary for the tribe. |
| Safe Journey | 10 | Finish the story mode without losing more than 5 villages. |
| Memories Found | 20 | Complete the Memory of the tribe. |
| Green Thumb | 20 | Cover each map with vegetation. |
| Gauntlet | 20 | Complete every challenge. |
| Last Breath | 50 | Complete all challenges, all territories, the Memory of the tribe and cover each map with vegetation. |
| Krakatau | 10 | Absorb the equivalent of the earth's core in lava. |
| Powermonger | 10 | Use the powers of the Breath 100 times. |
| Amazon | 10 | Uproot and replant 100 trees during the game. |

- **Achievements** in the main menu (between Memory of the Tribe and More from TRG Studios) lists all twelve, with what you have, when you got it, and your total. It works with a controller, the keyboard and the mouse.
- Achievements your profile had already earned, before the patch or without it, count too: they are added quietly, without a popup.
- Unlocks are kept in `FromDust.CommunityPatch.achievements.ini` next to the game, with the date.
- The icons are the original Xbox 360 ones. They aren't included with the patch: the first start fetches them from Xbox Live's own image server (`image.xboxlive.com`) and keeps them in `FromDust.CommunityPatch.cache\achievements`. The requests carry nothing but the address of the picture. Until they arrive, a trophy is drawn instead.
- In `FromDust.CommunityPatch.ini`: `[Achievements] Popups=0` turns the popup off, `Sound=0` the chime, `Volume` sets its loudness (0 to 100), and `Icons=0` stops the icons being fetched. `[Interface] AchievementsMenu=0` removes the menu entry.

## More from TRG Studios

<div align="center">

<img src="docs/images/more-from-trg.jpg" alt="More from TRG Studios" width="98%">

</div>

<br>

The main menu has **More from TRG Studios** between Achievements and Exit game. It opens a page with TRG Studios' other game projects: 1943 Reborn featured, a grid of the rest and the TRG Launcher. Choosing one opens its GitHub page in your web browser. It works with a controller (D-pad and A, B to go back), the keyboard (arrows, Enter, Esc) and the mouse.

The pictures are fetched the first time the page opens and kept in `FromDust.CommunityPatch.cache\projects`. For each project the patch uses a SteamGridDB picture where one is chosen, otherwise the first picture of the project's README on GitHub, otherwise the repository's preview image. Pictures from GitHub are checked again at most once a day. Until a picture arrives, the project's initials show. The requests carry nothing but the address of the picture. `[Interface] MoreFromTrg=0` removes the entry.

## The original game vs the Community Patch

| | Original PC version | Community Patch |
| --- | :---: | :---: |
| Frame rate | 30 fps | 30 to 120 fps, water and terrain at their original speed |
| Menus and HUD at 4K | tiny | the right size |
| Full screen | exclusive | borderless, instant Alt+Tab |
| Upscaling | none | AMD FSR 1 or NVIDIA NIS |
| Textures | original | optional, twice the resolution |
| Shadows and models | shorter distance, lower detail far away | longer, sharper, best models at any distance |
| Water | original | reflections, highlights, ripples, full resolution refraction |
| Glow and blur | always on | glow at half or off, depth of field blur off |
| Field of view | 69° | up to 100° (50° to 110° in the ini) |
| Zoom out | original | up to three times further |
| Controller camera | doesn't follow the stick | works |
| Controller slots | the first one | any, the one you used last |
| PlayStation controllers | through Steam Input only | read directly, with vibration |
| Button prompts | Xbox 360 | Xbox Series or PlayStation 5 |
| Typing a profile name | keyboard needed | on-screen keyboard |
| Mouse | acceleration and smoothing | raw input, normal pointer, edge panning options |
| Logos, videos and cutscenes | play | skip with a key or a controller button |
| Ubisoft Connect | sign-in on start | never needed |
| Sandbox | none | every map, all powers and events |
| World editor | hidden | F2 |
| Settings | the game's own | Community Patch Settings in the game, and the ini |

## Good to know

### Keys

| Key | Action |
| --- | --- |
| <kbd>F2</kbd> (or Select on a controller) | the developers' world editor, in a level |
| <kbd>F4</kbd> | in a sandbox map: hide or show the panel |
| <kbd>Ctrl</kbd> | move the camera faster (mouse) |
| <kbd>Space</kbd>, <kbd>Enter</kbd> | skip a video or cutscene (Cutscenes tab) |
| Number pad | with **World editing keys** on: mountains, craters, volcanoes, water, trees, a tsunami at the cursor (experimental) |

### Notes

- The patch is a `dinput8.dll` next to the game. It changes nothing in the game's own files except, if you allow it, the 4 GB memory flag of `From_Dust.exe` (a backup is kept).
- **Start without Ubisoft Connect** (`[General] Offline=2`) works also on a new install or a new Proton prefix. To bring saved games over from Ubisoft's cloud, set it to sign in once (`Offline=1`).
- On Steam, the Ubisoft Connect installer no longer pops up before every start. Steam runs it until it is recorded as done. When it isn't needed (`Offline=2`, or Ubisoft Connect is installed already) the patch and the Windows setup record it, and they take that record back if the game would need Ubisoft Connect and it isn't installed, or if you uninstall the patch.
- A Steam file check puts back the original `From_Dust.exe`, without the 4 GB flag. Run the setup again to set it.
- The upscaled textures are built on your PC from your own game files: nothing is downloaded.

<details>
<summary><b>How the controller changes work</b></summary>

- The game reads one XInput controller. The patch gives it whichever controller (XInput or PlayStation) was used last; with Steam Input on, Steam's virtual controller is just another XInput controller.
- The game's tooltips and subtitles are Flash movies that contain Xbox 360 and PlayStation 3 button art. Xbox prompts use the Xbox 360 art (the same A/B/X/Y and LB/RB/LT/RT labels as the Xbox Series controllers); PlayStation prompts use the PlayStation art (✕ ○ □ △, L1/R1/L2/R2). That art comes from the HUD's texture atlas (`SandBox_HUD_*_0_NOMIP`); its Xbox 360 and PlayStation 3 buttons are redrawn as Xbox Series and PlayStation 5 ones from `FromDust.CommunityPatch.prompts-hud.bin` as the game loads it. The engine's own button font is replaced with Xbox Series or PlayStation 5 artwork from `FromDust.CommunityPatch.prompts-xbox.dds` and `-playstation.dds`.
- The same file redraws the controller picture on the Control settings screen (Help & Options → Control settings → Gamepad): an Xbox Series controller for Xbox prompts, a DualSense for PlayStation prompts. The game always showed its Xbox 360 picture there, because it reports every XInput controller as an Xbox one; with PlayStation prompts the patch asks for the PlayStation picture instead, and fixes the game's bug that left that page's triggers labelled "L2" and "R2" instead of "Absorb matter" and "Release matter".
- The on-screen keyboard: the profile name box is a Flash movie of its own. As it loads, the patch adds a few lines to it that tell the patch when the box is shown and hidden. The keyboard is drawn by the patch over the game. Its letters reach the box as the window's typed characters; Delete and Done reach it as Backspace and Enter through the game's own keyboard input. Hidden with B, it leaves a small "Y: on-screen keyboard" hint. A real keyboard key closes it.
- Above 2880 pixels the game's Flash player fell back to the movies' authored size, which is why the UI was tiny at 4K. `UnclampStage` removes that limit.

</details>

### Reporting a problem

Open an [issue](https://github.com/TekRantGaming/From-Dust-Community-Patch/issues) and attach `FromDust.CommunityPatch.log` from the game folder (**Write a log** is on by default, on the Extras tab). Say whether you play the Steam or the Ubisoft Connect version, on Windows or Linux, and with which controller.

If the game hangs, turn on **Save a dump when the game hangs** on the Extras tab. When the game freezes for 8 seconds it saves `FromDust.CommunityPatch-hang1.dmp` next to the game: attach it too. A dump can contain your Windows user name.

<details>
<summary><b>Building from source (for developers)</b></summary>

Requires Visual Studio 2022 with the C++ tools, or the LLVM MinGW toolchain (`build-clang.sh`, i686 clang).

| Script | Purpose |
| --- | --- |
| `build.bat` | Builds `build/dinput8.dll` |
| `build-clang.sh` | Builds `build/dinput8.dll` with clang (set `CLANG_BIN` to the toolchain's bin folder) |
| `tools/prompts/gen_glyphs.py` | Draws the button artwork in `prompts/` (Python, Pillow) |
| `release.bat` | Packs `dist/FromDust.CommunityPatch.zip` |
| `build-installer.sh` | Builds the Windows setup and the zip into `build/release/` (after `build-clang.sh`; `HUD_BIN` is the HUD button atlas from `tools/prompts/gen_hud.py`) |
| `tools/installer/make_icon.py` | Draws `installer/installer.ico` (Python, Pillow) |
| `tools/installer/make_zip.py` | Packs the manual installation zip (used by `build-installer.sh`) |
| `installer/linux/build-appimage.sh` | Builds the Linux AppImage, on Linux (g++, mksquashfs; `PAYLOAD` is `build/payload` from `build-installer.sh`, `RUNTIME` the AppImage type 2 runtime) |
| `tools/installer/bake_font.py` | Bakes `installer/linux/font.bin`, the Linux setup's text, from Noto Sans (Python, Pillow) |
| `shaders/build.py` | Compiles the water shaders (Windows SDK, Python) |
| `tools/watertest.bat` | Compares the water shaders with the originals |
| `tools/hang.py` | Analyzes a hang dump |
| `shaders/build_upscale.py` | Compiles the FSR 1 and NIS shaders into `src/upscale_shaders.h` |
| `shaders/build_esrgan.py` | Compiles the Real-ESRGAN compute shaders into `src/esrgan_shaders.h` |
| `tools/textures/convert_esrgan.py` | Converts `realesr-general-x4v3.pth` to `data/FromDust.CommunityPatch.esrgan.bin` (reads the pickle without running it) |
| `tools/textures/esrgan_ref.py` | Runs the network on the processor (numpy), to check the compute shaders |

</details>

## License

The patch is licensed under the [**GNU General Public License version 3**](LICENSE), or any later version.

- Third-party parts keep their own licences: AMD FSR 1 and NVIDIA Image Scaling (MIT), Real-ESRGAN (BSD 3-Clause), and in the Linux setup Noto Sans (SIL Open Font License 1.1) and the AppImage runtime (MIT). Their notices are in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt), shipped as `FromDust.CommunityPatch.third-party.txt`.
- The project began from MIT-licensed code; its notice is kept at the end of [LICENSE](LICENSE), as that licence requires.
- The game's files are not part of this repository and are not covered by this licence.

## Credits

- **From Dust** by Ubisoft Montpellier, published by Ubisoft in 2011.
- **From Dust: Community Patch** by TRG Studios (TekRantGaming).
- The project began from the source code of an earlier From Dust fix by [**skoinks**](https://github.com/skoinks). Thanks for that groundwork.
- Steam user **Rheinheld**, for detailed bug reports on the Steam forums that led to fixes in the patch.
- [**AMD FidelityFX Super Resolution 1**](https://github.com/GPUOpen-Effects/FidelityFX-FSR) and the [**NVIDIA Image Scaling SDK**](https://github.com/NVIDIAGameWorks/NVIDIAImageScaling), both MIT licensed.
- [**Real-ESRGAN**](https://github.com/xinntao/Real-ESRGAN) by Xintao Wang and contributors (BSD 3-Clause), for the upscaled textures.
- [**Noto Sans**](https://github.com/notofonts/latin-greek-cyrillic) (SIL Open Font License 1.1) and the [**AppImage runtime**](https://github.com/AppImage/type2-runtime) (MIT), in the Linux setup.
- The pictures on the More from TRG Studios page come from [**SteamGridDB**](https://www.steamgriddb.com) and from each project's own GitHub page.
- The achievements, their names and their icons are Ubisoft's, from the Xbox 360 version of From Dust. The icons are fetched from Xbox Live and are not part of this project.

AMD and FidelityFX are trademarks of Advanced Micro Devices, Inc. NVIDIA is a trademark of NVIDIA Corporation. This project is not sponsored or endorsed by AMD or NVIDIA.

> [!NOTE]
> **AI disclosure:** this patch was made almost entirely with AI tools. The repository owner directed and tested the work; the AI did the analysis, code, tools and documentation.

> [!IMPORTANT]
> This project is not affiliated with or endorsed by Ubisoft, Microsoft, Xbox, Sony, PlayStation or Valve. From Dust is a trademark of Ubisoft Entertainment. The patch contains no game code or assets: the button artwork is drawn by the patch's own tools, and the upscaled textures are made on your PC from your own copy of the game. Do not open issues asking for game files.
