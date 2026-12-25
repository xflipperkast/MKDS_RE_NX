# Custom Stuff

This folder holds **build inputs on your computer**. The Switch reads the packed characters, portraits, voices and karts from the NRO. If your build already includes them, you only need the NRO and your usual game data. Copying these ZIPs to the SD card or the in-game `Mods` folder won't add anything.

**Names matter.** Keep the capitalization, spaces and punctuation shown below. The packers fill 18 existing driver slots and seven extra kart slots. Adding a ZIP here won't create a new slot.

## Rebuild after replacing an asset

1. Start in the repository root, the directory containing `tools/` and `Custom Stuff/`. Back up the input you're replacing.
2. Replace the matching files below. Each packer reads its **whole set** of inputs, even when you change only one driver. An ordinary Switch build skips these packers and reuses the generated files.
3. Use Python 3.12 for the packers. The voice script imports `audioop`. For character and voice packing, put your own compatible Mario Kart DS dump where both scripts look for it, for example `../Archive/Vanilla/MARIO KART DS.nds`. The first match for `../Archive/Vanilla*/MARIO*.nds` wins. This path is separate from the Switch's `mkds.nds`.
4. Run only the packers you need, then [build the NRO](../README.md#build-from-source). These commands assume Python 3.12 is available as `python3.12` and the Switch toolchain is installed.

```sh
# Install dependencies once for the character and voice packers
python3.12 -m pip install --target build/rosterdeps ndspy Pillow numpy soundfile

# Pick the relevant lines
python3.12 tools/pack_roster.py  # characters and portraits
python3.12 tools/pack_voices.py  # voices
python3.12 tools/pack_karts.py   # karts, standard library only

# After the selected packers succeed
bash tools/build-switch.sh
```

For example, to replace Rosalina's model, use `Custom Stuff/Rosalina.zip`, run `pack_roster.py`, then build. To change only her voice, replace the matching voice clips below and run `pack_voices.py` before building. Rosalina II shares her voice and portrait but has a separate model.

## Driver models and portraits

The [roster packer](../tools/pack_roster.py) reads these paths relative to this folder. Leave ZIPs compressed and keep the other four drivers in extracted folders.

| Driver | Exact folder or ZIP | Additional required image |
| --- | --- | --- |
| SNES Mario | `snes mario new/` | |
| SNES Luigi | `snes luigi/` | `snes luigi/Icons/css.png` |
| Toadette | `Toadette/` | `Toadette/UI/ToadetteIcon.png` |
| Rosalina | `Rosalina.zip` | |
| King Boo | `k boo/` | |
| Monty Mole | `Monty Mole.zip` | |
| TV Toad | `Toad (Super Show).zip` | |

Use one compatible player model, texture and four animations. The packer checks for the `P_` prefix and the six suffixes shown here. The character code can vary. For example, Rosalina uses these names.

```text
P_WL.nsbmd
P_WL.nsbtx
P_WL_drive.nsbca
P_WL_spin.nsbca
P_WL_win.nsbca
P_WL_lose.nsbca
```

Nested folders are fine. Extracted folders skip paths containing `menu`. The ZIP reader doesn't skip those paths, so avoid duplicate player sets. CPU files beginning with `E_` are ignored.

The other drivers use **prepared archives under `tools/`**. Keep the numbered directories at the ZIP root. These numbers identify archive folders, not the driver's position on screen.

| Archive | Folder → driver |
| --- | --- |
| `tools/roster_patch_assets.zip` | `0/` Hammer Bro, `1/` Lakitu, `2/` SM64 Mario, `3/` Wiggler, `4/` Kanga Yoshi |
| `tools/extra_drivers.zip` | `12/` Baby Mario, `13/` Baby Luigi, `14/` Rosalina II, `15/` Talking Flower, `16/` E. Gadd, `17/` Bob-omb |

Keep `4/portrait.bin` and `15/icon` in their respective archives. E. Gadd's head is generated from the existing model by [egadd_model.py](../tools/egadd_model.py), which expects that specific mesh. Raw RARs and xdelta patches placed here aren't processed by these packers.

For both Rosalinas, King Boo and Hammer Bro, the final portrait comes from `tools/rosalina_portrait.bin`, `tools/king_boo_portrait.bin` and `tools/hammer_bro_portrait.bin` respectively. Each file contains 512 bytes of tiled 32×32 4-bit pixels followed by 32 bytes of DS palette data. Other hand-drawn badges use `tools/roster_icons.txt`. Renaming a PNG to `.bin` won't convert it.

## Voices

The [voice packer](../tools/pack_voices.py) scans ZIPs directly in this folder matching `* - *.zip`. **Include a space on each side of the hyphen.** The rest of the ZIP name is flexible. These are the current filenames.

```text
3DS - Mario Kart 7 - Racers - Wiggler.zip
GameCube - Luigi's Mansion - Sequenced Character Voices - E. Gadd's Voice Sequences.zip
GameCube - Mario Kart_ Double Dash!! - Racers - Toadette.zip
Mobile - Mario Kart Tour - Racers - Hammer Bro. _ Boomerang Bro. _ Fire Bro. _ Ice Bro.zip
Mobile - Mario Kart Tour - Racers - Monty Mole.zip
Nintendo 64 - Super Mario 64 - Playable Characters - Mario.zip
Wii - Mario Kart Wii - Racers - Rosalina.zip
Wii U - Mario Kart 8 - Racers - Lakitu.zip
```

Inside these ZIPs, use lowercase `.wav` or `.ogg`. Preserve the original clip names, including case. The script ignores the folder path and removes only the last extension. It matches the requested key, a key followed by `_` and a suffix, or a name ending in ` - ` plus the key. For example, `Dash 1.wav` matches `Dash 1`. Avoid duplicate names across archives. See `build()` in the voice packer for all 12 event assignments per mapped driver.

- Bob-omb uses `bob-omb_over_baby_mario_voicepack.zip` separately. Keep one match for `bob-omb*voice*.zip` with its original sound groups and menu WAVs.
- Baby Mario, Baby Luigi and Talking Flower use the `audio/` entries in `tools/extra_drivers.zip`.
- King Boo uses samples from the local DS dump. Rosalina II reuses Rosalina's clips.

If you see `KeyError`, check the missing clip name or ZIP entry. For `StopIteration`, check the ROM path, archive patterns and required player file suffixes.

## Kart bodies

The [kart packer](../tools/pack_karts.py) reads `tools/kart_skins.zip`. Keep directories `1/` through `7/` at the archive root. Each needs `body.nsbmd`, `body.nsbtx` and a 224-byte file named `offsets`. Include `tire.nsbmd` and `tire.nsbtx` together for custom wheels. Slot 0 keeps the original kart. The script uses slot 3 as its seat reference and applies slot-specific wheel and seat adjustments.

## Before sharing a build

The generated files `decomp/include/roster_assets.h`, `port/platform/roster_pcm.inc` and `decomp/include/kart_skins.h` contain the asset data. Removing the original ZIPs leaves those copies and the compiled NRO intact. Check redistribution rights for the assets in both source and binary releases.
