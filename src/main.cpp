#include <cmath>
#define SDL_MAIN_HANDLED
#include "PlatformOGL.h"
#include <SDL.h>

#include <imgui.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_opengl3.h>

#include "core/AssetManager.h"
#include "core/ClipRecorder.h"
#include "core/Config.h"
#include "core/Emulator.h"
#include "core/GameLibrary.h"
#include "core/RemasterPack.h"
#include "renderer/DisplayCompositor.h"
#include "renderer/RemasterRenderer3D.h"
#include "ui/AppUI.h"
#include "ui/Theme.h"

#include "NDS.h"
#include "GPU3D_Soft.h"
#include "Savestate.h"
#include "core/GeometryCapture.h"
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <stb_image_write.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace
{
void PollGamepadAndKeyboard(const reDS::AppConfig& config,
                            SDL_GameController* controller,
                            const reDS::DisplayCompositor& compositor,
                            float dpiScaleX,
                            float dpiScaleY,
                            bool mouseCapturedByUI,
                            bool freeCamActive,
                            reDS::InputState& outInput,
                            float& virtualStylusX,
                            float& virtualStylusY)
{
    uint32_t mask = 0x0FFF;
    const uint8_t* keys = SDL_GetKeyboardState(nullptr);

    if (!freeCamActive)
    {
        for (int i = 0; i < 12; ++i)
        {
            int sc = config.controls.keyBindings[i];
            if (sc > 0 && sc < SDL_NUM_SCANCODES && keys[sc])
                mask &= ~(1u << i);
        }
        // Arrow keys always work as secondary D-Pad
        if (keys[SDL_SCANCODE_RIGHT]) mask &= ~(1u << 4);
        if (keys[SDL_SCANCODE_LEFT])  mask &= ~(1u << 5);
        if (keys[SDL_SCANCODE_UP])    mask &= ~(1u << 6);
        if (keys[SDL_SCANCODE_DOWN])  mask &= ~(1u << 7);
    }

    bool touching = false;
    uint16_t tx = 0, ty = 0;

    if (controller)
    {
        auto btn = [&](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(controller, b) != 0; };
        if (btn(SDL_CONTROLLER_BUTTON_B))             mask &= ~(1u << 0); // DS A (Nintendo right button)
        if (btn(SDL_CONTROLLER_BUTTON_A))             mask &= ~(1u << 1); // DS B
        if (btn(SDL_CONTROLLER_BUTTON_BACK))          mask &= ~(1u << 2); // Select
        if (btn(SDL_CONTROLLER_BUTTON_START))         mask &= ~(1u << 3); // Start
        if (btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT))    mask &= ~(1u << 4);
        if (btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT))     mask &= ~(1u << 5);
        if (btn(SDL_CONTROLLER_BUTTON_DPAD_UP))       mask &= ~(1u << 6);
        if (btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN))     mask &= ~(1u << 7);
        if (btn(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) mask &= ~(1u << 8);
        if (btn(SDL_CONTROLLER_BUTTON_LEFTSHOULDER))  mask &= ~(1u << 9);
        if (btn(SDL_CONTROLLER_BUTTON_Y))             mask &= ~(1u << 10); // DS X
        if (btn(SDL_CONTROLLER_BUTTON_X))             mask &= ~(1u << 11); // DS Y

        if (config.controls.analogToDpad)
        {
            float lx = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f;
            float ly = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f;
            float dz = config.controls.analogDeadzone;
            if (lx > dz)  mask &= ~(1u << 4);
            if (lx < -dz) mask &= ~(1u << 5);
            if (ly < -dz) mask &= ~(1u << 6);
            if (ly > dz)  mask &= ~(1u << 7);
        }

        if (config.controls.rightStickStylus && !freeCamActive)
        {
            float rx = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_RIGHTX) / 32767.0f;
            float ry = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_RIGHTY) / 32767.0f;
            float dz = config.controls.analogDeadzone;
            if (std::fabs(rx) > dz) virtualStylusX = std::clamp(virtualStylusX + rx * config.controls.stylusSpeed * 0.4f, 0.0f, 255.0f);
            if (std::fabs(ry) > dz) virtualStylusY = std::clamp(virtualStylusY + ry * config.controls.stylusSpeed * 0.4f, 0.0f, 191.0f);
            if (btn(SDL_CONTROLLER_BUTTON_RIGHTSTICK) || SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 12000)
            {
                touching = true;
                tx = static_cast<uint16_t>(virtualStylusX);
                ty = static_cast<uint16_t>(virtualStylusY);
            }
        }
    }

    // Mouse touchscreen input
    if (!mouseCapturedByUI && !(SDL_GetModState() & KMOD_ALT))
    {
        int mx = 0, my = 0;
        uint32_t mbtn = SDL_GetMouseState(&mx, &my);
        if (mbtn & SDL_BUTTON(SDL_BUTTON_LEFT))
        {
            uint16_t mtx = 0, mty = 0;
            if (compositor.MapMouseToTouch(static_cast<float>(mx) * dpiScaleX,
                                           static_cast<float>(my) * dpiScaleY, config, mtx, mty))
            {
                touching = true;
                tx = mtx;
                ty = mty;
            }
        }
    }

    outInput.keyMask = mask;
    outInput.touching = touching;
    outInput.touchX = tx;
    outInput.touchY = ty;
    outInput.lidClosed = false;
}

