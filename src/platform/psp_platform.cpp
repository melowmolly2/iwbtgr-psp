#include "platform.h"
#include "audio_common.h"
#include "../core/font8x8.h"

#ifdef IWBTGR_PLATFORM_PSP

#include <pspaudio.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspgum.h>
#include <pspkernel.h>
#include <psppower.h>
#include <vorbis/vorbisfile.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <unordered_map>
#include <vector>

PSP_MODULE_INFO("IWBTGR", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

namespace {

static volatile int g_running = 1;

static int exit_callback(int arg1, int arg2, void* common) {
    (void)arg1; (void)arg2; (void)common;
    g_running = 0;
    return 0;
}

static int callback_thread(SceSize args, void* argp) {
    (void)args; (void)argp;
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, nullptr);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

static void setup_callbacks() {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, nullptr);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, nullptr);
    }
}

static unsigned int __attribute__((aligned(16))) g_list[131072]; // 512 KB

static inline bool gu_has_space(size_t bytes) {
    int used = sceGuCheckList();
    return (used >= 0) && (size_t(used) + bytes + 4096u < sizeof(g_list));
}

struct PspTexture {
    bool valid = false;
    uint16_t tex_w = 0;
    uint16_t tex_h = 0;
    uint8_t format = 0;
    uint8_t* palette = nullptr; // 16-byte aligned, 1024 bytes for T8_CLUT
    uint8_t* pixels = nullptr;  // 16-byte aligned
};

static std::vector<PspTexture> g_textures;
static int g_bound_tex = -1;
static iwbtgr::ViewportRect g_vp = {61, 0, 358, 272};

// Strictly ordered for GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D
struct TexColorVertex2D {
    float u, v;
    uint32_t color;
    int16_t x, y, z;
    int16_t pad;
};

struct ColorVertex2D {
    uint32_t color;
    int16_t x, y, z;
    int16_t pad;
};

static bool bind_texture(int tex_id) {
    if (tex_id < 0 || tex_id >= int(g_textures.size())) return false;
    const PspTexture& t = g_textures[tex_id];
    if (!t.valid || !t.pixels) return false;
    if (tex_id == g_bound_tex) return true;

    if (t.format == iwbtgr::PTEX_T8_CLUT && t.palette) {
        sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
        sceGuClutLoad(256 / 8, t.palette);
        sceGuTexMode(GU_PSM_T8, 0, 0, 0);
    } else {
        sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    }
    sceGuTexImage(0, t.tex_w, t.tex_h, t.tex_w, t.pixels);
    sceGuTexFlush();
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    g_bound_tex = tex_id;
    return true;
}

} // namespace

