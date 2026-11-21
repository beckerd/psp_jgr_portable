# Build and asset preparation

This repository builds the PSP application and an optional browser asset
preparer. Both use the same C converters and versioned asset identities.
Building either artifact requires no game image, extracted assets or emulator.

For installation, start with the [project README](../../README.md).
The [browser guide](browser/README.md) explains the desktop preparation flow.

## Repository and releases

The Git repository contains source, build tools, documentation and packaging
inputs. Build a checkout or GitHub's automatic source download using the steps
below. Compiled packages are distributed through GitHub Releases.

A game release ZIP contains only `README.md`, `Prepare 1.0.2.html`, `LICENSES.txt`
and `EBOOT.PBP`. Use GitHub's automatic source downloads for the matching release tag; do not
upload another source archive. Users still prepare the game assets from their own supported disc
image before playing. Keep local builds and release packages under ignored
`build/`; publish packages as release attachments.

## Build requirements

- Python **3.10 or newer**.
- Git, GNU Make and a PSP toolchain on `PATH`. The checked toolchain uses PSP GCC
  **15.2.0**, PSPSDK and its PSP libraries and packaging tools.
- Emscripten **6.0.12**, only when building `prepare.html`. The browser build
  deliberately rejects other versions.
- A C compiler for host C tests; Node **22+** and desktop Google Chrome for
  browser tests.

The standard PSP build includes the project artwork and uses Python's standard
library. Install Pillow **11.3.0** to package custom XMB images.

```sh
python3 -m venv .venv
. .venv/bin/activate
python3 -m pip install Pillow==11.3.0
```

Optional host conversion and tests also use NumPy. Install their pinned
dependencies with `python3 -m pip install -r requirements-portable.txt`;
see [requirements-portable.txt](../../requirements-portable.txt).

Set `PSPDEV` to the root of your installed PSP toolchain and put its tools
on `PATH` (substitute your installation path):

```sh
export PSPDEV=/path/to/pspdev
export PATH="$PSPDEV/bin:$PATH"
```

This must make `psp-config`, `psp-gcc`, `psp-nm`, `psp-prxgen` and
the other SDK tools available. Install and activate Emscripten 6.0.12 separately.
Ensure `python3 --version` reports at least 3.10 on that same `PATH`: Emscripten also starts Python subprocesses, so
invoking the first command through a newer Python alone is insufficient.
Toolchains are not part of this repository.

Run the commands below from the repository root. On systems where GNU Make is
named `make`, substitute it for `gmake`. Use fresh packaging and test output
directories.

## Build the PSP executable

Texture limits apply to individual images, not blindly to packed sheets.
Keep the original prepared resolution of font, UI, credits, cutscene-panel,
building and sign atlases, including their 512-pixel pages. Smaller packed
items must not lose detail merely because their shared page is large.
Standalone 512x128 graffiti images use a 256-pixel width cap while keeping
all 128 source rows and their original on-screen proportions. Resizing is
performed during preparation on the computer.
Movie and ending preflight, loading and external texture binding use the
same runtime dimensions from `graffiti_texture_size.h`: 128x128 for small
art and 256x128 for medium and large art. Large-art validation must therefore
accept the installed 65,536-byte ARGB4444 image.

```sh
gmake -C psp -j4
python3 tools/portable/source_check.py --out build/reviewed-source \
  --identity psp/src/portable_asset_identity.h
python3 tools/portable/audit_build.py --build psp \
  --nm psp-nm --out build/build-audit.json
python3 tools/portable/package.py starter --build psp \
  --native-identity tools/portable/native_replay_identity.json \
  --out build/release/JGR_PORTABLE
```

The build embeds `icon/ICON0.png` and `icon/PIC1.png` in `psp/EBOOT.PBP`.
The starter command copies that EBOOT to `build/release/JGR_PORTABLE/`.
The EBOOT includes the game, on-device installer, project helper modules,
conversion instructions and required runtime notices. No separate PRX files
or disc-extracted game assets belong in the public release folder.

