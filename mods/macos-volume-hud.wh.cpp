// ==WindhawkMod==
// @id              macos-volume-hud
// @name            macOS Volume & Brightness HUD
// @description     macOS-inspired volume and brightness HUD with configurable backgrounds and animations
// @version         1.6.1
// @author          playr0264
// @github          https://github.com/playr0264
// @include         explorer.exe
// @compilerOptions -lole32 -loleaut32 -luser32 -lgdi32 -ladvapi32 -lwbemuuid
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# macOS Volume & Brightness HUD

Displays a compact macOS-inspired HUD in the top-right corner when
the volume or supported display brightness changes.

## Features
- Volume and brightness indicators
- Acrylic, Blur and Solid background modes
- Animated HUD appearance and dismissal
- Animated speaker waves and mute indicator
- Optional segmented progress bars
- Automatic light and dark color themes
- Custom icon, bar and track colors
- Adjustable corner radius, opacity, width and margins
- Optional suppression of the native Windows OSD

## Background effects
- Acrylic: Captured and blurred background with a translucent tint
- Blur: Captured and blurred background without the acrylic tint
- Solid: Solid theme-colored background

The background is captured when the HUD appears. It is not a live,
continuously updating desktop blur.

## Brightness
The HUD shows brightness changes reported by WMI on compatible built-in
displays. Brightness keys are handled by Windows or the device
manufacturer. External monitors without WMI brightness support are not
displayed by this mod.

## Volume
Volume keys are intercepted and volume is changed in fixed 2% steps.
Volume changes made elsewhere can also be displayed when external
volume monitoring is enabled.

## Settings
Configure the theme, background effect, blur radius, colors, size,
position, display duration and monitor in the mod settings.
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
- backgroundEffect: acrylic
  $name: Background effect
  $options:
  - acrylic: Acrylic
  - blur: Blur
  - none: Solid
- blurRadius: 12
  $name: Blur radius
  $description: Controls the strength of the captured background blur.
- hideNativeOsd: true
  $name: Hide the native Windows OSD
  $description: Attempts to suppress the native Windows volume and brightness popups.
- showExternal: true
  $name: Show volume changes made elsewhere
- showBrightness: true
  $name: Show brightness changes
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
#include <new>

#define WM_APP_KEY        (WM_APP + 1)
#define WM_APP_BRIGHT     (WM_APP + 2)
#define WM_APP_SETTINGS   (WM_APP + 3)
#define WM_APP_BRIGHT_KEY (WM_APP + 4)

#ifndef VK_BRIGHTNESS_UP
#define VK_BRIGHTNESS_UP 0x6F
#endif

#ifndef VK_BRIGHTNESS_DOWN
#define VK_BRIGHTNESS_DOWN 0x70
#endif

#define TID_ANIM 1
#define TID_POLL 2
#define TID_OSD  3

struct Settings {
    int theme, holdMs, brightnessStep;
    int backgroundEffect, blurRadius;
    bool intercept, hideOsd, showExternal, showBrightness;
    bool fineBrightness;
    bool segVolume, segBrightness, cursorMonitor;
    float radius, opacity, width, marginX, marginY;
    bool customIcon, customBar, customTrack;
    COLORREF iconColor, barColor, trackColor;
};

static Settings cfg{};

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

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

    cfg.backgroundEffect = 0;
    p = Wh_GetStringSetting(L"backgroundEffect");
    if (p) {
        if (!wcscmp(p, L"blur")) cfg.backgroundEffect = 1;
        else if (!wcscmp(p, L"none")) cfg.backgroundEffect = 2;
        Wh_FreeStringSetting(p);
    }

    cfg.blurRadius = clampi(Wh_GetIntSetting(L"blurRadius"), 2, 24);

    p = Wh_GetStringSetting(L"monitor");
    cfg.cursorMonitor = p && !wcscmp(p, L"cursor");
    if (p) Wh_FreeStringSetting(p);

    cfg.intercept = true;          // volume keys are always handled by the mod
    cfg.hideOsd = Wh_GetIntSetting(L"hideNativeOsd") != 0;
    cfg.showExternal = Wh_GetIntSetting(L"showExternal") != 0;
    cfg.showBrightness = Wh_GetIntSetting(L"showBrightness") != 0;
    cfg.fineBrightness = false;    // brightness keys are left to Windows
    cfg.brightnessStep = 2;        // unused while fineBrightness is off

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
    cfg.iconColor = parseColor(p, &ok);
    cfg.customIcon = ok;
    if (p) Wh_FreeStringSetting(p);

    p = Wh_GetStringSetting(L"barColor");
    cfg.barColor = parseColor(p, &ok);
    cfg.customBar = ok;
    if (p) Wh_FreeStringSetting(p);

    p = Wh_GetStringSetting(L"trackColor");
    cfg.trackColor = parseColor(p, &ok);
    cfg.customTrack = ok;
    if (p) Wh_FreeStringSetting(p);
}

// ----------------------------------------------------------------- globals

static HANDLE mutexHandle, uiThreadHandle, uiReady;
static HANDLE hookThreadHandle, hookReady, brightThreadHandle, stopEvent;
static DWORD uiThreadId, hookThreadId;

static HWND hwnd;
static HDC memDC;
static HBITMAP dib, oldBitmap;
static uint32_t* pixels;
static int dibW, dibH;

static RECT monitorRect{};
static float scaleFactor = 1.f;
static LARGE_INTEGER qpcFreq{};

static volatile LONG currentBrightness = -1;

static HDC blurDC;
static HBITMAP blurBitmap, blurOldBitmap;
static uint32_t* blurPixels;
static uint32_t* blurTemp;
static int blurW, blurH;
static bool blurCaptured = false;
static bool blurAttempted = false;

static const CLSID CLSID_MMDevEnum_ = {
    0xBCDE0395, 0xE52F, 0x467C,
    {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}
};

static const IID IID_IMMDevEnum_ = {
    0xA95664D2, 0x9614, 0x4F35,
    {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}
};

static const IID IID_IAudioEndpointVolume_ = {
    0x5CDF2C82, 0x841E, 0x4546,
    {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}
};

static IMMDeviceEnumerator* audioEnum;
static IAudioEndpointVolume* audioVolume;
static WCHAR* audioDeviceId;
static float lastVolume = -1.f;
static BOOL lastMute = FALSE;

struct Hud {
    bool active = false;
    bool visible = false;
    bool isBrightness = false;
    bool muted = false;

    ULONGLONG lastTrigger = 0;
    ULONGLONG lastKey = 0;

