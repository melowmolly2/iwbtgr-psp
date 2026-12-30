#include "platform.h"
#include "audio_common.h"
#include "../core/font8x8.h"

#ifdef IWBTGR_PLATFORM_WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace {

static HWND g_hwnd = nullptr;
static bool g_quit = false;
static uint32_t g_fb[iwbtgr::PSP_W * iwbtgr::PSP_H]; // 0x00RRGGBB for Win32 DIB
static iwbtgr::ViewportRect g_vp = {61, 0, 358, 272};

struct SwTexture {
    bool valid = false;
    uint16_t tex_w = 0;
    uint16_t tex_h = 0;
    std::vector<uint32_t> rgba; // decoded 0xAABBGGRR
};

static std::vector<SwTexture> g_textures;

static inline uint32_t rgba_to_bgra_win(uint32_t rgba) {
    uint32_t r = rgba & 0xFFu;
    uint32_t g = (rgba >> 8) & 0xFFu;
    uint32_t b = (rgba >> 16) & 0xFFu;
    return (r << 16) | (g << 8) | b;
}

static inline void blend_pixel(int sx, int sy, uint32_t rgba) {
    if (sx < 0 || sy < 0 || sx >= iwbtgr::PSP_W || sy >= iwbtgr::PSP_H) return;
    uint32_t sa = (rgba >> 24) & 0xFFu;
    if (sa == 0) return;
    uint32_t sr = rgba & 0xFFu;
    uint32_t sg = (rgba >> 8) & 0xFFu;
    uint32_t sb = (rgba >> 16) & 0xFFu;
    uint32_t& dst = g_fb[sy * iwbtgr::PSP_W + sx];
    if (sa == 255) {
        dst = (sr << 16) | (sg << 8) | sb;
        return;
    }
    uint32_t dr = (dst >> 16) & 0xFFu;
    uint32_t dg = (dst >> 8) & 0xFFu;
    uint32_t db = dst & 0xFFu;
    uint32_t ia = 255u - sa;
    uint32_t r = (sr * sa + dr * ia) / 255u;
    uint32_t g = (sg * sa + dg * ia) / 255u;
    uint32_t b = (sb * sa + db * ia) / 255u;
    dst = (r << 16) | (g << 8) | b;
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE:
        case WM_DESTROY:
            g_quit = true;
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

static inline int map_x_i(float vx) {
    return g_vp.x + int(std::floor(vx * float(g_vp.w) / float(iwbtgr::VIRTUAL_W) + 0.5f));
}
static inline int map_y_i(float vy) {
    return g_vp.y + int(std::floor(vy * float(g_vp.h) / float(iwbtgr::VIRTUAL_H) + 0.5f));
}

} // namespace

namespace iwbtgr {

bool plat_init(const char* window_title) {
    timeBeginPeriod(1);
    WNDCLASSA wc;
    std::memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "IWBTGR_PSP_PREVIEW";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassA(&wc);

    RECT rc = {0, 0, PSP_W * 2, PSP_H * 2};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW & ~(WS_MAXIMIZEBOX | WS_THICKFRAME), FALSE);
    g_hwnd = CreateWindowA(
        "IWBTGR_PSP_PREVIEW", window_title,
        WS_OVERLAPPEDWINDOW & ~(WS_MAXIMIZEBOX | WS_THICKFRAME),
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, wc.hInstance, nullptr
    );
    if (!g_hwnd) return false;
    // Keep window hidden during headless test unless ShowWindow is desired
    return true;
}

static bool g_window_shown = false;

void plat_shutdown() {
    plat_free_textures();
    if (g_hwnd) {
        DestroyWindow(g_hwnd);
        g_hwnd = nullptr;
    }
    timeEndPeriod(1);
}

bool plat_should_quit() {
    MSG msg;
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) g_quit = true;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return g_quit;
}