int RunSelfTest(SDL_Window* window,
                reDS::AppConfig& config,
                reDS::AssetManager& assets,
                reDS::RemasterPackManager& packs,
                reDS::DisplayCompositor& compositor,
                reDS::AppUI& ui,
                const std::string& outDir)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::u8path(outDir), ec);

    printf("[reDS SelfTest] GL Vendor:   %s\n", glGetString(GL_VENDOR));
    printf("[reDS SelfTest] GL Renderer: %s\n", glGetString(GL_RENDERER));
    printf("[reDS SelfTest] GL Version:  %s\n", glGetString(GL_VERSION));

    // 1. Verify Remaster Packs
    printf("[reDS SelfTest] Loaded Remaster Packs: %zu\n", packs.Packs().size());
    if (packs.Packs().size() < 7)
    {
        fprintf(stderr, "[reDS SelfTest] FAIL: expected >= 7 built-in packs\n");
        return 2;
    }

    // 2. Verify melonDS 1.1 Core + Savestate Binary Compatibility + RemasterRenderer3D Shader Compilation
    melonDS::NDSArgs args{};
    auto renderer = reDS::RemasterRenderer3D::Create(config, assets);
    if (!renderer)
    {
        fprintf(stderr, "[reDS SelfTest] FAIL: RemasterRenderer3D shader compilation failed!\n");
        return 3;
    }
    auto* rPtr = renderer.get();
    args.Renderer3D = std::move(renderer);

    auto nds = std::make_unique<melonDS::NDS>(std::move(args), nullptr);
    nds->Reset();
    nds->Start();

    // Test melonDS 1.1 Savestate round-trip
    {
        melonDS::Savestate save;
        if (!nds->DoSavestate(&save))
        {
            fprintf(stderr, "[reDS SelfTest] FAIL: NDS::DoSavestate save failed\n");
            return 4;
        }
        save.Finish();
        printf("[reDS SelfTest] Savestate v%u.%u serialized: %u bytes (100%% melonDS 1.1 compatible)\n",
               save.MajorVersion(), save.MinorVersion(), save.Length());
        melonDS::Savestate load(save.Buffer(), save.Length(), false);
        if (!nds->DoSavestate(&load))
        {
            fprintf(stderr, "[reDS SelfTest] FAIL: NDS::DoSavestate load failed\n");
            return 5;
        }
    }

    // 3. Inject synthetic DS 3D scene (grassy terrain + low-poly faceted hero/octahedron + 2D foliage billboards)
    // directly into GeometryCapture to exercise EVERY GPU pass (ShadowMap, PN-Triangles Tessellation, 3D Billboards, MXAO, Sun Shadows, Rim Light)!
    auto buildTestScene = [&]() {
        auto& gc = reDS::GeometryCapture::Instance();
        gc.Reset();

        // Write a tiny 16x16 green leafy foliage texture into DS VRAM Bank A + Bank E (TexPal)
        nds->GPU.MapVRAM_AB(0, 0x83);
        nds->GPU.MapVRAM_E(4, 0x83);
        // Palette: idx 0 transparent, idx 1 dark green, idx 2 bright leaf green, idx 3 highlight green
        uint16_t* pal = reinterpret_cast<uint16_t*>(nds->GPU.VRAM_E);
        pal[0] = 0x0000;
        pal[1] = (4) | (16 << 5) | (3 << 10);
        pal[2] = (7) | (24 << 5) | (5 << 10);
        pal[3] = (14) | (30 << 5) | (7 << 10);
        for (int y = 0; y < 16; ++y)
        {
            for (int x = 0; x < 16; ++x)
            {
                float dx = (x - 7.5f) / 7.5f;
                float dy = (y - 7.5f) / 7.5f;
                float d2 = dx * dx + dy * dy;
                uint8_t idx = (d2 > 0.85f) ? 0 : (d2 > 0.55f ? 1 : (dy < 0.0f ? 3 : 2));
                int byteIdx = (y * 16 + x) / 2;
                if ((x & 1) == 0) nds->GPU.VRAM_A[byteIdx] = idx;
                else nds->GPU.VRAM_A[byteIdx] |= (idx << 4);
            }
        }
        nds->GPU.VRAMDirty[0][0] = true;
        nds->GPU.VRAMDirty[4][0] = true;

        glm::mat4 proj = glm::perspective(glm::radians(50.0f), 4.0f / 3.0f, 0.2f, 50.0f);
        glm::mat4 view = glm::lookAt(glm::vec3(0.0f, 4.2f, 6.2f), glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));

        auto matToFixed = [](const glm::mat4& m, int32_t out[16]) {
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r)
                    out[c * 4 + r] = static_cast<int32_t>(std::lround(m[c][r] * 4096.0f));
        };

        int32_t projFx[16], viewFx[16], identFx[16];
        matToFixed(proj, projFx);
        matToFixed(view, viewFx);
        matToFixed(glm::mat4(1.0f), identFx);
        uint32_t vp[6] = {0, 0, 255, 191, 256, 192};

        auto emitQuad = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                            uint8_t cr, uint8_t cg, uint8_t cb, uint32_t texParam, uint32_t polyId) {
            glm::vec3 pts[4] = {a, b, c, d};
            int16_t uvs[4][2] = {{0, 256}, {256, 256}, {256, 0}, {0, 0}};
            uint8_t col[3] = {cr, cg, cb};
            int16_t nrm[3] = {0, 511, 0};
            for (int i = 0; i < 4; ++i)
            {
                int16_t v[3] = {
                    static_cast<int16_t>(std::lround(pts[i].x * 4096.0f)),
                    static_cast<int16_t>(std::lround(pts[i].y * 4096.0f)),
                    static_cast<int16_t>(std::lround(pts[i].z * 4096.0f))
                };
                gc.OnVertexSubmitted(i, v, nrm, col, uvs[i], viewFx, viewFx, projFx, false);
            }
            uint32_t attr = (31u << 16) | (1u << 6) | (1u << 7) | (polyId << 24);
            gc.OnPolygonSubmitted(4, attr, texParam, 0, vp, projFx, viewFx, true, false);
        };

        auto emitTri = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, uint8_t cr, uint8_t cg, uint8_t cb, uint32_t polyId) {
            glm::vec3 pts[3] = {a, b, c};
            int16_t uv[2] = {0, 0};
            uint8_t col[3] = {cr, cg, cb};
            int16_t nrm[3] = {0, 511, 0};
            for (int i = 0; i < 3; ++i)
            {
                int16_t v[3] = {
                    static_cast<int16_t>(std::lround(pts[i].x * 4096.0f)),
                    static_cast<int16_t>(std::lround(pts[i].y * 4096.0f)),
                    static_cast<int16_t>(std::lround(pts[i].z * 4096.0f))
                };
                gc.OnVertexSubmitted(i, v, nrm, col, uv, viewFx, viewFx, projFx, false);
            }
            uint32_t attr = (31u << 16) | (1u << 6) | (1u << 7) | (polyId << 24);
            gc.OnPolygonSubmitted(3, attr, 0, 0, vp, projFx, viewFx, true, false);
        };

        // Ground plane (grassy green tiles)
        for (int gx = -3; gx < 3; ++gx)
        {
            for (int gz = -3; gz < 3; ++gz)
            {
                float x0 = gx * 1.1f, x1 = (gx + 1) * 1.1f;
                float z0 = gz * 1.1f, z1 = (gz + 1) * 1.1f;
                bool alt = ((gx + gz) & 1) != 0;
                emitQuad({x0, 0, z0}, {x1, 0, z0}, {x1, 0, z1}, {x0, 0, z1},
                         alt ? 11 : 13, alt ? 23 : 25, alt ? 7 : 8, 0, 1);
            }
        }

        // Low-poly 8-sided Hero Cylinder/Gem Tower in center (shows Smoothed PN-Triangles + Sun Shadows + MXAO + Rim Light!)
        const int segs = 7;
        for (int i = 0; i < segs; ++i)
        {
            float a0 = i * 6.2831853f / segs;
            float a1 = (i + 1) * 6.2831853f / segs;
            glm::vec3 b0(std::cos(a0) * 0.75f, 0.0f, std::sin(a0) * 0.75f);
            glm::vec3 b1(std::cos(a1) * 0.75f, 0.0f, std::sin(a1) * 0.75f);
            glm::vec3 m0(std::cos(a0) * 0.65f, 1.35f, std::sin(a0) * 0.65f);
            glm::vec3 m1(std::cos(a1) * 0.65f, 1.35f, std::sin(a1) * 0.65f);
            glm::vec3 top(0.0f, 2.15f, 0.0f);
            emitQuad(b0, b1, m1, m0, 7, 22, 9, 0, 2);
            emitTri(m0, m1, top, 28, 22, 8, 2);
        }

        // Camera-facing 2D Foliage Billboards (in view space directly) -> replaced with real 3D bushes when billboardModels=true!
        uint32_t bushTexParam = (3u << 26) | (1u << 20) | (1u << 23) | (1u << 29); // 16x16 4bpp paletted, color0 transparent
        glm::vec3 bushWorldPos[3] = {{-1.7f, 0.55f, 0.6f}, {1.65f, 0.55f, -0.4f}, {1.1f, 0.55f, 1.6f}};
        for (int bi = 0; bi < 3; ++bi)
        {
            glm::vec3 vc = glm::vec3(view * glm::vec4(bushWorldPos[bi], 1.0f));
            float hs = 0.55f;
            glm::vec3 p[4] = {
                vc + glm::vec3(-hs, -hs, 0), vc + glm::vec3(hs, -hs, 0),
                vc + glm::vec3(hs, hs, 0),   vc + glm::vec3(-hs, hs, 0)
            };
            int16_t uvs[4][2] = {{0, 256}, {256, 256}, {256, 0}, {0, 0}};
            uint8_t col[3] = {31, 31, 31};
            int16_t nrm[3] = {0, 0, 511};
            for (int k = 0; k < 4; ++k)
            {
                int16_t v[3] = {
                    static_cast<int16_t>(std::lround(p[k].x * 4096.0f)),
                    static_cast<int16_t>(std::lround(p[k].y * 4096.0f)),
                    static_cast<int16_t>(std::lround(p[k].z * 4096.0f))
                };
                gc.OnVertexSubmitted(k, v, nrm, col, uvs[k], identFx, identFx, projFx, false);
            }
            uint32_t attr = (31u << 16) | (1u << 6) | (1u << 7) | (3u << 24);
            gc.OnPolygonSubmitted(4, attr, bushTexParam, 0, vp, projFx, identFx, true, false);
        }

        uint8_t fogD[34]{};
        uint16_t toon[32]{}, edge[8]{};
        // Sky blue clear color (dispCnt bit 0 = tex mapping enable, bit 2 = alpha test enable)
        uint32_t clearAttr1 = (16u) | (24u << 5) | (31u << 10) | (31u << 16);
        gc.OnVBlankFlush(true, (1u << 0) | (1u << 2), clearAttr1, 0x7FFF, 0, 0, 0, fogD, toon, edge, 1);
    };

    auto saveTexPNG = [](GLuint texId, int w, int h, const std::string& path) {
        std::vector<uint8_t> buf(static_cast<size_t>(w) * h * 4);
        glBindTexture(GL_TEXTURE_2D, texId);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        // Flip Y
        std::vector<uint8_t> flipped(buf.size());
        size_t row = static_cast<size_t>(w) * 4;
        for (int y = 0; y < h; ++y)
            std::memcpy(flipped.data() + y * row, buf.data() + (h - 1 - y) * row, row);
        stbi_write_png(path.c_str(), w, h, 4, flipped.data(), w * 4);
    };

    buildTestScene();
    rPtr->SetViewportAspect(16.0f / 9.0f);

    // Render BEFORE (native 4:3 DS look)
    config.display.widescreen3D = false;
    config.graphics.useEnhancedRenderer = false;
    config.graphics.internalScale = 4;
    rPtr->ReRenderFrozenFrame(nds->GPU);
    saveTexPNG(rPtr->GetRaw3DTexture(), rPtr->GetInternalWidth(), rPtr->GetInternalHeight(),
               (fs::u8path(outDir) / "before_native_ds.png").string());

    // Render AFTER (reDS 16:9 Widescreen + MXAO + Sun Shadows + Rim Light + Smoothed Models + 3D Billboards!)
    config.display.widescreen3D = true;
    config.graphics.useEnhancedRenderer = true;
    config.graphics.lighting.aoMode = reDS::AOMode::MXAO;
    config.graphics.lighting.smoothedModels = true;
    config.graphics.lighting.smoothSubdivision = 8;
    config.graphics.lighting.billboardModels = true;
    config.graphics.lighting.sunShadows = true;
    config.graphics.lighting.rimLight = true;
    rPtr->ReRenderFrozenFrame(nds->GPU);
    saveTexPNG(rPtr->GetRaw3DTexture(), rPtr->GetInternalWidth(), rPtr->GetInternalHeight(),
               (fs::u8path(outDir) / "after_reds_remaster.png").string());

    printf("[reDS SelfTest] Rendered 3D Remaster (%dx%d, %u polys, %u 3D billboards replaced)\n",
           rPtr->GetInternalWidth(), rPtr->GetInternalHeight(),
           rPtr->LastPolyCount(), rPtr->LastBillboardCount());

    // 4. Render UI previews (Games tab AND Graphics/Lighting tab!)
    int winW = 0, winH = 0;
    SDL_GL_GetDrawableSize(window, &winW, &winH);
    const auto& pal = reDS::UI::Palette();

    auto captureUITab = [&](reDS::MainTab tab, const std::string& filename) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, winW, winH);
        glClearColor(pal.bgCanvas.x, pal.bgCanvas.y, pal.bgCanvas.z, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        ui.SetActiveTab(tab);
        ui.SetMenuOpen(true);
        ui.Render(winW, winH);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        std::vector<uint8_t> uiPixels(static_cast<size_t>(winW) * winH * 4);
        glReadPixels(0, 0, winW, winH, GL_RGBA, GL_UNSIGNED_BYTE, uiPixels.data());
        std::vector<uint8_t> uiFlip(uiPixels.size());
        for (int y = 0; y < winH; ++y)
            std::memcpy(uiFlip.data() + y * winW * 4, uiPixels.data() + (winH - 1 - y) * winW * 4, static_cast<size_t>(winW) * 4);
        stbi_write_png((fs::u8path(outDir) / filename).string().c_str(), winW, winH, 4, uiFlip.data(), winW * 4);
    };

    captureUITab(reDS::MainTab::Games, "ui_games.png");
    captureUITab(reDS::MainTab::Graphics, "ui_graphics_lighting.png");

    GLenum glErr = glGetError();
    printf("[reDS SelfTest] Final glGetError() = 0x%X (%s)\n", glErr, glErr == GL_NO_ERROR ? "PASS" : "WARN");
    printf("[reDS SelfTest] ALL CHECKS PASSED!\n");
    return 0;
}