namespace iwbtgr {

static const int BUF_WIDTH = 512;

bool plat_init(const char* window_title) {
    (void)window_title;
    setup_callbacks();
    scePowerSetClockFrequency(333, 333, 166);

    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    void* fbp0 = reinterpret_cast<void*>(uintptr_t(0x000000));
    void* fbp1 = reinterpret_cast<void*>(uintptr_t(BUF_WIDTH * PSP_H * 4));
    void* zbp  = reinterpret_cast<void*>(uintptr_t(BUF_WIDTH * PSP_H * 4 * 2));

    sceGuInit();
    sceGuStart(GU_DIRECT, g_list);
    sceGuDrawBuffer(GU_PSM_8888, fbp0, BUF_WIDTH);
    sceGuDispBuffer(PSP_W, PSP_H, fbp1, BUF_WIDTH);
    sceGuDepthBuffer(zbp, BUF_WIDTH);
    sceGuOffset(2048 - (PSP_W / 2), 2048 - (PSP_H / 2));
    sceGuViewport(2048, 2048, PSP_W, PSP_H);
    sceGuScissor(0, 0, PSP_W, PSP_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_TRUE);
    sceGuFrontFace(GU_CW);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuEnable(GU_ALPHA_TEST);
    sceGuAlphaFunc(GU_GREATER, 0, 0xFF);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuClearColor(make_rgba(0, 0, 0, 255));
    sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuFinish();
    sceGuSync(0, 0);

    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    return true;
}

void plat_shutdown() {
    plat_free_textures();
    sceGuTerm();
    sceKernelExitGame();
}

bool plat_should_quit() {
    return g_running == 0;
}

uint32_t plat_poll_input() {
    SceCtrlData pad;
    sceCtrlReadBufferPositive(&pad, 1);
    uint32_t b = 0;
    if (pad.Buttons & PSP_CTRL_LEFT)     b |= BTN_LEFT;
    if (pad.Buttons & PSP_CTRL_RIGHT)    b |= BTN_RIGHT;
    if (pad.Buttons & PSP_CTRL_UP)       b |= BTN_UP;
    if (pad.Buttons & PSP_CTRL_DOWN)     b |= BTN_DOWN;
    if (pad.Lx < 80)                     b |= BTN_LEFT;
    if (pad.Lx > 175)                    b |= BTN_RIGHT;
    if (pad.Ly < 80)                     b |= BTN_UP;
    if (pad.Ly > 175)                    b |= BTN_DOWN;
    if (pad.Buttons & PSP_CTRL_CROSS)    b |= BTN_JUMP;
    if (pad.Buttons & PSP_CTRL_SQUARE)   b |= BTN_SHOOT;
    if (pad.Buttons & (PSP_CTRL_TRIANGLE | PSP_CTRL_LTRIGGER)) b |= BTN_RESTART;
    if (pad.Buttons & PSP_CTRL_CIRCLE)   b |= BTN_SKIP;
    if (pad.Buttons & PSP_CTRL_START)    b |= BTN_PAUSE;
    if (pad.Buttons & PSP_CTRL_SELECT)   b |= BTN_TOGGLE_ASPECT;
    if (pad.Buttons & PSP_CTRL_RTRIGGER) b |= BTN_DEBUG;
    return b;
}

bool plat_upload_texture(int tex_id, const PtexImage& img) {
    if (tex_id < 0 || img.tex_w == 0 || img.tex_h == 0 || img.pixels.empty()) return false;
    if (img.format != PTEX_T8_CLUT && img.format != PTEX_RGBA8888) return false;
    if (img.format == PTEX_T8_CLUT && img.palette.size() < 1024u) return false;
    if (int(g_textures.size()) <= tex_id) g_textures.resize(tex_id + 1);
    PspTexture& t = g_textures[tex_id];
    t.valid = false;
    if (g_bound_tex == tex_id) g_bound_tex = -1;
    if (t.palette) { std::free(t.palette); t.palette = nullptr; }
    if (t.pixels) { std::free(t.pixels); t.pixels = nullptr; }

    t.tex_w = img.tex_w;
    t.tex_h = img.tex_h;
    t.format = img.format;

    if (!img.palette.empty()) {
        t.palette = static_cast<uint8_t*>(memalign(16, img.palette.size()));
        if (!t.palette) return false;
        std::memcpy(t.palette, img.palette.data(), img.palette.size());
    }
    t.pixels = static_cast<uint8_t*>(memalign(16, img.pixels.size()));
    if (!t.pixels) {
        if (t.palette) { std::free(t.palette); t.palette = nullptr; }
        t.tex_w = 0;
        t.tex_h = 0;
        t.format = 0;
        return false;
    }
    std::memcpy(t.pixels, img.pixels.data(), img.pixels.size());
    t.valid = true;

    sceKernelDcacheWritebackAll();
    return true;
}

bool plat_upload_ptex_file(int tex_id, const std::string& full_path,
                           uint16_t& out_src_w, uint16_t& out_src_h, size_t& out_ram_bytes) {
    if (tex_id < 0) return false;
    FILE* f = std::fopen(full_path.c_str(), "rb");
    if (!f) return false;

    PtexHeader hdr;
    if (std::fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        std::memcmp(hdr.magic, "PTEX", 4) != 0 ||
        hdr.tex_w == 0 || hdr.tex_h == 0 ||
        (hdr.format != PTEX_T8_CLUT && hdr.format != PTEX_RGBA8888)) {
        std::fclose(f);
        return false;
    }

    size_t count = size_t(hdr.tex_w) * size_t(hdr.tex_h);
    size_t expected_pix = (hdr.format == PTEX_T8_CLUT) ? count : (count * 4u);
    if ((hdr.format == PTEX_T8_CLUT && hdr.palette_size < 1024u) ||
        hdr.pixel_size < expected_pix || hdr.pixel_size == 0u) {
        std::fclose(f);
        return false;
    }

    if (int(g_textures.size()) <= tex_id) g_textures.resize(tex_id + 1);
    PspTexture& t = g_textures[tex_id];
    t.valid = false;
    if (g_bound_tex == tex_id) g_bound_tex = -1;
    if (t.palette) { std::free(t.palette); t.palette = nullptr; }
    if (t.pixels) { std::free(t.pixels); t.pixels = nullptr; }

    if (hdr.palette_size > 0) {
        t.palette = static_cast<uint8_t*>(memalign(16, size_t(hdr.palette_size)));
        if (!t.palette || std::fread(t.palette, 1, size_t(hdr.palette_size), f) != size_t(hdr.palette_size)) {
            if (t.palette) { std::free(t.palette); t.palette = nullptr; }
            std::fclose(f);
            return false;
        }
    }

    t.pixels = static_cast<uint8_t*>(memalign(16, size_t(hdr.pixel_size)));
    if (!t.pixels || std::fread(t.pixels, 1, size_t(hdr.pixel_size), f) != size_t(hdr.pixel_size)) {
        if (t.palette) { std::free(t.palette); t.palette = nullptr; }
        if (t.pixels) { std::free(t.pixels); t.pixels = nullptr; }
        std::fclose(f);
        return false;
    }
    std::fclose(f);

    t.tex_w = hdr.tex_w;
    t.tex_h = hdr.tex_h;
    t.format = hdr.format;
    t.valid = true;
    sceKernelDcacheWritebackAll();

    out_src_w = hdr.src_w;
    out_src_h = hdr.src_h;
    out_ram_bytes = size_t(hdr.palette_size) + size_t(hdr.pixel_size);
    return true;
}

void plat_free_texture(int tex_id) {
    if (tex_id < 0 || tex_id >= int(g_textures.size())) return;
    PspTexture& t = g_textures[tex_id];
    if (t.palette) { std::free(t.palette); t.palette = nullptr; }
    if (t.pixels) { std::free(t.pixels); t.pixels = nullptr; }
    t.tex_w = 0;
    t.tex_h = 0;
    t.format = 0;
    t.valid = false;
    if (g_bound_tex == tex_id) g_bound_tex = -1;
}

void plat_free_textures() {
    for (size_t i = 0; i < g_textures.size(); ++i) {
        if (g_textures[i].palette) std::free(g_textures[i].palette);
        if (g_textures[i].pixels) std::free(g_textures[i].pixels);
    }
    g_textures.clear();
    g_bound_tex = -1;
}

void plat_begin_frame(uint32_t clear_rgba, DisplayMode mode) {
    g_vp = compute_viewport(mode);
    g_bound_tex = -1;

    sceGuStart(GU_DIRECT, g_list);
    sceGuScissor(0, 0, PSP_W, PSP_H);
    sceGuClearColor(make_rgba(0, 0, 0, 255));
    sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuScissor(g_vp.x, g_vp.y, g_vp.x + g_vp.w, g_vp.y + g_vp.h);
    if (clear_rgba != make_rgba(0, 0, 0, 255)) {
        sceGuClearColor(clear_rgba);
        sceGuClear(GU_COLOR_BUFFER_BIT);
    }
}

void plat_draw_rect_grad(float x, float y, float w, float h, uint32_t c_top, uint32_t c_bot) {
    if (w <= 0.0f || h <= 0.0f) return;
    float sx0 = float(g_vp.x) + x * float(g_vp.w) / float(iwbtgr::VIRTUAL_W);
    float sy0 = float(g_vp.y) + y * float(g_vp.h) / float(iwbtgr::VIRTUAL_H);
    float sx1 = float(g_vp.x) + (x + w) * float(g_vp.w) / float(iwbtgr::VIRTUAL_W);
    float sy1 = float(g_vp.y) + (y + h) * float(g_vp.h) / float(iwbtgr::VIRTUAL_H);
    if (sx1 <= 0.0f || sy1 <= 0.0f || sx0 >= float(PSP_W) || sy0 >= float(PSP_H)) return;
    float span_y = sy1 - sy0;
    if (span_y <= 0.001f) return;

    float cy0 = std::max(0.0f, std::min(float(PSP_H), sy0));
    float cy1 = std::max(0.0f, std::min(float(PSP_H), sy1));
    int16_t x0 = int16_t(std::max(0.0f, std::min(float(PSP_W), std::floor(sx0 + 0.5f))));
    int16_t y0 = int16_t(std::max(0.0f, std::min(float(PSP_H), std::floor(cy0 + 0.5f))));
    int16_t x1 = int16_t(std::max(0.0f, std::min(float(PSP_W), std::floor(sx1 + 0.5f))));
    int16_t y1 = int16_t(std::max(0.0f, std::min(float(PSP_H), std::floor(cy1 + 0.5f))));
    if (x1 <= x0 || y1 <= y0) return;
    if (!gu_has_space(4u * sizeof(ColorVertex2D))) return;

    auto lerp_rgba = [](uint32_t ca, uint32_t cb, float t) -> uint32_t {
        float r = float(ca & 0xFFu) + (float(cb & 0xFFu) - float(ca & 0xFFu)) * t;
        float g = float((ca >> 8) & 0xFFu) + (float((cb >> 8) & 0xFFu) - float((ca >> 8) & 0xFFu)) * t;
        float b = float((ca >> 16) & 0xFFu) + (float((cb >> 16) & 0xFFu) - float((ca >> 16) & 0xFFu)) * t;
        float a = float((ca >> 24) & 0xFFu) + (float((cb >> 24) & 0xFFu) - float((ca >> 24) & 0xFFu)) * t;
        return make_rgba(uint8_t(std::max(0.0f, std::min(255.0f, r))),
                         uint8_t(std::max(0.0f, std::min(255.0f, g))),
                         uint8_t(std::max(0.0f, std::min(255.0f, b))),
                         uint8_t(std::max(0.0f, std::min(255.0f, a))));
    };
    float t0 = std::max(0.0f, std::min(1.0f, (cy0 - sy0) / span_y));
    float t1 = std::max(0.0f, std::min(1.0f, (cy1 - sy0) / span_y));
    uint32_t ct = lerp_rgba(c_top, c_bot, t0);
    uint32_t cb = lerp_rgba(c_top, c_bot, t1);

    sceGuDisable(GU_TEXTURE_2D);
    ColorVertex2D* v = static_cast<ColorVertex2D*>(sceGuGetMemory(4 * sizeof(ColorVertex2D)));
    v[0] = {ct, x0, y0, 0, 0};
    v[1] = {ct, x1, y0, 0, 0};
    v[2] = {cb, x0, y1, 0, 0};
    v[3] = {cb, x1, y1, 0, 0};
    sceGuDrawArray(GU_TRIANGLE_STRIP, GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 4, nullptr, v);
    sceGuEnable(GU_TEXTURE_2D);
}

void plat_draw_rect_screen(int sx, int sy, int sw, int sh, uint32_t rgba) {
    int x0 = std::max(0, sx);
    int y0 = std::max(0, sy);
    int x1 = std::min(PSP_W, sx + sw);
    int y1 = std::min(PSP_H, sy + sh);
    if (x1 <= x0 || y1 <= y0) return;
    if (!gu_has_space(2u * sizeof(ColorVertex2D))) return;

    sceGuScissor(0, 0, PSP_W, PSP_H);
    sceGuDisable(GU_TEXTURE_2D);
    ColorVertex2D* v = static_cast<ColorVertex2D*>(sceGuGetMemory(2 * sizeof(ColorVertex2D)));
    v[0] = {rgba, int16_t(x0), int16_t(y0), 0, 0};
    v[1] = {rgba, int16_t(x1), int16_t(y1), 0, 0};
    sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, nullptr, v);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuScissor(g_vp.x, g_vp.y, g_vp.x + g_vp.w, g_vp.y + g_vp.h);
}

