// ==WindhawkMod==
// @id              macos-volume-hud
// @name            macOS Volume & Brightness HUD
// @description     Compact macOS Sonoma-style volume and brightness popup in the top-right corner, with smooth spring animations
// @version         1.2.0
// @author          playr0264
// @github          https://github.com/playr0264
// @include         explorer.exe
// @compilerOptions -lole32 -loleaut32 -luser32 -lgdi32 -ladvapi32 -lwbemuuid
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# macOS Volume & Brightness HUD

Replaces the Windows volume and brightness popups with a small, compact HUD in
the style of macOS Sonoma, shown in the top-right corner of the screen.

## Features
- Compact pill with a speaker or sun icon and a bar
- Spring animations: slide-in, fade-out, a bar that glides to the new value,
  animated speaker waves and an animated mute slash
- Optional segmented bar (16 segments), separately for volume and brightness
- Volume keys change the volume in steps of 2% (hold Shift+Alt for 0.5% steps)
- Follows the Windows light/dark app theme, or force light or dark
- Custom icon, bar and track colors, corner radius, opacity, width and margins
- Hides the Windows volume and brightness popups

## Notes
- Brightness is read through WMI, so it works for the built-in display of a
  laptop. External monitors without WMI brightness support are not shown.
- Brightness keys on laptops are handled by the firmware or driver and cannot
  be intercepted. The mod detects the change and hides the Windows popup by
  minimizing the shell's OSD window right after a volume or brightness change.
- If the Windows popup still flashes, enable debug logging for this mod and
  check the log for "Minimizing OSD host" lines.

## Settings
Everything can be changed in the mod settings: theme, colors, size, position,
time on screen, which monitor to use, and whether to handle the volume keys and
hide the Windows popups.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- theme: auto
  $name: Theme
  $options:
  - auto: Follow Windows app theme
  - light: Light
  - dark: Dark
- interceptKeys: true
  $name: Handle the volume keys myself
  $description: Changes the volume in 2% steps (Shift+Alt for 0.5%) and keeps the Windows volume popup from appearing.
- hideNativeOsd: true
  $name: Hide the Windows volume and brightness popup
  $description: Minimizes the Windows OSD window right after a volume or brightness change.
- showExternal: true
  $name: Show the HUD for volume changes made elsewhere
- showBrightness: true
  $name: Show the HUD for brightness changes
- segmentedVolume: true
  $name: Segmented volume bar
- segmentedBrightness: true
  $name: Segmented brightness bar
- radius: 10
  $name: Corner radius
- opacity: 92
  $name: Background opacity (%)
- iconColor: ""
  $name: Icon color (HEX, empty = automatic)
- barColor: ""
  $name: Bar fill color (HEX, empty = automatic)
- trackColor: ""
  $name: Bar track color (HEX, empty = automatic)
- width: 212
  $name: Width
- marginX: 16
  $name: Distance from the right edge
- marginY: 16
  $name: Distance from the top edge
- holdMs: 1400
  $name: Time on screen (ms)
- monitor: primary
  $name: Monitor
  $options:
  - primary: Primary monitor
  - cursor: Monitor with the mouse cursor
*/
// ==/WindhawkModSettings==

#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <wbemidl.h>
#include <oleauto.h>
#include <math.h>
#include <stdint.h>
#include <wchar.h>

#define WM_APP_KEY      (WM_APP + 1)
#define WM_APP_BRIGHT   (WM_APP + 2)
#define WM_APP_SETTINGS (WM_APP + 3)
#define TID_ANIM 1
#define TID_POLL 2
#define TID_OSD  3

// ---------------------------------------------------------------- settings

struct Settings {
    int theme, holdMs;
    bool intercept, hideOsd, showExternal, showBrightness;
    bool segVolume, segBrightness, cursorMonitor;
    float radius, opacity, width, marginX, marginY;
    bool customIcon, customBar, customTrack;
    COLORREF iconColor, barColor, trackColor;
};
static Settings cfg{};

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static COLORREF parseColor(PCWSTR p, bool* ok) {
    *ok = false;
    if (!p || !*p) return 0;
    if (*p == L'#') p++;
    if (wcslen(p) != 6) return 0;
    unsigned n = 0;
    for (int i = 0; i < 6; i++) {
        wchar_t c = p[i];
        int x = (c >= L'0' && c <= L'9') ? c - L'0'
              : (c >= L'a' && c <= L'f') ? c - L'a' + 10
              : (c >= L'A' && c <= L'F') ? c - L'A' + 10 : -1;
        if (x < 0) return 0;
        n = (n << 4) | (unsigned)x;
    }
    *ok = true;
    return RGB((n >> 16) & 255, (n >> 8) & 255, n & 255);
}

