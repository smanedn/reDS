# reDS — A Remastered Nintendo DS Experience

**reDS** is a native C++20 / OpenGL 4.3 Core Nintendo DS emulator built directly on top of the **melonDS 1.1** core with 100% bidirectional `.mln` save-state and `.sav` compatibility, a modern 11-tab Light/Dark Glass Control Center UI, and a real-time 3D remastering pipeline.

## Key Features

- **100% melonDS 1.1 Core & Save-State Compatibility**:
  - Load and save `.mln` (`v13.0`) and `.sav` battery files interchangeably with upstream melonDS 1.1, plus one-click `.sav` / DeSmuME `.dsv` battery save import.
  - Visual savestate bookmarks (`States` tab), Quick Slots (`F5`–`F10`), and automatic Resume-on-Exit with thumbnail capture.
- **True 16:9 Widescreen 3D, Scene Joiner & Flexible Display Layouts**:
  - Perspective projection matrix expansion paired with DS `BoxTest` frustum-culling expansion so off-screen terrain and objects render across widescreen edges while 2D HUD overlays stay centered and unstretched.
  - **Profile Scene Joiner**: stitches top + bottom screens seamlessly into one panoramic widescreen 16:9 scene with configurable seam gap, weights, and feather blending.
  - Hardware BG0 3D compositing guard (eliminates stale 3D geometry bleeding onto pure 2D menus/cutscenes) and dual-screen 3D alternating-engine handling (eliminates 30 Hz strobe on dual-3D screens).
  - 5 Layouts (`F3`): *Widescreen + Floating Rounded PiP*, *Unified Dual-Screen*, *Dual Side-by-Side*, *Dual Stacked*, and *Hybrid Large + Sidebar*.
  - Interactive PiP drag-to-move (`Alt + Left Drag`) and minimap crop controls.