void plat_draw_tex_region(int tex_id, int u, int v, int sw, int sh,
                          float dx, float dy, float dw, float dh,
                          bool flip_x, bool flip_y, uint32_t tint_rgba) {
    if (dw <= 0.0f || dh <= 0.0f || sw <= 0 || sh <= 0) return;
    float sx0 = float(g_vp.x) + dx * float(g_vp.w) / float(iwbtgr::VIRTUAL_W);
    float sy0 = float(g_vp.y) + dy * float(g_vp.h) / float(iwbtgr::VIRTUAL_H);
    float sx1 = float(g_vp.x) + (dx + dw) * float(g_vp.w) / float(iwbtgr::VIRTUAL_W);
    float sy1 = float(g_vp.y) + (dy + dh) * float(g_vp.h) / float(iwbtgr::VIRTUAL_H);
    if (sx1 <= 0.0f || sy1 <= 0.0f || sx0 >= float(PSP_W) || sy0 >= float(PSP_H)) return;

    float fu0 = float(flip_x ? (u + sw) : u);
    float fu1 = float(flip_x ? u : (u + sw));
    float fv0 = float(flip_y ? (v + sh) : v);
    float fv1 = float(flip_y ? v : (v + sh));

    float span_x = sx1 - sx0;
    float span_y = sy1 - sy0;
    if (span_x <= 0.001f || span_y <= 0.001f) return;

    // Clip against [0, PSP_W] x [0, PSP_H] so GU_TRANSFORM_2D never receives negative coords
    if (sx0 < 0.0f) {
        float t = (0.0f - sx0) / span_x;
        fu0 = fu0 + (fu1 - fu0) * t;
        sx0 = 0.0f;
    }
    if (sx1 > float(PSP_W)) {
        float t = (float(PSP_W) - sx0) / (sx1 - sx0);
        fu1 = fu0 + (fu1 - fu0) * t;
        sx1 = float(PSP_W);
    }
    if (sy0 < 0.0f) {
        float t = (0.0f - sy0) / span_y;
        fv0 = fv0 + (fv1 - fv0) * t;
        sy0 = 0.0f;
    }
    if (sy1 > float(PSP_H)) {
        float t = (float(PSP_H) - sy0) / (sy1 - sy0);
        fv1 = fv0 + (fv1 - fv0) * t;
        sy1 = float(PSP_H);
    }

    int ix0 = std::max(0, std::min(PSP_W, int(std::floor(sx0 + 0.5f))));
    int iy0 = std::max(0, std::min(PSP_H, int(std::floor(sy0 + 0.5f))));
    int ix1 = std::max(0, std::min(PSP_W, int(std::floor(sx1 + 0.5f))));
    int iy1 = std::max(0, std::min(PSP_H, int(std::floor(sy1 + 0.5f))));
    if (ix1 <= ix0 || iy1 <= iy0) return;
    if (!bind_texture(tex_id)) return;

    const int SLICE_W = 64;
    int width = ix1 - ix0;
    int slices = (width + SLICE_W - 1) / SLICE_W;
    size_t vbytes = size_t(slices) * 2u * sizeof(TexColorVertex2D);
    if (!gu_has_space(vbytes)) return;

    TexColorVertex2D* vt = static_cast<TexColorVertex2D*>(sceGuGetMemory(vbytes));
    for (int s = 0; s < slices; ++s) {
        int x0 = ix0 + s * SLICE_W;
        int x1 = std::min(ix1, x0 + SLICE_W);
        float t0 = float(x0 - ix0) / float(width);
        float t1 = float(x1 - ix0) / float(width);
        float su0 = fu0 + (fu1 - fu0) * t0;
        float su1 = fu0 + (fu1 - fu0) * t1;
        vt[s * 2 + 0] = {su0, fv0, tint_rgba, int16_t(x0), int16_t(iy0), 0, 0};
        vt[s * 2 + 1] = {su1, fv1, tint_rgba, int16_t(x1), int16_t(iy1), 0, 0};
    }
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D,
                   slices * 2, nullptr, vt);
}

void plat_draw_text_screen(int sx, int sy, const char* text, uint32_t rgba, int scale) {
    if (!text || !text[0] || scale <= 0) return;

    int run_count = 0;
    int cx = sx;
    for (const char* p = text; *p; ++p) {
        unsigned char ch = static_cast<unsigned char>(*p);
        if (ch >= 32 && ch <= 126) {
            const uint8_t* glyph = FONT8X8_DATA[ch - 32];
            for (int row = 0; row < 8; ++row) {
                int ry0 = std::max(0, sy + row * scale);
                int ry1 = std::min(PSP_H, sy + (row + 1) * scale);
                if (ry1 <= ry0) continue;
                uint8_t bits = glyph[row];
                int col = 0;
                while (col < 8) {
                    if (!(bits & (0x80 >> col))) { ++col; continue; }
                    int c0 = col;
                    while (col < 8 && (bits & (0x80 >> col))) ++col;
                    int rx0 = std::max(0, cx + c0 * scale);
                    int rx1 = std::min(PSP_W, cx + col * scale);
                    if (rx1 > rx0) ++run_count;
                }
            }
        }
        cx += 8 * scale;
    }
    if (run_count == 0) return;
    size_t vbytes = size_t(run_count) * 2u * sizeof(ColorVertex2D);
    if (!gu_has_space(vbytes)) return;

    sceGuScissor(0, 0, PSP_W, PSP_H);
    sceGuDisable(GU_TEXTURE_2D);
    ColorVertex2D* verts = static_cast<ColorVertex2D*>(sceGuGetMemory(vbytes));
    int idx = 0;
    cx = sx;
    for (const char* p = text; *p; ++p) {
        unsigned char ch = static_cast<unsigned char>(*p);
        if (ch >= 32 && ch <= 126) {
            const uint8_t* glyph = FONT8X8_DATA[ch - 32];
            for (int row = 0; row < 8; ++row) {
                int ry0 = std::max(0, sy + row * scale);
                int ry1 = std::min(PSP_H, sy + (row + 1) * scale);
                if (ry1 <= ry0) continue;
                uint8_t bits = glyph[row];
                int col = 0;
                while (col < 8) {
                    if (!(bits & (0x80 >> col))) { ++col; continue; }
                    int c0 = col;
                    while (col < 8 && (bits & (0x80 >> col))) ++col;
                    int rx0 = std::max(0, cx + c0 * scale);
                    int rx1 = std::min(PSP_W, cx + col * scale);
                    if (rx1 > rx0) {
                        verts[idx++] = {rgba, int16_t(rx0), int16_t(ry0), 0, 0};
                        verts[idx++] = {rgba, int16_t(rx1), int16_t(ry1), 0, 0};
                    }
                }
            }
        }
        cx += 8 * scale;
    }
    sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, idx, nullptr, verts);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuScissor(g_vp.x, g_vp.y, g_vp.x + g_vp.w, g_vp.y + g_vp.h);
}

