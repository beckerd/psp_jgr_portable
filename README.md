# JGR Portable
<img width="144" height="80" alt="ICON0" src="https://github.com/user-attachments/assets/2efe5097-aa16-48ea-8c9a-91e8b9d81ac2" />

JGR Portable is an unofficial native PSP port of Jet Grind Radio.

This is an educational project exploring reverse engineering and native PSP development.

This repository contains source code and conversion tools. Original game assets
are not included. Supply a supported Dreamcast disc image from your own copy;
the preparation tools process it locally.

This project is not affiliated with or endorsed by SEGA or Sony Interactive
Entertainment.

This was created using GPT6 Astra & Claude Fable 5.2. 
If you do not want code written by AI on your PSP, this is not a project for you.


## Download

Download a compiled package from this repository's **GitHub Releases** page.
The game ZIP contains only `README.md`, `LICENSES.txt` and `EBOOT.PBP`.
Extract it, then prepare assets as described below.

## Supported version

Jet Grind Radio for Dreamcast, USA release **MK-51058, V1.005**. A PSP capable of running homebrew is required.

The port targets PSP-1000, PSP-2000, PSP-3000, Street, and PSP Go.


## Install on the PSP

The game prepares its data on the PSP the first time it starts.

1. Extract the release ZIP (`JGR_PORTABLE-<version>.zip`) to a folder on your
   computer.
2. Connect your PSP by USB or insert its memory card into your computer.
   Inside `PSP/GAME`, create a folder named `JGR_PORTABLE` and copy
   `EBOOT.PBP` into it.
3. Add your own copy of Jet Grind Radio. A Dreamcast game copy in GDI format
   consists of several files: a small file ending in `.gdi` and track files
   usually ending in `.bin`. Copy the `.gdi` file and all its track files into
   the same folder as `EBOOT.PBP`. Don't rename them or mix files from different
   copies of the game. For a fresh installation, leave at least **1.4 GB free**
   on the PSP after copying the disc image and tracks. Setup uses this space for
   the prepared data and temporary files.

   ```text
   PSP/
     GAME/
       JGR_PORTABLE/
         EBOOT.PBP
         your .gdi file and all its track files
   ```

4. Safely eject your PSP or memory card, connect external power, then launch
   **JGR Portable** from the PSP's Game menu.

The first launch converts and verifies the assets before starting gameplay. A
completed on-device test took 30 mins; timing varies with the
build, PSP and storage. Keep external power connected during setup.

After successful setup you can remove the GDI and tracks. Keep the generated
`data` folder. Interrupted setup can resume verified work; repairs may need the
original image again. Setup errors are written to `data/log/setup.log`. 


## Upgrading from Beta1

Delete the game's existing `data` folder and prepare fresh data with this
release's `EBOOT.PBP`, using your supported GDI and all its tracks. 

Keep your saved games in `PSP/SAVEDATA`; those are separate from the game's
`data` folder.




## Saves

Saves are stored outside the game folder, in
`ms0:/PSP/SAVEDATA/JGR_PORTABLE/` on the Memory Stick. When the game is
launched from internal storage, it uses `ef0:/PSP/SAVEDATA/JGR_PORTABLE/`
instead. Back up that folder, including `jgr_story.sav` and its `.bak` file.
The folder also contains `PARAM.SFO` for the XMB title and `ICON0.PNG` copied
from the packaged executable for Saved Data Utility.

In **Garage → Graffiti**, select one design for each size, or choose
**Create New Graffiti** to draw your own. After saving a design in the editor,
equip its green **E** entry in the gallery. To import a JPEG, put it in
`PSP/SAVEDATA/JGR_PORTABLE/GRAFFITI/IMPORT/` and open the gallery. Back up
the `GRAFFITI` folder with the campaign to keep your custom artwork.

Normal launches trust the matching installation completion record and go
directly into the game. To check a damaged installation, remove only
`data/cache/assets.checked` and launch again; this does not remove saves.

## Controls

| PSP | Action |
| --- | --- |
| Analog nub or D-pad | Move; follow directional prompts while tagging |
| Cross | Jump / confirm |
| Circle | Back in menus |
| L | Spray / recenter the camera |
| R | Boost |
| Start | Pause / menu action |
| Select | Open the save prompt in the graffiti paint and lettering tools, or act as Start elsewhere in release builds |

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
its tracks, then follow **Install on the PSP** above.

The build embeds the project's XMB icon and background from `icon/ICON0.png`
and `icon/PIC1.png`. Packaging with custom images requires Pillow **11.3.0**.
The [build guide](tools/portable/README.md) covers artwork packaging and
source and binary checks.


## Source downloads

For source, use GitHub's **Source code (zip)** or **Source code (tar.gz)**
download on that release. Source is not needed to prepare assets or play.

Compiled release packages are published as release attachments. The Git repository
and GitHub's automatic **Source code** downloads require compilation; follow
the [build guide](tools/portable/README.md).



## Development

This is a work in progress; performance varies by level and scene.

Original code, tools and documentation are [MIT-licensed](LICENSE).
Third-party material retains its own terms; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for attribution and GPL build scope.

## Trademarks and affiliation

Jet Grind Radio and SEGA are trademarks of SEGA Corporation. PlayStation and PSP
are trademarks of Sony Interactive Entertainment Inc. This is an unofficial
project, not affiliated with, endorsed by, or sponsored by either company.