    float value = 0;
    float target = 0;
    float display = 0;
    float pos = 0;
    float velocity = 0;
    float bump = 0;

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
         RegGetValueW(
             HKEY_CURRENT_USER,
             L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
             L"AppsUseLightTheme",
             RRF_RT_REG_DWORD,
             nullptr,
             &light,
             &sz
         ) == ERROR_SUCCESS && light);

    if (isLight) {
        pal = {
            {.976f, .976f, .980f},
            {0, 0, 0},
            {0, 0, 0},
            {.10f, .10f, .11f},
            {.10f, .10f, .11f},
            cfg.opacity, .10f, .12f, .82f, .85f, .22f
        };
    } else {
        pal = {
            {.118f, .118f, .125f},
            {1, 1, 1},
            {1, 1, 1},
            {1, 1, 1},
            {1, 1, 1},
            cfg.opacity, .12f, .20f, .95f, .95f, .45f
        };
    }

    if (cfg.customIcon) rgbOf(cfg.iconColor, pal.icon);
    if (cfg.customBar) rgbOf(cfg.barColor, pal.fill);
    if (cfg.customTrack) rgbOf(cfg.trackColor, pal.track);
}

// ------------------------------------------------------ drawing helpers

static float coverage(float d, float k) {
    return clampf(0.5f - d * k, 0.f, 1.f);
}

static float roundBox(float x, float y, float hx, float hy, float r) {
    float qx = fabsf(x) - hx + r;
    float qy = fabsf(y) - hy + r;
    float mx = fmaxf(qx, 0.f);
    float my = fmaxf(qy, 0.f);

    return sqrtf(mx * mx + my * my) +
           fminf(fmaxf(qx, qy), 0.f) - r;
}

static float segDist(
    float x, float y,
    float ax, float ay,
    float bx, float by
) {
    float vx = bx - ax, vy = by - ay;
    float wx = x - ax, wy = y - ay;

    float t = clampf(
        (wx * vx + wy * vy) / (vx * vx + vy * vy + 1e-6f),
        0.f, 1.f
    );

    float dx = wx - vx * t;
    float dy = wy - vy * t;

    return sqrtf(dx * dx + dy * dy);
}

static float polyDist(
    const float (*v)[2],
    int n,
    float px,
    float py
) {
    float dx = px - v[0][0];
    float dy = py - v[0][1];
    float d = dx * dx + dy * dy;
    float sgn = 1.f;

    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float ex = v[j][0] - v[i][0];
        float ey = v[j][1] - v[i][1];
        float wx = px - v[i][0];
        float wy = py - v[i][1];

        float t = clampf(
            (wx * ex + wy * ey) / (ex * ex + ey * ey),
            0.f, 1.f
        );

        float bx = wx - ex * t;
        float by = wy - ey * t;

        d = fminf(d, bx * bx + by * by);

        bool c1 = py >= v[i][1];
        bool c2 = py < v[j][1];
        bool c3 = ex * wy > ey * wx;

        if ((c1 && c2 && c3) || (!c1 && !c2 && !c3))
            sgn = -sgn;
    }

    return sgn * sqrtf(d);
}

static float arcDist(
    float X, float Y,
    float sn, float cs,
    float ra, float rb
) {
    X = fabsf(X);
    float d;

    if (cs * X > sn * Y) {
        float dx = X - sn * ra;
        float dy = Y - cs * ra;
        d = sqrtf(dx * dx + dy * dy);
    } else {
        d = fabsf(sqrtf(X * X + Y * Y) - ra);
    }

    return d - rb;
}

static void blend(
    float& r, float& g, float& b, float& a,
    const float* c,
    float ca
) {
    float inv = 1.f - ca;

    r = c[0] * ca + r * inv;
    g = c[1] * ca + g * inv;
    b = c[2] * ca + b * inv;
    a = ca + a * inv;
}

static const float SPK[6][2] = {
    {4.2f, 10.f},
    {7.2f, 10.f},
    {11.4f, 6.6f},
    {11.4f, 17.4f},
    {7.2f, 14.f},
    {4.2f, 14.f}
};

static const float ARC_S = 0.6691f;
static const float ARC_C = 0.7431f;

// ------------------------------------------------------------- bitmap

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

    dib = CreateDIBSection(
        memDC, &bi, DIB_RGB_COLORS,
        (void**)&pixels, nullptr, 0
    );

    if (dib)
        oldBitmap = (HBITMAP)SelectObject(memDC, dib);

    dibW = w;
    dibH = h;
}

// ---------------------------------------------------------- blur engine

static bool ensureBlurBitmap(int w, int h) {
    if (blurBitmap && w == blurW && h == blurH &&
        blurTemp && blurPixels) {
        return true;
    }

    if (blurDC && blurOldBitmap)
        SelectObject(blurDC, blurOldBitmap);

    if (blurBitmap) {
        DeleteObject(blurBitmap);
        blurBitmap = nullptr;
    }

    if (blurDC) {
        DeleteDC(blurDC);
        blurDC = nullptr;
    }

    delete[] blurTemp;
    blurTemp = nullptr;
    blurPixels = nullptr;

    blurDC = CreateCompatibleDC(nullptr);
    if (!blurDC) return false;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    blurBitmap = CreateDIBSection(
        blurDC, &bi, DIB_RGB_COLORS,
        (void**)&blurPixels, nullptr, 0
    );

    if (!blurBitmap || !blurPixels) return false;

    blurOldBitmap = (HBITMAP)SelectObject(blurDC, blurBitmap);

    blurTemp = new (std::nothrow) uint32_t[(size_t)w * h];
    if (!blurTemp) return false;

    blurW = w;
    blurH = h;

    return true;
}