void plat_end_frame() {
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

bool plat_read_file(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz < 0) { std::fclose(f); return false; }
    out.resize(size_t(sz));
    size_t got = (sz > 0) ? std::fread(out.data(), 1, size_t(sz), f) : 0;
    std::fclose(f);
    return got == size_t(sz);
}

bool plat_write_file(const std::string& path, const void* data, size_t size) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    size_t put = (size > 0) ? std::fwrite(data, 1, size, f) : 0;
    std::fclose(f);
    return put == size;
}

uint64_t plat_get_time_us() {
    return uint64_t(sceKernelGetSystemTimeWide());
}

void plat_sleep_us(uint64_t us) {
    if (us > 0) sceKernelDelayThread(SceUInt(us));
}

void plat_save_screenshot(const char* bmp_path) {
    (void)bmp_path;
}

const char* plat_name() {
    return "PSP (MIPS/GU)";
}

static std::string g_psp_audio_root = "data";
static int g_psp_audio_ch = -1;
static SceUID g_psp_audio_thid = -1;
static SceUID g_psp_audio_sema = -1;
static volatile int g_psp_audio_running = 0;

static std::unordered_map<std::string, float> g_psp_loop_ms;
static std::unordered_map<std::string, float> g_psp_vol_map;
static std::unordered_set<std::string> g_psp_voices_set;
static bool g_psp_has_ext_audio = false;

static volatile int g_psp_bgm_vol = 70; // 0..100
static volatile int g_psp_sfx_vol = 80; // 0..100

struct CachedSfx {
    std::vector<int16_t> pcm; // stereo interleaved 44.1kHz
    std::string stream_ogg_path; // non-empty if long OGG -> stream via Channel B
    float gain = 0.7f;
    uint32_t last_use = 0;
};
static std::unordered_map<std::string, CachedSfx> g_psp_sfx_pcm;
static size_t g_psp_sfx_cache_bytes = 0;
static uint32_t g_psp_sfx_use_tick = 0;
static const size_t MAX_PSP_SFX_CACHE_BYTES = 2u * 1024u * 1024u; // 2 MB cap for PSP-1000

struct PspSfxVoice {
    const int16_t* data = nullptr;
    size_t total_frames = 0; // stereo frame count
    double pos_frame = 0.0;
    double step_frame = 1.0; // pitch multiplier
    float gain = 0.7f;
    bool active = false;
};
static const int MAX_PSP_VOICES = 8;
static PspSfxVoice g_psp_voices[MAX_PSP_VOICES];

// Channel A: Looping OGG BGM
static std::string g_psp_bgm_current;
static std::string g_psp_bgm_pending;
static float g_psp_bgm_pending_loop_ms = 0.0f;
static float g_psp_bgm_pending_gain = 0.7f;
static bool g_psp_bgm_dirty = false;
static bool g_psp_bgm_stop = false;
static volatile int g_psp_bgm_paused = 0;

// Channel B: Non-looping streaming OGG Jingle / Voice (important fanfares, 28.ogg, long voices)
static std::string g_psp_jingle_pending;
static float g_psp_jingle_pending_gain = 0.7f;
static bool g_psp_jingle_pending_important = false;
static bool g_psp_jingle_dirty = false;
static bool g_psp_jingle_stop = false;
static volatile int g_psp_important_active = 0;

static int16_t __attribute__((aligned(64))) g_audio_mix_buf[2][1024 * 2];

