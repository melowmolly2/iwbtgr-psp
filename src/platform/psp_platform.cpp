#include "platform.h"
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

static std::unordered_map<std::string, std::vector<int16_t>> g_psp_sfx_pcm;

struct PspSfxVoice {
    const int16_t* data = nullptr;
    size_t total_samples = 0; // stereo interleaved int16 count
    size_t pos = 0;
    bool active = false;
};
static const int MAX_PSP_VOICES = 8;
static PspSfxVoice g_psp_voices[MAX_PSP_VOICES];

static std::string g_psp_bgm_current;
static std::string g_psp_bgm_pending;
static bool g_psp_bgm_dirty = false;
static bool g_psp_bgm_stop = false;

static int16_t __attribute__((aligned(64))) g_audio_mix_buf[2][1024 * 2];

static int psp_audio_thread(SceSize args, void* argp) {
    (void)args; (void)argp;
    OggVorbis_File vf;
    bool vf_open = false;
    int vf_channels = 2;
    long vf_rate = 44100;
    int cur_bit_sec = -1;
    int buf_idx = 0;
    int16_t raw_ogg[1024 * 2];

    while (g_psp_audio_running) {
        // Check for BGM change/stop requests
        bool do_stop = false;
        std::string next_bgm;
        if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
        if (g_psp_bgm_stop) {
            do_stop = true;
            g_psp_bgm_stop = false;
            g_psp_bgm_dirty = false;
        } else if (g_psp_bgm_dirty) {
            next_bgm = g_psp_bgm_pending;
            g_psp_bgm_dirty = false;
        }
        if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);

        if (do_stop && vf_open) {
            ov_clear(&vf);
            vf_open = false;
            cur_bit_sec = -1;
        }
        if (!next_bgm.empty()) {
            if (vf_open) {
                ov_clear(&vf);
                vf_open = false;
                cur_bit_sec = -1;
            }
            if (ov_fopen(next_bgm.c_str(), &vf) == 0) {
                vorbis_info* vi = ov_info(&vf, -1);
                if (vi && (vi->channels == 1 || vi->channels == 2) && vi->rate > 0) {
                    vf_channels = vi->channels;
                    vf_rate = vi->rate;
                    cur_bit_sec = -1;
                    vf_open = true;
                } else {
                    ov_clear(&vf);
                }
            }
        }

        int16_t* out = g_audio_mix_buf[buf_idx];
        std::memset(out, 0, sizeof(g_audio_mix_buf[0]));

        // 1. Decode looping OGG BGM into out (70% volume)
        if (vf_open) {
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
                    if (looped || ov_pcm_seek(&vf, 0) != 0) break;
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
            if (bytes_per_frame > 0) {
                int got_frames = got_bytes / bytes_per_frame;
                if (exact_44k) {
                    for (int i = 0; i < got_frames && i < 1024; ++i) {
                        int16_t l = (vf_channels == 1) ? raw_ogg[i] : raw_ogg[i * 2];
                        int16_t r = (vf_channels == 1) ? raw_ogg[i] : raw_ogg[i * 2 + 1];
                        out[i * 2]     = int16_t((int32_t(l) * 7) / 10);
                        out[i * 2 + 1] = int16_t((int32_t(r) * 7) / 10);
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
                        float fl = float(l0) + (float(l1) - float(l0)) * frac;
                        float fr = float(r0) + (float(r1) - float(r0)) * frac;
                        out[i * 2]     = int16_t((int32_t(fl) * 7) / 10);
                        out[i * 2 + 1] = int16_t((int32_t(fr) * 7) / 10);
                    }
                }
            }
        }

        // 2. Mix up to 8 active WAV SFX voices
        if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
        for (int v = 0; v < MAX_PSP_VOICES; ++v) {
            PspSfxVoice& voice = g_psp_voices[v];
            if (!voice.active || !voice.data) continue;
            size_t avail = voice.total_samples - voice.pos;
            size_t count = std::min(size_t(1024 * 2), avail);
            for (size_t s = 0; s < count; ++s) {
                int32_t mixed = int32_t(out[s]) + int32_t(voice.data[voice.pos + s]);
                if (mixed > 32767) mixed = 32767;
                else if (mixed < -32768) mixed = -32768;
                out[s] = int16_t(mixed);
            }
            voice.pos += count;
            if (voice.pos >= voice.total_samples) {
                voice.active = false;
            }
        }
        if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);

        if (sceAudioOutputBlocking(g_psp_audio_ch, PSP_AUDIO_VOLUME_MAX, out) < 0) {
            sceKernelDelayThread(10000);
        }
        buf_idx ^= 1;
    }

    if (vf_open) ov_clear(&vf);
    return 0;
}

bool plat_audio_init(const std::string& data_root) {
    g_psp_audio_root = data_root.empty() ? "data" : data_root;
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
        g_psp_voices[v].total_samples = 0;
        g_psp_voices[v].pos = 0;
    }
    g_psp_sfx_pcm.clear();
    g_psp_bgm_current.clear();
    g_psp_bgm_pending.clear();
    g_psp_bgm_dirty = false;
    g_psp_bgm_stop = false;
}