static void loadSettings() {
    cfg.theme = 0;
    PCWSTR p = Wh_GetStringSetting(L"theme");
    if (p) {
        if (!wcscmp(p, L"light")) cfg.theme = 1;
        else if (!wcscmp(p, L"dark")) cfg.theme = 2;
        Wh_FreeStringSetting(p);
    }
    p = Wh_GetStringSetting(L"monitor");
    cfg.cursorMonitor = p && !wcscmp(p, L"cursor");
    if (p) Wh_FreeStringSetting(p);

    cfg.intercept = Wh_GetIntSetting(L"interceptKeys") != 0;
    cfg.hideOsd = Wh_GetIntSetting(L"hideNativeOsd") != 0;
    cfg.showExternal = Wh_GetIntSetting(L"showExternal") != 0;
    cfg.showBrightness = Wh_GetIntSetting(L"showBrightness") != 0;
    cfg.segVolume = Wh_GetIntSetting(L"segmentedVolume") != 0;
    cfg.segBrightness = Wh_GetIntSetting(L"segmentedBrightness") != 0;
    cfg.radius = (float)clampi(Wh_GetIntSetting(L"radius"), 0, 23);
    cfg.opacity = clampi(Wh_GetIntSetting(L"opacity"), 0, 100) / 100.f;
    cfg.width = (float)clampi(Wh_GetIntSetting(L"width"), 160, 320);
    cfg.marginX = (float)clampi(Wh_GetIntSetting(L"marginX"), 0, 400);
    cfg.marginY = (float)clampi(Wh_GetIntSetting(L"marginY"), 0, 400);
    cfg.holdMs = clampi(Wh_GetIntSetting(L"holdMs"), 400, 6000);

    bool ok = false;
    p = Wh_GetStringSetting(L"iconColor");
    cfg.iconColor = parseColor(p, &ok); cfg.customIcon = ok;
    if (p) Wh_FreeStringSetting(p);
    p = Wh_GetStringSetting(L"barColor");
    cfg.barColor = parseColor(p, &ok); cfg.customBar = ok;
    if (p) Wh_FreeStringSetting(p);
    p = Wh_GetStringSetting(L"trackColor");
    cfg.trackColor = parseColor(p, &ok); cfg.customTrack = ok;
    if (p) Wh_FreeStringSetting(p);
}

// ----------------------------------------------------------------- globals

static HANDLE mutexHandle, uiThreadHandle, uiReady, hookThreadHandle, hookReady, brightThreadHandle, stopEvent;
static DWORD uiThreadId, hookThreadId;
static HWND hwnd;
static HDC memDC;
static HBITMAP dib, oldBitmap;
static uint32_t* pixels;
static int dibW, dibH;
static RECT monitorRect{};
static float scaleFactor = 1.f;
static LARGE_INTEGER qpcFreq{};

static const CLSID CLSID_MMDevEnum_ = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const IID IID_IMMDevEnum_ = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const IID IID_IAudioEndpointVolume_ = {0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};
static IMMDeviceEnumerator* audioEnum;
static IAudioEndpointVolume* audioVolume;
static WCHAR* audioDeviceId;
static float lastVolume = -1.f;
static BOOL lastMute = FALSE;

struct Hud {
    bool active = false, visible = false, isBrightness = false, muted = false;
    ULONGLONG lastTrigger = 0, lastKey = 0;
    float value = 0, target = 0, display = 0, pos = 0, velocity = 0, bump = 0;
    float wave[3] = {0, 0, 0};
    float slash = 0;
    LARGE_INTEGER lastFrame{};
};
static Hud hud;

struct Palette {
    float bg[3], border[3], track[3], fill[3], icon[3];
    float bgA, borderA, trackA, fillA, iconA, shadowA;
};
static Palette pal{};

// --------------------------------------------------------------- theme

static void rgbOf(COLORREF c, float* o) {
    o[0] = GetRValue(c) / 255.f;
    o[1] = GetGValue(c) / 255.f;
    o[2] = GetBValue(c) / 255.f;
}

static void buildPalette() {
    DWORD light = 0, sz = sizeof(light);
    bool isLight = cfg.theme == 1 ||
        (cfg.theme == 0 &&
         RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &sz) == ERROR_SUCCESS && light);
    if (isLight)
        pal = {{.976f, .976f, .980f}, {0, 0, 0}, {0, 0, 0}, {.10f, .10f, .11f}, {.10f, .10f, .11f},
               cfg.opacity, .10f, .12f, .82f, .85f, .22f};
    else
        pal = {{.118f, .118f, .125f}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1},
               cfg.opacity, .12f, .20f, .95f, .95f, .45f};
    if (cfg.customIcon) rgbOf(cfg.iconColor, pal.icon);
    if (cfg.customBar) rgbOf(cfg.barColor, pal.fill);
    if (cfg.customTrack) rgbOf(cfg.trackColor, pal.track);
}

// ------------------------------------------------------ drawing helpers