static bool captureAndBlur(
    POINT dst,
    int w,
    int h,
    int radius
) {
    if (!ensureBlurBitmap(w, h))
        return false;

    HDC screen = GetDC(nullptr);
    if (!screen) return false;

    BOOL copied = BitBlt(
        blurDC,
        0, 0,
        w, h,
        screen,
        dst.x, dst.y,
        SRCCOPY
    );

    ReleaseDC(nullptr, screen);

    if (!copied) return false;

    radius = clampi(radius, 1, 24);

    for (int y = 0; y < h; y++) {
        unsigned int sr = 0;
        unsigned int sg = 0;
        unsigned int sb = 0;

        for (int i = -radius; i <= radius; i++) {
            uint32_t p = blurPixels[
                (size_t)y * w + clampi(i, 0, w - 1)
            ];

            sr += (p >> 16) & 255;
            sg += (p >> 8) & 255;
            sb += p & 255;
        }

        for (int x = 0; x < w; x++) {
            unsigned int count = radius * 2 + 1;

            blurTemp[(size_t)y * w + x] =
                0xFF000000 |
                ((sr / count) << 16) |
                ((sg / count) << 8) |
                (sb / count);

            int removeX = clampi(x - radius, 0, w - 1);
            int addX = clampi(x + radius + 1, 0, w - 1);

            uint32_t remove =
                blurPixels[(size_t)y * w + removeX];

            uint32_t add =
                blurPixels[(size_t)y * w + addX];

            sr -= (remove >> 16) & 255;
            sg -= (remove >> 8) & 255;
            sb -= remove & 255;

            sr += (add >> 16) & 255;
            sg += (add >> 8) & 255;
            sb += add & 255;
        }
    }

    for (int x = 0; x < w; x++) {
        unsigned int sr = 0;
        unsigned int sg = 0;
        unsigned int sb = 0;

        for (int i = -radius; i <= radius; i++) {
            uint32_t p = blurTemp[
                (size_t)clampi(i, 0, h - 1) * w + x
            ];

            sr += (p >> 16) & 255;
            sg += (p >> 8) & 255;
            sb += p & 255;
        }

        for (int y = 0; y < h; y++) {
            unsigned int count = radius * 2 + 1;

            blurPixels[(size_t)y * w + x] =
                0xFF000000 |
                ((sr / count) << 16) |
                ((sg / count) << 8) |
                (sb / count);

            int removeY = clampi(y - radius, 0, h - 1);
            int addY = clampi(y + radius + 1, 0, h - 1);

            uint32_t remove =
                blurTemp[(size_t)removeY * w + x];

            uint32_t add =
                blurTemp[(size_t)addY * w + x];

            sr -= (remove >> 16) & 255;
            sg -= (remove >> 8) & 255;
            sb -= remove & 255;

            sr += (add >> 16) & 255;
            sg += (add >> 8) & 255;
            sb += add & 255;
        }
    }

    return true;
}

// ---------------------------------------------------------- monitor

static void updateMonitor() {
    POINT pt{0, 0};

    if (cfg.cursorMonitor)
        GetCursorPos(&pt);

    HMONITOR mon = MonitorFromPoint(
        pt,
        cfg.cursorMonitor
            ? MONITOR_DEFAULTTONEAREST
            : MONITOR_DEFAULTTOPRIMARY
    );

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);

    if (!GetMonitorInfoW(mon, &mi))
        return;

    monitorRect = mi.rcWork;

    typedef HRESULT(WINAPI* DpiFn)(
        HMONITOR, int, UINT*, UINT*
    );

    static HMODULE shcore = LoadLibraryW(L"shcore.dll");

    static DpiFn fn = shcore
        ? (DpiFn)GetProcAddress(shcore, "GetDpiForMonitor")
        : nullptr;

    UINT dx = 96, dy = 96;

    scaleFactor =
        (fn && SUCCEEDED(fn(mon, 0, &dx, &dy)) && dx)
            ? dx / 96.f
            : 1.f;
}

// ---------------------------------------------------------------- render