- **Real-Time 3D Remastering & Lighting Pipeline (OpenGL 4.3 Core)**:
  - **Ambient Occlusion**: Scale-invariant `Off | SSAO | MXAO` multi-scale horizon occlusion with depth-aware bilateral blur, configurable *Occlusion distance*, and purely topological **Per-Vertex AO**.
  - **Smoothed Models**: Watertight, crease-aware vertex welding (preserving explicit DS vertex normals) + GPU **Phong / PN-Triangles Tessellation Shaders** (2x–16x subdivision) with scale-invariant displacement clamping.
  - **Billboard Models**: Automatic alpha-cutout foliage detection replacing 2D bush/grass/tree billboards with volumetric 3D meshes (with per-texture override rules).
  - **Sun Shadows**: Real-time **4096×4096** world-texel-snapped directional shadow mapping (power-of-two frustum quantization + sticky world rotation) with deterministic 16-tap hardware bilinear PCF, texel-scaled normal-offset bias, and automatic base-game baked blob-shadow suppression.
  - **Hardware-Accurate W-Buffer Depth**: Linear W-buffer depth precision across opaque and forward translucent passes (eliminates Z-fighting on overlapping DS models such as Pokémon Platinum's Giratina intro).
  - **Forward Translucent Pass**: Separate post-lighting translucent pass sharing the opaque G-Buffer depth with DS polygon-ID stencil guards, `GL_EQUAL` decal support, and zero MXAO/G-Buffer corruption.
  - **60 FPS 3D Interpolation & Object Tracking**: Vertex-coherent 30/20 Hz → 60 Hz 3D interpolation (zero torn/spiked polygons) with isolated rigid-object fallback (`ObjectTracker`).
  - **Texture Upscaling & Shading**: Bit-exact integer DS `TexcoordWrap` + `texelFetch` (zero tiled seams), `Nearest / Bilinear / xBRZ-Edge / Lanczos` filtering, DS `ToonTable` & Highlight shading, Rim Light, Bloom, Color Grading, 1x–8x internal resolution, and 8x Anisotropic Filtering.
- **Crackle-Free Audio (DRC)**:
  - 16,384-frame stereo ring buffer with cold-start priming, fade-in, and Dynamic Rate Control (DRC) linear fractional resampling locked to the DS's native 59.826 Hz timing.
- **11-Tab Control Center UI**:
  - `Games`, `States`, `Clips`, `Display`, `Graphics`, `Sound`, `Controls`, `Cheats`, `Packs`, `Assets`, and `System`.
- **Per-Game Remaster Packs (`Packs`) & Live Asset Inspector (`Assets`)**:
  - Ships with 7 built-in starter packs (`AZE` Zelda: Phantom Hourglass, `ADM` Animal Crossing: Wild World, `AMC` Mario Kart DS, `ASM` Super Mario 64 DS, `IPK`/`IPG` Pokémon HeartGold/SoulSilver, `CPU` Pokémon Platinum).
  - Live VRAM texture browser (XXHash64), one-click PNG texture & `.obj` mesh dumping, and hot-swap HD texture (`.png`/`.jpg`) + custom 3D model (`.obj`/`.glb`/`.gltf`) replacement.
- **3D Replay Studio, Free Camera & MP4 Export (`Clips`)**:
  - Deterministic input+state clip recording, timeline scrubber, single-frame stepping (`.`), **Free Camera**, Catmull-Rom **Camera Keyframes**, and direct MP4 export via `ffmpeg`.

## Build Prerequisites (Windows x64)

- Visual Studio 2022 (or Build Tools 2022) with **Desktop development with C++** (MSVC v143, Windows 10/11 SDK)
- CMake 3.20+ & Ninja (bundled automatically with Visual Studio C++ CMake tools)
- OpenGL 4.3+ capable GPU
- *(Optional)* `ffmpeg` in `PATH` for MP4 video export from the Replay Studio

## Building

All required C/C++ dependencies are vendored under `third_party/` — no package manager or extra downloads needed:

```powershell
git clone https://github.com/smanedn/reDS.git
cd reDS
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Outputs a single self-contained executable at `build\reDS.exe` (with `build\packs\` copied alongside it). Pass `-Clean` for a fresh rebuild.

## Packaging a Release

To build a clean Windows x64 distribution archive under `release\reDS-v0.2.0-win64.zip` (containing only `reDS.exe`, `packs\`, `README.md`, `LICENSE`, and `THIRD_PARTY_NOTICES.md`):

```powershell
powershell -ExecutionPolicy Bypass -File .\package_release.ps1
```

Pass `-Version "0.2.0"` to customize the version suffix or `-SkipBuild` to package the existing `build\reDS.exe`.

## Verification Self-Test

```powershell
.\build\reDS.exe --self-test selftest_out
```

Compiles and runs all OpenGL 4.3 shaders, verifies melonDS 1.1 `Savestate v13.0` round-trip serialization, validates Remaster Pack loading, and outputs before/after 3D remaster and UI PNG snapshots.

## Controls & Shortcuts

| Shortcut | Action |
|---|---|
| `Tab` / `Esc` | Toggle Control Center menu (11 tabs) |
| `F1` | Toggle Live Lighting Drawer beside the live game |
| `F2` | Toggle Free Camera (`Right-Drag` orbit, `WASD` + `Q/E` fly, `Wheel` zoom) |
| `F3` | Cycle Display Layout |
| `P` | Pause / Resume (Lighting & Free Camera update live while paused) |
| `M` | Toggle Mute / Unmute audio (or pass `--muted` on CLI) |
| `.` | Step one frame while paused or in Replay Studio |
| `F5`–`F10` | Load Quick Slot 1–6 |
| `Shift + F5`–`F10` | Save Quick Slot 1–6 |
| `Alt + Drag` on PiP | Reposition floating subscreen / minimap overlay |
| `` ` `` (Backtick) | Hold to Fast-Forward |
| Drag & Drop `.nds` / `.mln` | Load ROM or melonDS save state immediately |

## License & Credits

- Licensed under the **GNU General Public License v3.0** — see [LICENSE](LICENSE).
- Powered by the [melonDS](https://melonds.kuribo64.net/) 1.1 emulation core. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for all vendored libraries and licenses.
- Nintendo DS ROM files are **not** included and must be dumped legally from cartridges you own.