static float coverage(float d, float k) { return clampf(0.5f - d * k, 0.f, 1.f); }

static float roundBox(float x, float y, float hx, float hy, float r) {
    float qx = fabsf(x) - hx + r, qy = fabsf(y) - hy + r;
    float mx = fmaxf(qx, 0.f), my = fmaxf(qy, 0.f);
    return sqrtf(mx * mx + my * my) + fminf(fmaxf(qx, qy), 0.f) - r;
}

static float segDist(float x, float y, float ax, float ay, float bx, float by) {
    float vx = bx - ax, vy = by - ay, wx = x - ax, wy = y - ay;
    float t = clampf((wx * vx + wy * vy) / (vx * vx + vy * vy + 1e-6f), 0.f, 1.f);
    float dx = wx - vx * t, dy = wy - vy * t;
    return sqrtf(dx * dx + dy * dy);
}

static float polyDist(const float (*v)[2], int n, float px, float py) {
    float dx = px - v[0][0], dy = py - v[0][1];
    float d = dx * dx + dy * dy, sgn = 1.f;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float ex = v[j][0] - v[i][0], ey = v[j][1] - v[i][1];
        float wx = px - v[i][0], wy = py - v[i][1];
        float t = clampf((wx * ex + wy * ey) / (ex * ex + ey * ey), 0.f, 1.f);
        float bx = wx - ex * t, by = wy - ey * t;
        d = fminf(d, bx * bx + by * by);
        bool c1 = py >= v[i][1], c2 = py < v[j][1], c3 = ex * wy > ey * wx;
        if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) sgn = -sgn;
    }
    return sgn * sqrtf(d);
}

// Arc symmetric around the +Y axis; sn/cs describe the half-aperture angle.
static float arcDist(float X, float Y, float sn, float cs, float ra, float rb) {
    X = fabsf(X);
    float d;
    if (cs * X > sn * Y) {
        float dx = X - sn * ra, dy = Y - cs * ra;
        d = sqrtf(dx * dx + dy * dy);
    } else {
        d = fabsf(sqrtf(X * X + Y * Y) - ra);
    }
    return d - rb;
}

static void blend(float& r, float& g, float& b, float& a, const float* c, float ca) {
    float inv = 1.f - ca;
    r = c[0] * ca + r * inv;
    g = c[1] * ca + g * inv;
    b = c[2] * ca + b * inv;
    a = ca + a * inv;
}

static const float SPK[6][2] = {{4.2f, 10.f}, {7.2f, 10.f}, {11.4f, 6.6f}, {11.4f, 17.4f}, {7.2f, 14.f}, {4.2f, 14.f}};
static const float ARC_S = 0.6691f, ARC_C = 0.7431f;  // 42 degree half-aperture

static void ensureBitmap(int w, int h) {
    if (dib && w == dibW && h == dibH) return;
    if (dib) {
        SelectObject(memDC, oldBitmap);
        DeleteObject(dib);
        dib = nullptr;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, (void**)&pixels, nullptr, 0);
    if (dib) oldBitmap = (HBITMAP)SelectObject(memDC, dib);
    dibW = w;
    dibH = h;
}

static void updateMonitor() {
    POINT pt{0, 0};
    if (cfg.cursorMonitor) GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, cfg.cursorMonitor ? MONITOR_DEFAULTTONEAREST : MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return;
    monitorRect = mi.rcWork;
    typedef HRESULT(WINAPI * DpiFn)(HMONITOR, int, UINT*, UINT*);
    static HMODULE shcore = LoadLibraryW(L"shcore.dll");
    static DpiFn fn = shcore ? (DpiFn)GetProcAddress(shcore, "GetDpiForMonitor") : nullptr;
    UINT dx = 96, dy = 96;
    scaleFactor = (fn && SUCCEEDED(fn(mon, 0, &dx, &dy)) && dx) ? dx / 96.f : 1.f;
}

// ------------------------------------------------------------------ render