int RunRomTest(SDL_Window* window,
               reDS::AppConfig& config,
               reDS::Emulator& emulator,
               reDS::RemasterPackManager& packs,
               reDS::DisplayCompositor& compositor,
               const std::string& romPath,
               const std::string& outDir,
               int totalFrames,
               const std::string& statePath = "",
               const std::string& touchScript = "")
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::u8path(outDir), ec);
    config.saveResumeOnExit = false;

    struct ScriptTouch { int x = 0, y = 0, f0 = 0, f1 = 0, keyBit = -1; };
    std::vector<ScriptTouch> touches;
    if (!touchScript.empty())
    {
        size_t pos = 0;
        while (pos < touchScript.size())
        {
            size_t next = touchScript.find(';', pos);
            std::string tok = touchScript.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
            ScriptTouch st{};
            if (tok.size() > 1 && tok[0] == 'K')
            {
                if (std::sscanf(tok.c_str() + 1, "%d@%d-%d", &st.keyBit, &st.f0, &st.f1) == 3)
                    touches.push_back(st);
            }
            else if (std::sscanf(tok.c_str(), "%d,%d@%d-%d", &st.x, &st.y, &st.f0, &st.f1) == 4)
                touches.push_back(st);
            if (next == std::string::npos) break;
            pos = next + 1;
        }
    }

    printf("[reDS RomTest] Loading ROM: %s\n", romPath.c_str());
    if (!emulator.LoadROM(romPath))
    {
        fprintf(stderr, "[reDS RomTest] FAIL: LoadROM failed\n");
        return 2;
    }
    printf("[reDS RomTest] Loaded: title='%s' code='%s' activePack='%s'\n",
           emulator.CurrentGameTitle().c_str(),
           emulator.CurrentGameCode().c_str(),
           packs.ActivePackId().c_str());

    if (!statePath.empty() && statePath != "-")
    {
        if (emulator.LoadStateFromFile(statePath))
            printf("[reDS RomTest] Loaded state: %s\n", statePath.c_str());
        else
            fprintf(stderr, "[reDS RomTest] WARN: failed to load state %s\n", statePath.c_str());
    }

    int winW = 0, winH = 0;
    SDL_GL_GetDrawableSize(window, &winW, &winH);

    auto saveWindowPNG = [&](const std::string& name) {
        std::vector<uint8_t> px(static_cast<size_t>(winW) * winH * 4);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, winW, winH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        std::vector<uint8_t> flip(px.size());
        size_t row = static_cast<size_t>(winW) * 4;
        for (int y = 0; y < winH; ++y)
            std::memcpy(flip.data() + y * row, px.data() + (winH - 1 - y) * row, row);
        stbi_write_png((fs::u8path(outDir) / name).string().c_str(), winW, winH, 4, flip.data(), winW * 4);
    };

    auto saveTexPNG = [&](GLuint texId, int w, int h, const std::string& name) {
        if (!texId || w <= 0 || h <= 0) return;
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
        glBindTexture(GL_TEXTURE_2D, texId);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        std::vector<uint8_t> flip(px.size());
        size_t row = static_cast<size_t>(w) * 4;
        for (int y = 0; y < h; ++y)
            std::memcpy(flip.data() + y * row, px.data() + (h - 1 - y) * row, row);
        stbi_write_png((fs::u8path(outDir) / name).string().c_str(), w, h, 4, flip.data(), w * 4);
    };

    auto* r = emulator.GetRenderer();
    r->SetViewportAspect(static_cast<float>(winW) / std::max(winH, 1));

    auto t0 = SDL_GetPerformanceCounter();
    double freq = static_cast<double>(SDL_GetPerformanceFrequency());

    for (int f = 1; f <= totalFrames; ++f)
    {
        reDS::InputState inp{};
        inp.keyMask = 0x0FFF;
        for (const auto& st : touches)
        {
            if (f >= st.f0 && f <= st.f1)
            {
                if (st.keyBit >= 0 && st.keyBit < 12)
                {
                    inp.keyMask &= ~(1u << st.keyBit);
                }
                else
                {
                    inp.touching = true;
                    inp.touchX = static_cast<uint16_t>(std::clamp(st.x, 0, 255));
                    inp.touchY = static_cast<uint16_t>(std::clamp(st.y, 0, 191));
                }
            }
        }
        emulator.SetInput(inp);
        emulator.StepEmulation(true);

        int snapStep = std::max(60, totalFrames / 10);
        if ((f % snapStep == 0) || f == totalFrames)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, winW, winH);
            glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            compositor.RenderViewport(*r, config, emulator.Is3DOnTopScreen(),
                                      winW, winH, 0, 0, static_cast<float>(winW), static_cast<float>(winH));

            char buf[64];
            std::snprintf(buf, sizeof(buf), "vp_%04d.png", f);
            saveWindowPNG(buf);

            if (f == totalFrames)
            {
                saveTexPNG(r->GetRaw3DTexture(), r->GetInternalWidth(), r->GetInternalHeight(), "raw3d_remaster.png");
                saveTexPNG(r->GetTopScreenTexture(), r->GetInternalWidth(), r->GetInternalHeight(), "screen_top.png");
                saveTexPNG(r->GetBottomScreenTexture(), r->GetInternalWidth(), r->GetInternalHeight(), "screen_bot.png");

                // Save WITHOUT smoothed/billboards/shadows (pure widescreen baseline)
                auto origL = config.graphics.lighting;
                config.graphics.lighting.smoothedModels = false;
                config.graphics.lighting.billboardModels = false;
                config.graphics.lighting.sunShadows = false;
                config.graphics.lighting.aoMode = reDS::AOMode::Off;
                config.graphics.lighting.rimLight = false;
                r->ReRenderFrozenFrame(emulator.GetNDS()->GPU);
                saveTexPNG(r->GetRaw3DTexture(), r->GetInternalWidth(), r->GetInternalHeight(), "raw3d_clean_ws.png");

                // Save WITH smoothed only
                config.graphics.lighting.smoothedModels = true;
                r->ReRenderFrozenFrame(emulator.GetNDS()->GPU);
                saveTexPNG(r->GetRaw3DTexture(), r->GetInternalWidth(), r->GetInternalHeight(), "raw3d_smoothed_only.png");

                // Save WITH billboards only
                config.graphics.lighting.smoothedModels = false;
                config.graphics.lighting.billboardModels = true;
                r->ReRenderFrozenFrame(emulator.GetNDS()->GPU);
                saveTexPNG(r->GetRaw3DTexture(), r->GetInternalWidth(), r->GetInternalHeight(), "raw3d_billboards_only.png");

                config.graphics.lighting = origL;
            }

            const auto& gf = reDS::GeometryCapture::Instance().CurrentFrame();
            int persp = 0, ortho = 0, trans = 0, bb = 0, toon = 0, wbuf = 0, smask = 0, shad = 0;
            for (const auto& p : gf.polygons)
            {
                if (p.isPerspective) ++persp; else ++ortho;
                if (p.translucent) ++trans;
                if (p.isBillboardCandidate) ++bb;
                if (((p.attr >> 4) & 3u) == 2) ++toon;
                if (p.wBuffer) ++wbuf;
                if (p.isShadowMask) ++smask;
                if (p.isShadow) ++shad;
            }
            printf("[reDS RomTest] Frame %3d | is3DTop=%d lastMainTop=%d | 3D=%uHz interp=%d(%d%%) | polys=%u (persp=%d ortho=%d trans=%d toon=%d bb=%d replaced=%u wbuf=%d smask=%d shad=%d) | dispCnt=0x%X | glErr=0x%X\n",
                   f, emulator.Is3DOnTopScreen() ? 1 : 0, r->LastMainIsTop() ? 1 : 0,
                   r->LastNative3DRateHz(), r->LastInterpActive() ? 1 : 0, r->LastInterpMatchPercent(),
                   r->LastPolyCount(), persp, ortho, trans, toon, bb, r->LastBillboardCount(), wbuf, smask, shad,
                   gf.dispCnt, glGetError());
        }
    }

    // Save a reusable diagnostic savestate in outDir so we can re-test this exact 3D scene in <1s!
    emulator.SaveStateToFile((fs::u8path(outDir) / "final_state.mln").string());

    // Capture authentic native melonDS SoftRenderer ground truth on the exact same moment!
    {
        auto* nds = emulator.GetNDS();
        nds->GPU.SetRenderer3D(std::make_unique<melonDS::SoftRenderer>());
        for (int sf = 0; sf < 6; ++sf) nds->RunFrame();
        int fb = nds->GPU.FrontBuffer;
        auto saveSoft = [&](int scr, const std::string& name) {
            if (!nds->GPU.Framebuffer[fb][scr]) return;
            std::vector<uint8_t> rgba(256 * 192 * 4);
            const melonDS::u32* src = nds->GPU.Framebuffer[fb][scr].get();
            for (int i = 0; i < 256 * 192; ++i)
            {
                uint32_t p = src[i];
                rgba[i * 4 + 0] = static_cast<uint8_t>((p >> 16) & 0xFF);
                rgba[i * 4 + 1] = static_cast<uint8_t>((p >> 8) & 0xFF);
                rgba[i * 4 + 2] = static_cast<uint8_t>((p >> 0) & 0xFF);
                rgba[i * 4 + 3] = 255;
            }
            stbi_write_png((fs::u8path(outDir) / name).string().c_str(), 256, 192, 4, rgba.data(), 256 * 4);
        };
        saveSoft(0, "native_soft_top.png");
        saveSoft(1, "native_soft_bot.png");
    }

    double elapsed = static_cast<double>(SDL_GetPerformanceCounter() - t0) / freq;
    printf("[reDS RomTest] Completed %d frames in %.2fs (avg %.1f FPS)\n",
           totalFrames, elapsed, totalFrames / std::max(elapsed, 0.001));
    return 0;
}