static void render() {
    const float S = scaleFactor;
    const float W = cfg.width;
    const float H = 46.f;
    const float M = 38.f;

    const int bw = (int)ceilf((W + 2 * M) * S);
    const int bh = (int)ceilf((H + 2 * M) * S);

    ensureBitmap(bw, bh);

    if (!dib || !pixels)
        return;

    POINT dst{};
    dst.x = (int)roundf(
        monitorRect.right -
        cfg.marginX * S -
        W * S * 0.5f -
        bw * 0.5f
    );

    dst.y = (int)roundf(
        monitorRect.top +
        cfg.marginY * S +
        H * S * 0.5f -
        bh * 0.5f
    );

    if (cfg.backgroundEffect != 2 && !blurAttempted) {
        blurAttempted = true;
        blurCaptured = captureAndBlur(
            dst, bw, bh, cfg.blurRadius
        );
    }

    const bool useBlur =
        cfg.backgroundEffect != 2 &&
        blurCaptured &&
        blurPixels != nullptr;

    const float k =
        S * (0.90f + 0.10f * hud.pos) *
        (1.f + 0.018f * hud.bump);

    const float cx = bw * 0.5f;
    const float cy =
        bh * 0.5f - (1.f - hud.pos) * 14.f * S;

    const float hw = W * 0.5f;
    const float hh = H * 0.5f;
    const float rad = clampf(cfg.radius, 0.f, hh);

    const float barL = -hw + 46.f;
    const float barR = hw - 18.f;
    const float barW = barR - barL;
    const float barH = 6.f;
    const float barC = (barL + barR) * 0.5f;
    const float iconX = -hw + 24.f;

    const float fillW =
        barW * clampf(hud.display, 0.f, 1.f);

    const int N = 16;
    const float segW = barW / N;

    const bool segmented =
        hud.isBrightness
            ? cfg.segBrightness
            : cfg.segVolume;

    const float iconS = 20.f / 24.f;
    const float ks = k * iconS;

    for (int y = 0; y < bh; y++) {
        const float py = ((y + 0.5f) - cy) / k;
        uint32_t* row = pixels + (size_t)y * bw;

        for (int x = 0; x < bw; x++) {
            const float px = ((x + 0.5f) - cx) / k;

            float r = 0, g = 0, b = 0, a = 0;

            const float d =
                roundBox(px, py, hw, hh, rad);

            const float c0 = coverage(d, k);

            if (c0 < 1.f) {
                const float ds =
                    roundBox(px, py - 4.f, hw, hh, rad);

                const float sh =
                    pal.shadowA *
                    expf(-fmaxf(ds, 0.f) / 7.f) *
                    (1.f - c0);

                static const float black[3] = {0, 0, 0};

                if (sh > 0.0005f)
                    blend(r, g, b, a, black, sh);
            }

            if (c0 > 0.f) {
                if (useBlur) {
                    uint32_t bp =
                        blurPixels[(size_t)y * bw + x];

                    float blurred[3] = {
                        ((bp >> 16) & 255) / 255.f,
                        ((bp >> 8) & 255) / 255.f,
                        (bp & 255) / 255.f
                    };

                    blend(
                        r, g, b, a,
                        blurred,
                        cfg.opacity * c0
                    );

                    if (cfg.backgroundEffect == 0) {
                        blend(
                            r, g, b, a,
                            pal.bg,
                            0.32f * c0
                        );
                    }
                } else {
                    blend(
                        r, g, b, a,
                        pal.bg,
                        pal.bgA * c0
                    );
                }

                const float edge = clampf(
                    c0 - coverage(d + 1.f, k),
                    0.f, 1.f
                );

                if (edge > 0.f) {
                    blend(
                        r, g, b, a,
                        pal.border,
                        pal.borderA * edge
                    );
                }

                if (
                    fabsf(py) < barH * 0.5f + 1.5f &&
                    px > barL - 1.5f &&
                    px < barR + 1.5f
                ) {
                    float mask = 1.f;

                    if (segmented) {
                        const int j = (int)floorf(
                            (px - barL) / segW + 0.5f
                        );

                        if (j > 0 && j < N) {
                            mask = clampf(
                                (fabsf(
                                    px - barL - j * segW
                                ) - 0.8f) * k + 0.5f,
                                0.f, 1.f
                            );
                        }
                    }

                    const float ct =
                        coverage(
                            roundBox(
                                px - barC,
                                py,
                                barW * 0.5f,
                                barH * 0.5f,
                                barH * 0.5f
                            ),
                            k
                        ) * mask;

                    if (ct > 0.f) {
                        blend(
                            r, g, b, a,
                            pal.track,
                            pal.trackA * ct
                        );
                    }

                    if (fillW > 0.2f) {
                        const float rr =
                            fminf(barH * 0.5f, fillW * 0.5f);

                        const float cf =
                            coverage(
                                roundBox(
                                    px - (barL + fillW * 0.5f),
                                    py,
                                    fillW * 0.5f,
                                    barH * 0.5f,
                                    rr
                                ),
                                k
                            ) * mask;

                        if (cf > 0.f) {
                            blend(
                                r, g, b, a,
                                pal.fill,
                                pal.fillA * cf
                            );
                        }
                    }
                }

                if (
                    fabsf(px - iconX) < 13.f &&
                    fabsf(py) < 13.f
                ) {
                    if (hud.isBrightness) {
                        const float ix = px - iconX;
                        const float iy = py;
                        const float dist =
                            sqrtf(ix * ix + iy * iy);

                        float glyph = coverage(
                            fabsf(dist - 5.f) - 1.2f,
                            k
                        );

                        for (int q = 0; q < 8; q++) {
                            const float ang =
                                q * 0.7853981634f;

                            const float ax = cosf(ang);
                            const float ay = sinf(ang);

                            const float ray = coverage(
                                segDist(
                                    ix, iy,
                                    ax * 8.f, ay * 8.f,
                                    ax * 11.f, ay * 11.f
                                ) - 0.9f,
                                k
                            );

                            glyph =
                                1.f - (1.f - glyph) * (1.f - ray);
                        }

                        if (glyph > 0.f) {
                            blend(
                                r, g, b, a,
                                pal.icon,
                                pal.iconA * glyph * c0
                            );
                        }
                    } else {
                        const float ix =
                            (px - iconX) / iconS + 12.f;

                        const float iy =
                            py / iconS + 12.f;

                        float u = coverage(
                            polyDist(SPK, 6, ix, iy) - 1.f,
                            ks
                        );

                        for (int i = 0; i < 3; i++) {
                            if (hud.wave[i] > 0.01f) {
                                const float dw = arcDist(
                                    iy - 12.f,
                                    ix - 11.f,
                                    ARC_S,
                                    ARC_C,
                                    4.8f + 3.f * i,
                                    0.95f
                                );

                                const float cw =
                                    coverage(dw, ks) * hud.wave[i];

                                u = 1.f -
                                    (1.f - u) * (1.f - cw);
                            }
                        }

                        if (hud.slash > 0.01f) {
                            const float ex =
                                4.2f + 15.6f * hud.slash;

                            const float ey =
                                4.4f + 15.2f * hud.slash;

                            const float dsg = segDist(
                                ix, iy,
                                4.2f, 4.4f,
                                ex, ey
                            );

                            u *= (
                                1.f - coverage(dsg - 2.2f, ks)
                            );

                            const float cs =
                                coverage(dsg - 1.05f, ks);

                            u = 1.f -
                                (1.f - u) * (1.f - cs);
                        }

                        if (u > 0.f) {
                            blend(
                                r, g, b, a,
                                pal.icon,
                                pal.iconA * u * c0
                            );
                        }
                    }
                }
            }

            const int A = clampi(
                (int)(a * 255.f + 0.5f), 0, 255
            );

            const int R = clampi(
                (int)(r * 255.f + 0.5f), 0, 255
            );

            const int G = clampi(
                (int)(g * 255.f + 0.5f), 0, 255
            );

            const int B = clampi(
                (int)(b * 255.f + 0.5f), 0, 255
            );

            row[x] =
                ((uint32_t)A << 24) |
                ((uint32_t)R << 16) |
                ((uint32_t)G << 8) |
                (uint32_t)B;
        }
    }

    SIZE size{bw, bh};
    POINT src{0, 0};

    BLENDFUNCTION bf{
        AC_SRC_OVER,
        0,
        (BYTE)(
            clampf(hud.pos * 1.6f, 0.f, 1.f) *
            255.f + 0.5f
        ),
        AC_SRC_ALPHA
    };

    UpdateLayeredWindow(
        hwnd,
        nullptr,
        &dst,
        &size,
        memDC,
        &src,
        0,
        &bf,
        ULW_ALPHA
    );
}

// ------------------------------------------------------------------- audio

static void waveTargets(
    float v,
    bool m,
    float* wt,
    float* sl
) {
    const bool off = m || v <= 0.001f;

    wt[0] = off ? 0.f : 1.f;
    wt[1] = (!off && v > 0.34f) ? 1.f : 0.f;
    wt[2] = (!off && v > 0.67f) ? 1.f : 0.f;

    *sl = off ? 1.f : 0.f;
}

static void snapVolume(float v, bool m) {
    hud.isBrightness = false;
    hud.value = v;
    hud.muted = m;
    hud.target = hud.display = m ? 0.f : v;

    float wt[3], sl;
    waveTargets(v, m, wt, &sl);

    for (int i = 0; i < 3; i++)
        hud.wave[i] = wt[i];

    hud.slash = sl;
}

static void releaseAudio() {
    if (audioVolume) {
        audioVolume->Release();
        audioVolume = nullptr;
    }

    if (audioDeviceId) {
        CoTaskMemFree(audioDeviceId);
        audioDeviceId = nullptr;
    }
}

static bool acquireAudio(bool force) {
    if (
        !audioEnum &&
        FAILED(CoCreateInstance(
            CLSID_MMDevEnum_,
            nullptr,
            CLSCTX_ALL,
            IID_IMMDevEnum_,
            (void**)&audioEnum
        ))
    ) {
        return false;
    }

    IMMDevice* dev = nullptr;

    if (
        FAILED(audioEnum->GetDefaultAudioEndpoint(
            eRender, eMultimedia, &dev
        )) || !dev
    ) {
        releaseAudio();
        return false;
    }

    LPWSTR id = nullptr;
    dev->GetId(&id);

    const bool same =
        audioVolume &&
        audioDeviceId &&
        id &&
        !wcscmp(audioDeviceId, id);

    if (same && !force) {
        dev->Release();
        CoTaskMemFree(id);
        return true;
    }

    releaseAudio();

    IAudioEndpointVolume* ep = nullptr;

    HRESULT hr = dev->Activate(
        IID_IAudioEndpointVolume_,
        CLSCTX_ALL,
        nullptr,
        (void**)&ep
    );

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

    if (!hud.visible)
        snapVolume(v, m != FALSE);

    return true;
}