static void render() {
    const float S = scaleFactor, W = cfg.width, H = 46.f, M = 38.f;
    const int bw = (int)ceilf((W + 2 * M) * S), bh = (int)ceilf((H + 2 * M) * S);
    ensureBitmap(bw, bh);
    if (!dib || !pixels) return;

    const float k = S * (0.90f + 0.10f * hud.pos) * (1.f + 0.018f * hud.bump);
    const float cx = bw * 0.5f, cy = bh * 0.5f - (1.f - hud.pos) * 14.f * S;
    const float hw = W * 0.5f, hh = H * 0.5f, rad = clampf(cfg.radius, 0.f, hh);
    const float barL = -hw + 46.f, barR = hw - 18.f, barW = barR - barL, barH = 6.f, barC = (barL + barR) * 0.5f;
    const float iconX = -hw + 24.f;
    const float fillW = barW * clampf(hud.display, 0.f, 1.f);
    const int N = 16;
    const float segW = barW / N;
    const bool segmented = hud.isBrightness ? cfg.segBrightness : cfg.segVolume;
    const float iconS = 20.f / 24.f, ks = k * iconS;

    for (int y = 0; y < bh; y++) {
        const float py = ((y + 0.5f) - cy) / k;
        uint32_t* row = pixels + (size_t)y * bw;
        for (int x = 0; x < bw; x++) {
            const float px = ((x + 0.5f) - cx) / k;
            float r = 0, g = 0, b = 0, a = 0;

            const float d = roundBox(px, py, hw, hh, rad);
            const float c0 = coverage(d, k);

            if (c0 < 1.f) {
                const float ds = roundBox(px, py - 4.f, hw, hh, rad);
                const float sh = pal.shadowA * expf(-fmaxf(ds, 0.f) / 7.f) * (1.f - c0);
                static const float black[3] = {0, 0, 0};
                if (sh > 0.0005f) blend(r, g, b, a, black, sh);
            }

            if (c0 > 0.f) {
                blend(r, g, b, a, pal.bg, pal.bgA * c0);
                const float edge = clampf(c0 - coverage(d + 1.f, k), 0.f, 1.f);
                if (edge > 0.f) blend(r, g, b, a, pal.border, pal.borderA * edge);

                // bar
                if (fabsf(py) < barH * 0.5f + 1.5f && px > barL - 1.5f && px < barR + 1.5f) {
                    float mask = 1.f;
                    if (segmented) {
                        const int j = (int)floorf((px - barL) / segW + 0.5f);
                        if (j > 0 && j < N)
                            mask = clampf((fabsf(px - barL - j * segW) - 0.8f) * k + 0.5f, 0.f, 1.f);
                    }
                    const float ct = coverage(roundBox(px - barC, py, barW * 0.5f, barH * 0.5f, barH * 0.5f), k) * mask;
                    if (ct > 0.f) blend(r, g, b, a, pal.track, pal.trackA * ct);
                    if (fillW > 0.2f) {
                        const float rr = fminf(barH * 0.5f, fillW * 0.5f);
                        const float cf = coverage(roundBox(px - (barL + fillW * 0.5f), py, fillW * 0.5f, barH * 0.5f, rr), k) * mask;
                        if (cf > 0.f) blend(r, g, b, a, pal.fill, pal.fillA * cf);
                    }
                }

                // icon
                if (fabsf(px - iconX) < 13.f && fabsf(py) < 13.f) {
                    if (hud.isBrightness) {
                        const float ix = px - iconX, iy = py;
                        const float dist = sqrtf(ix * ix + iy * iy);
                        float glyph = coverage(fabsf(dist - 5.f) - 1.2f, k);
                        for (int q = 0; q < 8; q++) {
                            const float ang = q * 0.7853981634f, ax = cosf(ang), ay = sinf(ang);
                            const float ray = coverage(segDist(ix, iy, ax * 8.f, ay * 8.f, ax * 11.f, ay * 11.f) - 0.9f, k);
                            glyph = 1.f - (1.f - glyph) * (1.f - ray);
                        }
                        if (glyph > 0.f) blend(r, g, b, a, pal.icon, pal.iconA * glyph * c0);
                    } else {
                        const float ix = (px - iconX) / iconS + 12.f, iy = py / iconS + 12.f;
                        float u = coverage(polyDist(SPK, 6, ix, iy) - 1.f, ks);
                        for (int i = 0; i < 3; i++) {
                            if (hud.wave[i] > 0.01f) {
                                const float dw = arcDist(iy - 12.f, ix - 11.f, ARC_S, ARC_C, 4.8f + 3.f * i, 0.95f);
                                const float cw = coverage(dw, ks) * hud.wave[i];
                                u = 1.f - (1.f - u) * (1.f - cw);
                            }
                        }
                        if (hud.slash > 0.01f) {
                            const float ex = 4.2f + 15.6f * hud.slash, ey = 4.4f + 15.2f * hud.slash;
                            const float dsg = segDist(ix, iy, 4.2f, 4.4f, ex, ey);
                            u *= (1.f - coverage(dsg - 2.2f, ks));
                            const float cs = coverage(dsg - 1.05f, ks);
                            u = 1.f - (1.f - u) * (1.f - cs);
                        }
                        if (u > 0.f) blend(r, g, b, a, pal.icon, pal.iconA * u * c0);
                    }
                }
            }

            const int A = clampi((int)(a * 255.f + 0.5f), 0, 255);
            const int R = clampi((int)(r * 255.f + 0.5f), 0, 255);
            const int G = clampi((int)(g * 255.f + 0.5f), 0, 255);
            const int B = clampi((int)(b * 255.f + 0.5f), 0, 255);
            row[x] = ((uint32_t)A << 24) | ((uint32_t)R << 16) | ((uint32_t)G << 8) | (uint32_t)B;
        }
    }

    POINT dst{};
    dst.x = (int)roundf(monitorRect.right - cfg.marginX * S - W * S * 0.5f - bw * 0.5f);
    dst.y = (int)roundf(monitorRect.top + cfg.marginY * S + H * S * 0.5f - bh * 0.5f);
    SIZE size{bw, bh};
    POINT src{0, 0};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, (BYTE)(clampf(hud.pos * 1.6f, 0.f, 1.f) * 255.f + 0.5f), AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, nullptr, &dst, &size, memDC, &src, 0, &bf, ULW_ALPHA);
}