void plat_play_sfx(const char* name) {
    if (!name || !name[0] || g_psp_audio_ch < 0) return;
    std::string key(name);
    auto it = g_psp_sfx_pcm.find(key);
    if (it == g_psp_sfx_pcm.end()) {
        std::vector<uint8_t> raw;
        std::string p1 = g_psp_audio_root + "/" + key + ".wav";
        std::string p2 = g_psp_audio_root + "/sounds/" + key + ".wav";
        bool ok = plat_read_file(p1, raw) || plat_read_file(p2, raw);
        std::vector<int16_t> pcm;
        if (ok && raw.size() >= 44u &&
            std::memcmp(raw.data(), "RIFF", 4) == 0 &&
            std::memcmp(raw.data() + 8, "WAVE", 4) == 0) {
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
                           have_fmt && audio_fmt == 1 && bps == 16 &&
                           (ch == 1 || ch == 2) && sample_rate > 0) {
                    size_t dstart = pos + 8;
                    size_t dbytes = size_t(csz);
                    size_t samples = dbytes / 2u;
                    std::vector<int16_t> decoded;
                    if (ch == 2) {
                        samples &= ~size_t(1u);
                        decoded.resize(samples);
                        if (samples > 0) {
                            std::memcpy(decoded.data(), raw.data() + dstart, samples * 2u);
                        }
                    } else {
                        decoded.resize(samples * 2u);
                        for (size_t s = 0; s < samples; ++s) {
                            int16_t v = 0;
                            std::memcpy(&v, raw.data() + dstart + s * 2u, 2);
                            decoded[s * 2u] = v;
                            decoded[s * 2u + 1u] = v;
                        }
                    }
                    if (sample_rate == 44100u || decoded.size() < 4u) {
                        pcm.swap(decoded);
                    } else {
                        size_t in_frames = decoded.size() / 2u;
                        size_t out_frames = size_t((uint64_t(in_frames) * 44100ull) / uint64_t(sample_rate));
                        if (out_frames > 0) {
                            pcm.resize(out_frames * 2u);
                            for (size_t f = 0; f < out_frames; ++f) {
                                float sp = (float(f) * float(sample_rate)) / 44100.0f;
                                size_t i0 = size_t(sp);
                                if (i0 >= in_frames) i0 = in_frames - 1u;
                                size_t i1 = std::min(in_frames - 1u, i0 + 1u);
                                float frac = sp - float(i0);
                                float l = float(decoded[i0 * 2u]) + (float(decoded[i1 * 2u]) - float(decoded[i0 * 2u])) * frac;
                                float r = float(decoded[i0 * 2u + 1u]) + (float(decoded[i1 * 2u + 1u]) - float(decoded[i0 * 2u + 1u])) * frac;
                                pcm[f * 2u] = int16_t(l);
                                pcm[f * 2u + 1u] = int16_t(r);
                            }
                        }
                    }
                    break;
                }
                pos += 8 + size_t(csz) + (size_t(csz) & 1u);
            }
        }
        it = g_psp_sfx_pcm.emplace(key, std::move(pcm)).first;
    }
    const std::vector<int16_t>& buf = it->second;
    if (buf.empty()) return;

    if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
    int slot = -1;
    size_t oldest_pos = 0;
    int oldest_slot = 0;
    for (int v = 0; v < MAX_PSP_VOICES; ++v) {
        if (!g_psp_voices[v].active) { slot = v; break; }
        if (g_psp_voices[v].pos >= oldest_pos) {
            oldest_pos = g_psp_voices[v].pos;
            oldest_slot = v;
        }
    }
    if (slot < 0) slot = oldest_slot;
    g_psp_voices[slot].data = buf.data();
    g_psp_voices[slot].total_samples = buf.size();
    g_psp_voices[slot].pos = 0;
    g_psp_voices[slot].active = true;
    if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
}

void plat_play_bgm(const char* name) {
    if (!name || !name[0]) {
        plat_stop_bgm();
        return;
    }
    if (g_psp_audio_ch < 0) return;
    std::string track(name);
    if (track == g_psp_bgm_current) return;
    g_psp_bgm_current = track;
    std::string path = g_psp_audio_root + "/" + track + ".ogg";
    if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
    g_psp_bgm_pending = path;
    g_psp_bgm_dirty = true;
    g_psp_bgm_stop = false;
    if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
}

void plat_stop_bgm() {
    g_psp_bgm_current.clear();
    if (g_psp_audio_sema >= 0) sceKernelWaitSema(g_psp_audio_sema, 1, nullptr);
    g_psp_bgm_stop = true;
    g_psp_bgm_dirty = false;
    if (g_psp_audio_sema >= 0) sceKernelSignalSema(g_psp_audio_sema, 1);
}

} // namespace iwbtgr

#endif // IWBTGR_PLATFORM_PSP