static bool psp_file_exists(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

static void psp_decode_ogg_chunk(OggVorbis_File& vf, bool& vf_open, int& vf_channels, long& vf_rate,
                                 int& cur_bit_sec, bool loop_enable, ogg_int64_t loop_pcm,
                                 int16_t* raw_ogg, int16_t* mix_out, float gain_scale,
                                 bool add_to_mix) {
    if (!vf_open) return;
    bool exact_44k = (vf_rate == 44100);
    int need_frames = exact_44k
                          ? 1024
                          : std::max(1, std::min(1024, int((int64_t(1024) * int64_t(vf_rate) + 22050) / 44100)));
    int bytes_per_frame = vf_channels * 2;
    int need_bytes = need_frames * bytes_per_frame;
    int got_bytes = 0;
    int bit_sec = 0;
    bool looped = false;
    int holes = 0;
    while (got_bytes < need_bytes) {
        long r = ov_read(&vf, reinterpret_cast<char*>(raw_ogg) + got_bytes,
                         need_bytes - got_bytes, 0, 2, 1, &bit_sec);
        if (r == 0) {
            if (!loop_enable) {
                ov_clear(&vf);
                vf_open = false;
                cur_bit_sec = -1;
                break;
            }
            ogg_int64_t target = (loop_pcm > 0) ? loop_pcm : 0;
            if (looped || ov_pcm_seek(&vf, target) != 0) {
                if (target > 0 && ov_pcm_seek(&vf, 0) == 0) {
                    looped = true;
                    continue;
                }
                break;
            }
            looped = true;
        } else if (r == OV_HOLE) {
            if (++holes > 8) break;
            continue;
        } else if (r < 0) {
            ov_clear(&vf);
            vf_open = false;
            cur_bit_sec = -1;
            break;
        } else {
            if (cur_bit_sec != -1 && bit_sec != cur_bit_sec) {
                vorbis_info* vi = ov_info(&vf, bit_sec);
                if (!vi || (vi->channels != 1 && vi->channels != 2) || vi->rate <= 0) {
                    ov_clear(&vf);
                    vf_open = false;
                    cur_bit_sec = -1;
                    break;
                }
                if (vi->channels != vf_channels || vi->rate != vf_rate) {
                    vf_channels = vi->channels;
                    vf_rate = vi->rate;
                    cur_bit_sec = bit_sec;
                    got_bytes += int(r);
                    break;
                }
            }
            cur_bit_sec = bit_sec;
            got_bytes += int(r);
        }
    }
    if (bytes_per_frame <= 0 || got_bytes <= 0) return;
    int got_frames = got_bytes / bytes_per_frame;
    int32_t g256 = int32_t(gain_scale * 256.0f);
    if (g256 < 0) g256 = 0;
    if (g256 > 512) g256 = 512;

    if (exact_44k) {
        for (int i = 0; i < got_frames && i < 1024; ++i) {
            int32_t l = (int32_t((vf_channels == 1) ? raw_ogg[i] : raw_ogg[i * 2]) * g256) >> 8;
            int32_t r = (int32_t((vf_channels == 1) ? raw_ogg[i] : raw_ogg[i * 2 + 1]) * g256) >> 8;
            if (add_to_mix) {
                l += int32_t(mix_out[i * 2]);
                r += int32_t(mix_out[i * 2 + 1]);
            }
            if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
            if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
            mix_out[i * 2] = int16_t(l);
            mix_out[i * 2 + 1] = int16_t(r);
        }
    } else if (got_frames > 0) {
        for (int i = 0; i < 1024; ++i) {
            float src_pos = (float(i) * float(got_frames - 1)) / 1023.0f;
            int i0 = int(src_pos);
            int i1 = std::min(got_frames - 1, i0 + 1);
            float frac = src_pos - float(i0);
            int16_t l0 = (vf_channels == 1) ? raw_ogg[i0] : raw_ogg[i0 * 2];
            int16_t r0 = (vf_channels == 1) ? raw_ogg[i0] : raw_ogg[i0 * 2 + 1];
            int16_t l1 = (vf_channels == 1) ? raw_ogg[i1] : raw_ogg[i1 * 2];
            int16_t r1 = (vf_channels == 1) ? raw_ogg[i1] : raw_ogg[i1 * 2 + 1];
            int32_t l = (int32_t(float(l0) + (float(l1) - float(l0)) * frac) * g256) >> 8;
            int32_t r = (int32_t(float(r0) + (float(r1) - float(r0)) * frac) * g256) >> 8;
            if (add_to_mix) {
                l += int32_t(mix_out[i * 2]);
                r += int32_t(mix_out[i * 2 + 1]);
            }
            if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
            if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
            mix_out[i * 2] = int16_t(l);
            mix_out[i * 2 + 1] = int16_t(r);
        }
    }
}

static int psp_audio_thread(SceSize args, void* argp) {
    (void)args; (void)argp;
    // Channel A: BGM
    OggVorbis_File bgm_vf;
    bool bgm_open = false;
    int bgm_ch = 2;
    long bgm_rate = 44100;
    int bgm_bit_sec = -1;
    ogg_int64_t bgm_loop_pcm = 0;
    float bgm_track_gain = 0.7f;

    // Channel B: Streaming jingle / voice
    OggVorbis_File jng_vf;
    bool jng_open = false;
    int jng_ch = 2;
    long jng_rate = 44100;
    int jng_bit_sec = -1;
    float jng_track_gain = 0.7f;
    bool jng_is_important = false;

    int buf_idx = 0;
    int16_t raw_ogg[1024 * 2];

    while (g_psp_audio_running) {
        bool do_bgm_stop = false;
        std::string next_bgm;
        float next_bgm_loop_ms = 0.0f;
        float next_bgm_gain = 0.7f;

        bool do_jng_stop = false;
        std::string next_jng;
        float next_jng_gain = 0.7f;
        bool next_jng_imp = false;

        if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
        if (g_psp_bgm_stop) {
            do_bgm_stop = true;
            g_psp_bgm_stop = false;
            g_psp_bgm_dirty = false;
        } else if (g_psp_bgm_dirty) {
            next_bgm = g_psp_bgm_pending;
            next_bgm_loop_ms = g_psp_bgm_pending_loop_ms;
            next_bgm_gain = g_psp_bgm_pending_gain;
            g_psp_bgm_dirty = false;
        }
        if (g_psp_jingle_stop) {
            do_jng_stop = true;
            g_psp_jingle_stop = false;
            g_psp_jingle_dirty = false;
        } else if (g_psp_jingle_dirty) {
            next_jng = g_psp_jingle_pending;
            next_jng_gain = g_psp_jingle_pending_gain;
            next_jng_imp = g_psp_jingle_pending_important;
            g_psp_jingle_dirty = false;
        }
        if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);

        if (do_bgm_stop && bgm_open) {
            ov_clear(&bgm_vf);
            bgm_open = false;
            bgm_bit_sec = -1;
        }
        if (!next_bgm.empty()) {
            if (bgm_open) {
                ov_clear(&bgm_vf);
                bgm_open = false;
                bgm_bit_sec = -1;
            }
            if (ov_fopen(next_bgm.c_str(), &bgm_vf) == 0) {
                vorbis_info* vi = ov_info(&bgm_vf, -1);
                if (vi && (vi->channels == 1 || vi->channels == 2) && vi->rate > 0) {
                    bgm_ch = vi->channels;
                    bgm_rate = vi->rate;
                    bgm_bit_sec = -1;
                    bgm_loop_pcm = (next_bgm_loop_ms > 0.0f)
                                       ? ogg_int64_t((double(next_bgm_loop_ms) * double(bgm_rate)) / 1000.0)
                                       : 0;
                    bgm_track_gain = next_bgm_gain;
                    bgm_open = true;
                } else {
                    ov_clear(&bgm_vf);
                }
            }
        }

        if (do_jng_stop && jng_open) {
            ov_clear(&jng_vf);
            jng_open = false;
            jng_bit_sec = -1;
            jng_is_important = false;
            g_psp_important_active = 0;
        }
        if (!next_jng.empty()) {
            if (jng_open) {
                ov_clear(&jng_vf);
                jng_open = false;
                jng_bit_sec = -1;
            }
            if (ov_fopen(next_jng.c_str(), &jng_vf) == 0) {
                vorbis_info* vi = ov_info(&jng_vf, -1);
                if (vi && (vi->channels == 1 || vi->channels == 2) && vi->rate > 0) {
                    jng_ch = vi->channels;
                    jng_rate = vi->rate;
                    jng_bit_sec = -1;
                    jng_track_gain = next_jng_gain;
                    jng_is_important = next_jng_imp;
                    jng_open = true;
                    g_psp_important_active = next_jng_imp ? 1 : 0;
                } else {
                    ov_clear(&jng_vf);
                    g_psp_important_active = 0;
                }
            } else {
                g_psp_important_active = 0;
            }
        }

        int16_t* out = g_audio_mix_buf[buf_idx];
        std::memset(out, 0, sizeof(g_audio_mix_buf[0]));

        // 1. Decode looping OGG BGM (Channel A)
        if (bgm_open && !g_psp_bgm_paused && g_psp_bgm_vol > 0) {
            float g = bgm_track_gain * (float(g_psp_bgm_vol) / 100.0f);
            psp_decode_ogg_chunk(bgm_vf, bgm_open, bgm_ch, bgm_rate, bgm_bit_sec,
                                 true, bgm_loop_pcm, raw_ogg, out, g, false);
        }

        // 2. Decode one-shot OGG Jingle / Voice (Channel B)
        if (jng_open) {
            float g = jng_track_gain * (float(g_psp_sfx_vol) / 100.0f);
            psp_decode_ogg_chunk(jng_vf, jng_open, jng_ch, jng_rate, jng_bit_sec,
                                 false, 0, raw_ogg, out, g, true);
            if (!jng_open && jng_is_important) {
                jng_is_important = false;
                g_psp_important_active = 0;
            }
        }

        // 3. Mix up to 8 active PCM SFX voices with pitch + volume (Channel C)
        float sfx_master = float(g_psp_sfx_vol) / 100.0f;
        if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
        for (int v = 0; v < MAX_PSP_VOICES; ++v) {
            PspSfxVoice& voice = g_psp_voices[v];
            if (!voice.active || !voice.data || voice.total_frames == 0) continue;
            int32_t vg256 = int32_t(voice.gain * sfx_master * 256.0f);
            if (vg256 <= 0) {
                voice.pos_frame += voice.step_frame * 1024.0;
                if (voice.pos_frame >= double(voice.total_frames)) voice.active = false;
                continue;
            }
            if (voice.step_frame == 1.0) {
                size_t pf = size_t(voice.pos_frame);
                size_t avail = (pf < voice.total_frames) ? (voice.total_frames - pf) : 0u;
                size_t count = std::min(size_t(1024u), avail);
                for (size_t i = 0; i < count; ++i) {
                    size_t si = (pf + i) * 2u;
                    int32_t ml = int32_t(out[i * 2u]) + ((int32_t(voice.data[si]) * vg256) >> 8);
                    int32_t mr = int32_t(out[i * 2u + 1u]) + ((int32_t(voice.data[si + 1u]) * vg256) >> 8);
                    if (ml > 32767) ml = 32767; else if (ml < -32768) ml = -32768;
                    if (mr > 32767) mr = 32767; else if (mr < -32768) mr = -32768;
                    out[i * 2u] = int16_t(ml);
                    out[i * 2u + 1u] = int16_t(mr);
                }
                voice.pos_frame = double(pf + count);
                if (pf + count >= voice.total_frames) voice.active = false;
            } else {
                for (size_t i = 0; i < 1024u; ++i) {
                    size_t pf = size_t(voice.pos_frame);
                    if (pf >= voice.total_frames) {
                        voice.active = false;
                        break;
                    }
                    size_t si = pf * 2u;
                    int32_t ml = int32_t(out[i * 2u]) + ((int32_t(voice.data[si]) * vg256) >> 8);
                    int32_t mr = int32_t(out[i * 2u + 1u]) + ((int32_t(voice.data[si + 1u]) * vg256) >> 8);
                    if (ml > 32767) ml = 32767; else if (ml < -32768) ml = -32768;
                    if (mr > 32767) mr = 32767; else if (mr < -32768) mr = -32768;
                    out[i * 2u] = int16_t(ml);
                    out[i * 2u + 1u] = int16_t(mr);
                    voice.pos_frame += voice.step_frame;
                }
            }
        }
        if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);

        if (sceAudioOutputBlocking(g_psp_audio_ch, PSP_AUDIO_VOLUME_MAX, out) < 0) {
            sceKernelDelayThread(10000);
        }
        buf_idx ^= 1;
    }

    if (bgm_open) ov_clear(&bgm_vf);
    if (jng_open) ov_clear(&jng_vf);
    return 0;
}