// ------------------------------------------------------------------- audio

static void waveTargets(float v, bool m, float* wt, float* sl) {
    const bool off = m || v <= 0.001f;
    wt[0] = off ? 0.f : 1.f;
    wt[1] = (!off && v > 0.34f) ? 1.f : 0.f;
    wt[2] = (!off && v > 0.67f) ? 1.f : 0.f;
    *sl = off ? 1.f : 0.f;
}

// Jump straight to a volume state without animating (only while the HUD is hidden).
static void snapVolume(float v, bool m) {
    hud.isBrightness = false;
    hud.value = v;
    hud.muted = m;
    hud.target = hud.display = m ? 0.f : v;
    float wt[3], sl;
    waveTargets(v, m, wt, &sl);
    for (int i = 0; i < 3; i++) hud.wave[i] = wt[i];
    hud.slash = sl;
}

static void releaseAudio() {
    if (audioVolume) { audioVolume->Release(); audioVolume = nullptr; }
    if (audioDeviceId) { CoTaskMemFree(audioDeviceId); audioDeviceId = nullptr; }
}

static bool acquireAudio(bool force) {
    if (!audioEnum && FAILED(CoCreateInstance(CLSID_MMDevEnum_, nullptr, CLSCTX_ALL, IID_IMMDevEnum_, (void**)&audioEnum)))
        return false;
    IMMDevice* dev = nullptr;
    if (FAILED(audioEnum->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev)) || !dev) {
        releaseAudio();
        return false;
    }
    LPWSTR id = nullptr;
    dev->GetId(&id);
    const bool same = audioVolume && audioDeviceId && id && !wcscmp(audioDeviceId, id);
    if (same && !force) {
        dev->Release();
        CoTaskMemFree(id);
        return true;
    }
    releaseAudio();
    IAudioEndpointVolume* ep = nullptr;
    HRESULT hr = dev->Activate(IID_IAudioEndpointVolume_, CLSCTX_ALL, nullptr, (void**)&ep);
    dev->Release();
    if (FAILED(hr) || !ep) {
        if (id) CoTaskMemFree(id);
        return false;
    }
    audioVolume = ep;
    audioDeviceId = id;
    float v = 0;
    BOOL m = FALSE;
    ep->GetMasterVolumeLevelScalar(&v);
    ep->GetMute(&m);
    lastVolume = v;
    lastMute = m;
    if (!hud.visible) snapVolume(v, m != FALSE);
    return true;
}

// ------------------------------------------- hiding the Windows OSD window

static ULONGLONG osdUntil = 0;
static bool osdArmed = false;
static HWND osdHandles[4];
static int osdHandleCount = 0;

static bool isOsdHost(HWND h) {
    HWND bridge = FindWindowExW(h, nullptr, L"Windows.UI.Composition.DesktopWindowContentBridge", nullptr);
    return bridge != nullptr;
}

static void hideOsdWindows() {
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, L"XamlExplorerHostIslandWindow", nullptr)) != nullptr) {
        if (!IsWindowVisible(h) || IsIconic(h) || !isOsdHost(h)) continue;
        RECT r{};
        if (!GetWindowRect(h, &r)) continue;
        const int w = r.right - r.left, ht = r.bottom - r.top;
        // The OSD is small. Skip big hosts such as Alt+Tab and Task View.
        if (w <= 0 || ht <= 0 || w > 1200 || ht > 600) continue;
        Wh_Log(L"Minimizing OSD host %p (%dx%d)", h, w, ht);
        bool known = false;
        for (int i = 0; i < osdHandleCount; i++) if (osdHandles[i] == h) known = true;
        if (!known && osdHandleCount < 4) osdHandles[osdHandleCount++] = h;
        ShowWindowAsync(h, SW_MINIMIZE);
    }
}

static void restoreOsd() {
    for (int i = 0; i < osdHandleCount; i++) {
        if (IsWindow(osdHandles[i]) && IsIconic(osdHandles[i])) ShowWindowAsync(osdHandles[i], SW_RESTORE);
    }
    osdHandleCount = 0;
}

