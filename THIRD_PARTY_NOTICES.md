# Third-Party Notices & Vendored Dependencies

**reDS** vendors a trimmed subset of its C/C++ dependencies under `third_party/` so the repository builds cleanly offline with a single command (`.\build.ps1`). Each library retains its original license file inside its `third_party/<name>/` directory.

| Library | Upstream Repository | Version / Commit | License | Notes |
|---|---|---|---|---|
| **melonDS** | https://github.com/melonDS-emu/melonDS | `1.1` (`b86390e`) | GNU GPL v3.0 | Patched minimally for MSVC C++20 builds and read-only `melonDS::ReDSHook` geometry/BoxTest callbacks in `GPU3D.cpp` (`DoSavestate` is untouched for 100% binary `.mln` v13.0 compatibility). |
| **SDL2** | https://github.com/libsdl-org/SDL | `release-2.30.11` (`fa24d86`) | zlib License | Trimmed tests & non-desktop platform wrappers; built statically. |
| **Dear ImGui** | https://github.com/ocornut/imgui | `v1.91.8` (`dbb5eea`) | MIT License | Core + SDL2 & OpenGL3 backends. |
| **GLM** | https://github.com/g-truc/glm | `1.0.1` (`0af55cc`) | Happy Bunny / MIT License | Header-only math library (`glm/`). |
| **nlohmann/json** | https://github.com/nlohmann/json | `v3.11.3` (`9cca280`) | MIT License | Single-header `json.hpp`. |
| **stb** | https://github.com/nothings/stb | `2186693` | MIT / Public Domain | `stb_image.h` & `stb_image_write.h`. |
| **TinyGLTF** | https://github.com/syoyo/tinygltf | `7c6d603` | MIT License | Single-header `tiny_gltf.h` for `.glb`/`.gltf` model overrides. |
| **dirent (Win32)** | https://github.com/tronkko/dirent | `31db647` | MIT License | POSIX `dirent.h` compatibility layer for melonDS on MSVC. |