bool plat_audio_init(const std::string& data_root) {
    g_psp_audio_root = data_root.empty() ? "data" : data_root;
    g_psp_loop_ms.clear();
    g_psp_vol_map.clear();
    g_psp_voices_set.clear();
    g_psp_has_ext_audio = false;
    g_psp_bgm_paused = 0;
    g_psp_important_active = 0;

    std::vector<uint8_t> raw;
    if (plat_read_file(g_psp_audio_root + "/_loop.txt", raw)) {
        audio_util::parse_kv_bytes(raw, g_psp_loop_ms);
        g_psp_has_ext_audio = true;
    }
    raw.clear();
    if (plat_read_file(g_psp_audio_root + "/_volume.txt", raw)) {
        audio_util::parse_kv_bytes(raw, g_psp_vol_map);
        g_psp_has_ext_audio = true;
    }
    raw.clear();
    if (plat_read_file(g_psp_audio_root + "/_voices.txt", raw)) {
        audio_util::parse_list_bytes(raw, g_psp_voices_set);
        g_psp_has_ext_audio = true;
    }
    if (!g_psp_has_ext_audio) {
        if (psp_file_exists(g_psp_audio_root + "/jump1.wav") ||
            psp_file_exists(g_psp_audio_root + "/12.ogg")) {
            g_psp_has_ext_audio = true;
        }
    }

    if (g_psp_audio_ch < 0) {
        g_psp_audio_ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, 1024, PSP_AUDIO_FORMAT_STEREO);
    }
    if (g_psp_audio_ch < 0) return false;
    if (g_psp_audio_sema < 0) {
        g_psp_audio_sema = sceKernelCreateSema("iwbtgr_audio_sema", 0, 1, 1, nullptr);
        if (g_psp_audio_sema < 0) {
            sceAudioChRelease(g_psp_audio_ch);
            g_psp_audio_ch = -1;
            return false;
        }
    }
    if (!g_psp_audio_running) {
        g_psp_audio_thid = sceKernelCreateThread("iwbtgr_audio", psp_audio_thread, 0x12, 0x10000,
                                                 PSP_THREAD_ATTR_USER, nullptr);
        if (g_psp_audio_thid < 0) {
            sceKernelDeleteSema(g_psp_audio_sema);
            g_psp_audio_sema = -1;
            sceAudioChRelease(g_psp_audio_ch);
            g_psp_audio_ch = -1;
            return false;
        }
        g_psp_audio_running = 1;
        if (sceKernelStartThread(g_psp_audio_thid, 0, nullptr) < 0) {
            g_psp_audio_running = 0;
            sceKernelDeleteThread(g_psp_audio_thid);
            g_psp_audio_thid = -1;
            sceKernelDeleteSema(g_psp_audio_sema);
            g_psp_audio_sema = -1;
            sceAudioChRelease(g_psp_audio_ch);
            g_psp_audio_ch = -1;
            return false;
        }
    }
    return true;
}

void plat_audio_shutdown() {
    if (g_psp_audio_running) {
        g_psp_audio_running = 0;
        if (g_psp_audio_thid >= 0) {
            SceUInt timeout = 500000;
            if (sceKernelWaitThreadEnd(g_psp_audio_thid, &timeout) < 0) {
                sceKernelTerminateDeleteThread(g_psp_audio_thid);
            } else {
                sceKernelDeleteThread(g_psp_audio_thid);
            }
            g_psp_audio_thid = -1;
        }
    }
    if (g_psp_audio_sema >= 0) {
        sceKernelDeleteSema(g_psp_audio_sema);
        g_psp_audio_sema = -1;
    }
    if (g_psp_audio_ch >= 0) {
        sceAudioChRelease(g_psp_audio_ch);
        g_psp_audio_ch = -1;
    }
    for (int v = 0; v < MAX_PSP_VOICES; ++v) {
        g_psp_voices[v].active = false;
        g_psp_voices[v].data = nullptr;
        g_psp_voices[v].total_frames = 0;
        g_psp_voices[v].pos_frame = 0.0;
    }
    g_psp_sfx_pcm.clear();
    g_psp_sfx_cache_bytes = 0;
    g_psp_bgm_current.clear();
    g_psp_bgm_pending.clear();
    g_psp_bgm_dirty = false;
    g_psp_bgm_stop = false;
    g_psp_bgm_paused = 0;
    g_psp_jingle_pending.clear();
    g_psp_jingle_dirty = false;
    g_psp_jingle_stop = false;
    g_psp_important_active = 0;
}