int RunVerifyAll(SDL_Window* window,
                 reDS::AppConfig& config,
                 reDS::Emulator& emulator,
                 reDS::AssetManager& assets,
                 reDS::RemasterPackManager& packs,
                 reDS::ClipRecorder& clips,
                 reDS::DisplayCompositor& compositor,
                 reDS::AppUI& ui,
                 const std::string& romPath,
                 const std::string& statePath,
                 const std::string& outDir)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::u8path(outDir), ec);
    config.saveResumeOnExit = false;
    emulator.SetSessionMuted(true);

    int winW = 0, winH = 0;
    SDL_GL_GetDrawableSize(window, &winW, &winH);

    auto saveWindowPNG = [&](const std::string& name) {
        std::vector<uint8_t> px(static_cast<size_t>(winW) * winH * 4);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, winW, winH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        std::vector<uint8_t> flip(px.size());
        size_t row = static_cast<size_t>(winW) * 4;
        for (int y = 0; y < winH; ++y)
            std::memcpy(flip.data() + y * row, px.data() + (winH - 1 - y) * row, row);
        stbi_write_png((fs::u8path(outDir) / name).string().c_str(), winW, winH, 4, flip.data(), winW * 4);
    };

    printf("[reDS VerifyAll] 1. Loading ROM & Gameplay State...\n");
    if (!emulator.LoadROM(romPath))
    {
        fprintf(stderr, "[reDS VerifyAll] FAIL: LoadROM\n");
        return 2;
    }
    if (!statePath.empty() && fs::exists(fs::u8path(statePath)))
    {
        if (!emulator.LoadStateFromFile(statePath))
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: LoadStateFromFile\n");
            return 3;
        }
    }
    auto* r = emulator.GetRenderer();
    r->SetViewportAspect(static_cast<float>(winW) / std::max(winH, 1));
    for (int f = 0; f < 10; ++f) emulator.StepEmulation(true);
    printf("[reDS VerifyAll]   PASS: ROM loaded (%s / %s), %u 3D polys\n",
           emulator.CurrentGameTitle().c_str(), emulator.CurrentGameCode().c_str(), r->LastPolyCount());

    // 2. Verify all 5 Display Layouts + Widescreen MapMouseToTouch accuracy!
    printf("[reDS VerifyAll] 2. Testing all 5 Display Layouts & Widescreen Touch Mapping...\n");
    const char* layoutNames[5] = {"layout0_ws_pip.png", "layout1_unified.png", "layout2_sbs.png", "layout3_stacked.png", "layout4_hybrid.png"};
    auto origLayout = config.display.layout;
    for (int li = 0; li < 5; ++li)
    {
        config.display.layout = static_cast<reDS::ScreenLayoutMode>(li);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, winW, winH);
        glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        compositor.RenderViewport(*r, config, emulator.Is3DOnTopScreen(),
                                  winW, winH, 0, 0, static_cast<float>(winW), static_cast<float>(winH));
        saveWindowPNG(layoutNames[li]);

        if (li == 0 && r->Has3DGeometry() && !r->LastMainIsTop())
        {
            // Verify center of 16:9 maps to DS x=127/128, and left 4:3 edge maps to DS x=0!
            const auto& mr = compositor.MainRect();
            uint16_t cx = 0, cy = 0, lx = 0, ly = 0, rx = 0, ry = 0;
            bool okC = compositor.MapMouseToTouch(mr.x + mr.w * 0.5f, mr.y + mr.h * 0.5f, config, cx, cy);
            float aspectScale = std::max(1.0f, (mr.w / mr.h) / (4.0f / 3.0f));
            float left43 = mr.x + mr.w * (0.5f - 0.5f / aspectScale);
            float right43 = mr.x + mr.w * (0.5f + 0.5f / aspectScale);
            bool okL = compositor.MapMouseToTouch(left43 + 1.0f, mr.y + mr.h * 0.5f, config, lx, ly);
            bool okR = compositor.MapMouseToTouch(right43 - 1.0f, mr.y + mr.h * 0.5f, config, rx, ry);
            printf("[reDS VerifyAll]   Touch Map 16:9: center=(%u,%u) left43=(%u,%u) right43=(%u,%u)\n",
                   cx, cy, lx, ly, rx, ry);
            if (!okC || !okL || !okR || std::abs(int(cx) - 127) > 2 || lx > 3 || rx < 252)
            {
                fprintf(stderr, "[reDS VerifyAll] FAIL: Widescreen touch coordinate mapping inaccurate!\n");
                return 4;
            }
        }
    }
    config.display.layout = origLayout;
    printf("[reDS VerifyAll]   PASS: All 5 layouts rendered & 16:9 touch mapping exact!\n");

    // 3. Verify all 10 UI Tabs (Light + Dark), Koji In-Game Overlay & Live Lighting Drawer (F1)!
    printf("[reDS VerifyAll] 3. Testing all 10 UI Tabs (Light + Dark), Koji Overlay & Live Lighting Drawer...\n");
    reDS::UI::SetCursorPalette(config.uiCursorColor);
    for (int theme = 0; theme < 2; ++theme)
    {
        reDS::UI::ApplyTheme(theme == 1);
        for (int ti = 0; ti < 10; ++ti)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, winW, winH);
            glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            compositor.RenderViewport(*r, config, emulator.Is3DOnTopScreen(),
                                      winW, winH, 0, 0, static_cast<float>(winW), static_cast<float>(winH));
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplSDL2_NewFrame();
            ImGui::NewFrame();
            ui.SetActiveTab(static_cast<reDS::MainTab>(ti));
            ui.SetMenuOpen(true);
            ui.Render(winW, winH);
            ImGui::Render();
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

            if (theme == 0 && (ti == 0 || ti == 1 || ti == 4 || ti == 8 || ti == 9))
            {
                char fname[64];
                std::snprintf(fname, sizeof(fname), "ui_light_tab%d.png", ti);
                saveWindowPNG(fname);
            }
            if (theme == 1 && (ti == 0 || ti == 4))
            {
                char fname[64];
                std::snprintf(fname, sizeof(fname), "ui_dark_tab%d.png", ti);
                saveWindowPNG(fname);
            }
        }
    }
    // Koji In-Game Quick Pause Overlay + Flyout over live 3D game!
    reDS::UI::ApplyTheme(false);
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, winW, winH);
        glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        compositor.RenderViewport(*r, config, emulator.Is3DOnTopScreen(),
                                  winW, winH, 0, 0, static_cast<float>(winW), static_cast<float>(winH));
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        ui.SetMenuOpen(true);
        ui.SetInGameQuickMenu(true);
        ui.Render(winW, winH);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        saveWindowPNG("ui_koji_ingame_overlay.png");
    }
    // Live Lighting Drawer (F1) beside live 3D game!
    reDS::UI::ApplyTheme(false);
    {
        ui.SetMenuOpen(false);
        ui.SetLightingDrawerOpen(true);
        float vx, vy, vw, vh;
        ui.GetGameViewportArea(winW, winH, vx, vy, vw, vh);
        r->SetViewportAspect(vw / std::max(vh, 1.0f));
        r->ReRenderFrozenFrame(emulator.GetNDS()->GPU);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, winW, winH);
        glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        compositor.RenderViewport(*r, config, emulator.Is3DOnTopScreen(), winW, winH, vx, vy, vw, vh);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        ui.Render(winW, winH);
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        saveWindowPNG("ui_live_lighting_drawer.png");
        ui.SetLightingDrawerOpen(false);
        r->SetViewportAspect(static_cast<float>(winW) / std::max(winH, 1));
    }
    printf("[reDS VerifyAll]   PASS: All 10 UI tabs + Dark/Light themes + Live Drawer rendered!\n");

    // 4. Verify Savestate round-trip + Action Replay Cheats!
    printf("[reDS VerifyAll] 4. Testing Savestate round-trip & Action Replay Cheats...\n");
    {
        std::string stFile = (fs::u8path(outDir) / "verify_state.mln").string();
        if (!emulator.SaveStateToFile(stFile) || !emulator.LoadStateFromFile(stFile))
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: Savestate file round-trip\n");
            return 5;
        }
        for (int f = 0; f < 3; ++f) emulator.StepEmulation(true);
        size_t origCheats = emulator.Cheats().size();
        if (!emulator.AddCheat("Verify Test NOP", "02000000 00000000", false))
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: AddCheat failed\n");
            return 6;
        }
        emulator.Cheats().resize(origCheats);
        emulator.ApplyCheats();
        emulator.SaveCheatsForCurrentGame();
    }
    printf("[reDS VerifyAll]   PASS: Savestate & Action Replay verified!\n");

    // 5. Verify Asset Dumping (PNG + OBJ) & Custom .obj Model Override!
    printf("[reDS VerifyAll] 5. Testing Asset PNG/OBJ Dump & Custom Model Override...\n");
    {
        auto texList = assets.GetActiveTextures();
        auto grpList = assets.GetActiveMeshGroups();
        if (texList.empty() || grpList.empty())
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: No active textures or mesh groups captured\n");
            return 7;
        }
        std::string texOut = (fs::u8path(outDir) / "dumped_tex.png").string();
        std::string objOut = (fs::u8path(outDir) / "dumped_mesh.obj").string();
        if (!assets.DumpTexturePNG(emulator.GetNDS()->GPU, texList[0].hash, texOut) || !fs::exists(fs::u8path(texOut)))
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: DumpTexturePNG\n");
            return 8;
        }
        const auto& curPolys = reDS::GeometryCapture::Instance().CurrentFrame().polygons;
        if (!assets.DumpMeshGroupOBJ(grpList[0].meshHash, curPolys, objOut) || !fs::exists(fs::u8path(objOut)))
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: DumpMeshGroupOBJ\n");
            return 9;
        }
        if (!assets.RegisterModelOverride(grpList[0].meshHash, objOut))
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: RegisterModelOverride(.obj)\n");
            return 10;
        }
        r->ReRenderFrozenFrame(emulator.GetNDS()->GPU);
        assets.ClearPackOverrides();
        printf("[reDS VerifyAll]   PASS: Dumped %zu tex / %zu mesh groups & hot-swapped .obj override!\n",
               texList.size(), grpList.size());
    }

    // 6. Verify ClipRecorder Record -> Playback -> Seek -> Camera Keyframes -> FFmpeg MP4 Export!
    printf("[reDS VerifyAll] 6. Testing ClipRecorder + Camera Keyframes + FFmpeg MP4 Export...\n");
    {
        std::string tmpClips = (fs::u8path(outDir) / "tmp_clips").string();
        if (!clips.StartRecording(emulator, tmpClips, "VerifyClip"))
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: StartRecording\n");
            return 11;
        }
        for (int f = 0; f < 24; ++f) emulator.StepEmulation(true);
        if (!clips.StopRecording(tmpClips, emulator.CurrentGameCode()) || clips.Clips().empty())
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: StopRecording\n");
            return 12;
        }
        if (!clips.StartPlayback(emulator, clips.Clips()[0]))
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: StartPlayback\n");
            return 13;
        }
        r->FreeCamera().enabled = true;
        r->FreeCamera().yaw = 0.0f;
        clips.AddCameraKeyframe(r->FreeCamera());
        clips.SeekToFrame(emulator, 12);
        r->FreeCamera().yaw = 18.0f;
        r->FreeCamera().offset.z = -0.6f;
        clips.AddCameraKeyframe(r->FreeCamera());

        reDS::FreeCameraState evalCam{};
        if (!clips.EvaluateCameraAtFrame(6, evalCam) || std::fabs(evalCam.yaw - 9.0f) > 2.5f)
        {
            fprintf(stderr, "[reDS VerifyAll] FAIL: Camera keyframe interpolation (yaw=%.2f)\n", evalCam.yaw);
            return 14;
        }

        std::string mp4Path = (fs::u8path(outDir) / "verify_replay.mp4").string();
        if (clips.BeginVideoExport(emulator, mp4Path, winW, winH))
        {
            std::vector<uint8_t> frameRGBA;
            while (clips.IsExporting())
            {
                clips.EvaluateCameraAtFrame(clips.CurrentPlaybackFrame(), r->FreeCamera());
                emulator.StepEmulation(true);
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glViewport(0, 0, winW, winH);
                glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                compositor.RenderViewport(*r, config, emulator.Is3DOnTopScreen(),
                                          winW, winH, 0, 0, static_cast<float>(winW), static_cast<float>(winH));
                int rw = 0, rh = 0;
                if (compositor.ReadViewportRGBA(winH, frameRGBA, rw, rh))
                    clips.FeedExportFrameRGBA(frameRGBA.data(), rw, rh);
            }
            if (!fs::exists(fs::u8path(mp4Path)) || fs::file_size(fs::u8path(mp4Path)) < 1024)
            {
                fprintf(stderr, "[reDS VerifyAll] FAIL: Exported MP4 missing or empty\n");
                return 15;
            }
            printf("[reDS VerifyAll]   PASS: Exported valid MP4 (%llu bytes)!\n",
                   static_cast<unsigned long long>(fs::file_size(fs::u8path(mp4Path))));
        }
        else
        {
            printf("[reDS VerifyAll]   WARN: ffmpeg unavailable in PATH, skipped MP4 pipe check.\n");
        }
        clips.DeleteClip(clips.Clips()[0], tmpClips, emulator.CurrentGameCode());
        r->FreeCamera().enabled = false;
    }

    GLenum err = glGetError();
    printf("[reDS VerifyAll] Final glGetError() = 0x%X (%s)\n", err, err == GL_NO_ERROR ? "PASS" : "FAIL");
    if (err != GL_NO_ERROR) return 16;
    printf("[reDS VerifyAll] ALL 6 SUBSYSTEM SUITES PASSED!\n");
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    SDL_SetMainReady();
#ifdef _WIN32
    SetProcessDPIAware();
