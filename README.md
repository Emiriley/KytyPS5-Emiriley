# KytyPS5 — Emiriley

**Emiriley** is a build of the [KytyPS5](https://github.com/KytyPS5/KytyPS5) PS5 emulator tuned for
one game: **SILENT HILL: The Short Message (PPSA10112)**. It aims at a steady frame rate (60 FPS in the
busiest views) on a desktop PC, with every uncertain change behind a launcher checkbox.

Builds show `Fork build KytyPS5-Emiriley <version> <commit>` in the window title, the log and crash
reports. For everything about the emulator itself (features, system requirements, usage), read the
[KytyPS5 README](https://github.com/KytyPS5/KytyPS5#readme).

> [!IMPORTANT]
> Emiriley and KytyPS5 are not affiliated with Sony Interactive Entertainment, PlayStation or
> Konami. The project does not distribute games or copyrighted system software. Use only game
> files that you have obtained legally.

<p align="center">
  <img src="docs/images/silent-hill-1-face.webp" alt="SILENT HILL: The Short Message on Emiriley, 60 FPS" width="100%">
</p>
<p align="center">
  <img src="docs/images/silent-hill-2-room.webp" alt="Apartment with the performance panel" width="32%">
  <img src="docs/images/silent-hill-3-anita.webp" alt="Cutscene at 58 FPS" width="32%">
  <img src="docs/images/silent-hill-4-notes.webp" alt="Sticky notes corridor at 60 FPS" width="32%">
</p>

## Install

1. Download `Emiriley-<version>-Windows-x64.zip` from the Releases page and extract it to a folder
   you can write to (not `Program Files`).
2. Run `kyty_launcher.exe`, add the folder that holds your game, select SILENT HILL: The Short
   Message and press Run.
3. The first start compiles the game's shaders and pipelines from the catalog that ships in
   `assets/pipelines`; later starts reuse the cache in `_PipelineCache`.

Release builds check this repository's releases at startup and offer a newer one ("Check for
updates" in the launcher); your settings, saves and caches are kept.

## Status

SILENT HILL: The Short Message runs at 40–50 FPS in most places, and many areas reach 60 FPS, with almost no drops below 30 FPS (1280x720, RTX 3090, Ryzen 7 5700X). It also runs very well at
3840x2160 (4K) on the same RTX 3090.

## Emiriley options

In the launcher's configuration (all on by default except where noted):

| Option | What it does |
| --- | --- |
| Keep textures in GPU memory | Textures stay in video memory instead of being evicted and uploaded again. |
| Reserve PS5 memory on demand | Commits the game's memory when it maps it, not ~12 GB at start (Windows). |
| Fewer render target barriers | No barrier when a render target goes back to an access it covers (experimental). |
| Batch GPU submits | Holds finished command lists briefly so the GPU gets fewer, larger submits (experimental). |
| Faster mip statistics | The emulated GET_LOD_STATS counters use far fewer atomics; same results for the game. |
| Skip mip statistics | Off by default. No mip statistics at all (experimental; texture streaming may suffer). |
| Lock at 30 FPS | Off by default. Each frame stays on screen for at least two vblanks. |
| Background pipeline compilation | New pipelines compile on other threads; their draws wait a moment instead of stopping the game. |
| Record the pipeline catalog | Off by default. Records the shaders and pipelines of a session in `_PipelineCache`, which later sessions compile while the game loads. |

In the main window:

- **Emiriley game profiles** applies the settings tuned for SILENT HILL: The Short Message (tiled and
  storage image readback off) and offers the recommended settings once before launch.
- **Emiriley diagnostics** writes the GPU time per shader, frame pacing and counters to the session
  log every 5 seconds (some GPU overhead).

## Requirements

- A Vulkan 1.3 GPU with mesh shaders (tested on an RTX 3090).
- Windows needs about 20 GB of commit memory (RAM plus paging file) for a PS5 game. With 32 GB of
  RAM, set the paging file to a custom size with an initial 16384 MB; otherwise the game may close
  by itself. The launcher warns before launch when less is available.

## Building

The same as KytyPS5 (CMake, clang-cl, Qt 6 for the launcher). Emiriley builds use
`-DKYTY_BUILD_ORIGIN=Fork -DKYTY_BUILD_REPOSITORY=<owner>/<repository> -DKYTY_EMIRILEY_VERSION=<version>`
(and `-DKYTY_RELEASE_TAG=Emiriley-<version>` for a release, which turns the updater on), and
`-DKYTY_PGO=ON` (or `-DKYTY_PGO_USE=<profile>`) to optimize with the Silent Hill PGO profile
`pgo/emiriley-sh.profdata`.

## License and credits

Emiriley is made by [Emiriley](https://github.com/Emiriley) with Claude (Anthropic).

Emiriley is free software under the GNU General Public License v2 (see [LICENSE](LICENSE)), like
KytyPS5. It is built on the work of the KytyPS5 developers and contributors; third-party components
keep their own licenses (see `3rdparty` and the `licenses` folder of a build).
