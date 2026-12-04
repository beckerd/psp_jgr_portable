# JGR Portable — @VERSION@

An unofficial native PSP port of Jet Grind Radio. The project is not affiliated
with or endorsed by SEGA or Sony Interactive Entertainment.

No Dreamcast disc image, music, textures, or other original game assets are
included. You must prepare the game data from your own supported copy.

## What you need

- A PSP capable of running homebrew.
- Jet Grind Radio for Dreamcast, **USA MK-51058, V1.005**, in GDI format,
  with every track file referenced by the GDI. Other regions, revisions,
  CHD, and CDI are not supported by this release.
- At least **1.4 GB free on the PSP after copying the GDI and its tracks**.
  A fresh installation uses this space for the prepared data and temporary files.

This package contains only `README.md`, `LICENSES.txt` and `EBOOT.PBP`.
For source, use GitHub's **Source code (zip)** or **Source code (tar.gz)**
on the [release page](https://github.com/beckerd/psp_jgr_portable/releases/tag/@VERSION@).
Source is not needed to prepare assets or play.

## Updating an existing installation

If you are upgrading from Beta1, delete the game's existing `data` folder
and prepare fresh data using your supported GDI and all its tracks. If you
already prepared data with a Beta2 build, keep the `data` folder and replace
`EBOOT.PBP`. Setup reuses verified files. Keep your GDI and tracks available
in case it needs to rebuild a file.

Keep your saved games in `PSP/SAVEDATA`; those are separate from the game's
`data` folder.

## Prepare on the PSP

The game prepares its data on the PSP the first time it starts.

1. Extract `JGR_PORTABLE-@VERSION@.zip` to a folder on your computer.
2. Connect your PSP by USB or insert its memory card into your computer.
   Inside `PSP/GAME`, create a folder named `JGR_PORTABLE` and copy
   `EBOOT.PBP` into it.
3. Add your own copy of Jet Grind Radio. A Dreamcast game copy in GDI format
   consists of several files: a small file ending in `.gdi` and track files
   usually ending in `.bin`. Copy the `.gdi` file and all its track files into
   the same folder as `EBOOT.PBP`. Don't rename them or mix files from different
   copies of the game.

   ```text
   PSP/
     GAME/
       JGR_PORTABLE/
         EBOOT.PBP
         your .gdi file and all its track files
   ```

4. Safely eject your PSP or memory card, connect external power, then launch
   **JGR Portable** from the PSP's Game menu.

The first launch prepares and verifies the data before starting gameplay. A
hardware test took about half an hour, and timing varies. Interrupted
preparation can resume verified work. Keep the original disc files available
until preparation succeeds. Then you may remove them; keep `EBOOT.PBP` and the
generated `data` folder.

## Saves

Saves are separate from the game folder:

- Memory Stick: `ms0:/PSP/SAVEDATA/JGR_PORTABLE/`
- PSP Go internal storage: `ef0:/PSP/SAVEDATA/JGR_PORTABLE/`

Back up the entire save folder, including `jgr_story.sav` and
`jgr_story.sav.bak`, before changing an existing installation. Preparing game
data does not require deleting saves.

## Controls

| Control | Action |
| --- | --- |
| Analog nub or D-pad | Move; directional prompts while tagging |
| Cross | Jump / confirm |
| Circle | Back in menus |
| L | Spray / recenter camera |
| R | Boost |
| Start | Pause / menu action |
| Select | Save in the graffiti editor, or act as Start elsewhere |

In **Radio**, use left/right to change songs and Start or Circle to return
to the garage.

## Building from source

Requirements: Git, the [pspdev](https://pspdev.github.io/) toolchain with PSPSDK
(tested with PSP GCC **15.2.0**), GNU make (`gmake` on macOS), and Python
**3.10 or newer** on `PATH`. No game image is needed to compile the port.

```sh
git clone https://github.com/beckerd/psp_jgr_portable.git
cd psp_jgr_portable

# Set this to your installed PSP toolchain.
export PSPDEV=/path/to/pspdev
export PATH="$PSPDEV/bin:$PATH"

# Build the game, bundled helpers and on-device asset preparer.
gmake -C psp -j4                     # -> psp/EBOOT.PBP
```

Use `make` instead of `gmake` where GNU make is installed as `make`. Copy the
built `EBOOT.PBP` to `PSP/GAME/JGR_PORTABLE/` with your supported GDI and all
its tracks, then follow **Prepare on the PSP** above.

For release packaging with the XMB artwork, install Pillow **11.3.0**. The
[build guide](https://github.com/beckerd/psp_jgr_portable/blob/main/tools/portable/README.md) covers artwork packaging and
source and binary checks.

## Garage graffiti

Collect a Graffiti Soul and clear the mission to unlock its design. In the
garage, open **Graffiti** and choose **Select Graffiti from the List**. Pick a
size, browse with the D-pad or stick, and press Cross to equip a design. The
three previews show your equipped Small, Large and X-Large tags. Save your
campaign in **System** to keep those choices for next time.

Choose **Create New Graffiti** to make a tag. Choose a size, enter up to seven
letters, and use the lettering or paint tools. In paint mode the stick moves
the brush, L sprays a fine line and R sprays a broad line. Save your design,
then equip its green **E** icon in the list. Each size has its own editor save.

For a photo, put a `.jpg` or `.jpeg` in
`PSP/SAVEDATA/JGR_PORTABLE/GRAFFITI/IMPORT/` on the Memory Stick or internal
storage. Open the list, choose a size and select the **DL** entry. L and R
adjust how much of the background color to erase. For a phone photo, a
640×480 color or grayscale JPEG works well. The gallery checks available RAM
before importing a larger file. If it cannot fit, resize the photo and try again.
After import, the saved tag works even if you remove the original JPEG. Copy the entire
`PSP/SAVEDATA/JGR_PORTABLE/` folder when moving a campaign and its custom tags.

## Known limitations and troubleshooting

- Performance varies by level and scene. Testing does not yet cover every
  PSP model and firmware combination.
- If preparation reports a missing track, check its filename against the GDI,
  copy it beside `EBOOT.PBP`, and restart the game.
- For preparation failures, the error screen identifies the problem and
  gives recovery instructions, including unsupported disc revisions, a missing
  disc image and missing tracks. For more detail, check
  `data/log/setup.log` in the game folder.
  Keep the GDI and tracks available for a repair.
- To verify a suspected damaged installation, remove only
  `data/cache/assets.checked` and launch again. This does not remove saves.

When reporting a problem, include the PSP model, firmware, mission/menu,
what happened, and any available logs.

Project and third-party terms are included in `LICENSES.txt`. The matching
source is the [release tag source](https://github.com/beckerd/psp_jgr_portable/archive/refs/tags/@VERSION@.zip).

## Trademarks and affiliation

Jet Grind Radio and SEGA are trademarks of SEGA Corporation. PlayStation and PSP
are trademarks of Sony Interactive Entertainment Inc. This is an unofficial
project, not affiliated with, endorsed by, or sponsored by either company.