The game Makefile includes `psp/src/runtime_optimizations.h` in ordinary and
profiling builds. It enables city mesh reduction, cached and partial clipping,
opaque material ordering and palette upload trimming alongside the existing
prop, visibility and rendering caches. These settings no longer require a
private `JGR_EXTRA_CFLAGS` command. Explicit `-DJGR_...=0` flags can still select
reference paths for testing. World rendering remains native 480x272; diagnostic
probes and detailed timing remain off by default. Startup records the effective
settings in `RENDER_OPTIMIZATIONS` in `data/log/jgr_log.txt`.

City loading also reverses converter subdivision for 2,398 source-verified
objects across the five city banks, plus nine Grind Square light strips.
This restores authored triangles without changing LOD selection, materials,
animation, graffiti offsets or the moving-camera guard clipper. Reconstruction
runs once during loading, reuses owned geometry storage (including fragmented
pages), and protects shared vertex/index ranges. Unexpected geometry is left
intact; each streamed object commits only after its whole result validates.
`NATIVE_STREAM` and `LIGHT_MESH` record completion at load time. Existing
prepared data works without conversion; Kogane's separate eight-triangle
water restoration remains enabled.

Pedestrian bank loading also repacks strip joins in memory, keeping each
visible triangle's order, winding and last vertex. Each material group retains
its original indices or uses a shorter strip/triangle list. The CPU and ME
renderers share the resulting immutable plans, with no per-frame repacking or
additional draw calls. Existing JPN1 files remain compatible; temporary
workspace allocation failure leaves the validated original geometry intact.

Independent source references and the sanitizer regression suite can be run
with locally extracted game data:

```sh
python3 decompile/tools/native_mesh_reference.py --source /path/to/extracted \
  --assets /path/to/data/assets --out build/native-reference
JGR_TEST_ASSETS=/path/to/data/assets JGR_NATIVE_REFERENCE=build/native-reference \
  python3 -m unittest psp.tests.test_native_mesh psp.tests.test_water_mesh
```

These check source positions, UVs and winding, intentional sign offsets,
unchanged neighboring geometry, allocation failures, both memory layouts,
and moving-camera clipping. Geometry totals include near/far alternatives;
they are not per-frame triangle counts or a substitute for hardware FPS tests.

### Game executable and temporary converter

Grind Square distant street details are simplified during preparation, with a four-unit endpoint error limit. The far elevator recipe uses `far-detail=1` (1.5 units). Small flat components, long supports, bone ownership, corner attributes and material order are retained; no connected component may disappear. Near meshes, collisions, animation tracks and the existing 250/500-unit selectors stay unchanged. The reducer runs only in the converter; prepared assets require no additional gameplay work. `test_far_detail.py` verifies the error bound and near/animation preservation.

The application packages the game in EBOOT's `DATA.PSP` section. When the prepared
asset receipt is missing or mismatched, an early startup hook verifies and
loads the bundled converter PRX before the game initializes its libc heap.
The converter starts a separate setup thread and returns from `module_start`
before setup loads helper modules. It checks or prepares the assets, stops its
workers and callbacks, and frees its heap. The game waits for completion, joins
the setup thread through `module_stop`, then unloads the module and continues its own
startup. There is no setup-to-game `LoadExec` handoff. A matching asset receipt
skips loading the converter entirely.

When setup replaces Sony's ME firmware, it passes a scalar ownership receipt
through the resident startup hook only after its helper has stopped and unloaded.
Gameplay consumes that receipt once when loading its own helper. This allows
ME audio and pose work after conversion without restoring Sony's suspend handler
against replaced firmware. A missing receipt or a still-live helper keeps the
existing CPU fallback.

Setup, game startup and resume share one clock policy. They request the ordinary
333/166 MHz CPU/bus defaults only for valid lower CPU readings with a bus at or
below 166 MHz. Reported CPU clocks at or above 333 MHz, higher bus clocks and
unknown readings are preserved. Setup and game logs record before/after values
and setter results only at these lifecycle points. These are Sony API reports,
not frequency measurements; firmware PLL overrides may still report 333 MHz.

The version 2 application bundle uses asset layout 2. Use the matching
`Prepare 1.0.2.html` for a fresh installation. Updating an existing installation
to shared character animations requires the new `chars_roster.bin` and its
matching manifest. Both the desktop and PSP converters build this archive from
`chars_compact.jgc` and `playerlight.bin`.