// ------------------------------------------- hiding the Windows OSD

static ULONGLONG osdUntil = 0;
static bool osdArmed = false;
static HWND osdHandles[4];
static int osdHandleCount = 0;

static bool isOsdHost(HWND h) {
    HWND bridge = FindWindowExW(
        h,
        nullptr,
        L"Windows.UI.Composition.DesktopWindowContentBridge",
        nullptr
    );

    return bridge != nullptr;
}

static void hideOsdWindows() {
    HWND h = nullptr;

    while (
        (h = FindWindowExW(
            nullptr, h,
            L"XamlExplorerHostIslandWindow",
            nullptr
        )) != nullptr
    ) {
        if (
            !IsWindowVisible(h) ||
            IsIconic(h) ||
            !isOsdHost(h)
        ) {
            continue;
        }

        RECT r{};

        if (!GetWindowRect(h, &r))
            continue;

        const int w = r.right - r.left;
        const int ht = r.bottom - r.top;

        if (
            w <= 0 || ht <= 0 ||
            w > 1200 || ht > 600
        ) {
            continue;
        }

        Wh_Log(
            L"Minimizing OSD host %p (%dx%d)",
            h, w, ht
        );

        bool known = false;

        for (int i = 0; i < osdHandleCount; i++) {
            if (osdHandles[i] == h)
                known = true;
        }

        if (!known && osdHandleCount < 4)
            osdHandles[osdHandleCount++] = h;

        ShowWindowAsync(h, SW_MINIMIZE);
    }
}

static void restoreOsd() {
    for (int i = 0; i < osdHandleCount; i++) {
        if (
            IsWindow(osdHandles[i]) &&
            IsIconic(osdHandles[i])
        ) {
            ShowWindowAsync(osdHandles[i], SW_RESTORE);
        }
    }

    osdHandleCount = 0;
}

static void armOsd() {
    if (!cfg.hideOsd || !hwnd)
        return;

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

static void trigger(
    float value,
    bool muted,
    bool key,
    bool brightness
) {
    const ULONGLONG now = GetTickCount64();

    if (!key)
        armOsd();

    hud.value = value;
    hud.muted = muted;
    hud.target = muted ? 0.f : value;

    if (hud.isBrightness != brightness) {
        hud.isBrightness = brightness;
        hud.display = hud.target;
    }

    hud.lastTrigger = now;

    if (key) {
        if (now - hud.lastKey > 220)
            hud.bump = 1.f;

        hud.lastKey = now;
    }

    buildPalette();
    updateMonitor();

    hud.active = true;

    if (!hud.visible) {
        blurCaptured = false;
        blurAttempted = false;

        hud.visible = true;
        hud.pos = 0;
        hud.velocity = 0;

        QueryPerformanceCounter(&hud.lastFrame);

        render();

        SetWindowPos(
            hwnd,
            HWND_TOPMOST,
            0, 0, 0, 0,
            SWP_NOMOVE |
            SWP_NOSIZE |
            SWP_NOACTIVATE |
            SWP_SHOWWINDOW
        );

        SetTimer(hwnd, TID_ANIM, 8, nullptr);
    }
}

// ------------------------------------------------------------------- tick

static void tick() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);

    float dt = (float)(
        (double)(now.QuadPart - hud.lastFrame.QuadPart) /
        (double)qpcFreq.QuadPart
    );

    hud.lastFrame = now;
    dt = clampf(dt, 0.001f, 0.05f);

    if (
        hud.active &&
        GetTickCount64() - hud.lastTrigger >
            (ULONGLONG)cfg.holdMs
    ) {
        hud.active = false;
    }

    const float target = hud.active ? 1.f : 0.f;
    const float w = hud.active ? 38.f : 26.f;
    const float z = hud.active ? 0.72f : 1.f;

    int count = (int)ceilf(dt * 240.f);
    if (count < 1) count = 1;

    const float h = dt / count;

    for (int i = 0; i < count; i++) {
        const float acc =
            -w * w * (hud.pos - target) -
            2.f * z * w * hud.velocity;

        hud.velocity += acc * h;
        hud.pos += hud.velocity * h;
    }

    hud.display +=
        (hud.target - hud.display) *
        (1.f - expf(-dt * 22.f));

    hud.bump *= expf(-dt * 9.f);

    float wt[3], st;
    waveTargets(hud.value, hud.muted, wt, &st);

    const float e2 = 1.f - expf(-dt * 16.f);

    for (int i = 0; i < 3; i++)
        hud.wave[i] += (wt[i] - hud.wave[i]) * e2;

    hud.slash +=
        (st - hud.slash) *
        (1.f - expf(-dt * 13.f));

    if (
        !hud.active &&
        hud.pos < 0.015f &&
        fabsf(hud.velocity) < 1.f
    ) {
        hud.pos = 0;
        hud.velocity = 0;
        hud.visible = false;

        KillTimer(hwnd, TID_ANIM);
        ShowWindow(hwnd, SW_HIDE);

        return;
    }

    render();
}

// -------------------------------------------------------------- volume keys

static void volumeKey(UINT vk) {
    if (!acquireAudio(false) || !audioVolume)
        return;

    float v = 0;
    BOOL m = FALSE;

    audioVolume->GetMasterVolumeLevelScalar(&v);
    audioVolume->GetMute(&m);

    if (vk == VK_VOLUME_MUTE) {
        m = !m;
        audioVolume->SetMute(m, nullptr);
    } else {
        const float step = 2.f / 100.f;

        v = roundf(v * 200.f) / 200.f;

        v = clampf(
            v + (vk == VK_VOLUME_UP ? step : -step),
            0.f, 1.f
        );

        audioVolume->SetMasterVolumeLevelScalar(v, nullptr);

        if (m) {
            m = FALSE;
            audioVolume->SetMute(FALSE, nullptr);
        }
    }

    audioVolume->GetMasterVolumeLevelScalar(&v);
    audioVolume->GetMute(&m);

    lastVolume = v;
    lastMute = m;

    trigger(v, m != FALSE, true, false);
}