uint32_t plat_poll_input() {
    if (!g_window_shown && g_hwnd) {
        ShowWindow(g_hwnd, SW_SHOW);
        g_window_shown = true;
    }
    uint32_t b = 0;
    if (GetFocus() == g_hwnd) {
        if (GetAsyncKeyState(VK_LEFT) & 0x8000)  b |= BTN_LEFT;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) b |= BTN_RIGHT;
        if (GetAsyncKeyState(VK_UP) & 0x8000)    b |= BTN_UP;
        if (GetAsyncKeyState(VK_DOWN) & 0x8000)  b |= BTN_DOWN;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) b |= BTN_JUMP;
        if (GetAsyncKeyState('Z') & 0x8000)      b |= BTN_JUMP;
        if (GetAsyncKeyState('X') & 0x8000)      b |= BTN_SHOOT;
        if (GetAsyncKeyState('R') & 0x8000)      b |= BTN_RESTART;
        if (GetAsyncKeyState('S') & 0x8000)      b |= BTN_SKIP;
        if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) b |= BTN_PAUSE;
        if (GetAsyncKeyState(VK_RETURN) & 0x8000) b |= BTN_PAUSE;
        if (GetAsyncKeyState(VK_F2) & 0x8000)    b |= BTN_TOGGLE_ASPECT;
        if (GetAsyncKeyState(VK_F3) & 0x8000)    b |= BTN_DEBUG;
    }
    return b;
}

bool plat_upload_texture(int tex_id, const PtexImage& img) {
    if (tex_id < 0) return false;
    if (int(g_textures.size()) <= tex_id) g_textures.resize(tex_id + 1);
    SwTexture& t = g_textures[tex_id];
    t.tex_w = img.tex_w;
    t.tex_h = img.tex_h;
    size_t count = size_t(img.tex_w) * size_t(img.tex_h);
    t.rgba.assign(count, 0);

    if (img.format == PTEX_T8_CLUT && img.palette.size() >= 1024 && img.pixels.size() >= count) {
        for (size_t i = 0; i < count; ++i) {
            uint8_t idx = img.pixels[i];
            uint32_t c;
            std::memcpy(&c, &img.palette[size_t(idx) * 4], 4);
            t.rgba[i] = c;
        }
    } else if (img.format == PTEX_RGBA8888 && img.pixels.size() >= count * 4) {
        std::memcpy(t.rgba.data(), img.pixels.data(), count * 4);
    } else {
        return false;
    }
    t.valid = true;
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
        hdr.pixel_size < expected_pix) {
        std::fclose(f);
        return false;
    }

    PtexImage img;
    img.tex_w = hdr.tex_w;
    img.tex_h = hdr.tex_h;
    img.src_w = hdr.src_w;
    img.src_h = hdr.src_h;
    img.format = hdr.format;

    if (hdr.palette_size > 0) {
        img.palette.resize(size_t(hdr.palette_size));
        if (std::fread(img.palette.data(), 1, img.palette.size(), f) != img.palette.size()) {
            std::fclose(f);
            return false;
        }
    }
    img.pixels.resize(size_t(hdr.pixel_size));
    if (std::fread(img.pixels.data(), 1, img.pixels.size(), f) != img.pixels.size()) {
        std::fclose(f);
        return false;
    }
    std::fclose(f);

    if (!plat_upload_texture(tex_id, img)) return false;
    out_src_w = hdr.src_w;
    out_src_h = hdr.src_h;
    out_ram_bytes = size_t(hdr.palette_size) + size_t(hdr.pixel_size);
    return true;
}

void plat_free_texture(int tex_id) {
    if (tex_id < 0 || tex_id >= int(g_textures.size())) return;
    g_textures[tex_id].rgba.clear();
    g_textures[tex_id].rgba.shrink_to_fit();
    g_textures[tex_id].tex_w = 0;
    g_textures[tex_id].tex_h = 0;
    g_textures[tex_id].valid = false;
}

void plat_free_textures() {
    g_textures.clear();
}

void plat_begin_frame(uint32_t clear_rgba, DisplayMode mode) {
    g_vp = compute_viewport(mode);
    uint32_t c = rgba_to_bgra_win(clear_rgba);
    std::fill(g_fb, g_fb + PSP_W * PSP_H, c);
}

