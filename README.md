# From Dust: Community Patch

An open-source community patch for the PC version of From Dust: controller and 4K fixes, higher frame rates, upscaling, upscaled textures, sandbox mode and more.

<p>
  <a href="docs/preview.webp"><img src="docs/preview.webp" alt="Preview" width="49%"></a>
  <a href="docs/screenshot.webp"><img src="docs/screenshot.webp" alt="Screenshot" width="49%"></a>
</p>

## Features

**Performance**
- 60 FPS support (up to 120) with original simulation speed
- Frame rate independent game logic and effects
- Accurate frame pacing
- Deferred water and terrain simulation
- Hybrid CPU support (performance cores)

**Input**
- Raw mouse input without acceleration, smoothing or minimum step
- Screen-space cursor movement
- Optional standard mouse pointer
- Unrestricted camera rotation, without recentering on the cursor
- Removed object snapping and terrain slowdown for mouse
- Configurable edge panning and edge push-back
- No camera drift when the pointer is outside the playing field
- Adjustable cursor and camera speed
- Faster camera movement while holding Ctrl

**Camera**
- Field of view setting, 69 degrees (the game's) to 100 degrees across, with the global view widened in proportion; cutscenes keep theirs
- The same view height on screens wider than 16:9 (the game keeps the width and cuts the top and bottom)
- Farther zoom out (up to three times) with the mouse wheel, the right stick and the global view

**Controller**
- Working controller camera: the cursor and the camera follow the left stick again (the mouse fixes turn themselves off while a controller is in use)
- Automatic switching between controller and keyboard and mouse, as soon as either is used
- Controllers in any XInput slot, and the one last used is the one the game reads
- PlayStation controllers (DualShock 4, DualSense, DualSense Edge) by USB or Bluetooth without Steam Input, with vibration
- Controller list refreshed when a controller is plugged in after the game started
- Xbox Series and PlayStation button prompts, chosen by the controller in use
- Controller buttons skip videos and cutscenes
- On-screen keyboard wherever the game asks for text (the profile name): it opens by itself when you play with a controller (`[Controller] OnScreenKeyboard`)

**Graphics**
- Maximum model detail at all distances (terrain, vegetation, objects, villagers)
- Extended sun shadow distance
- Increased shadow resolution (2x, 4x)
- Shadows for small and distant objects
- Improved water: screen-space reflections, sun specular, detail ripples, smooth normals, full resolution refraction
- Adjustable water shimmer speed
- Upscaling: AMD FSR 1 or NVIDIA NIS, with Native (sharpening only), Quality, Balanced, Performance and Ultra performance; the menus and HUD stay at full resolution
- Upscaled textures: every texture of the game at twice its resolution, built on your PC from the settings page (AI for colour and interface textures)

**System**
- Borderless full screen with instant Alt+Tab
- High DPI support
- Menus and HUD at the right size at 4K and above
- Community Patch Settings in Help & Options, to change these settings in the game
- More from TRG Studios in the main menu: TRG Studios' other game projects, each opening its page on GitHub
- Skippable intro, videos and cutscenes
- Starts without Ubisoft Connect, also on a new install or a new Linux (Proton) prefix: you never need to sign in (`[General] Offline=2`). To bring saved games over from Ubisoft's cloud, set `Offline=1` and sign in once.
- Job queue race condition fix

**Extras**
- Sandbox mode
- Developer world editor (F2)
- World powers on the numeric keypad (experimental)
- Unlockable story maps and challenges

All features can be configured in `FromDust.CommunityPatch.ini`, or in the game: **Help & Options → Community Patch Settings**, in the main menu and the pause menu.
It works with a controller (D-pad or left stick to choose and change, LB/RB for the group, A to change, Y for defaults, Start/Menu to apply, B to go back), the keyboard (arrows, Tab, Enter, Esc) and the mouse (click a value: left half goes back, right half forward).
Apply writes the file. The frame rate (30 to 120), button prompts, vibration and pointer size change at once; the rest when the game next starts, as the line under the list says.

## Sandbox

<a href="docs/sandbox.webp"><img src="docs/sandbox.webp" alt="Sandbox mode" width="100%"></a>

Every story map and challenge map without goals, villagers or totems, with all powers and natural events. Story progress and challenge results are not affected.

Choose **Play → Sandbox** in the main menu, then a map. **Play → Challenge mode** shows the challenges as before.

In a map the panel at the left lists the powers and events.

| Keyboard | Controller | Action |
|---|---|---|
| 1 2 3 4 | D-pad up/down to the row, D-pad right | Sand, lava, water, plants |
| 5 6 7 | the same | Jellify water, evaporate water, bigger sphere |
| 8 9 0 - | the same | Infinite earth, black hole, caldera, inverse caldera |
| Number pad 1 2 3 4 | the same | Rain, volcano, caldera, crack, at the Breath |
| Number pad 0 | the same | Stop all events |
| T | the same | Kind of tree: fire, water, explosive |
| Shift, X (tap or hold) | X, B (Square, Circle) (tap or hold) | Actions of the selected matter: mountains, calderas, volcanoes, sources, trees, tsunami |
| F4 | Right stick click | Hide or show the panel |

The game's own D-pad power slots do nothing in a sandbox map, so the D-pad is free for the panel. The panel shows the controller's buttons while a controller is in use.

Can be disabled with `Sandbox=0`.

## Upscaling

**Upscaling** tab: the 3D scene is drawn at a lower resolution and enlarged before the menus and HUD, which stay sharp.

| Mode | Scene resolution | At 3840x2160 |
|---|---|---|
| Native | 100% | 3840x2160, sharpening only |
| Quality | 67% | 2560x1440 |
| Balanced | 59% | 2256x1268 |
| Performance | 50% | 1920x1080 |
| Ultra performance | 33% | 1280x720 |

- AMD FSR 1 (EASU and RCAS) and NVIDIA Image Scaling are spatial upscalers that run on any Direct3D 9 graphics card. They have no anti-aliasing of their own, and the game has none switched on to turn off.
- DLSS, FSR 2/3, XeSS and frame generation need Direct3D 11 or 12 and motion vectors, which this Direct3D 9 game does not have.
- The resolution needs a restart; the upscaler and the sharpness change at once.
- Textures get a negative mipmap bias while the scene is drawn smaller, as AMD and NVIDIA recommend, so they stay as detailed as at full resolution.

## Upscaled textures

**Textures** tab, **Build upscaled textures**: every 2D texture of the game (293 different ones in `BinPC`) is made twice as large:

- Colour textures, the menus, HUD, fonts and icons go through Real-ESRGAN (realesr-general-x4v3) on the graphics card (Direct3D 11 compute).
- Normal maps, specular maps, masks, ambient occlusion and colour ramps are smoothed only, since a network made for pictures would invent detail in them.
- The results are DDS files in `FromDust.CommunityPatch.textures` next to the game, about 300 MB.
- The build takes 1 to 2 minutes on an RTX 4070 Ti, and much longer on slower cards. It keeps the graphics card and processor busy, so the game slows down until it is done.
- **Pause**, **Resume** and **Cancel** work at any time. What is built stays built, and **Start** goes on from there.
- The textures are shown from the next map loaded.
- The 23 cube and volume textures (a few animated effects and one sky) keep their size.

The game is a 32-bit program. The larger textures need the 4 GB of address space a "large address aware" exe gets, so `From_Dust.exe` has to carry that flag. The log says whether it does: `[memory] large address aware`. A Steam file check puts back the original exe, without it. Without the flag, the loader stops adding textures when memory runs short.

## More from TRG Studios

The main menu has **More from TRG Studios** between Memory of the Tribe and Exit game. It opens a page with TRG Studios' other game projects: 1943 Reborn featured, a grid of the rest and the TRG Launcher. Choosing one opens its GitHub page in your web browser. It works with a controller (D-pad and A, B to go back), the keyboard (arrows, Enter, Esc) and the mouse.

The pictures are fetched the first time the page opens and kept in `FromDust.CommunityPatch.cache\projects`. For each project the patch uses a SteamGridDB picture where one is chosen, otherwise the first picture of the project's README on GitHub, otherwise the repository's preview image. Pictures from GitHub are checked again at most once a day. Until a picture arrives, the project's initials show. The requests carry nothing but the address of the picture. `[Interface] MoreFromTrg=0` removes the entry.

## Installation

Download the latest release from this repository's Releases page. There are two ways to install it.

**The installer** (`FromDust.CommunityPatch-<version>-Automatic-Setup-Windows.exe`): it finds From Dust in your Steam libraries and in Ubisoft Connect, or you choose the game folder yourself. Then it installs the patch, updates it, or removes it.
- It keeps an existing `FromDust.CommunityPatch.ini`, so your settings stay.
- If another `dinput8.dll` is in the folder, it moves it to `dinput8.dll.backup` and puts it back when you uninstall.
- It can set `From_Dust.exe` to use 4 GB of memory, which the upscaled textures need. It keeps `From_Dust.exe.backup` and clears the flag again when you uninstall.
- It asks for administrator rights only when Windows refuses a write, for example in `C:\Program Files (x86)`.
- The installer is not signed, so Windows SmartScreen may warn you about it. Choose More info > Run anyway.

**On Linux and Steam Deck** (`FromDust.CommunityPatch-<version>-Automatic-Setup-Linux.AppImage`, for x86-64): make it executable (right-click > Properties > Permissions, or `chmod +x`) and open it, in Desktop Mode on a Steam Deck. It finds From Dust in Steam (also the Flatpak and Snap Steam) and in Ubisoft Connect under Wine, Lutris, Heroic or Bottles, or you choose the folder. It installs the same files as the Windows installer, keeps your ini, and can set the 4 GB flag in the same way. Without a desktop it works from a terminal: `--detect`, `--install <folder>`, `--uninstall <folder>`. The game needs no launch options: Proton loads the patch's `dinput8.dll` by itself. The Windows installer also works under Proton or Wine, and the zip works everywhere.

**By hand** (`FromDust.CommunityPatch-<version>-Manual-Installation-Windows-Linux.zip`): extract it, open the `Game files` folder and drag everything in it into the game folder, next to `From_Dust.exe`. `HOW TO INSTALL.txt` in the zip explains each step.

The controller works as soon as the patch is installed: the controls switch to the gamepad when you use it, and back to keyboard and mouse when you use those (`[Controller] AutoSwitch`).

To uninstall, run the installer and choose Uninstall. To do it by hand, delete `dinput8.dll`, `FromDust.CommunityPatch.*` and the `FromDust.CommunityPatch.textures` and `FromDust.CommunityPatch.cache` folders.

## Compatibility

| Version | Status |
|---|---|
| Ubisoft Connect | Supported |
| Steam | Supported |
| Linux, Steam Deck (Proton) | Supported |

The Steam version has the gameplay DLL of September 2011, from before the mouse camera update of February 2012. The patch gives it the same mouse camera. `RecenterWhileRotating` and `FollowPointerOffField` do not apply there, and `ScreenSpaceCursor=0` or `EdgePushBack=1` keeps its original camera.

Tested on Windows 10 and 11, with both gameplay DLLs, and on Linux (Bazzite on a ROG Ally, Proton Experimental). `From_Dust.exe` SHA-1: `8b9288f81c084853a77b4993a9fd8a968a3198fc` (Ubisoft Connect). The Steam one, `7d279a03701649db0a25f2714d60fa7cc352b0d4`, is the same program with a different signature.

## Reporting issues

Open an issue on this repository and attach `FromDust.CommunityPatch.log`.

## Building

Requires Visual Studio 2022 with the C++ tools, or the LLVM MinGW toolchain (`build-clang.sh`, i686 clang).

| Script | Purpose |
|---|---|
| `build.bat` | Builds `build/dinput8.dll` |
| `build-clang.sh` | Builds `build/dinput8.dll` with clang (set `CLANG_BIN` to the toolchain's bin folder) |
| `tools/prompts/gen_glyphs.py` | Draws the button artwork in `prompts/` (Python, Pillow) |
| `release.bat` | Packs `dist/FromDust.CommunityPatch.zip` |
| `build-installer.sh` | Builds the installer and the zip into `build/release/` (after `build-clang.sh`; `HUD_BIN` is the HUD button atlas from `tools/prompts/gen_hud.py`) |
| `tools/installer/make_icon.py` | Draws `installer/installer.ico` (Python, Pillow) |
| `tools/installer/make_zip.py` | Packs the manual-install zip (used by `build-installer.sh`) |
| `installer/linux/build-appimage.sh` | Builds the Linux AppImage, on Linux (g++, mksquashfs; `PAYLOAD` is `build/payload` from `build-installer.sh`, `RUNTIME` the AppImage type 2 runtime) |
| `tools/installer/bake_font.py` | Bakes `installer/linux/font.bin`, the Linux installer's text, from Noto Sans (Python, Pillow) |
| `shaders/build.py` | Compiles the water shaders (Windows SDK, Python) |
| `tools/watertest.bat` | Compares the water shaders with the originals |
| `tools/hang.py` | Analyzes a hang dump |
| `shaders/build_upscale.py` | Compiles the FSR 1 and NIS shaders into `src/upscale_shaders.h` |
| `shaders/build_esrgan.py` | Compiles the Real-ESRGAN compute shaders into `src/esrgan_shaders.h` |
| `tools/textures/convert_esrgan.py` | Converts `realesr-general-x4v3.pth` to `data/FromDust.CommunityPatch.esrgan.bin` (reads the pickle without running it) |
| `tools/textures/esrgan_ref.py` | Runs the network on the processor (numpy), to check the compute shaders |

## License

[GPL-3.0](LICENSE) (version 3 or later). Third-party parts (AMD FSR 1 and NVIDIA Image Scaling, MIT; Real-ESRGAN, BSD 3-Clause; in the Linux installer, Noto Sans, SIL Open Font License 1.1, and the AppImage runtime, MIT): [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt), shipped as `FromDust.CommunityPatch.third-party.txt`.

## Credits

From Dust: Community Patch is a separate project. It began from the MIT-licensed source code of an earlier From Dust fix by [skoinks](https://github.com/skoinks), whose MIT notice is kept at the end of [LICENSE](LICENSE) as that licence requires. Thanks to skoinks for that groundwork.

Not affiliated with Ubisoft. From Dust is a trademark of Ubisoft Entertainment.

## Notes on the controller changes

- The game reads one XInput controller. The patch gives it whichever controller (XInput or PlayStation) was used last; with Steam Input on, Steam's virtual controller is just another XInput controller.
- The game's tooltips and subtitles are Flash movies that contain Xbox 360 and PlayStation 3 button art. Xbox prompts use the Xbox 360 art (the same A/B/X/Y and LB/RB/LT/RT labels as the Xbox Series controllers); PlayStation prompts use the PlayStation art (✕ ○ □ △, L1/R1/L2/R2). That art comes from the HUD's texture atlas (`SandBox_HUD_*_0_NOMIP`); its Xbox 360 and PlayStation 3 buttons are redrawn as Xbox Series and PlayStation 5 ones from `FromDust.CommunityPatch.prompts-hud.bin` as the game loads it. The engine's own button font is replaced with Xbox Series or PlayStation 5 artwork from `FromDust.CommunityPatch.prompts-xbox.dds` and `-playstation.dds`. The same file redraws the controller picture on the Control settings screen (Help & Options → Control settings → Gamepad): an Xbox Series controller for Xbox prompts, a DualSense for PlayStation prompts. The game always showed its Xbox 360 picture there, because it reports every XInput controller as an Xbox one; with PlayStation prompts the patch asks for the PlayStation picture instead, and fixes the game's bug that left that page's triggers labelled "L2" and "R2" instead of "Absorb matter" and "Release matter".
- The on-screen keyboard: the profile name box is a Flash movie of its own. As it loads, the patch adds a few lines to it that tell the patch when the box is shown and hidden. The keyboard is drawn by the patch over the game. Its letters reach the box as the window's typed characters; Delete and Done reach it as Backspace and Enter through the game's own keyboard input. Hidden with B, it leaves a small "Y: on-screen keyboard" hint. A real keyboard key closes it.
- Above 2880 pixels the game's Flash player fell back to the movies' authored size, which is why the UI was tiny at 4K. `UnclampStage` removes that limit.