static void pollAudio() {
    static int counter = 0;

    if (!audioVolume || (++counter % 10) == 0)
        acquireAudio(false);

    if (!audioVolume)
        return;

    float v = 0;
    BOOL m = FALSE;

    if (
        FAILED(audioVolume->GetMasterVolumeLevelScalar(&v)) ||
        FAILED(audioVolume->GetMute(&m))
    ) {
        acquireAudio(true);
        return;
    }

    if (
        fabsf(v - lastVolume) > 0.0015f ||
        m != lastMute
    ) {
        lastVolume = v;
        lastMute = m;

        if (cfg.showExternal)
            trigger(v, m != FALSE, false, false);
        else if (!hud.visible)
            snapVolume(v, m != FALSE);
    }
}

// -------------------------------------------- brightness (WMI thread)

static int wmiGetByte(
    IWbemClassObject* obj,
    const wchar_t* name
) {
    VARIANT v;
    VariantInit(&v);

    int r = -1;

    if (SUCCEEDED(obj->Get(name, 0, &v, nullptr, nullptr))) {
        if (v.vt == VT_UI1) r = v.bVal;
        else if (v.vt == VT_I4) r = v.lVal;
        else if (v.vt == VT_I2) r = v.iVal;
        else if (v.vt == VT_UI4) r = (int)v.ulVal;
    }

    VariantClear(&v);

    return r < 0 ? -1 : (r > 100 ? 100 : r);
}

static bool wmiConnect(
    IWbemLocator** loc,
    IWbemServices** svc
) {
    *loc = nullptr;
    *svc = nullptr;

    if (FAILED(CoCreateInstance(
        CLSID_WbemLocator,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IWbemLocator,
        (void**)loc
    ))) {
        return false;
    }

    BSTR ns = SysAllocString(L"ROOT\\WMI");
    if (!ns) {
        (*loc)->Release();
        *loc = nullptr;
        return false;
    }

    HRESULT hr = (*loc)->ConnectServer(
        ns, nullptr, nullptr, nullptr,
        0, nullptr, nullptr, svc
    );

    SysFreeString(ns);

    if (FAILED(hr)) {
        (*loc)->Release();
        *loc = nullptr;
        *svc = nullptr;
        return false;
    }

    CoSetProxyBlanket(
        *svc,
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        nullptr,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE
    );

    return true;
}

static int wmiReadBrightness(IWbemServices* svc) {
    IEnumWbemClassObject* en = nullptr;

    BSTR lang = SysAllocString(L"WQL");
    BSTR q = SysAllocString(
        L"SELECT CurrentBrightness FROM WmiMonitorBrightness"
    );

    if (!lang || !q) {
        if (lang) SysFreeString(lang);
        if (q) SysFreeString(q);
        return -1;
    }

    HRESULT hr = svc->ExecQuery(
        lang,
        q,
        WBEM_FLAG_FORWARD_ONLY |
        WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr,
        &en
    );

    SysFreeString(lang);
    SysFreeString(q);

    if (FAILED(hr) || !en)
        return -1;

    IWbemClassObject* obj = nullptr;
    ULONG n = 0;
    int result = -1;

    if (
        SUCCEEDED(en->Next(1000, 1, &obj, &n)) &&
        n && obj
    ) {
        result = wmiGetByte(obj, L"CurrentBrightness");
        obj->Release();
    }

    en->Release();

    return result;
}

// svcIn: optional existing connection to reuse (not released here).
static bool wmiSetBrightness(IWbemServices* svcIn, int brightness) {
    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;
    IEnumWbemClassObject* en = nullptr;
    IWbemClassObject* instance = nullptr;
    IWbemClassObject* classObj = nullptr;
    IWbemClassObject* inDef = nullptr;
    IWbemClassObject* inParams = nullptr;
    IWbemClassObject* outParams = nullptr;

    VARIANT path;
    VariantInit(&path);

    BSTR lang = nullptr;
    BSTR query = nullptr;
    BSTR className = nullptr;
    BSTR methodName = nullptr;

    bool success = false;

    brightness = clampi(brightness, 0, 100);

    if (svcIn) {
        svc = svcIn;
    } else if (!wmiConnect(&loc, &svc)) {
        goto cleanup;
    }

    lang = SysAllocString(L"WQL");
    query = SysAllocString(
        L"SELECT * FROM WmiMonitorBrightnessMethods"
    );

    if (!lang || !query)
        goto cleanup;

    {
        HRESULT hr = svc->ExecQuery(
            lang,
            query,
            WBEM_FLAG_FORWARD_ONLY |
            WBEM_FLAG_RETURN_IMMEDIATELY,
            nullptr,
            &en
        );

        if (FAILED(hr) || !en)
            goto cleanup;
    }

    CoSetProxyBlanket(
        en,
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        nullptr,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE
    );

    {
        ULONG count = 0;
        HRESULT hr = en->Next(2000, 1, &instance, &count);

        if (FAILED(hr) || count == 0 || !instance)
            goto cleanup;
    }

    if (FAILED(instance->Get(
        L"__PATH",
        0,
        &path,
        nullptr,
        nullptr
    ))) {
        goto cleanup;
    }

    if (path.vt != VT_BSTR || !path.bstrVal)
        goto cleanup;

    className = SysAllocString(
        L"WmiMonitorBrightnessMethods"
    );

    methodName = SysAllocString(L"WmiSetBrightness");

    if (!className || !methodName)
        goto cleanup;

    {
        HRESULT hr = svc->GetObject(
            className,
            0,
            nullptr,
            &classObj,
            nullptr
        );

        if (FAILED(hr) || !classObj)
            goto cleanup;
    }

    {
        HRESULT hr = classObj->GetMethod(
            methodName,
            0,
            &inDef,
            nullptr
        );

        if (FAILED(hr) || !inDef)
            goto cleanup;
    }

    {
        HRESULT hr = inDef->SpawnInstance(
            0,
            &inParams
        );

        if (FAILED(hr) || !inParams)
            goto cleanup;
    }

    {
        VARIANT timeout;
        VariantInit(&timeout);
        timeout.vt = VT_UI4;
        timeout.ulVal = 0;

        HRESULT hr = inParams->Put(
            L"Timeout",
            0,
            &timeout,
            0
        );

        VariantClear(&timeout);

        if (FAILED(hr))
            goto cleanup;
    }

    {
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_UI1;
        value.bVal = (BYTE)brightness;

        HRESULT hr = inParams->Put(
            L"Brightness",
            0,
            &value,
            0
        );

        VariantClear(&value);

        if (FAILED(hr))
            goto cleanup;
    }

    {
        HRESULT hr = svc->ExecMethod(
            path.bstrVal,
            methodName,
            0,
            nullptr,
            inParams,
            &outParams,
            nullptr
        );

        if (FAILED(hr) || !outParams)
            goto cleanup;
    }

    {
        VARIANT result;
        VariantInit(&result);

        HRESULT hr = outParams->Get(
            L"ReturnValue",
            0,
            &result,
            nullptr,
            nullptr
        );

        if (SUCCEEDED(hr)) {
            if (result.vt == VT_UI4)
                success = result.ulVal == 0;
            else if (result.vt == VT_I4)
                success = result.lVal == 0;
            else if (result.vt == VT_UI1)
                success = result.bVal == 0;
            else
                success = true;
        }

        VariantClear(&result);
    }

cleanup:
    VariantClear(&path);

    if (lang) SysFreeString(lang);
    if (query) SysFreeString(query);
    if (className) SysFreeString(className);
    if (methodName) SysFreeString(methodName);

    if (outParams) outParams->Release();
    if (inParams) inParams->Release();
    if (inDef) inDef->Release();
    if (classObj) classObj->Release();
    if (instance) instance->Release();
    if (en) en->Release();
    if (svc && !svcIn) svc->Release();
    if (loc) loc->Release();

    return success;
}