// Watch for the Windows popup for a short while after a volume/brightness change.
static void armOsd() {
    if (!cfg.hideOsd || !hwnd) return;
    osdUntil = GetTickCount64() + 1800;
    if (!osdArmed) {
        osdArmed = true;
        SetTimer(hwnd, TID_OSD, 15, nullptr);
    }
}

static void osdTick() {
    hideOsdWindows();
    if (GetTickCount64() > osdUntil) {
        KillTimer(hwnd, TID_OSD);
        osdArmed = false;
    }
}

// -------------------------------------------------------------- HUD logic

static void trigger(float value, bool muted, bool key, bool brightness) {
    const ULONGLONG now = GetTickCount64();
    if (!key) armOsd();

    hud.value = value;
    hud.muted = muted;
    hud.target = muted ? 0.f : value;
    if (hud.isBrightness != brightness) {
        hud.isBrightness = brightness;
        hud.display = hud.target;  // different bar, don't glide from the other value
    }
    hud.lastTrigger = now;
    if (key) {
        // Only bump on separate taps, not on every auto-repeat while a key is held.
        if (now - hud.lastKey > 220) hud.bump = 1.f;
        hud.lastKey = now;
    }

    buildPalette();
    updateMonitor();
    hud.active = true;

    if (!hud.visible) {
        hud.visible = true;
        hud.pos = 0;
        hud.velocity = 0;
        QueryPerformanceCounter(&hud.lastFrame);
        render();
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetTimer(hwnd, TID_ANIM, 8, nullptr);
    }
}

static void tick() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (float)((double)(now.QuadPart - hud.lastFrame.QuadPart) / (double)qpcFreq.QuadPart);
    hud.lastFrame = now;
    dt = clampf(dt, 0.001f, 0.05f);

    if (hud.active && GetTickCount64() - hud.lastTrigger > (ULONGLONG)cfg.holdMs) hud.active = false;

    const float target = hud.active ? 1.f : 0.f;
    const float w = hud.active ? 38.f : 26.f;
    const float z = hud.active ? 0.72f : 1.f;
    int count = (int)ceilf(dt * 240.f);
    if (count < 1) count = 1;
    const float h = dt / count;
    for (int i = 0; i < count; i++) {
        const float acc = -w * w * (hud.pos - target) - 2.f * z * w * hud.velocity;
        hud.velocity += acc * h;
        hud.pos += hud.velocity * h;
    }

    hud.display += (hud.target - hud.display) * (1.f - expf(-dt * 22.f));
    hud.bump *= expf(-dt * 9.f);

    float wt[3], st;
    waveTargets(hud.value, hud.muted, wt, &st);
    const float e2 = 1.f - expf(-dt * 16.f);
    for (int i = 0; i < 3; i++) hud.wave[i] += (wt[i] - hud.wave[i]) * e2;
    hud.slash += (st - hud.slash) * (1.f - expf(-dt * 13.f));

    if (!hud.active && hud.pos < 0.015f && fabsf(hud.velocity) < 1.f) {
        hud.pos = 0;
        hud.velocity = 0;
        hud.visible = false;
        KillTimer(hwnd, TID_ANIM);
        ShowWindow(hwnd, SW_HIDE);
        return;
    }
    render();
}

static void volumeKey(UINT vk) {
    if (!acquireAudio(false) || !audioVolume) return;
    float v = 0;
    BOOL m = FALSE;
    audioVolume->GetMasterVolumeLevelScalar(&v);
    audioVolume->GetMute(&m);

    if (vk == VK_VOLUME_MUTE) {
        m = !m;
        audioVolume->SetMute(m, nullptr);
    } else {
        const bool fine = (GetAsyncKeyState(VK_SHIFT) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000);
        const float step = (fine ? 0.5f : 2.f) / 100.f;
        v = roundf(v * 200.f) / 200.f;  // keep on a clean 0.5% grid
        v = clampf(v + (vk == VK_VOLUME_UP ? step : -step), 0.f, 1.f);
        audioVolume->SetMasterVolumeLevelScalar(v, nullptr);
        if (m) {
            m = FALSE;
            audioVolume->SetMute(FALSE, nullptr);
        }
    }
    // Read back what the device really did, so polling doesn't see a "change" afterwards.
    audioVolume->GetMasterVolumeLevelScalar(&v);
    audioVolume->GetMute(&m);
    lastVolume = v;
    lastMute = m;
    trigger(v, m != FALSE, true, false);
}

static void pollAudio() {
    static int counter = 0;
    if (!audioVolume || (++counter % 10) == 0) acquireAudio(false);
    if (!audioVolume) return;
    float v = 0;
    BOOL m = FALSE;
    if (FAILED(audioVolume->GetMasterVolumeLevelScalar(&v)) || FAILED(audioVolume->GetMute(&m))) {
        acquireAudio(true);
        return;
    }
    if (fabsf(v - lastVolume) > 0.0015f || m != lastMute) {
        lastVolume = v;
        lastMute = m;
        if (cfg.showExternal) trigger(v, m != FALSE, false, false);
        else if (!hud.visible) snapVolume(v, m != FALSE);
    }
}