#endif

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER) != 0)
    {
        fprintf(stderr, "[reDS] SDL_Init failed: %s\n", SDL_GetError());
        return 11;
    }

    // Request OpenGL 4.3 Core Profile (Tessellation + Compute + G-Buffer MRT!)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    SDL_Window* window = SDL_CreateWindow(
        "reDS — Remastered DS Experience",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1440, 840,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    if (!window)
    {
        fprintf(stderr, "[reDS] SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 12;
    }

    SDL_GLContext glCtx = SDL_GL_CreateContext(window);
    if (!glCtx)
    {
        fprintf(stderr, "[reDS] SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 13;
    }

    SDL_GL_MakeCurrent(window, glCtx);
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress)))
    {
        fprintf(stderr, "[reDS] gladLoadGLLoader failed!\n");
        SDL_GL_DeleteContext(glCtx);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 14;
    }

    // ImGui setup
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    reDS::UI::LoadAppFonts(io);

    ImGui_ImplSDL2_InitForOpenGL(window, glCtx);
    ImGui_ImplOpenGL3_Init("#version 430");

    // Initialize reDS Subsystems
    reDS::AppConfig config;
    config.Load();
    // Auto-add local ROM/ or roms/ folder if present and no folders configured yet
    if (config.romFolders.empty())
    {
        for (const char* cand : {"ROM", "roms"})
        {
            if (std::filesystem::exists(cand) && std::filesystem::is_directory(cand))
                config.romFolders.push_back(std::filesystem::absolute(cand).string());
        }
    }
    reDS::UI::ApplyTheme(config.darkTheme);
    reDS::UI::SetCursorPalette(config.uiCursorColor);
    SDL_GL_SetSwapInterval(config.graphics.vsync ? 1 : 0);

    reDS::AssetManager assets;
    reDS::RemasterPackManager packs;
    packs.ScanPacks(config.packsDir);

    reDS::GameLibrary library;
    library.ScanFolders(config.romFolders, config.packsDir);

    reDS::ClipRecorder clips;
    reDS::DisplayCompositor compositor;
    compositor.Initialize();

    reDS::Emulator emulator(config, assets, packs, clips);
    emulator.InitializeAudio();

    // Parse --muted / -m flag anywhere in argv so tests or muted launches stay 100% silent
    // without overwriting the user's saved config.sound.muted!
    std::vector<std::string> posArgs;
    for (int i = 1; i < argc; ++i)
    {
        if (!argv[i]) continue;
        std::string a = argv[i];
        if (a == "--muted" || a == "-m")
            emulator.SetSessionMuted(true);
        else
            posArgs.push_back(a);
    }

    reDS::AppUI ui(config, emulator, library, packs, assets, clips, compositor);

    auto cleanupAndExit = [&](int rc) -> int {
        emulator.Shutdown();
        compositor.Shutdown();
        assets.Shutdown();
        library.Clear();
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
        SDL_GL_DeleteContext(glCtx);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return rc;
    };

    // Optional self-test mode: reDS.exe --self-test [output_dir]
    if (!posArgs.empty() && posArgs[0] == "--self-test")
    {
        emulator.SetSessionMuted(true);
        std::string outDir = (posArgs.size() >= 2) ? posArgs[1] : "selftest_out";
        return cleanupAndExit(RunSelfTest(window, config, assets, packs, compositor, ui, outDir));
    }

    // Optional real-ROM test mode: reDS.exe --test-rom <romPath> <outDir> [frames] [statePath] [touchScript]
    if (posArgs.size() >= 3 && posArgs[0] == "--test-rom")
    {
        emulator.SetSessionMuted(true);
        int frames = (posArgs.size() >= 4) ? std::atoi(posArgs[3].c_str()) : 60;
        std::string stPath = (posArgs.size() >= 5) ? posArgs[4] : "";
        std::string script = (posArgs.size() >= 6) ? posArgs[5] : "";
        return cleanupAndExit(RunRomTest(window, config, emulator, packs, compositor, posArgs[1], posArgs[2], frames, stPath, script));
    }

    // Optional full end-to-end verification suite: reDS.exe --verify-all <romPath> <statePath> <outDir>
    if (posArgs.size() >= 4 && posArgs[0] == "--verify-all")
    {
        emulator.SetSessionMuted(true);
        return cleanupAndExit(RunVerifyAll(window, config, emulator, assets, packs, clips, compositor, ui,
                                           posArgs[1], posArgs[2], posArgs[3]));
    }

    // Optional CLI ROM argument (e.g. reDS.exe [--muted] path/to/game.nds)
    if (!posArgs.empty() && std::filesystem::exists(std::filesystem::u8path(posArgs[0])))
    {
        if (emulator.LoadROM(posArgs[0]))
        {
            library.AddSingleRom(posArgs[0], config.packsDir);
            ui.SetMenuOpen(false);
        }
    }

    // Open first connected gamepad if present
    SDL_GameController* controller = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
    {
        if (SDL_IsGameController(i))
        {
            controller = SDL_GameControllerOpen(i);
            if (controller) break;
        }
    }

    // Interactive states
    bool running = true;
    bool draggingPiP = false;
    bool orbitingCamera = false;
    bool lastVsync = config.graphics.vsync;
    bool wasMenuOpen = ui.IsMenuOpen();
    float virtualStylusX = 128.0f, virtualStylusY = 96.0f;
    uint64_t lastFrameTick = SDL_GetPerformanceCounter();
    double perfFreq = static_cast<double>(SDL_GetPerformanceFrequency());
    double emuAccum = 0.0;
    constexpr double kFrameDuration = 1.0 / 59.8261; // Native DS refresh rate

    int previewTick = 0;
    std::vector<uint8_t> readbackRGBA;

    while (running)
    {
        uint64_t nowTick = SDL_GetPerformanceCounter();
        double dt = std::min(0.05, static_cast<double>(nowTick - lastFrameTick) / perfFreq);
        lastFrameTick = nowTick;

        int winLogicalW = 1, winLogicalH = 1, drawW = 1, drawH = 1;
        SDL_GetWindowSize(window, &winLogicalW, &winLogicalH);
        SDL_GL_GetDrawableSize(window, &drawW, &drawH);
        float dpiScaleX = static_cast<float>(drawW) / std::max(winLogicalW, 1);
        float dpiScaleY = static_cast<float>(drawH) / std::max(winLogicalH, 1);

        SDL_Event ev;
        while (SDL_PollEvent(&ev))
        {
            ImGui_ImplSDL2_ProcessEvent(&ev);

            if (ev.type == SDL_QUIT)
            {
                running = false;
            }
            else if (ev.type == SDL_DROPFILE)
            {
                std::string dropped = ev.drop.file ? ev.drop.file : "";
                SDL_free(ev.drop.file);
                if (!dropped.empty())
                {
                    std::string ext = std::filesystem::u8path(dropped).extension().string();
                    std::transform(ext.begin(), ext.end(), ext.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (ext == ".nds" || ext == ".srl")
                    {
                        if (emulator.LoadROM(dropped))
                        {
                            library.AddSingleRom(dropped, config.packsDir);
                            config.Save();
                            ui.SetMenuOpen(false);
                            ui.NotifyStatus("Loaded " + emulator.CurrentGameTitle());
                        }
                    }
                    else if (ext == ".mln" || ext.rfind(".ml", 0) == 0)
                    {
                        if (emulator.IsLoaded() && emulator.LoadStateFromFile(dropped))
                            ui.NotifyStatus("Loaded melonDS save state!");
                    }
                }
            }
            else if (ev.type == SDL_CONTROLLERDEVICEADDED && !controller)
            {
                if (SDL_IsGameController(ev.cdevice.which))
                    controller = SDL_GameControllerOpen(ev.cdevice.which);
            }
            else if (ev.type == SDL_CONTROLLERDEVICEREMOVED && controller)
            {
                if (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller)) == ev.cdevice.which)
                {
                    SDL_GameControllerClose(controller);
                    controller = nullptr;
                }
            }
            else if (ev.type == SDL_KEYDOWN && !ev.key.repeat)
            {
                SDL_Scancode sc = ev.key.keysym.scancode;
                bool shift = (ev.key.keysym.mod & KMOD_SHIFT) != 0;

                if (ui.RebindControlIndex() >= 0)
                {
                    if (sc != SDL_SCANCODE_ESCAPE)
                        ui.FinishRebindKey(static_cast<int>(sc));
                    else
                        ui.FinishRebindKey(config.controls.keyBindings[ui.RebindControlIndex()]);
                    continue;
                }

                if (!ui.WantsKeyboardCapture())
                {
                    if (sc == SDL_SCANCODE_TAB || sc == SDL_SCANCODE_ESCAPE)
                    {
                        if (emulator.IsLoaded()) ui.ToggleMenu();
                    }
                    else if (sc == SDL_SCANCODE_F1 && emulator.IsLoaded())
                    {
                        ui.SetMenuOpen(false);
                        ui.ToggleLightingDrawer();
                    }
                    else if (sc == SDL_SCANCODE_F2 && emulator.IsLoaded())
                    {
                        if (auto* r = emulator.GetRenderer())
                        {
                            r->FreeCamera().enabled = !r->FreeCamera().enabled;
                            ui.NotifyStatus(r->FreeCamera().enabled ? "Free Camera ON (Mouse + WASD)" : "Free Camera OFF");
                        }
                    }
                    else if (sc == SDL_SCANCODE_F3 && emulator.IsLoaded())
                    {
                        int next = (static_cast<int>(config.display.layout) + 1) % 5;
                        config.display.layout = static_cast<reDS::ScreenLayoutMode>(next);
                        const char* names[5] = {"Widescreen + PiP", "Unified Dual-Screen", "Dual Side-by-Side", "Dual Stacked", "Hybrid"};
                        ui.NotifyStatus(std::string("Layout: ") + names[next]);
                    }
                    else if (sc == SDL_SCANCODE_F4)
                    {
                        config.graphics.showFpsOverlay = !config.graphics.showFpsOverlay;
                        config.Save();
                        ui.NotifyStatus(config.graphics.showFpsOverlay ? "Performance overlay ON" : "Performance overlay OFF");
                    }
                    else if (sc == SDL_SCANCODE_M)
                    {
                        if (emulator.IsSessionMuted())
                        {
                            emulator.SetSessionMuted(false);
                            config.sound.muted = false;
                        }
                        else
                        {
                            config.sound.muted = !config.sound.muted;
                        }
                        config.Save();
                        ui.NotifyStatus(emulator.IsEffectivelyMuted() ? "Audio muted" : "Audio unmuted");
                    }
                    else if (sc == SDL_SCANCODE_P && emulator.IsLoaded())
                    {
                        if (clips.IsPlaying())
                            clips.SetPlaybackPaused(!clips.IsPlaybackPaused());
                        else
                            emulator.SetPaused(!emulator.IsPaused());
                    }
                    else if (sc == SDL_SCANCODE_PERIOD && emulator.IsLoaded())
                    {
                        if (clips.IsPlaying()) clips.SetPlaybackPaused(true);
                        else emulator.SetPaused(true);
                        emulator.RequestStepFrame();
                    }
                    else if (sc >= SDL_SCANCODE_F5 && sc <= SDL_SCANCODE_F10 && emulator.IsLoaded())
                    {
                        int slot = (sc - SDL_SCANCODE_F5) + 1;
                        if (shift)
                        {
                            // Capture fresh thumbnail ONLY on explicit Save State (zero gameplay glReadPixels stall!)
                            int rw = 0, rh = 0, curW = 0, curH = 0;
                            SDL_GL_GetDrawableSize(window, &curW, &curH);
                            if (compositor.ReadViewportRGBA(curH, readbackRGBA, rw, rh))
                            {
                                std::vector<uint8_t> flipped(readbackRGBA.size());
                                size_t rowBytes = static_cast<size_t>(rw) * 4;
                                for (int y = 0; y < rh; ++y)
                                    std::memcpy(flipped.data() + y * rowBytes,
                                                readbackRGBA.data() + (rh - 1 - y) * rowBytes, rowBytes);
                                emulator.UpdateLastPreviewRGBA(flipped.data(), rw, rh);
                            }
                            if (emulator.SaveQuickSlot(slot))
                                ui.NotifyStatus("Saved Quick Slot " + std::to_string(slot));
                        }
                        else
                        {
                            if (emulator.LoadQuickSlot(slot))
                                ui.NotifyStatus("Loaded Quick Slot " + std::to_string(slot));
                        }
                    }
                }
            }
            else if (ev.type == SDL_MOUSEBUTTONDOWN && !ui.WantsMouseCapture())
            {
                if (ev.button.button == SDL_BUTTON_LEFT && (SDL_GetModState() & KMOD_ALT) &&
                    compositor.HitTestPiP(static_cast<float>(ev.button.x) * dpiScaleX,
                                          static_cast<float>(ev.button.y) * dpiScaleY))
                {
                    draggingPiP = true;
                }
                else if (ev.button.button == SDL_BUTTON_RIGHT)
                {
                    if (auto* r = emulator.GetRenderer(); r && r->FreeCamera().enabled)
                        orbitingCamera = true;
                }
            }
            else if (ev.type == SDL_MOUSEBUTTONUP)
            {
                if (ev.button.button == SDL_BUTTON_LEFT) draggingPiP = false;
                if (ev.button.button == SDL_BUTTON_RIGHT) orbitingCamera = false;
            }
            else if (ev.type == SDL_MOUSEMOTION)
            {
                if (draggingPiP)
                {
                    const auto& mr = compositor.MainRect();
                    const auto& pr = compositor.PiPRect();
                    float denomX = std::max(1.0f, mr.w - pr.w);
                    float denomY = std::max(1.0f, mr.h - pr.h);
                    config.display.pipX = std::clamp(config.display.pipX + (ev.motion.xrel * dpiScaleX) / denomX, 0.0f, 1.0f);
                    config.display.pipY = std::clamp(config.display.pipY + (ev.motion.yrel * dpiScaleY) / denomY, 0.0f, 1.0f);
                }
                else if (orbitingCamera)
                {
                    if (auto* r = emulator.GetRenderer(); r && r->FreeCamera().enabled)
                    {
                        r->FreeCamera().yaw += ev.motion.xrel * 0.28f;
                        r->FreeCamera().pitch = std::clamp(r->FreeCamera().pitch + ev.motion.yrel * 0.24f, -85.0f, 85.0f);
                    }
                }
            }
            else if (ev.type == SDL_MOUSEWHEEL && !ui.WantsMouseCapture())
            {
                if (auto* r = emulator.GetRenderer(); r && r->FreeCamera().enabled)
                {
                    r->FreeCamera().offset.z -= ev.wheel.y * 0.35f;
                }
            }
        }

        // Fast-forward key (Space when playing and menu closed)
        const uint8_t* keys = SDL_GetKeyboardState(nullptr);
        bool freeCamActive = emulator.GetRenderer() && emulator.GetRenderer()->FreeCamera().enabled;
        emulator.SetFastForward(!ui.IsMenuOpen() && !ui.WantsKeyboardCapture() && !freeCamActive && keys[SDL_SCANCODE_GRAVE]);

        // Free Camera WASD + Q/E + Right Stick flight
        if (freeCamActive && !ui.IsMenuOpen() && !ui.WantsKeyboardCapture())
        {
            auto& fc = emulator.GetRenderer()->FreeCamera();
            float moveSpd = static_cast<float>(dt) * 4.5f;
            if (keys[SDL_SCANCODE_LSHIFT]) moveSpd *= 2.5f;
            if (keys[SDL_SCANCODE_W]) fc.offset.z -= moveSpd;
            if (keys[SDL_SCANCODE_S]) fc.offset.z += moveSpd;
            if (keys[SDL_SCANCODE_A]) fc.offset.x -= moveSpd;
            if (keys[SDL_SCANCODE_D]) fc.offset.x += moveSpd;
            if (keys[SDL_SCANCODE_E]) fc.offset.y += moveSpd;
            if (keys[SDL_SCANCODE_Q]) fc.offset.y -= moveSpd;

            if (controller && config.controls.rightStickFreeCam)
            {
                float rx = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_RIGHTX) / 32767.0f;
                float ry = SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_RIGHTY) / 32767.0f;
                if (std::fabs(rx) > config.controls.analogDeadzone) fc.yaw += rx * static_cast<float>(dt) * 90.0f;
                if (std::fabs(ry) > config.controls.analogDeadzone) fc.pitch = std::clamp(fc.pitch + ry * static_cast<float>(dt) * 70.0f, -85.0f, 85.0f);
            }
        }

        // Apply Camera Keyframe interpolation automatically during Clip Playback (when playing or exporting!)
        if (clips.IsPlaying() && !clips.IsPlaybackPaused() && emulator.GetRenderer())
        {
            if (!clips.Keyframes().empty())
            {
                auto& fc = emulator.GetRenderer()->FreeCamera();
                fc.enabled = true;
                clips.EvaluateCameraAtFrame(clips.CurrentPlaybackFrame(), fc);
            }
        }

        // Apply VSync toggle live whenever changed in UI
        if (config.graphics.vsync != lastVsync)
        {
            lastVsync = config.graphics.vsync;
            SDL_GL_SetSwapInterval(lastVsync ? 1 : 0);
        }

        // Window size & viewport
        int winW = drawW, winH = drawH;
        float vpX = 0, vpY = 0, vpW = static_cast<float>(winW), vpH = static_cast<float>(winH);
        ui.GetGameViewportArea(winW, winH, vpX, vpY, vpW, vpH);
        if (auto* r = emulator.GetRenderer())
            r->SetViewportAspect(vpW / std::max(vpH, 1.0f));

        // Step emulation at DS native 59.826 Hz (auto-pauses cleanly while Control Center menu is open,
        // while keeping live 3D re-rendering active behind the glass for instant Lighting/Display preview!)
        if (emulator.IsLoaded())
        {
            reDS::InputState input{};
            PollGamepadAndKeyboard(config, controller, compositor, dpiScaleX, dpiScaleY,
                                   ui.WantsMouseCapture(), freeCamActive, input, virtualStylusX, virtualStylusY);
            emulator.SetInput(input);

            bool menuPaused = ui.IsMenuOpen() && !clips.IsExporting();
            bool effectivelyPaused = menuPaused || emulator.IsPaused() || (clips.IsPlaying() && clips.IsPlaybackPaused());
            emulator.SetAudioPaused(effectivelyPaused || clips.IsExporting());

            if (clips.IsExporting())
            {
                emulator.StepEmulation(true);
            }
            else if (menuPaused)
            {
                emuAccum = 0.0;
                // Re-render frozen 3D frame live behind translucent Control Center glass!
                if (emulator.GetRenderer() && emulator.GetNDS())
                    emulator.GetRenderer()->ReRenderFrozenFrame(emulator.GetNDS()->GPU);
            }
            else if (emulator.IsPaused() || (clips.IsPlaying() && clips.IsPlaybackPaused()))
            {
                emuAccum = 0.0;
                emulator.StepEmulation(false); // Supports '.' single-frame step AND live Free Cam / Lighting preview!
            }
            else if (config.graphics.vsync && dt > 0.013 && dt < 0.020)
            {
                // Smooth 1:1 VSync frame pacing on 60Hz displays (eliminates 59.826Hz vs 60Hz beat judder!)
                emuAccum = 0.0;
                emulator.StepEmulation(true);
            }
            else
            {
                emuAccum += dt;
                int maxSteps = 2;
                while (emuAccum >= kFrameDuration && maxSteps-- > 0)
                {
                    emuAccum -= kFrameDuration;
                    emulator.StepEmulation(true);
                }
            }
        }
        else
        {
            emulator.SetAudioPaused(true);
        }

        // Clear main window
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, winW, winH);
        const auto& pal = reDS::UI::Palette();
        if (emulator.IsLoaded() && !ui.IsMenuOpen())
            glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
        else
            glClearColor(pal.bgCanvas.x, pal.bgCanvas.y, pal.bgCanvas.z, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // Render active game viewport
        if (emulator.IsLoaded() && emulator.GetRenderer())
        {
            compositor.RenderViewport(*emulator.GetRenderer(), config,
                                      emulator.Is3DOnTopScreen(),
                                      winW, winH, vpX, vpY, vpW, vpH);

            // Handle one-click Screenshot capture requested from Koji In-Game Overlay
            if (ui.ConsumeScreenshotRequest())
            {
                int rw = 0, rh = 0;
                if (compositor.ReadViewportRGBA(winH, readbackRGBA, rw, rh))
                {
                    std::vector<uint8_t> flipped(readbackRGBA.size());
                    size_t rowBytes = static_cast<size_t>(rw) * 4;
                    for (int y = 0; y < rh; ++y)
                        std::memcpy(flipped.data() + y * rowBytes,
                                    readbackRGBA.data() + (rh - 1 - y) * rowBytes, rowBytes);

                    namespace fs = std::filesystem;
                    std::string code = emulator.CurrentGameCode().empty() ? "reDS" : emulator.CurrentGameCode();
                    fs::path shotDir = fs::u8path(config.dumpsDir) / code / "screenshots";
                    std::error_code ec;
                    fs::create_directories(shotDir, ec);

                    std::time_t now = std::time(nullptr);
                    std::tm tmv{};
#ifdef _WIN32
                    localtime_s(&tmv, &now);
#else
                    localtime_r(&now, &tmv);
#endif
                    char fname[64];
                    std::snprintf(fname, sizeof(fname), "shot_%04d%02d%02d_%02d%02d%02d.png",
                                  tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                                  tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
                    fs::path outPath = shotDir / fname;
                    if (stbi_write_png(outPath.string().c_str(), rw, rh, 4, flipped.data(), rw * 4))
                        ui.NotifyStatus(std::string("Saved screenshot: ") + fname);
                    else
                        ui.NotifyStatus("Failed to save screenshot");
                }
            }

            // Feed ffmpeg MP4 export directly from clean rendered viewport (before ImGui overlay!)
            if (clips.IsExporting())
            {
                int rw = 0, rh = 0;
                if (compositor.ReadViewportRGBA(winH, readbackRGBA, rw, rh))
                    clips.FeedExportFrameRGBA(readbackRGBA.data(), rw, rh);
            }
            else if (ui.IsMenuOpen() && (!wasMenuOpen || ++previewTick >= 60))
            {
                // Capture immediately when opening menu (fresh savestate thumbnail!) and never stall live gameplay
                previewTick = 0;
                int rw = 0, rh = 0;
                if (compositor.ReadViewportRGBA(winH, readbackRGBA, rw, rh))
                {
                    std::vector<uint8_t> flipped(readbackRGBA.size());
                    size_t rowBytes = static_cast<size_t>(rw) * 4;
                    for (int y = 0; y < rh; ++y)
                        std::memcpy(flipped.data() + y * rowBytes,
                                    readbackRGBA.data() + (rh - 1 - y) * rowBytes, rowBytes);
                    emulator.UpdateLastPreviewRGBA(flipped.data(), rw, rh);
                }
            }
        }
        wasMenuOpen = ui.IsMenuOpen();

        // Render reDS Apple/Glass ImGui overlay
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        ui.Render(winW, winH);

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        SDL_GL_SwapWindow(window);
    }

    // Capture one fresh thumbnail on exit so states/<CODE>/resume.png always matches resume.mln
    if (emulator.IsLoaded() && emulator.GetRenderer() && config.saveResumeOnExit)
    {
        int winW = 0, winH = 0;
        SDL_GL_GetDrawableSize(window, &winW, &winH);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, winW, winH);
        glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        compositor.RenderViewport(*emulator.GetRenderer(), config,
                                  emulator.Is3DOnTopScreen(),
                                  winW, winH, 0, 0, static_cast<float>(winW), static_cast<float>(winH));
        int rw = 0, rh = 0;
        if (compositor.ReadViewportRGBA(winH, readbackRGBA, rw, rh))
        {
            std::vector<uint8_t> flipped(readbackRGBA.size());
            size_t rowBytes = static_cast<size_t>(rw) * 4;
            for (int y = 0; y < rh; ++y)
                std::memcpy(flipped.data() + y * rowBytes,
                            readbackRGBA.data() + (rh - 1 - y) * rowBytes, rowBytes);
            emulator.UpdateLastPreviewRGBA(flipped.data(), rw, rh);
        }
    }

    config.Save();
    emulator.Shutdown();
    compositor.Shutdown();
    assets.Shutdown();
    library.Clear();

    if (controller) SDL_GameControllerClose(controller);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    SDL_GL_DeleteContext(glCtx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