The roster stores one copy of each identical animation key sequence and bone
channel table. At level entry the game reads the ranges used by the selected
characters into their resident motion bank. The normal pose sampler reads those
arrays directly throughout gameplay.

The game's static storage remains resident while the converter runs.
`data/log/startup-module.log` records module results and free memory before
loading and after unloading. To check an already prepared installation,
remove only `data/cache/assets.checked`; setup will recheck its assets before
entering the game. A subsequent launch should skip the converter.

For development updates to a mounted PSP, finish the installation on the
computer. Use the matching packaged EBOOT and complete prepared asset folder:

Grind Square's main mission (`S6M01`) and its navigation graph (`set56_graph.bin`)
use the US `MISSIONDATA` and `MISSIONSET` images. The alternate `E_` mission
has an invalid agent-removal reference at the helicopter escalation; its graph
also differs in two connections and two bounds. Updates need the newly prepared
`missions.bin` and `set56_graph.bin` as well as the matching EBOOT and manifest.
The starting encounter remains two groups of three agents.

```sh
python3 tools/portable/deploy_prepared.py \
  --assets /path/to/prepared/data/assets \
  --eboot build/release/JGR_PORTABLE/EBOOT.PBP \
  --target "/Volumes/PSP/PSP/GAME/JGR_PORTABLE" \
  --backup build/psp-update-backup \
  --report build/psp-update.json
```

Choose a new backup directory for each update. A matching manifest and completion
record reuse the installed pack without opening its individual files. Otherwise
the tool checks assets in one pass on the computer and copies only missing or
different files. For a changed release, `--previous-catalog old-effective-catalog.json`
can reuse unchanged assets when that catalog's manifest and completion record
match the installed pack. Supply the previous catalog after selecting its native
profile; only changed/new assets are checked. A missing or mismatched record
falls back to full verification. Use `--verify-all` to explicitly check/repair a completed pack,
including externally changed or deleted assets. The tool also
extracts matching application helpers, assembles the startup table cache, and
publishes `assets.checked` last. Saves are not modified. Copying only EBOOT,
assets and the manifest without this completion record can make the PSP verify
the entire installation again. An interrupted update leaves the record absent;
rerun with a new backup directory after resolving the reported error. If a
`.desktop-tmp` file remains, remove only that named temporary before retrying.

Explicit verification uses one size/checksum pass. After conversion, both the
PSP and browser preparers reuse the installer's checksum and final-size checks
when committing completion, instead of scanning the files again. Normal boots
use the existing completion fast path without walking the asset directory.

Packaging requires a new destination and refuses to overwrite an existing one.
For another build, choose a fresh output path rather than an installed game
folder. It does not modify saves or prepared installations.

Use `gmake -C psp release` for a release build. This explicitly clears inherited
diagnostic, FPS, view-capture and extra probe flags and enables the complete
installer. The configuration stamp rebuilds objects after a profiling build.
Then run `audit_build.py --build psp --release --out /path/to/audit.json` (supply
`--nm /path/to/psp-nm` if the SDK is not on PATH). In addition to the ordinary
artifact checks, this rejects active capture flags and linked performance
collectors, including Grind/gang timing and the Triangle benchmark.

### Triangle view diagnostic

Build with `gmake -C psp -j8 view-diagnostic` using the same PSP SDK as the release.
The packaged game is `build/view-diagnostic/psp/EBOOT.PBP`. It uses the current
prepared assets. The build keeps its own objects, installer and artwork.

Press **Triangle** while playing a mission to capture the last rendered camera.
You can press it while skating. The report includes up to 30 ordinary frames
before the press so you can compare moving play with the initial fixed view.
The sweep holds steering and the mission countdown. Actors, traffic and audio
continue running during the rendering trials. Triangle stops the sweep, Start
returns to the mission's pause menu, and a sector or scene change ends the test.

Allow about 80–120 seconds at 30–20 FPS. The game tries 28 switches in both
orders and measures normal frames before and after each trial. The switches
cover city geometry and props, shadow casters and receiving passes, player and
NPC models, traffic, graffiti, effects, the HUD and the audio mixer. Three
additional comparisons within those 28 hold the main gameplay update, reduce
the world viewport and suppress the tested draws together.