void plat_draw_rect_grad(float x, float y, float w, float h, uint32_t c_top, uint32_t c_bot) {
    int x0 = std::max(g_vp.x, map_x_i(x));
    int y0 = std::max(g_vp.y, map_y_i(y));
    int x1 = std::min(g_vp.x + g_vp.w, map_x_i(x + w));
    int y1 = std::min(g_vp.y + g_vp.h, map_y_i(y + h));
    if (x1 <= x0 || y1 <= y0) return;

    float r0 = float(c_top & 0xFFu), g0 = float((c_top >> 8) & 0xFFu), b0 = float((c_top >> 16) & 0xFFu);
    float r1 = float(c_bot & 0xFFu), g1 = float((c_bot >> 8) & 0xFFu), b1 = float((c_bot >> 16) & 0xFFu);
    float denom = std::max(1.0f, float(map_y_i(y + h) - map_y_i(y)));
    int base_y = map_y_i(y);

    for (int py = y0; py < y1; ++py) {
        float t = std::max(0.0f, std::min(1.0f, float(py - base_y) / denom));
        uint32_t col = make_rgba(uint8_t(r0 + (r1 - r0) * t),
                                 uint8_t(g0 + (g1 - g0) * t),
                                 uint8_t(b0 + (b1 - b0) * t), 255);
        uint32_t win_col = rgba_to_bgra_win(col);
        for (int px = x0; px < x1; ++px) {
            g_fb[py * PSP_W + px] = win_col;
        }
    }
}

void plat_draw_rect_screen(int sx, int sy, int sw, int sh, uint32_t rgba) {
    int x0 = std::max(0, sx);
    int y0 = std::max(0, sy);
    int x1 = std::min(PSP_W, sx + sw);
    int y1 = std::min(PSP_H, sy + sh);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            blend_pixel(px, py, rgba);
        }
    }
}

void plat_draw_tex_region(int tex_id, int u, int v, int sw, int sh,
                          float dx, float dy, float dw, float dh,
                          bool flip_x, bool flip_y, uint32_t tint_rgba) {
    if (tex_id < 0 || tex_id >= int(g_textures.size())) return;
    const SwTexture& tex = g_textures[tex_id];
    if (!tex.valid || sw <= 0 || sh <= 0 || dw <= 0.0f || dh <= 0.0f) return;

    float fx0 = float(g_vp.x) + dx * float(g_vp.w) / float(VIRTUAL_W);
    float fy0 = float(g_vp.y) + dy * float(g_vp.h) / float(VIRTUAL_H);
    float fx1 = float(g_vp.x) + (dx + dw) * float(g_vp.w) / float(VIRTUAL_W);
    float fy1 = float(g_vp.y) + (dy + dh) * float(g_vp.h) / float(VIRTUAL_H);

    int ix0 = std::max(g_vp.x, int(std::floor(fx0)));
    int iy0 = std::max(g_vp.y, int(std::floor(fy0)));
    int ix1 = std::min(g_vp.x + g_vp.w, int(std::ceil(fx1)));
    int iy1 = std::min(g_vp.y + g_vp.h, int(std::ceil(fy1)));
    if (ix1 <= ix0 || iy1 <= iy0) return;

    float span_x = std::max(0.001f, fx1 - fx0);
    float span_y = std::max(0.001f, fy1 - fy0);
    uint32_t tr = tint_rgba & 0xFFu;
    uint32_t tg = (tint_rgba >> 8) & 0xFFu;
    uint32_t tb = (tint_rgba >> 16) & 0xFFu;
    uint32_t ta = (tint_rgba >> 24) & 0xFFu;
    bool modulated = (tint_rgba != 0xFFFFFFFFu);

    for (int py = iy0; py < iy1; ++py) {
        float ty = (float(py) + 0.5f - fy0) / span_y;
        if (flip_y) ty = 1.0f - ty;
        int sv = v + std::max(0, std::min(sh - 1, int(std::floor(ty * float(sh)))));
        if (sv < 0 || sv >= int(tex.tex_h)) continue;

        for (int px = ix0; px < ix1; ++px) {
            float tx = (float(px) + 0.5f - fx0) / span_x;
            if (flip_x) tx = 1.0f - tx;
            int su = u + std::max(0, std::min(sw - 1, int(std::floor(tx * float(sw)))));
            if (su < 0 || su >= int(tex.tex_w)) continue;

            uint32_t c = tex.rgba[size_t(sv) * size_t(tex.tex_w) + size_t(su)];
            if ((c >> 24) == 0) continue;
            if (modulated) {
                uint32_t r = ((c & 0xFFu) * tr) / 255u;
                uint32_t g = (((c >> 8) & 0xFFu) * tg) / 255u;
                uint32_t b = (((c >> 16) & 0xFFu) * tb) / 255u;
                uint32_t a = (((c >> 24) & 0xFFu) * ta) / 255u;
                c = make_rgba(uint8_t(r), uint8_t(g), uint8_t(b), uint8_t(a));
            }
            blend_pixel(px, py, c);
        }
    }
}