// -------------------------------------------- brightness (WMI, own thread)

static int wmiGetByte(IWbemClassObject* obj, const wchar_t* name) {
    VARIANT v;
    VariantInit(&v);
    int r = -1;
    if (SUCCEEDED(obj->Get(name, 0, &v, nullptr, nullptr))) {
        if (v.vt == VT_UI1) r = v.bVal;
        else if (v.vt == VT_I4) r = v.lVal;
        else if (v.vt == VT_I2) r = v.iVal;
    }
    VariantClear(&v);
    return r < 0 ? -1 : (r > 100 ? 100 : r);
}

static bool wmiConnect(IWbemLocator** loc, IWbemServices** svc) {
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (void**)loc)))
        return false;
    BSTR ns = SysAllocString(L"ROOT\\WMI");
    HRESULT hr = (*loc)->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, svc);
    SysFreeString(ns);
    if (FAILED(hr)) {
        (*loc)->Release();
        *loc = nullptr;
        *svc = nullptr;
        return false;
    }
    CoSetProxyBlanket(*svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    return true;
}

static int wmiReadBrightness(IWbemServices* svc) {
    IEnumWbemClassObject* en = nullptr;
    BSTR lang = SysAllocString(L"WQL");
    BSTR q = SysAllocString(L"SELECT CurrentBrightness FROM WmiMonitorBrightness");
    HRESULT hr = svc->ExecQuery(lang, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
    SysFreeString(lang);
    SysFreeString(q);
    if (FAILED(hr) || !en) return -1;
    IWbemClassObject* obj = nullptr;
    ULONG n = 0;
    int result = -1;
    if (SUCCEEDED(en->Next(1000, 1, &obj, &n)) && n && obj) {
        result = wmiGetByte(obj, L"CurrentBrightness");
        obj->Release();
    }
    en->Release();
    return result;
}

static IEnumWbemClassObject* wmiSubscribe(IWbemServices* svc) {
    IEnumWbemClassObject* en = nullptr;
    BSTR lang = SysAllocString(L"WQL");
    BSTR q = SysAllocString(L"SELECT * FROM WmiMonitorBrightnessEvent");
    HRESULT hr = svc->ExecNotificationQuery(lang, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
    SysFreeString(lang);
    SysFreeString(q);
    if (FAILED(hr) || !en) return nullptr;
    CoSetProxyBlanket(en, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    return en;
}

// All WMI work happens here, so the UI thread and the keyboard hook never wait on it.
static DWORD WINAPI brightnessThread(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;
    IEnumWbemClassObject* ev = nullptr;
    int last = -1, failures = 0;
    ULONGLONG nextPoll = 0;

    while (WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0) {
        if (!svc) {
            if (!wmiConnect(&loc, &svc)) {
                if (WaitForSingleObject(stopEvent, 15000) == WAIT_OBJECT_0) break;
                continue;
            }
            ev = wmiSubscribe(svc);
            last = -1;
            failures = 0;
            nextPoll = 0;
        }

        int v = -1;
        if (ev) {
            IWbemClassObject* obj = nullptr;
            ULONG n = 0;
            HRESULT hr = ev->Next(200, 1, &obj, &n);
            if (FAILED(hr)) {
                ev->Release();
                ev = nullptr;
            } else if (n && obj) {
                v = wmiGetByte(obj, L"Brightness");
                obj->Release();
            }
        } else if (WaitForSingleObject(stopEvent, 200) == WAIT_OBJECT_0) {
            break;
        }

        // Fallback poll, in case the system doesn't raise brightness events.
        if (v < 0 && GetTickCount64() >= nextPoll) {
            nextPoll = GetTickCount64() + 1200;
            v = wmiReadBrightness(svc);
            if (v < 0) {
                if (++failures >= 3) {
                    // No WMI brightness (desktop PC?). Back off and try again later.
                    if (ev) { ev->Release(); ev = nullptr; }
                    svc->Release(); svc = nullptr;
                    loc->Release(); loc = nullptr;
                    if (WaitForSingleObject(stopEvent, 30000) == WAIT_OBJECT_0) break;
                }
                continue;
            }
            failures = 0;
        }

        if (v >= 0 && v != last) {
            const bool first = last < 0;
            last = v;
            if (!first && hwnd) PostMessageW(hwnd, WM_APP_BRIGHT, (WPARAM)v, 0);
        }
    }

    if (ev) ev->Release();
    if (svc) svc->Release();
    if (loc) loc->Release();
    CoUninitialize();
    return 0;
}

// ---------------------------------------------- keyboard hook (own thread)

static LRESULT CALLBACK keyProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && hwnd && cfg.intercept) {
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)lp;
        if (k->vkCode == VK_VOLUME_UP || k->vkCode == VK_VOLUME_DOWN || k->vkCode == VK_VOLUME_MUTE) {
            if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) PostMessageW(hwnd, WM_APP_KEY, k->vkCode, 0);
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

static DWORD WINAPI hookThread(LPVOID) {
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);  // create the message queue
    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, keyProc, GetModuleHandleW(nullptr), 0);
    SetEvent(hookReady);
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (hook) UnhookWindowsHookEx(hook);
    return 0;
}