Afterward, press **Square** to page forward or **Circle** to page back through
the pre-trigger sample and each switch on the PSP. Each complete run saves its frame counts,
timings and comparisons to `data/log/view_NNN.txt` inside the game folder.
Interrupted runs save the blocks collected so far and their completion status.
The summary credits a component with reaching 30 only when both passes improve
by at least 1.5 FPS over both adjacent normal blocks and each pass averages
at least 29 FPS with at least 15 of 16 frames presented in two refreshes.
Disabling a whole component measures its potential contribution in that view.

The default build also disables those diagnostics. Holding Select for three
seconds still toggles the optional FPS/status overlay; it is closed by default.
Normal release builds keep lightweight RAM-only crash context and startup/error
reporting. Allocator surveys and log flushing happen at safe points, not during
active play. Detailed per-frame timers, gang sampling, benchmark banners and
fixture-file triggers are disabled. Grind sign work counters compile out too;
ME scheduling, prepared caches and rendering optimizations remain enabled.
Incomplete converter recipes are rejected. Do not enable `JGR_TEST_FIXTURES`
in releases. A release build and its caches can be prepared/deployed locally;
these checks do not publish a release or approve distributing game assets.

The source check rejects changed reviewed inputs and unreviewed files that
could be added to Git, including already tracked files that are now ignored.
It verifies the generated identity against checksum metadata and keeps a fresh
source-only snapshot in `build/reviewed-source`; that destination must not
already exist.
Changes to the reviewed source need a corresponding source review before this
check will pass. Its generated receipts bind the checked files.

The compiled-data audit checks that external game-data storage is
zero-initialized and that compiler dependencies do not include excluded
original data. It also binds the audited game, installer and helpers to the
packaged executable. Run it after building and before changing the sources.

## Build the browser preparer

Build the PSP executable first: that generates the asset identity shared with
the browser converter. Then run:

```sh
python3 tools/portable/browser/build.py \
  --emcc /path/to/emsdk/upstream/emscripten/emcc.py \
  --source-url https://github.com/beckerd/psp_jgr_portable/archive/refs/tags/1.0.2.zip \
  --psp psp --out build/browser/preparer
cp build/browser/preparer/prepare.html \
  "build/release/JGR_PORTABLE/Prepare 1.0.2.html"
sed 's/@VERSION@/1.0.2/g' tools/portable/RELEASE_README.md \
  > build/release/JGR_PORTABLE/README.md
```

The game folder now contains `EBOOT.PBP`, `Prepare 1.0.2.html` and `README.md`.
Use [RELEASE_README.md](RELEASE_README.md) as the installation README for
every release, replacing `@VERSION@` with that release's version as shown
above. Add the complete `LICENSES.txt`, and ZIP only those four files.
Keep any checksum file outside the game ZIP.

Set `--source-url` to GitHub's automatic source download for the release tag
that contains the exact source used to build both converters. Do not upload a
duplicate source attachment. Use a fresh browser output directory for each
release. The preparer's **Licenses & source** disclosure links to that tag's
source and includes the full project and component notices without JavaScript.

Distribute the emitted HTML, not `tools/portable/browser/prepare.html`, which
is a source template. The HTML includes its worker and WebAssembly converter;
its user does not need Python, a compiler or a server.

For an offline distribution, omit `--source-url`. The build then emits a
local matching source ZIP with a checksum, which must stay beside the HTML.
The source snapshot excludes Git history, SDKs, compiled outputs and game data.
Source is not needed on the PSP.