static IEnumWbemClassObject* wmiSubscribe(
    IWbemServices* svc
) {
    IEnumWbemClassObject* en = nullptr;

    BSTR lang = SysAllocString(L"WQL");
    BSTR q = SysAllocString(
        L"SELECT * FROM WmiMonitorBrightnessEvent"
    );

    if (!lang || !q) {
        if (lang) SysFreeString(lang);
        if (q) SysFreeString(q);
        return nullptr;
    }

    HRESULT hr = svc->ExecNotificationQuery(
        lang,
        q,
        WBEM_FLAG_FORWARD_ONLY |
        WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr,
        &en
    );

    SysFreeString(lang);
    SysFreeString(q);

    if (FAILED(hr) || !en)
        return nullptr;

    CoSetProxyBlanket(
        en,
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        nullptr,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE
    );

    return en;
}

static DWORD WINAPI brightnessThread(LPVOID) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;
    IEnumWbemClassObject* ev = nullptr;

    int last = -1;
    int failures = 0;
    ULONGLONG nextPoll = 0;

    while (
        WaitForSingleObject(stopEvent, 0) !=
        WAIT_OBJECT_0
    ) {
        if (!svc) {
            if (!wmiConnect(&loc, &svc)) {
                if (
                    WaitForSingleObject(stopEvent, 15000) ==
                    WAIT_OBJECT_0
                ) {
                    break;
                }

                continue;
            }

            ev = wmiSubscribe(svc);

            last = wmiReadBrightness(svc);

            if (last >= 0)
                InterlockedExchange(&currentBrightness, last);

            failures = 0;
            nextPoll = GetTickCount64() + 1200;
        }

        int v = -1;
        bool fromEvent = false;
        bool handled = false;

        if (ev) {
            IWbemClassObject* obj = nullptr;
            ULONG n = 0;

            HRESULT hr = ev->Next(200, 1, &obj, &n);

            if (FAILED(hr)) {
                ev->Release();
                ev = nullptr;
            } else if (n && obj) {
                v = wmiGetByte(obj, L"Brightness");
                fromEvent = v >= 0;
                obj->Release();
            }
        } else if (
            WaitForSingleObject(stopEvent, 200) ==
            WAIT_OBJECT_0
        ) {
            break;
        }

        // Correct native brightness-key jumps when fixed steps are enabled.
        // This also covers the fallback path when direct WMI control fails.
        if (
            fromEvent &&
            cfg.fineBrightness &&
            last >= 0 &&
            v != last
        ) {
            const int delta = v - last;
            const int absDelta = delta < 0 ? -delta : delta;
            const int step = cfg.brightnessStep;

            if (absDelta > step && absDelta <= 15) {
                const int t = clampi(
                    last + (delta > 0 ? step : -step),
                    0,
                    100
                );

                if (wmiSetBrightness(svc, t)) {
                    last = t;
                    InterlockedExchange(&currentBrightness, t);
                    nextPoll = GetTickCount64() + 1200;
                    handled = true;
                    v = -1;

                    if (hwnd) {
                        PostMessageW(
                            hwnd,
                            WM_APP_BRIGHT,
                            (WPARAM)t,
                            0
                        );
                    }
                }
            }
        }

        if (
            !handled &&
            v < 0 &&
            GetTickCount64() >= nextPoll
        ) {
            nextPoll = GetTickCount64() + 1200;
            v = wmiReadBrightness(svc);

            if (v < 0) {
                if (++failures >= 3) {
                    if (ev) {
                        ev->Release();
                        ev = nullptr;
                    }

                    svc->Release();
                    svc = nullptr;

                    loc->Release();
                    loc = nullptr;

                    InterlockedExchange(&currentBrightness, -1);

                    if (
                        WaitForSingleObject(stopEvent, 30000) ==
                        WAIT_OBJECT_0
                    ) {
                        break;
                    }
                }

                continue;
            }

            failures = 0;
        }

        if (v >= 0) {
            InterlockedExchange(&currentBrightness, v);

            if (v != last) {
                const bool first = last < 0;
                last = v;

                if (!first && hwnd) {
                    PostMessageW(
                        hwnd,
                        WM_APP_BRIGHT,
                        (WPARAM)v,
                        0
                    );
                }
            }
        }
    }

    if (ev) ev->Release();
    if (svc) svc->Release();
    if (loc) loc->Release();

    CoUninitialize();

    return 0;
}

// ---------------------------------------------- keyboard hook

static LRESULT CALLBACK keyProc(
    int code,
    WPARAM wp,
    LPARAM lp
) {
    if (code == HC_ACTION && hwnd) {
        const KBDLLHOOKSTRUCT* k =
            (const KBDLLHOOKSTRUCT*)lp;

        if (k->flags & LLKHF_INJECTED)
            return CallNextHookEx(nullptr, code, wp, lp);

        const bool keyDown =
            wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN;

        if (keyDown) {
            if (
                cfg.intercept &&
                (
                    k->vkCode == VK_VOLUME_UP ||
                    k->vkCode == VK_VOLUME_DOWN ||
                    k->vkCode == VK_VOLUME_MUTE
                )
            ) {
                PostMessageW(hwnd, WM_APP_KEY, k->vkCode, 0);
                return 1;
            }

            // Intercept brightness keys only when WMI has reported
            // a usable brightness value and fixed steps are enabled.
            if (
                cfg.fineBrightness &&
                (
                    k->vkCode == VK_BRIGHTNESS_UP ||
                    k->vkCode == VK_BRIGHTNESS_DOWN
                ) &&
                InterlockedCompareExchange(
                    &currentBrightness, 0, 0
                ) >= 0
            ) {
                PostMessageW(
                    hwnd,
                    WM_APP_BRIGHT_KEY,
                    k->vkCode,
                    0
                );

                return 1;
            }
        }
    }

    return CallNextHookEx(nullptr, code, wp, lp);
}