// ---------------------------------------------------------- UI thread

static LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_APP_KEY:
            volumeKey((UINT)wp);
            return 0;
        case WM_APP_BRIGHT:
            if (cfg.showBrightness) trigger((int)wp / 100.f, false, false, true);
            else armOsd();
            return 0;
        case WM_APP_SETTINGS:
            buildPalette();
            updateMonitor();
            if (!cfg.hideOsd) restoreOsd();
            if (hud.visible) render();
            return 0;
        case WM_TIMER:
            if (wp == TID_ANIM) tick();
            else if (wp == TID_POLL) pollAudio();
            else if (wp == TID_OSD) osdTick();
            return 0;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static DWORD WINAPI uiThread(LPVOID) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    QueryPerformanceFrequency(&qpcFreq);
    HINSTANCE inst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"WH_MacVolumeHUD";
    RegisterClassExW(&wc);

    HWND created = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                   wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
    memDC = CreateCompatibleDC(nullptr);
    buildPalette();
    updateMonitor();
    acquireAudio(true);
    if (created) SetTimer(created, TID_POLL, 100, nullptr);
    hwnd = created;
    SetEvent(uiReady);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    restoreOsd();
    HWND toDestroy = hwnd;
    hwnd = nullptr;
    if (toDestroy) {
        KillTimer(toDestroy, TID_ANIM);
        KillTimer(toDestroy, TID_POLL);
        KillTimer(toDestroy, TID_OSD);
        DestroyWindow(toDestroy);
    }
    releaseAudio();
    if (audioEnum) { audioEnum->Release(); audioEnum = nullptr; }
    if (dib) { SelectObject(memDC, oldBitmap); DeleteObject(dib); dib = nullptr; pixels = nullptr; }
    if (memDC) { DeleteDC(memDC); memDC = nullptr; }
    UnregisterClassW(wc.lpszClassName, inst);
    CoUninitialize();
    return 0;
}

// ------------------------------------------------- Windhawk entry points

BOOL Wh_ModInit() {
    // Only one explorer.exe process should own the HUD.
    mutexHandle = CreateMutexW(nullptr, FALSE, L"Local\\WH_MacVolumeHUD_Instance");
    if (mutexHandle && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutexHandle);
        mutexHandle = nullptr;
        return TRUE;
    }
    loadSettings();
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    uiReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    hookReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    uiThreadHandle = CreateThread(nullptr, 0, uiThread, nullptr, 0, &uiThreadId);
    if (!uiThreadHandle) return FALSE;
    WaitForSingleObject(uiReady, 5000);

    if (hwnd) {
        hookThreadHandle = CreateThread(nullptr, 0, hookThread, nullptr, 0, &hookThreadId);
        if (hookThreadHandle) WaitForSingleObject(hookReady, 3000);
        brightThreadHandle = CreateThread(nullptr, 0, brightnessThread, nullptr, 0, nullptr);
    }
    return TRUE;
}

void Wh_ModUninit() {
    if (stopEvent) SetEvent(stopEvent);
    if (hookThreadHandle) {
        PostThreadMessageW(hookThreadId, WM_QUIT, 0, 0);
        WaitForSingleObject(hookThreadHandle, 5000);
        CloseHandle(hookThreadHandle);
        hookThreadHandle = nullptr;
    }
    if (brightThreadHandle) {
        WaitForSingleObject(brightThreadHandle, 8000);
        CloseHandle(brightThreadHandle);
        brightThreadHandle = nullptr;
    }
    if (uiThreadHandle) {
        PostThreadMessageW(uiThreadId, WM_QUIT, 0, 0);
        WaitForSingleObject(uiThreadHandle, 5000);
        CloseHandle(uiThreadHandle);
        uiThreadHandle = nullptr;
    }
    if (stopEvent) { CloseHandle(stopEvent); stopEvent = nullptr; }
    if (uiReady) { CloseHandle(uiReady); uiReady = nullptr; }
    if (hookReady) { CloseHandle(hookReady); hookReady = nullptr; }
    if (mutexHandle) { CloseHandle(mutexHandle); mutexHandle = nullptr; }
}

void Wh_ModSettingsChanged() {
    loadSettings();
    if (hwnd) PostMessageW(hwnd, WM_APP_SETTINGS, 0, 0);
}