The [project license](../../LICENSE) describes MIT coverage.
[Third-party notices](../../THIRD_PARTY_NOTICES.md#gpl-build-scope) describe the
GPL scope of both converters.

Keep the HTML and EBOOT from the same build together. The preparer checks the
selected executable's asset identity and instructions before conversion.
Browser compilation writes a `build.json` receipt recording the sources,
compiler and artifact hashes; a successful build alone is not a conversion
or gameplay test.

## What is generated

The source catalogs describe filenames, expected sizes and checksums. Recipes
retain source addresses, counts, individual resource selectors and conversion
schemas describing how to read the user's supported disc. Meshes, textures,
audio, captured routes and decoded asset lookup payloads are generated locally.
For example, `chars_spec.txt` uses `texbinding=` to read texture mappings
from source data, or scalar `tex=` selectors, rather than decoded map arrays.

The default `native-v1` profile generates routes using the native player,
collision and animation implementations. Its identity also fingerprints the
generator source. A change to that source requires reviewed output validation;
do not bypass a stale fingerprint by replacing expected hashes without testing.

The build generates `psp/src/portable_asset_identity.h`, `install.recipe`
and crash/build identifiers from source and metadata. These are build outputs.
Runtime loaders leave game-data storage empty until they read the user's
prepared files.

Indexed texture preparation preserves all distinct RGBA colours when the resized
image fits the 256-entry palette. Larger images use a full-precision weighted
palette instead of coarse colour buckets. Transparent and opaque endpoints and
the renderer's alpha-test boundary remain separate. The CPU and setup ME worker
share this deterministic encoder; conversion adds no per-frame work. Texture
resolutions and authored mipmap selection are unchanged. Regenerate prepared
assets with the matching preparer to receive the corrected palettes.

Grind Square uses JGM3 prepared city mip chains. Source matching includes
transparent textures and 32-pixel bases; each matched original chain ends at
8 pixels. The other cities retain JGM2. The eight-byte texture plan remains
palette size, storage format (0=T8, 1=T4, 2=RGBA8888), lower-level count and
original base FNV. A JGM3 record uses its first offset/size for a complete
prepared palette, base and lower images; its second offset/size is zero.
Images are swizzled with at least one 16-byte-wide, eight-row hardware block.
This also pads the 8-pixel T8 level to a 16-pixel buffer stride.

Preparation preserves every decoded base colour and every original mip alpha
value. Spare palette entries represent authored lower colours; a chain falls
back to RGBA8888 if any level exceeds the existing RGB error ceiling or cannot
retain exact alpha. No missing source chains are synthesized. Runtime copies
prepared chains into the existing VRAM/RAM allocation policy and binds their
actual level count; it does no mip generation, palette search or extra drawing.

Offline normal-based lighting is restricted to character bodies and facial
variants. City meshes, static props, traffic and effects retain the original
material/vertex colours without an additional lighting bake. Existing authored
runtime lighting is preserved. Texture conversion, alpha, mipmaps and original
vertex colours remain independent of this preparation-only policy.

The installed layout separates game files from saves. The `data/` paths
below are inside the game folder; the save directory is outside it.

| Directory | Contents |
| --- | --- |
| `data/assets/` | Prepared game assets |
| `ms0:/PSP/SAVEDATA/JGR_PORTABLE/` | Player saves and backups on the Memory Stick |
| `data/cache/` | Installation marker, bundled modules and startup cache |
| `data/setup/` | Optional locally prepared startup/setup artwork |
| `data/log/` | Setup and runtime reports |

A launch from internal storage uses `ef0:/PSP/SAVEDATA/JGR_PORTABLE/` instead.
The save files are `jgr_story.sav` and its `.bak` recovery copy; a `.tmp`
file is used while writing. Back up the save directory on the same storage
device as the game. Host and browser conversion tools do not create or manage
save directories.

The optional `data/setup/startup-warning.jbg` comes from the user's disc. It
preserves the original 4:3 image, centered at 360×270 on a black 480×272 screen.
Missing or invalid artwork does not prevent launch. It is not embedded in the
executable, HTML or source repository. ICON0 and PIC1 are XMB artwork created
by the maintainer for this project. The PSP build embeds both images from `icon/`.
The browser can derive the setup background from the packaged PIC1 image;
the original startup warning still comes from the user's disc.

Later launches trust a matching completed-installation marker and do not scan
the entire asset pack or reopen the disc. An explicit repair invalidates the
marker before changing installed assets.

## Tests

Install the optional Python requirements before tests that use Pillow or NumPy.
These focused checks use synthetic inputs and do not need a game image:

```sh
python3 -m unittest discover -s tools/portable -p 'test_bundle.py'
python3 -m unittest discover -s tools/portable -p 'test_package.py'
python3 -m unittest discover -s tools/portable -p 'test_startup_warning.py'
python3 -m unittest discover -s tools/portable/browser/tests -p 'test_*.py'
```

For the complete host regression suites, use the Python environment containing
the pinned requirements and a host C compiler:

```sh
python3 -m unittest discover -s tools/portable -p '*test*.py'
python3 -m unittest discover -s tools/portable/tests -p 'test_*.py'
python3 -m unittest discover -s psp/tests -p 'test_*.py'
python3 -m unittest discover -s tools/portable/browser/tests -p 'test_*.py'
```

The first pattern includes both `test_*.py` and `*_test.py`. Set `PSP_CC` to
your `psp-gcc` path to include optional cross-compiler checks. Tests requiring
original disc data skip unless their fixture variables are supplied. For
prepared-asset loader checks and enemy-audio CPU/ME lifetime coverage, set
`JGR_TEST_ASSETS` to an existing installation's `data/assets` directory. These
tests read its files; they do not modify the installation. The asynchronous
radio tests use synthetic ADX data and need no game assets. Host ME transport
tests execute the production mixer with controlled reply timing; they do not
validate physical Media Engine execution or performance.

The browser filesystem tests use an isolated Chrome profile and temporary
browser storage:

```sh
node tools/portable/browser/test_filesystem.mjs \
  --chrome /path/to/chrome --out build/browser/filesystem-test
```

See the [browser guide](browser/README.md#validation) for full conversion
comparison using an explicitly supplied disc and expected installation.
Before releasing converter changes, compare every generated asset, exercise
the external-folder browser flow, and test startup and gameplay on the PSP.
Emulator timing is not a measurement of physical PSP performance.

## Contributor boundaries

Keep disc images, extracted or prepared assets, captures, saves and build outputs
outside source control. Use ignored `build/` or `private/` directories for
local work. The ignore rules reduce accidental additions; they do not replace
review of the files being committed or packaged.

Preserve notices in individual files and follow the component requirements in
[THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md).


Grind Square owns optional CPU preparation caches (about 47 KiB total) for its signs and lifts. Exact model, root, animation frame, explicit-pose revision and camera-plane values control reuse; sampled poses and guard classifications are shared between opaque/alpha passes. Distant lift poses are deferred until a visible draw needs them, while nearby collision and the source lift state/sound clock keep their original update rate. Light strips share material state and clip planes across their ordered UV draws; all UV clocks keep the source cadence. `test_render_batching.py` verifies preparation reuse and light-strip batching against the uncached triangle/state stream.

Static city collision rays can reject consecutive groups of four triangles using
optional bounds prepared at load time. The allocation is capped at 24 KiB per
loaded collision source; unsupported sizes or allocation failure use the original
traversal. Source order, aliases, nearest-hit results, filtered callbacks and
moving surfaces retain their original behavior. Body and sphere queries keep
their original collision path. `test_collision_subpatch.py` compares the paths
on prepared city assets, including world replacement and allocation failure.

Body collision queries compute their outward-rounded box midpoint and half-size
once per query, then reuse them for the infinite-edge tests. The original edge
rules, floating-point operation order and ordered contacts are retained. This
uses query-local stack storage only; `test_collision_body_bounds.py` compares
the previous broadphase and full contacts across prepared city banks.

Grind component diagnostic: build with `FPS_LOGGING=1 JGR_EXTRA_CFLAGS='-DJGR_SAVINGS_PROBE=1 -DJGR_GRIND_PROBE=1'` and `DIAGNOSTICS=0`. In Grind Square gameplay, stand still on stationary ground, let the camera settle, then press Triangle. The 57 blocks take roughly two minutes, alternating normal rendering with one changed component, then repeating in reverse. Triangle cancels; movement, camera/zone changes, gameplay interruptions or ME/audio health changes invalidate the capture. Normal rendering returns immediately, and the result is saved as `data/log/savings_NNN.txt` after measurement. Repeat at several slow views; avoid standing on the elevator. No SELECT overlay or fixture files are needed.

The fourteen tests hide signs, hold skeletal sign poses, hide lifts, light strips, traffic, city drawing, shadows, actors, pedestrians, sky, world arrows, wall graffiti, effects and pickups. Sign/light UV clocks, lift collision, traffic logic, city occlusion preparation and sky preparation remain active. Actor removal also omits actor shadows. These are individual visual-cost ceilings, not additive optimization promises. Detailed city timers stay off; the capture records coarse phases, geometry counts, simulation ticks, sampled material timing counts and observer cost. Analyze a complete capture with `python3 tools/analyze_savings_probe.py CAPTURE --json REPORT.json`; inspect both repeats, baseline drift, CPU fallbacks, presentation time and player milliseconds per tick before selecting an optimization. The default build compiles out all probe storage and policies.

For a shorter Grind Square test, enable `JGR_GRIND_FOCUS=1` and
`JGR_GRIND_LOD_TRIALS=1` alongside the Grind component flags above. Press
Triangle once in a slow view and keep the camera still until the result is
saved. The 25 blocks compare earlier sign and building model switches,
individually and together, and a one-level bias toward smaller city texture
mips. Two further trials briefly hide signs or far city geometry to measure
their total cost. The resolution stays at 480×272. The result screen shows
normal and test FPS for the combined model changes and the texture change.
The file also records each repeat and its adjacent normal samples.

### Prepared Grind Square signs

The sign bank retains its original prepared atlas resolution, including ten
512-square pages containing multiple smaller graphics. Do not downsample
these sheets to enforce a cap intended for individual images.

Prepare the optional runtime cache on the computer after preparing the normal assets:

```sh
python3 tools/portable/prepare_grind_signs.py --assets /path/to/data/assets --out /path/to/grind_signs.gsp
```

The host C preparer first checks the original cache against every source animation frame, both LODs, clipped views, triangle order, UV changes and shared material state. A computer-only pass then removes redundant planar tessellation in distant signs and combines compatible opaque materials. Near models, textures, prepared colors and animation updates remain unchanged; transparent material order is preserved. Planar cleanup retains the geometric boundary and limits UV differences to one source texel. A `.report.json` beside the cache records each placement/LOD's triangles and draws. Preparation requires a C compiler and the repository's host renderer fixtures.

Pass `--grind-signs-cache /path/to/grind_signs.gsp` to `deploy_prepared.py`. Deployment validates and copies the cache alongside EBOOT, before publishing the completion receipt; existing saves remain untouched. Keep this file in `data/cache/grind_signs.gsp`, beside `data/assets`.

The cache retains world-space geometry for fixed sign pieces, fixed colors, prepared draw ranges and bounds covering every animation frame. The original sector lifecycle, object-circle gates and view bounds decide which signs draw. The experimental per-sign/per-panel city-occlusion work was removed after hardware regression; early ME scheduling again precedes city preparation. UV clocks and sector entry/reset behavior retain the source cadence. Both LODs remain available, the transparent pass retains its authored material order, and geometry is never duplicated into additional passes.

The optional far-assets pass targets sign classes 16, 20, 21, 23, 24 and 27. Decorative trim uses a prepared visible pose at the existing far LOD; lettering, ticker motion, sector resets and shared UV clocks remain live. Small complete draw regions share lossless indexed pages, without downsampling or splitting a draw across pages. Nearby packets and original sheets remain intact. GSP3 appends validated texture pages; GSP2 stays supported.

The far-sign preparer packs compatible adjacent material runs together, allowing
an image to appear on multiple pages when that removes a texture switch. It
merges only consecutive compatible draws and retains triangle order, including
transparent geometry. Palette encoding is lossless. Merged bounds can admit a
few additional offscreen triangles; camera sweeps check the net submission work
alongside animation, clipping and texture sampling.

To create that pass, first export representative far poses using the existing host animation check, then prepare the cache (NumPy and Pillow are computer-side dependencies):

```sh
JGR_TEST_ASSETS=/path/to/data/assets JGR_TEST_GRIND_GSP=/path/to/base.gsp \
JGR_GSP_FAR_POSES=/path/to/far-poses.bin python3 -m unittest \
psp.tests.test_render_batching.RenderBatchingTests.test_optimized_grind_sign_cache_all_motion_bounds
python3 tools/portable/prepare_grind_far_signs.py --assets /path/to/data/assets \
  --cache /path/to/base.gsp --poses /path/to/far-poses.bin --out /path/to/grind_signs.gsp
python3 tools/portable/prepare_grind_far_city.py --assets /path/to/data/assets --out /path/to/grind_city
```

The city pass combines covered window and wall layers within each authored far
record. It bakes broad paint colours and lighting into the vertices of distant
buildings and groups opaque surfaces that use the same raster state within one
object. It removes duplicate faces and redundant subdivisions on planar walls.
Openings and roof edges constrain simplification. Uncovered glass keeps its
ordered transparent draw. The towers, purple window facade, and green shopfront
keep patterned textures at a distance.

The desktop converter can use up to 353,792 bytes of facade textures to prepare
colours. The PSP loads only the composite pages still sampled by the final
meshes. The default build uses one 128-pixel page and its mips through 8 pixels,
totalling 22,912 bytes. The generated `texture-usage.inc` contains the new
residency binding for `stage_grind_facade_residency.inc`. Keep the entries for
older caches. Verify the 40 banner ranges and aliases before registering the
visibility key in `stage_sign_offset_data.inc`.

Deploy with `--grind-city-cache /path/to/grind_city` as well as `--grind-signs-cache`. The computer verifies and installs the four city files, then publishes a small receipt bound to the original asset catalog. The game reads their headers at level load and uses the existing city loaders; no preparation or new per-frame culling runs on PSP. Missing or mismatched packages use the original city. These are optional private prepared caches, separate from the original asset pack. Work-count and image comparisons do not establish a hardware FPS gain.

Grind city rendering also joins adjacent visible near or far packets with the
same material. Transparent packets retain their exact triangle order and
depth-write/decal state; clipping, instances and near/far boundaries split runs.
The existing command arena retains joined indices until its GE fence, with the
ordinary draw path used when capacity is exhausted. `test_far_city.py` checks
the ordered triangle/state stream and cache-pressure behavior. The private
`JGR_CITY_ORDERED_BATCH=0` override retains the preceding opaque-far-only policy
for comparison builds.

The focused Grind diagnostic includes an isolated `hide_shadows` step in place of the former far-city batching comparison. The saved capture names identify each mode; normal gameplay uses the optimized shadow path. Emulator comparisons validate rendering, while physical PSP captures remain necessary for timing claims.

All 16 gameplay skaters use 12 animated shadow pieces, including when they appear as rivals. Each keeps the original six leg and skate meshes. The loader combines them with upper-body shapes from the installed shadow banks. Combo retains two separate upper-left-arm pieces to accommodate his different right-arm geometry. See `level_shadows.txt` for the grouping, clipping and validation.

The PSP checks the cache's version, content checksum, source geometry, placement transforms and lighting once on load. A missing, incompatible or unallocatable cache uses the ordinary renderer. It never generates this cache on the PSP. The prepared image replaces the original full vertex allocation and avoids the generic sign instance/bone-bounds caches. The existing two-job ME pool can prepare the largest visible animated pieces early; a late job uses the current CPU pose without waiting. GE buffers remain resident, and animated updates occur after the previous frame's GE fence.

The optional Grind hotspot build adds `-DJGR_GRIND_HOTSPOTS=1` to the existing `JGR_SAVINGS_PROBE`, `JGR_GRIND_PROBE`, and `JGR_GRIND_FOCUS` flags. Triangle starts the same approximately two-minute, baseline-bracketed test, now removing six sign classes (24, 27, 23, 16, 20, 21) and six far-city material groups separately. The log uses `profile=grind_hotspots`; `tools/analyze_savings_probe.py` accepts it. Sign trials skip preparation and drawing for that class while retaining sector state and shared UV clocks. City trials retain visibility preparation and near geometry. The removal results are diagnostic upper bounds, not final visuals or additive savings.

During ordinary Grind gameplay, the focus build also samples one rendered frame in eight inside `gang_tick`. `GRIND_GANG` records total, navigation, floor, obstacle and contact times; `GRIND_GANG_TYPE` attributes totals to controller kind/mode. Child scopes are subsets of the total and can overlap each other. Families beyond seven distinct kinds/modes share an explicitly labelled overflow bucket. Samples follow the submitted frame and are included in the retained slow windows. Timer work runs only in sampled gang scopes; RAM is bounded to 8 KiB including existing focus windows, and logging occurs at the existing pause/exit flush points. These samples identify pursuit cost on hardware; an idle emulator camera replay is not an equivalent pursuit.