void plat_draw_text_screen(int sx, int sy, const char* text, uint32_t rgba, int scale) {
    if (!text) return;
    int cx = sx;
    for (const char* p = text; *p; ++p) {
        unsigned char ch = static_cast<unsigned char>(*p);
        if (ch >= 32 && ch <= 126) {
            const uint8_t* glyph = FONT8X8_DATA[ch - 32];
            for (int row = 0; row < 8; ++row) {
                uint8_t bits = glyph[row];
                for (int col = 0; col < 8; ++col) {
                    if (bits & (0x80 >> col)) {
                        for (int dy = 0; dy < scale; ++dy) {
                            for (int dx = 0; dx < scale; ++dx) {
                                blend_pixel(cx + col * scale + dx, sy + row * scale + dy, rgba);
                            }
                        }
                    }
                }
            }
        }
        cx += 8 * scale;
    }
}

void plat_end_frame() {
    if (!g_hwnd || !g_window_shown) return;
    HDC hdc = GetDC(g_hwnd);
    BITMAPINFO bmi;
    std::memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = PSP_W;
    bmi.bmiHeader.biHeight = -PSP_H; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    StretchDIBits(hdc, 0, 0, PSP_W * 2, PSP_H * 2,
                  0, 0, PSP_W, PSP_H, g_fb, &bmi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(g_hwnd, hdc);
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
    static LARGE_INTEGER freq = {};
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return uint64_t((now.QuadPart * 1000000.0) / double(freq.QuadPart));
}

void plat_sleep_us(uint64_t us) {
    DWORD ms = DWORD(us / 1000ull);
    if (ms > 0) Sleep(ms);
}

void plat_save_screenshot(const char* bmp_path) {
    FILE* f = std::fopen(bmp_path, "wb");
    if (!f) return;
    const uint32_t row_bytes = PSP_W * 3;
    const uint32_t img_bytes = row_bytes * PSP_H;
    const uint32_t file_size = 54 + img_bytes;

    uint8_t hdr[54];
    std::memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    std::memcpy(&hdr[2], &file_size, 4);
    uint32_t pix_off = 54;
    std::memcpy(&hdr[10], &pix_off, 4);
    uint32_t info_sz = 40;
    std::memcpy(&hdr[14], &info_sz, 4);
    int32_t w = PSP_W, h = PSP_H;
    std::memcpy(&hdr[18], &w, 4);
    std::memcpy(&hdr[22], &h, 4);
    uint16_t planes = 1, bpp = 24;
    std::memcpy(&hdr[26], &planes, 2);
    std::memcpy(&hdr[28], &bpp, 2);
    std::memcpy(&hdr[34], &img_bytes, 4);
    std::fwrite(hdr, 1, 54, f);

    std::vector<uint8_t> row(row_bytes);
    for (int y = PSP_H - 1; y >= 0; --y) {
        for (int x = 0; x < PSP_W; ++x) {
            uint32_t p = g_fb[y * PSP_W + x];
            row[x * 3 + 0] = uint8_t(p & 0xFFu);
            row[x * 3 + 1] = uint8_t((p >> 8) & 0xFFu);
            row[x * 3 + 2] = uint8_t((p >> 16) & 0xFFu);
        }
        std::fwrite(row.data(), 1, row_bytes, f);
    }
    std::fclose(f);
}

const char* plat_name() {
    return "WIN32 PREVIEW (480x272)";
}

static std::string g_audio_root = "data";
static std::unordered_map<std::string, std::string> g_sfx_cache;
static std::unordered_map<std::string, std::vector<uint8_t>> g_synth_wav_cache;
static std::unordered_map<std::string, float> g_win_loop_ms;
static std::unordered_map<std::string, float> g_win_vol_map;
static std::string g_current_bgm;
static bool g_bgm_paused = false;
static bool g_has_ext_audio = false;
static int g_win_bgm_vol = 70;
static int g_win_sfx_vol = 80;
static int g_win_important_frames = 0;

static bool win_file_exists(const std::string& p) {
    DWORD attr = GetFileAttributesA(p.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static void win_apply_bgm_volume() {
    if (!g_hwnd || g_current_bgm.empty()) return;
    float track_g = audio_util::compute_track_gain(g_win_vol_map, g_current_bgm);
    int mci_vol = int(float(g_win_bgm_vol) * track_g * 10.0f);
    if (mci_vol < 0) mci_vol = 0;
    if (mci_vol > 1000) mci_vol = 1000;
    char cmd[64];
    std::snprintf(cmd, sizeof(cmd), "setaudio iwbtgr_bgm volume to %d", mci_vol);
    mciSendStringA(cmd, nullptr, 0, nullptr);
}

bool plat_audio_init(const std::string& data_root) {
    g_audio_root = data_root.empty() ? "data" : data_root;
    g_sfx_cache.clear();
    g_synth_wav_cache.clear();
    g_win_loop_ms.clear();
    g_win_vol_map.clear();
    g_current_bgm.clear();
    g_bgm_paused = false;
    g_has_ext_audio = false;
    g_win_important_frames = 0;

    std::vector<uint8_t> raw;
    if (plat_read_file(g_audio_root + "/_loop.txt", raw)) {
        audio_util::parse_kv_bytes(raw, g_win_loop_ms);
        g_has_ext_audio = true;
    }
    raw.clear();
    if (plat_read_file(g_audio_root + "/_volume.txt", raw)) {
        audio_util::parse_kv_bytes(raw, g_win_vol_map);
        g_has_ext_audio = true;
    }
    if (!g_has_ext_audio) {
        if (win_file_exists(g_audio_root + "/jump1.wav") ||
            win_file_exists(g_audio_root + "/12.ogg")) {
            g_has_ext_audio = true;
        }
    }
    return true;
}

void plat_audio_shutdown() {
    plat_stop_bgm();
    if (g_hwnd) PlaySoundA(nullptr, nullptr, 0);
    g_sfx_cache.clear();
    g_synth_wav_cache.clear();
}

void plat_play_sfx_pitch(const char* name, float pitch) {
    (void)pitch;
    plat_play_sfx(name);
}

void plat_play_sfx(const char* name) {
    if (!name || !name[0] || !g_hwnd || g_win_sfx_vol <= 0) return;
    std::string key(name);
    auto it = g_sfx_cache.find(key);
    std::string resolved;
    if (it != g_sfx_cache.end()) {
        resolved = it->second;
    } else {
        std::string c1 = g_audio_root + "/sounds/" + key + ".wav";
        std::string c2 = g_audio_root + "/" + key + ".wav";
        if (win_file_exists(c1)) resolved = c1;
        else if (win_file_exists(c2)) resolved = c2;
        g_sfx_cache[key] = resolved;
    }
    if (!resolved.empty()) {
        PlaySoundA(resolved.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
        return;
    }
    // Retro chiptune fallback when external WAV is absent
    auto sit = g_synth_wav_cache.find(key);
    if (sit == g_synth_wav_cache.end()) {
        std::vector<int16_t> pcm;
        std::vector<uint8_t> wav;
        if (audio_util::synth_fallback_sfx(key, pcm)) {
            audio_util::wrap_pcm_as_wav(pcm, g_win_sfx_vol, wav);
        }
        sit = g_synth_wav_cache.emplace(key, std::move(wav)).first;
    }
    if (!sit->second.empty()) {
        PlaySoundA(reinterpret_cast<const char*>(sit->second.data()), nullptr,
                   SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    }
}

void plat_stop_bgm() {
    if (!g_current_bgm.empty()) {
        if (g_hwnd) {
            mciSendStringA("stop iwbtgr_bgm", nullptr, 0, nullptr);
            mciSendStringA("close iwbtgr_bgm", nullptr, 0, nullptr);
        }
        g_current_bgm.clear();
        g_bgm_paused = false;
    }
}

void plat_pause_bgm() {
    if (!g_current_bgm.empty() && !g_bgm_paused) {
        if (g_hwnd) mciSendStringA("pause iwbtgr_bgm", nullptr, 0, nullptr);
        g_bgm_paused = true;
    }
}

void plat_resume_bgm() {
    if (!g_current_bgm.empty() && g_bgm_paused) {
        if (g_hwnd) mciSendStringA("resume iwbtgr_bgm", nullptr, 0, nullptr);
        g_bgm_paused = false;
    }
}

void plat_play_bgm(const char* name) {
    if (!name || !name[0]) {
        plat_stop_bgm();
        return;
    }
    std::string key(name);
    if (key == g_current_bgm) {
        if (g_bgm_paused) plat_resume_bgm();
        return;
    }
    if (!g_hwnd) {
        g_current_bgm = key;
        g_bgm_paused = false;
        return;
    }
    static const char* exts[3] = {".wav", ".mp3", ".ogg"};
    std::string found;
    for (int i = 0; i < 3; ++i) {
        std::string p1 = g_audio_root + "/music/" + key + exts[i];
        std::string p2 = g_audio_root + "/" + key + exts[i];
        if (win_file_exists(p1)) { found = p1; break; }
        if (win_file_exists(p2)) { found = p2; break; }
    }
    if (found.empty()) {
        plat_stop_bgm();
        return;
    }
    plat_stop_bgm();
    std::string cmd = "open \"" + found + "\" type mpegvideo alias iwbtgr_bgm";
    if (mciSendStringA(cmd.c_str(), nullptr, 0, nullptr) == 0) {
        g_current_bgm = key;
        g_bgm_paused = false;
        win_apply_bgm_volume();
        mciSendStringA("play iwbtgr_bgm repeat", nullptr, 0, nullptr);
    }
}

void plat_play_important(const char* name) {
    plat_stop_bgm();
    plat_play_sfx(name);
    g_win_important_frames = 150;
}

void plat_stop_jingle() {
    g_win_important_frames = 0;
    if (g_hwnd) PlaySoundA(nullptr, nullptr, 0);
}

bool plat_is_important_playing() {
    if (g_win_important_frames > 0) {
        --g_win_important_frames;
        return true;
    }
    return false;
}

void plat_set_bgm_volume(int vol_0_100) {
    g_win_bgm_vol = std::max(0, std::min(100, vol_0_100));
    win_apply_bgm_volume();
}

void plat_set_sfx_volume(int vol_0_100) {
    int nv = std::max(0, std::min(100, vol_0_100));
    if (nv != g_win_sfx_vol) {
        g_win_sfx_vol = nv;
        g_synth_wav_cache.clear();
    }
}

int plat_get_bgm_volume() { return g_win_bgm_vol; }
int plat_get_sfx_volume() { return g_win_sfx_vol; }
bool plat_audio_has_external_data() { return g_has_ext_audio; }

} // namespace iwbtgr

#endif // IWBTGR_PLATFORM_WIN32