static DWORD WINAPI hookThread(LPVOID) {
    MSG msg;

    PeekMessageW(
        &msg,
        nullptr,
        WM_USER,
        WM_USER,
        PM_NOREMOVE
    );

    HHOOK hook = SetWindowsHookExW(
        WH_KEYBOARD_LL,
        keyProc,
        GetModuleHandleW(nullptr),
        0
    );

    SetEvent(hookReady);

    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (hook)
        UnhookWindowsHookEx(hook);

    return 0;
}

// ---------------------------------------------------------- UI thread

static LRESULT CALLBACK wndProc(
    HWND h,
    UINT msg,
    WPARAM wp,
    LPARAM lp
) {
    switch (msg) {
        case WM_APP_KEY:
            volumeKey((UINT)wp);
            return 0;

        case WM_APP_BRIGHT:
            if (cfg.showBrightness) {
                trigger(
                    (int)wp / 100.f,
                    false,
                    false,
                    true
                );
            } else {
                armOsd();
            }
            return 0;

        case WM_APP_BRIGHT_KEY: {
            const UINT vk = (UINT)wp;

            LONG brightness = InterlockedCompareExchange(
                &currentBrightness,
                0,
                0
            );

            if (brightness >= 0) {
                const int direction =
                    vk == VK_BRIGHTNESS_UP ? 1 : -1;

                const int target = clampi(
                    (int)brightness +
                    direction * cfg.brightnessStep,
                    0,
                    100
                );

                if (target == brightness) {
                    if (cfg.showBrightness) {
                        trigger(
                            target / 100.f,
                            false,
                            true,
                            true
                        );
                    }

                    return 0;
                }

                if (wmiSetBrightness(nullptr, target)) {
                    InterlockedExchange(
                        &currentBrightness,
                        target
                    );

                    if (cfg.showBrightness) {
                        trigger(
                            target / 100.f,
                            false,
                            true,
                            true
                        );
                    }
                } else {
                    // WMI failed. Pass the original key to Windows.
                    INPUT inputs[2]{};

                    inputs[0].type = INPUT_KEYBOARD;
                    inputs[0].ki.wVk = (WORD)vk;

                    inputs[1].type = INPUT_KEYBOARD;
                    inputs[1].ki.wVk = (WORD)vk;
                    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;

                    SendInput(
                        2,
                        inputs,
                        sizeof(INPUT)
                    );
                }
            }

            return 0;
        }

        case WM_APP_SETTINGS:
            buildPalette();
            updateMonitor();

            blurCaptured = false;
            blurAttempted = false;

            if (!cfg.hideOsd)
                restoreOsd();

            if (hud.visible)
                render();

            return 0;

        case WM_TIMER:
            if (wp == TID_ANIM)
                tick();
            else if (wp == TID_POLL)
                pollAudio();
            else if (wp == TID_OSD)
                osdTick();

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

    HWND created = CreateWindowExW(
        WS_EX_LAYERED |
        WS_EX_TOPMOST |
        WS_EX_TOOLWINDOW |
        WS_EX_NOACTIVATE |
        WS_EX_TRANSPARENT,
        wc.lpszClassName,
        L"",
        WS_POPUP,
        0, 0, 1, 1,
        nullptr,
        nullptr,
        inst,
        nullptr
    );

    memDC = CreateCompatibleDC(nullptr);

    buildPalette();
    updateMonitor();
    acquireAudio(true);

    if (created)
        SetTimer(created, TID_POLL, 100, nullptr);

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

    if (audioEnum) {
        audioEnum->Release();
        audioEnum = nullptr;
    }

    if (dib) {
        SelectObject(memDC, oldBitmap);
        DeleteObject(dib);
        dib = nullptr;
        pixels = nullptr;
    }

    if (memDC) {
        DeleteDC(memDC);
        memDC = nullptr;
    }

    if (blurDC && blurOldBitmap)
        SelectObject(blurDC, blurOldBitmap);

    if (blurBitmap) {
        DeleteObject(blurBitmap);
        blurBitmap = nullptr;
    }

    if (blurDC) {
        DeleteDC(blurDC);
        blurDC = nullptr;
    }

    delete[] blurTemp;
    blurTemp = nullptr;
    blurPixels = nullptr;

    UnregisterClassW(wc.lpszClassName, inst);

    CoUninitialize();

    return 0;
}

// ------------------------------------------------- Windhawk entry points

BOOL Wh_ModInit() {
    mutexHandle = CreateMutexW(
        nullptr,
        FALSE,
        L"Local\\WH_MacVolumeHUD_Instance"
    );

    if (
        mutexHandle &&
        GetLastError() == ERROR_ALREADY_EXISTS
    ) {
        CloseHandle(mutexHandle);
        mutexHandle = nullptr;
        return TRUE;
    }

    loadSettings();

    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    uiReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    hookReady = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    uiThreadHandle = CreateThread(
        nullptr,
        0,
        uiThread,
        nullptr,
        0,
        &uiThreadId
    );

    if (!uiThreadHandle)
        return FALSE;

    WaitForSingleObject(uiReady, 5000);

    if (hwnd) {
        hookThreadHandle = CreateThread(
            nullptr,
            0,
            hookThread,
            nullptr,
            0,
            &hookThreadId
        );

        if (hookThreadHandle)
            WaitForSingleObject(hookReady, 3000);

        brightThreadHandle = CreateThread(
            nullptr,
            0,
            brightnessThread,
            nullptr,
            0,
            nullptr
        );
    }

    return TRUE;
}

void Wh_ModUninit() {
    if (stopEvent)
        SetEvent(stopEvent);

    if (hookThreadHandle) {
        PostThreadMessageW(
            hookThreadId,
            WM_QUIT,
            0,
            0
        );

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
        PostThreadMessageW(
            uiThreadId,
            WM_QUIT,
            0,
            0
        );

        WaitForSingleObject(uiThreadHandle, 5000);
        CloseHandle(uiThreadHandle);
        uiThreadHandle = nullptr;
    }

    if (stopEvent) {
        CloseHandle(stopEvent);
        stopEvent = nullptr;
    }

    if (uiReady) {
        CloseHandle(uiReady);
        uiReady = nullptr;
    }

    if (hookReady) {
        CloseHandle(hookReady);
        hookReady = nullptr;
    }

    if (mutexHandle) {
        CloseHandle(mutexHandle);
        mutexHandle = nullptr;
    }
}

void Wh_ModSettingsChanged() {
    loadSettings();

    if (hwnd)
        PostMessageW(hwnd, WM_APP_SETTINGS, 0, 0);
}