static void psp_evict_sfx_cache_if_needed() {
    while (g_psp_sfx_cache_bytes > MAX_PSP_SFX_CACHE_BYTES && g_psp_sfx_pcm.size() > 8u) {
        std::string victim;
        uint32_t oldest = 0xFFFFFFFFu;
        if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
        for (auto it = g_psp_sfx_pcm.begin(); it != g_psp_sfx_pcm.end(); ++it) {
            if (it->second.pcm.empty()) continue;
            bool in_use = false;
            const int16_t* ptr = it->second.pcm.data();
            for (int v = 0; v < MAX_PSP_VOICES; ++v) {
                if (g_psp_voices[v].active && g_psp_voices[v].data == ptr) {
                    in_use = true;
                    break;
                }
            }
            if (!in_use && it->second.last_use < oldest) {
                oldest = it->second.last_use;
                victim = it->first;
            }
        }
        if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
        if (victim.empty()) break;
        auto vit = g_psp_sfx_pcm.find(victim);
        if (vit != g_psp_sfx_pcm.end()) {
            size_t b = vit->second.pcm.size() * 2u;
            if (g_psp_sfx_cache_bytes >= b) g_psp_sfx_cache_bytes -= b;
            else g_psp_sfx_cache_bytes = 0;
            g_psp_sfx_pcm.erase(vit);
        }
    }
}

static void psp_resample_to_44k(const std::vector<int16_t>& decoded, uint32_t sample_rate,
                                std::vector<int16_t>& out_pcm) {
    if (sample_rate == 44100u || decoded.size() < 4u) {
        out_pcm = decoded;
        return;
    }
    size_t in_frames = decoded.size() / 2u;
    size_t out_frames = size_t((uint64_t(in_frames) * 44100ull) / uint64_t(sample_rate));
    if (out_frames == 0) return;
    out_pcm.resize(out_frames * 2u);
    for (size_t f = 0; f < out_frames; ++f) {
        float sp = (float(f) * float(sample_rate)) / 44100.0f;
        size_t i0 = size_t(sp);
        if (i0 >= in_frames) i0 = in_frames - 1u;
        size_t i1 = std::min(in_frames - 1u, i0 + 1u);
        float frac = sp - float(i0);
        float l = float(decoded[i0 * 2u]) + (float(decoded[i1 * 2u]) - float(decoded[i0 * 2u])) * frac;
        float r = float(decoded[i0 * 2u + 1u]) + (float(decoded[i1 * 2u + 1u]) - float(decoded[i0 * 2u + 1u])) * frac;
        out_pcm[f * 2u] = int16_t(l);
        out_pcm[f * 2u + 1u] = int16_t(r);
    }
}

static bool psp_load_wav_pcm(const std::vector<uint8_t>& raw, std::vector<int16_t>& pcm) {
    if (raw.size() < 44u ||
        std::memcmp(raw.data(), "RIFF", 4) != 0 ||
        std::memcmp(raw.data() + 8, "WAVE", 4) != 0) {
        return false;
    }
    bool have_fmt = false;
    uint16_t audio_fmt = 0, ch = 0, bps = 0;
    uint32_t sample_rate = 0;
    size_t pos = 12;
    while (pos + 8 <= raw.size()) {
        uint32_t csz = 0;
        std::memcpy(&csz, raw.data() + pos + 4, 4);
        if (size_t(csz) > raw.size() - (pos + 8)) break;
        if (std::memcmp(raw.data() + pos, "fmt ", 4) == 0 && csz >= 16u) {
            std::memcpy(&audio_fmt, raw.data() + pos + 8, 2);
            std::memcpy(&ch, raw.data() + pos + 10, 2);
            std::memcpy(&sample_rate, raw.data() + pos + 12, 4);
            std::memcpy(&bps, raw.data() + pos + 22, 2);
            have_fmt = true;
        } else if (std::memcmp(raw.data() + pos, "data", 4) == 0 &&
                   have_fmt && audio_fmt == 1 && (bps == 16 || bps == 8) &&
                   (ch == 1 || ch == 2) && sample_rate > 0) {
            size_t dstart = pos + 8;
            size_t dbytes = size_t(csz);
            std::vector<int16_t> decoded;
            if (bps == 16) {
                size_t samples = dbytes / 2u;
                if (ch == 2) {
                    samples &= ~size_t(1u);
                    decoded.resize(samples);
                    if (samples > 0) std::memcpy(decoded.data(), raw.data() + dstart, samples * 2u);
                } else {
                    decoded.resize(samples * 2u);
                    for (size_t s = 0; s < samples; ++s) {
                        int16_t v = 0;
                        std::memcpy(&v, raw.data() + dstart + s * 2u, 2);
                        decoded[s * 2u] = v;
                        decoded[s * 2u + 1u] = v;
                    }
                }
            } else {
                // 8-bit unsigned PCM
                if (ch == 2) {
                    size_t samples = dbytes & ~size_t(1u);
                    decoded.resize(samples);
                    for (size_t s = 0; s < samples; ++s) {
                        decoded[s] = int16_t((int(raw[dstart + s]) - 128) << 8);
                    }
                } else {
                    decoded.resize(dbytes * 2u);
                    for (size_t s = 0; s < dbytes; ++s) {
                        int16_t v = int16_t((int(raw[dstart + s]) - 128) << 8);
                        decoded[s * 2u] = v;
                        decoded[s * 2u + 1u] = v;
                    }
                }
            }
            psp_resample_to_44k(decoded, sample_rate, pcm);
            return !pcm.empty();
        }
        pos += 8 + size_t(csz) + (size_t(csz) & 1u);
    }
    return false;
}

static bool psp_load_short_ogg_pcm(const std::string& path, std::vector<int16_t>& pcm, bool& out_too_long) {
    out_too_long = false;
    OggVorbis_File vf;
    if (ov_fopen(path.c_str(), &vf) != 0) return false;
    vorbis_info* vi = ov_info(&vf, -1);
    if (!vi || (vi->channels != 1 && vi->channels != 2) || vi->rate <= 0) {
        ov_clear(&vf);
        return false;
    }
    ogg_int64_t total_pcm = ov_pcm_total(&vf, -1);
    if (total_pcm < 0 || total_pcm > ogg_int64_t(vi->rate) * 2) {
        // Longer than 2 seconds -> stream on Channel B to save PSP-1000 RAM!
        out_too_long = true;
        ov_clear(&vf);
        return false;
    }
    std::vector<int16_t> decoded;
    decoded.reserve(size_t(total_pcm) * 2u);
    int16_t tmp[1024];
    int bit_sec = 0;
    for (;;) {
        long r = ov_read(&vf, reinterpret_cast<char*>(tmp), sizeof(tmp), 0, 2, 1, &bit_sec);
        if (r == 0) break;
        if (r < 0) {
            if (r == OV_HOLE) continue;
            break;
        }
        size_t ns = size_t(r) / 2u;
        if (vi->channels == 2) {
            for (size_t i = 0; i < ns; ++i) decoded.push_back(tmp[i]);
        } else {
            for (size_t i = 0; i < ns; ++i) {
                decoded.push_back(tmp[i]);
                decoded.push_back(tmp[i]);
            }
        }
    }
    uint32_t rate = uint32_t(vi->rate);
    ov_clear(&vf);
    if (decoded.empty()) return false;
    psp_resample_to_44k(decoded, rate, pcm);
    return !pcm.empty();
}

