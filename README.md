# MKDS_RE_NX
[![Switch](https://img.shields.io/badge/Nintendo_Switch-Homebrew-E60012?style=for-the-badge&logo=nintendoswitch&logoColor=white)](#)
[![Ko-fi](https://img.shields.io/badge/Support_on_Ko--fi-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/flippyy)

**Mario Kart DS, running natively on Nintendo Switch.** Race in widescreen, play with up to four people on one console, or take on CTGP Nitro’s extra cups and courses.

[Install](#install) · [Controls](#controls-and-settings) · [Multiplayer](#multiplayer) · [Mods](#mods) · [Build](#build-from-source)

![Vanilla Figure-8 Circuit in widescreen with standings, lap time, and the course map visible](docs/screenshots/vanilla-widescreen-race.jpg)

<details>
<summary>More Vanilla screenshots</summary>

| Original title screen | DS bottom screen during a race |
| --- | --- |
| ![Vanilla Mario Kart DS title and main menu in the large-top layout](docs/screenshots/vanilla-title.jpg) | ![Figure-8 Circuit standings and course map on the DS bottom screen](docs/screenshots/vanilla-bottom-screen.jpg) |

</details>

## Install

1. Get `MKDS_RE_NX.nro` or [build it from source](#build-from-source).
2. Rename your European Mario Kart DS ROM dump (`AMCP`) to `mkds.nds`.
3. Place both files on your Switch SD card as shown below. Hold **R** while launching a game to open full-memory hbmenu, then start **MKDS_RE_NX**.

```text
sdmc:/switch/MKDS_RE_NX/
├── MKDS_RE_NX.nro
└── mkds.nds
```

The port stores its save, WFC identity, and settings beside the ROM. Existing installations in `/switch/mkds-native/` still work with `mkds.nds` in that folder.

## Controls and settings

| Action | Default control |
| --- | --- |
| Drift | **ZR** or **R** on a full controller, **SR** on a sideways Joy-Con |
| Use item | **ZL** or **L** on a full controller, **SL** on a sideways Joy-Con |
| Open Settings | **Minus + left stick click** on a full controller, **Minus/Plus + stick click** on a sideways Joy-Con |
| Show the map | Hold **left stick click** on a full controller or **stick click + Y** on a sideways Joy-Con |
| Switch screens | **Right stick click** on a full controller. In Solo widescreen, hold it to peek at the bottom screen. |

In Settings, use **L/R** to switch tabs and **B** to return to the game. On the **Controller** tab, highlight a control and press **A**. Release **A**, then press one button or hold several together and release them to save. **Restore default controls** resets both controller profiles. Sideways face-button labels follow the printed buttons on the right Joy-Con and the matching positions on the left Joy-Con.

### Choose how you race

- **Solo widescreen** fills the display with the race view. **Solo race HUD** brings the standings, timer, and translucent map onto that view in **Solo widescreen** and **Top only**.
- **First-person view** puts the camera at the driver’s eye level in solo and multiplayer races.
- **Screen layout** can stack the DS screens, put them side by side, enlarge one, show one as an inset, or display a single screen.
- **3D resolution** offers **1×, 2×, 3×, 4×, and 8×** in solo play and up to **4×** in multiplayer. **Split-screen resolution → Auto** follows the main setting up to 4×. Four-player races can adjust resolution dynamically to target 60 FPS.
- **Turbo button** assigns **ZL** to boosts when enabled.

![The Display settings on Switch showing 4× rendering, Solo widescreen, First-person view, and Solo race HUD](docs/screenshots/display-settings.jpg)

## Multiplayer

Choose **One Switch** when creating a multiplayer group, then pair two to four controllers. Each player can switch their own view to the bottom DS screen during a race.

| Players | Race layout |
| --- | --- |
| **2** | Two full-width views stacked vertically, with a shared course map on the right. Each player gets a separate bottom screen for race menus and results. |
| **3** | Widescreen player views in a grid, with the spare pane available for a shared map. |
| **4** | Four widescreen views with a shared center map by default. Change it under **Controls & HUD → Four-player minimap**. |

Use **Switch-to-Switch** to host a group across consoles on the same local network.

## Mods

1. Create a `Mods` folder beside `mkds.nds` and place your European `.xdelta` patch inside it.
2. Open Settings, tab to **Mods**, and press **A** on the patch to activate it and restart.
3. To return to the base game, select **Vanilla** or select the active patch again.

Each mod has its own save in the `Mods` folder. The port loads one patch at a time and supports compatible asset replacements in standard xdelta3 VCDIFF format, with LZMA or no secondary compression. The port’s beta cups and extra Shy Guy picker are disabled while a mod is active.

(please note that not all .xdelta mods work out of the box. make an issue if they do NOT work)

### CTGP Nitro 1.1.0 (Europe)

![CTGP Nitro widescreen race on Cliffside Sand Slide with an alternate Mario skin](docs/screenshots/widescreen-race.jpg)

| Alternate character skins | Custom cup selection |
| --- | --- |
| ![CTGP’s alternate character selection page with retro-style Mario selected](docs/screenshots/ctgp-alternate-skins.jpg) | ![CTGP’s Egg Cup with Cliffside Sand Slide and three more courses](docs/screenshots/ctgp-egg-cup.jpg) |

- **18 extra cups** in solo Grand Prix and VS, and in One Switch VS. Press **L/R** at cup select to browse them.
- **Six extra Battle arenas** in solo and One Switch Battle. Press **L/R** at stage select to browse them.
- **Two character skin pages** at character select. Press **L/R** to switch. The selected skin carries through to race portraits, standings, and map icons.
- **Course music** plays through the native sound engine. The original cups, Mirror, characters, karts, and mission levels are unlocked from the start.

Custom cup results last for the current session. CTGP-specific additions are limited to the modes above. Nintendo WFC, and course-specific DS scripts are outside that support.

## Build from source

Build with devkitPro and Ninja from the repository root.

```sh
bash tools/build-switch.sh
```

The build produces `build/MKDS_RE_NX.nro`. For a custom hbmenu icon, place a 256×256 JPEG at `build/hbmenu-icon/mkds.jpg` or set `MKDS_SWITCH_ICON` to its absolute path.

<details>
<summary>Linux test build and source layout</summary>

The headless test build dumps both DS screens as PNGs.

```sh
CC=clang CFLAGS=-m32 cmake -S port -B build/host -G Ninja
ninja -C build/host
build/host/mkds rom.nds --frames 1800 --dump-every 100 --out frames --press 330:A:4
```

| Path | Purpose |
| --- | --- |
| `decomp/` | Game decompilation with changes for the port |
| `port/platform/` | DS hardware layer for graphics, sound, wireless, and ROM access |
| `port/platform/switch/` | Switch input, display settings, multiplayer, and mod loading |
| `port/guest/` | AArch64 game image with 32-bit pointers, loaded below 4 GiB |
| `tools/portify.py` | Prepares the decompiled sources for the port build |
| `tools/relay_server.py` | Relay for the host’s online play implementation |

</details>

## Credits
Some diddnt have sounds so i changed them custom images for some characters are missing i am working on those

Custom Characters:
Baby Luigi	- Oddzoff
Baby Mario -	Oddzoff
Hammer Bro -	Oddzoff
Kangaroo Yoshi -	AltairYoshi
King Boo -	piazzols
Lakitu -	Oddzoff
Wiggler -	piazzols
Toadette -	PiPPiN
SM64 Mario -	6b
SNES Luigi -	Southport
SNES Mario	- rocoloco321
Rosalina -	MiiChannel24
Monty Mole -	MiiChannel24
E. Gadd - WIIGADD
talking flower  -GamesofSayaka
bob omb - RainbowRhapsody

Custom Karts:
Red Fire Karts - KTRMAmbiance
Arcade GP Kart - Omega/Golden Glitch
Standard Kart - Birdo
Standard Pipeframe - (Has not been stated who made it)
Switch port by xFlippy, based on [RonyxDumb’s Android port](https://github.com/RonyxDumb/mkds-android) and the [Mario Kart DS decompilation](https://github.com/RonyxDumb/mkds). CTGP Nitro is made by the CTGP Nitro Team.

This is an unofficial fan project. Mario Kart DS and Nintendo DS are trademarks of Nintendo. Use your own European ROM dump.