static void psp_queue_jingle(const std::string& path, float gain, bool important) {
    if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
    g_psp_jingle_pending = path;
    g_psp_jingle_pending_gain = gain;
    g_psp_jingle_pending_important = important;
    g_psp_jingle_dirty = true;
    g_psp_jingle_stop = false;
    if (important) g_psp_important_active = 1;
    if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
}

void plat_play_sfx_pitch(const char* name, float pitch) {
    if (!name || !name[0] || g_psp_audio_ch < 0) return;
    if (pitch < 0.25f) pitch = 0.25f;
    if (pitch > 3.0f) pitch = 3.0f;

    std::string key(name);
    auto it = g_psp_sfx_pcm.find(key);
    if (it == g_psp_sfx_pcm.end()) {
        CachedSfx entry;
        entry.gain = audio_util::compute_track_gain(g_psp_vol_map, key);
        std::vector<uint8_t> raw;
        std::string w1 = g_psp_audio_root + "/" + key + ".wav";
        std::string w2 = g_psp_audio_root + "/sounds/" + key + ".wav";
        bool loaded = false;
        if (plat_read_file(w1, raw) || plat_read_file(w2, raw)) {
            loaded = psp_load_wav_pcm(raw, entry.pcm);
        }
        if (!loaded) {
            std::string o1 = g_psp_audio_root + "/" + key + ".ogg";
            std::string o2 = g_psp_audio_root + "/sounds/" + key + ".ogg";
            std::string ogg_path;
            if (psp_file_exists(o1)) ogg_path = o1;
            else if (psp_file_exists(o2)) ogg_path = o2;
            if (!ogg_path.empty()) {
                bool too_long = false;
                if (psp_load_short_ogg_pcm(ogg_path, entry.pcm, too_long)) {
                    loaded = true;
                } else if (too_long) {
                    entry.stream_ogg_path = ogg_path;
                    loaded = true;
                }
            }
        }
        if (!loaded) {
            audio_util::synth_fallback_sfx(key, entry.pcm);
        }
        g_psp_sfx_cache_bytes += entry.pcm.size() * 2u;
        entry.last_use = ++g_psp_sfx_use_tick;
        it = g_psp_sfx_pcm.emplace(key, std::move(entry)).first;
        psp_evict_sfx_cache_if_needed();
        it = g_psp_sfx_pcm.find(key);
        if (it == g_psp_sfx_pcm.end()) return;
    } else {
        it->second.last_use = ++g_psp_sfx_use_tick;
    }

    if (!it->second.stream_ogg_path.empty()) {
        psp_queue_jingle(it->second.stream_ogg_path, it->second.gain, false);
        return;
    }
    const std::vector<int16_t>& buf = it->second.pcm;
    if (buf.size() < 2u) return;

    if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
    int slot = -1;
    double oldest_pos = -1.0;
    int oldest_slot = 0;
    for (int v = 0; v < MAX_PSP_VOICES; ++v) {
        if (!g_psp_voices[v].active) { slot = v; break; }
        if (g_psp_voices[v].pos_frame >= oldest_pos) {
            oldest_pos = g_psp_voices[v].pos_frame;
            oldest_slot = v;
        }
    }
    if (slot < 0) slot = oldest_slot;
    g_psp_voices[slot].data = buf.data();
    g_psp_voices[slot].total_frames = buf.size() / 2u;
    g_psp_voices[slot].pos_frame = 0.0;
    g_psp_voices[slot].step_frame = double(pitch);
    g_psp_voices[slot].gain = it->second.gain;
    g_psp_voices[slot].active = true;
    if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
}

void plat_play_sfx(const char* name) {
    plat_play_sfx_pitch(name, 1.0f);
}

void plat_play_bgm(const char* name) {
    if (!name || !name[0]) {
        plat_stop_bgm();
        return;
    }
    if (g_psp_audio_ch < 0) return;
    if (g_psp_important_active) return; // GM8.2 play_music.gml: if (!global.importantsound)
    std::string track(name);
    if (track == g_psp_bgm_current) {
        g_psp_bgm_paused = 0;
        return;
    }
    g_psp_bgm_current = track;
    g_psp_bgm_paused = 0;
    std::string path = g_psp_audio_root + "/" + track + ".ogg";
    if (!psp_file_exists(path)) {
        std::string p2 = g_psp_audio_root + "/music/" + track + ".ogg";
        if (psp_file_exists(p2)) path = p2;
    }
    float loop_ms = 0.0f;
    auto lit = g_psp_loop_ms.find(track);
    if (lit != g_psp_loop_ms.end()) loop_ms = lit->second;
    float gain = audio_util::compute_track_gain(g_psp_vol_map, track);

    if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
    g_psp_bgm_pending = path;
    g_psp_bgm_pending_loop_ms = loop_ms;
    g_psp_bgm_pending_gain = gain;
    g_psp_bgm_dirty = true;
    g_psp_bgm_stop = false;
    if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
}

void plat_pause_bgm() {
    g_psp_bgm_paused = 1;
}

void plat_resume_bgm() {
    g_psp_bgm_paused = 0;
}

void plat_stop_bgm() {
    g_psp_bgm_current.clear();
    g_psp_bgm_paused = 0;
    if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
    g_psp_bgm_stop = true;
    g_psp_bgm_dirty = false;
    if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
}

void plat_play_important(const char* name) {
    plat_stop_bgm();
    if (!name || !name[0] || g_psp_audio_ch < 0) return;
    std::string key(name);
    std::string o1 = g_psp_audio_root + "/" + key + ".ogg";
    std::string o2 = g_psp_audio_root + "/sounds/" + key + ".ogg";
    std::string path;
    if (psp_file_exists(o1)) path = o1;
    else if (psp_file_exists(o2)) path = o2;
    if (!path.empty()) {
        float gain = audio_util::compute_track_gain(g_psp_vol_map, key);
        psp_queue_jingle(path, gain, true);
    } else {
        plat_play_sfx(name);
    }
}

void plat_stop_jingle() {
    g_psp_important_active = 0;
    if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
    g_psp_jingle_stop = true;
    g_psp_jingle_dirty = false;
    if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
}

bool plat_is_important_playing() {
    return g_psp_important_active != 0;
}

void plat_set_bgm_volume(int vol_0_100) {
    if (vol_0_100 < 0) vol_0_100 = 0;
    if (vol_0_100 > 100) vol_0_100 = 100;
    g_psp_bgm_vol = vol_0_100;
}

void plat_set_sfx_volume(int vol_0_100) {
    if (vol_0_100 < 0) vol_0_100 = 0;
    if (vol_0_100 > 100) vol_0_100 = 100;
    g_psp_sfx_vol = vol_0_100;
}

int plat_get_bgm_volume() { return int(g_psp_bgm_vol); }
int plat_get_sfx_volume() { return int(g_psp_sfx_vol); }
bool plat_audio_has_external_data() { return g_psp_has_ext_audio; }

} // namespace iwbtgr

#endif // IWBTGR_PLATFORM_PSP
