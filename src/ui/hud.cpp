#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "hud.h"
#include "ui_utils.h"
#include "app_state.h"
#include "app_messages.h"
#include "ui_theme.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <windowsx.h>
#include <ShellScalingApi.h>  // GetDpiForMonitor, MDT_EFFECTIVE_DPI

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "shcore.lib")

HWND g_hudWindow = nullptr;
bool g_hudHasSpoken = false;
bool g_hudIsRefining = false;
static float g_hudSmoothedLevel = 0.0f;
static std::wstring g_hudText = L"Ready";

static ID2D1Factory* g_d2dFactory = nullptr;
static IDWriteFactory* g_dwriteFactory = nullptr;
static ID2D1HwndRenderTarget* g_hudRenderTarget = nullptr;
static ID2D1SolidColorBrush* g_hudBrush = nullptr;
static ID2D1LinearGradientBrush* g_hudBarGradientRec = nullptr;
static ID2D1LinearGradientBrush* g_hudBarGradientIdle = nullptr;
static ID2D1GradientStopCollection* g_hudBarGradientStopsRec = nullptr;
static ID2D1GradientStopCollection* g_hudBarGradientStopsIdle = nullptr;
static IDWriteTextFormat* g_hudTextFormat = nullptr;
static IDWriteTextFormat* g_hudStatusTextFormat = nullptr;
static IDWriteTextFormat* g_hudPreviewTextFormat = nullptr;
static IDWriteTextFormat* g_hudButtonTextFormat = nullptr;
static IDWriteInlineObject* g_hudStatusEllipsis = nullptr;
static IDWriteInlineObject* g_hudPreviewEllipsis = nullptr;

void SetHudRecording(bool recording) {
    g_recording.store(recording);
    if (recording) {
        g_hudSmoothedLevel = 0.0f;
    }
}

bool IsHudRecording() {
    return g_recording.load();
}

namespace {
float g_hudMaxWidthDip = 0.0f;
float g_hudMaxScreenWidthFraction = 0.0f;
int g_hudMaxLines = 0;
int g_hudFixedLines = 0;

HudActionSpec g_hudAction;
HudActionLayout g_hudActionLayout;
HudHideDeadline g_hideDeadline;
bool g_hudHovered = false;
bool g_hudTrackingLeave = false;
HudHitTarget g_hudHoverTarget = HudHitTarget::None;
HudHitTarget g_hudPressedTarget = HudHitTarget::None;

void SetHudInteractive(HWND hwnd, bool interactive) {
    if (!hwnd) return;
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    LONG_PTR desired = exStyle | WS_EX_NOACTIVATE;
    if (interactive) {
        desired &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    } else {
        desired |= WS_EX_TRANSPARENT;
    }
    if (desired != exStyle) {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, desired);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

void ScheduleHudHide(HWND hwnd, UINT delayMs) {
    g_hideDeadline.Set(GetTickCount64(), delayMs);
    if (!hwnd) return;
    if (delayMs) SetTimer(hwnd, kHudHideTimer, delayMs, nullptr);
    else KillTimer(hwnd, kHudHideTimer);
}

void ResetHudActionState(HWND hwnd) {
    if (hwnd && GetCapture() == hwnd) {
        ReleaseCapture();
    }
    ScheduleHudHide(hwnd, 0);
    if (hwnd && g_hudTrackingLeave) {
        TRACKMOUSEEVENT cancel = {sizeof(cancel), TME_CANCEL | TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&cancel);
    }
    g_hudAction = {};
    g_hudActionLayout = {};
    g_hudHovered = false;
    g_hudTrackingLeave = false;
    g_hudHoverTarget = HudHitTarget::None;
    g_hudPressedTarget = HudHitTarget::None;
}

DWRITE_TEXT_METRICS MeasureTextWithFormat(IDWriteTextFormat* format,
                                          const std::wstring& text,
                                          float maxWidth,
                                          DWRITE_WORD_WRAPPING wrapping) {
    DWRITE_TEXT_METRICS metrics = {};
    if (!g_dwriteFactory || !format || text.empty()) return metrics;

    IDWriteTextLayout* layout = nullptr;
    const HRESULT hr = g_dwriteFactory->CreateTextLayout(
        text.c_str(),
        static_cast<UINT32>(text.size()),
        format,
        maxWidth,
        1000.0f,
        &layout);
    if (FAILED(hr) || !layout) return metrics;

    layout->SetWordWrapping(wrapping);
    layout->GetMetrics(&metrics);
    layout->Release();
    return metrics;
}

D2D1_RECT_F ToD2DRect(const HudRectDip& r) noexcept {
    return D2D1::RectF(r.left, r.top, r.right, r.bottom);
}

bool EnsureHudWindowCreated(float scale) {
    if (g_hudWindow) return true;
    const int initW = DipToPx(kHudMinWidthDip, scale);
    const int initH = DipToPx(kHudMinHeightDip, scale);
    g_hudWindow = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        kHudClass,
        kAppName,
        WS_POPUP,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        initW,
        initH,
        nullptr,
        nullptr,
        g_instance,
        nullptr);
    if (!g_hudWindow) return false;
    SetLayeredWindowAttributes(g_hudWindow, 0, 242, LWA_ALPHA);
    return true;
}

void ConfigureEllipsisFormat(IDWriteTextFormat* format, IDWriteInlineObject** ellipsisOut) {
    if (!g_dwriteFactory || !format || !ellipsisOut) return;
    if (!*ellipsisOut) {
        g_dwriteFactory->CreateEllipsisTrimmingSign(format, ellipsisOut);
    }
    DWRITE_TRIMMING trimming = {};
    trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
    format->SetTrimming(&trimming, *ellipsisOut);
}
} // namespace

HudActionKind CurrentHudActionKind() {
    return g_hudAction.kind;
}

std::wstring CurrentHudCopyText() {
    return g_hudAction.CopyText();
}

// Return DPI scale for a specific monitor (not tied to a window).
static float DpiScaleForMonitor(HMONITOR monitor) {
    UINT dpiX = 96, dpiY = 96;
    if (monitor) {
        // GetDpiForMonitor is Win8.1+, always available on Win11.
        GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
    }
    return static_cast<float>(dpiX) / 96.0f;
}

void AddTrayIcon(HWND hwnd) {
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = kTrayMessage;
    nid.hIcon = g_appIcon;
    wcscpy_s(nid.szTip, L"VoxType");
    Shell_NotifyIconW(NIM_ADD, &nid);
    nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid);
}

float CurrentHudLevel() {
    const float raw = g_recording ? g_audioLevel.load() : 0.0f;
    const float factor = raw > g_hudSmoothedLevel ? 0.4f : 0.15f;
    g_hudSmoothedLevel += (raw - g_hudSmoothedLevel) * factor;
    return std::clamp(g_hudSmoothedLevel, 0.0f, 1.0f);
}

DWRITE_TEXT_METRICS MeasureHudText(const std::wstring& text, float maxWidth, DWRITE_WORD_WRAPPING wrapping) {
    return MeasureTextWithFormat(g_hudTextFormat, text, maxWidth, wrapping);
}

static float ConstrainedHudMaxWidthDip(const RECT& workArea,
                                       float scale,
                                       float maxWidthDipOverride,
                                       float maxScreenWidthFraction) {
    const float workWidthDip = static_cast<float>(std::max(1L, workArea.right - workArea.left)) / scale;
    float maxWidthDip = std::max(kHudMinWidthDip, workWidthDip - kHudScreenMarginXDip);
    if (maxScreenWidthFraction > 0.0f) {
        maxWidthDip = std::min(maxWidthDip, workWidthDip * maxScreenWidthFraction);
    }
    if (maxWidthDipOverride > 0.0f) {
        maxWidthDip = std::min(maxWidthDip, maxWidthDipOverride);
    }
    return std::max(kHudMinWidthDip, maxWidthDip);
}

UINT32 HudWrappedLineCount(const std::wstring& text,
                           float maxWidthDip,
                           float maxScreenWidthFraction) {
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(monitor, &mi);
    const float scale = DpiScaleForMonitor(monitor);
    const float textX = kHudLeftPad + kHudWaveWidth + kHudGap;
    const float hudWidthDip = ConstrainedHudMaxWidthDip(mi.rcWork, scale, maxWidthDip, maxScreenWidthFraction);
    const float maxTextWidth = hudWidthDip - textX - kHudRightPad;
    const DWRITE_TEXT_METRICS metrics = MeasureHudText(text, maxTextWidth, DWRITE_WORD_WRAPPING_WRAP);
    return metrics.lineCount;
}

HudSize IdealHudSize(const std::wstring& text, const RECT& workArea, float scale) {
    const float textX = kHudLeftPad + kHudWaveWidth + kHudGap;
    const float workHeightDip = static_cast<float>(std::max(1L, workArea.bottom - workArea.top)) / scale;
    const float maxWidthDip = ConstrainedHudMaxWidthDip(
        workArea, scale, g_hudMaxWidthDip, g_hudMaxScreenWidthFraction);
    const float maxHeightDip = std::max(kHudMinHeightDip, workHeightDip - kHudScreenMarginYDip);
    const float maxTextWidth = maxWidthDip - textX - kHudRightPad;
    const DWRITE_TEXT_METRICS singleLineMetrics =
        MeasureHudText(text, 4096.0f, DWRITE_WORD_WRAPPING_NO_WRAP);
    const float singleLineWidthDip =
        textX + singleLineMetrics.widthIncludingTrailingWhitespace + kHudRightPad + kHudTextSlack;

    if (g_hudFixedLines <= 0 && singleLineWidthDip <= maxWidthDip) {
        return {
            std::clamp(singleLineWidthDip, kHudMinWidthDip, maxWidthDip),
            kHudMinHeightDip,
        };
    }

    const DWRITE_TEXT_METRICS metrics = MeasureHudText(text, maxTextWidth, DWRITE_WORD_WRAPPING_WRAP);

    const float measuredWidthDip = std::max(kHudMinWidthDip, maxWidthDip);
    float measuredHeightDip = metrics.height + 30.0f;
    if (g_hudFixedLines > 0 && metrics.lineCount > 0) {
        const float lineHeightDip = metrics.height / static_cast<float>(metrics.lineCount);
        measuredHeightDip = lineHeightDip * static_cast<float>(g_hudFixedLines) + 30.0f;
    } else if (g_hudMaxLines > 0 && metrics.lineCount > 0) {
        const float lineHeightDip = metrics.height / static_cast<float>(metrics.lineCount);
        measuredHeightDip = std::min(measuredHeightDip,
                                     lineHeightDip * static_cast<float>(g_hudMaxLines) + 30.0f);
    }
    return {
        std::clamp(measuredWidthDip, kHudMinWidthDip, maxWidthDip),
        std::clamp(measuredHeightDip, kHudMinHeightDip, maxHeightDip),
    };
}

void RemoveTrayIcon(HWND hwnd) {
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

void PositionHud(HWND hwnd) {
    static int s_lastWidth = 0;
    static int s_lastHeight = 0;

    POINT pt;
    GetCursorPos(&pt);
    HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(monitor, &mi);
    const float scale = DpiScaleForMonitor(monitor);

    HudSize hud;
    if (g_hudAction.kind != HudActionKind::None) {
        const float workWidthDip = static_cast<float>(std::max(1L, mi.rcWork.right - mi.rcWork.left)) / scale;
        const auto statusMetrics = MeasureTextWithFormat(
            g_hudStatusTextFormat ? g_hudStatusTextFormat : g_hudTextFormat,
            g_hudAction.statusText, 4096.0f, DWRITE_WORD_WRAPPING_NO_WRAP);
        const auto previewMetrics = MeasureTextWithFormat(
            g_hudPreviewTextFormat ? g_hudPreviewTextFormat : g_hudTextFormat,
            g_hudText, 4096.0f, DWRITE_WORD_WRAPPING_NO_WRAP);
        const auto buttonMetrics = MeasureTextWithFormat(
            g_hudButtonTextFormat ? g_hudButtonTextFormat : g_hudTextFormat,
            g_hudAction.buttonText, 1024.0f, DWRITE_WORD_WRAPPING_NO_WRAP);
        g_hudActionLayout = ComputeHudActionLayout(
            workWidthDip,
            statusMetrics.widthIncludingTrailingWhitespace,
            previewMetrics.widthIncludingTrailingWhitespace,
            buttonMetrics.widthIncludingTrailingWhitespace,
            !g_hudText.empty());
        hud = { g_hudActionLayout.widthDip, g_hudActionLayout.heightDip };
    } else {
        hud = IdealHudSize(g_hudText, mi.rcWork, scale);
    }

    const int width = DipToPx(hud.widthDip, scale);
    const int height = DipToPx(hud.heightDip, scale);
    const int bottomMargin = DipToPx(kHudBottomMarginDip, scale);
    const int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - width) / 2;
    const int y = mi.rcWork.bottom - height - bottomMargin;

    if (width != s_lastWidth || height != s_lastHeight) {
        HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, height, height);
        if (region) {
            if (!SetWindowRgn(hwnd, region, TRUE)) {
                DeleteObject(region);
            }
        }
        s_lastWidth = width;
        s_lastHeight = height;
    }
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, width, height, SWP_SHOWWINDOW | SWP_NOACTIVATE);
}

static void ShowHudInternal(const std::wstring& text,
                            float maxWidthDip,
                            float maxScreenWidthFraction,
                            int maxLines,
                            int fixedLines) {
    ResetHudActionState(g_hudWindow);
    g_hudMaxWidthDip = maxWidthDip;
    g_hudMaxScreenWidthFraction = maxScreenWidthFraction;
    g_hudMaxLines = maxLines;
    g_hudFixedLines = fixedLines;
    g_hudText = text;
    if (!g_hudWindow) {
        POINT pt;
        GetCursorPos(&pt);
        HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        if (!EnsureHudWindowCreated(DpiScaleForMonitor(monitor))) return;
    }
    SetHudInteractive(g_hudWindow, false);
    PositionHud(g_hudWindow);
    if (g_recording) {
        SetTimer(g_hudWindow, kHudAnimationTimer, 33, nullptr);
    } else {
        KillTimer(g_hudWindow, kHudAnimationTimer);
    }
    InvalidateRect(g_hudWindow, nullptr, TRUE);
}

void ShowHud(const std::wstring& text, UINT autoHideMs) {
    ShowHudInternal(text, 0.0f, 0.0f, 0, 0);
    if (autoHideMs) ScheduleHudHide(g_hudWindow, autoHideMs);
}

void ShowHudConstrained(const std::wstring& text,
                        float maxWidthDip,
                        float maxScreenWidthFraction,
                        int maxLines,
                        int fixedLines) {
    ShowHudInternal(text, maxWidthDip, maxScreenWidthFraction, maxLines, fixedLines);
}

void ShowHudAction(HudActionSpec spec) {
    if (g_recording.load()) return;
    if (spec.kind == HudActionKind::None) {
        ShowHud(spec.statusText);
        return;
    }
    if (!g_hudWindow) {
        POINT pt;
        GetCursorPos(&pt);
        HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        if (!EnsureHudWindowCreated(DpiScaleForMonitor(monitor))) return;
    }

    ResetHudActionState(g_hudWindow);
    spec.statusText = SanitizeHudPreviewText(spec.statusText, 120);
    g_hudText = SanitizeHudPreviewText(spec.content);
    g_hudAction = std::move(spec);
    SetHudInteractive(g_hudWindow, true);
    PositionHud(g_hudWindow);
    KillTimer(g_hudWindow, kHudAnimationTimer);
    ScheduleHudHide(g_hudWindow, g_hudAction.autoHideMs);
    InvalidateRect(g_hudWindow, nullptr, TRUE);
}

void StartHudRecordingAnimation() {
    g_hudSmoothedLevel = 0.0f;
    if (!g_hudWindow || !g_recording.load()) return;
    SetTimer(g_hudWindow, kHudAnimationTimer, 33, nullptr);
    InvalidateRect(g_hudWindow, nullptr, FALSE);
}

void HideHud() {
    ResetHudActionState(g_hudWindow);
    g_hudText.clear();
    if (g_hudWindow) {
        KillTimer(g_hudWindow, kHudAnimationTimer);
        SetHudInteractive(g_hudWindow, false);
        ShowWindow(g_hudWindow, SW_HIDE);
    }
}

HFONT MakeFont(int pointSize, int weight) {
    HDC hdc = GetDC(nullptr);
    const int height = -MulDiv(pointSize, GetDeviceCaps(hdc, LOGPIXELSY), 72);
    ReleaseDC(nullptr, hdc);
    return CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

void CreateUiResources() {
    ui_theme::InitTheme();
    if (!g_d2dFactory) {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2dFactory);
    }
    if (!g_dwriteFactory) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&g_dwriteFactory));
    }
    if (g_dwriteFactory && !g_hudTextFormat) {
        if (SUCCEEDED(g_dwriteFactory->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                15.0f,
                L"",
                &g_hudTextFormat))) {
            g_hudTextFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
            g_hudTextFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            g_hudTextFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
    }
    if (g_dwriteFactory && !g_hudStatusTextFormat) {
        if (SUCCEEDED(g_dwriteFactory->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                12.0f,
                L"",
                &g_hudStatusTextFormat))) {
            g_hudStatusTextFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            g_hudStatusTextFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            g_hudStatusTextFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            ConfigureEllipsisFormat(g_hudStatusTextFormat, &g_hudStatusEllipsis);
        }
    }
    if (g_dwriteFactory && !g_hudPreviewTextFormat) {
        if (SUCCEEDED(g_dwriteFactory->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                14.5f,
                L"",
                &g_hudPreviewTextFormat))) {
            g_hudPreviewTextFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            g_hudPreviewTextFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            g_hudPreviewTextFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            ConfigureEllipsisFormat(g_hudPreviewTextFormat, &g_hudPreviewEllipsis);
        }
    }
    if (g_dwriteFactory && !g_hudButtonTextFormat) {
        if (SUCCEEDED(g_dwriteFactory->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                DWRITE_FONT_WEIGHT_SEMI_BOLD,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                13.5f,
                L"",
                &g_hudButtonTextFormat))) {
            g_hudButtonTextFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            g_hudButtonTextFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            g_hudButtonTextFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        }
    }
}

void DeleteUiResources() {
    SafeRelease(g_hudBrush);
    SafeRelease(g_hudBarGradientRec);
    SafeRelease(g_hudBarGradientIdle);
    SafeRelease(g_hudBarGradientStopsRec);
    SafeRelease(g_hudBarGradientStopsIdle);
    SafeRelease(g_hudRenderTarget);
    SafeRelease(g_hudStatusEllipsis);
    SafeRelease(g_hudPreviewEllipsis);
    SafeRelease(g_hudStatusTextFormat);
    SafeRelease(g_hudPreviewTextFormat);
    SafeRelease(g_hudButtonTextFormat);
    SafeRelease(g_hudTextFormat);
    SafeRelease(g_dwriteFactory);
    SafeRelease(g_d2dFactory);
    ui_theme::CleanupTheme();
}

bool EnsureHudRenderTarget(HWND hwnd) {
    if (!g_d2dFactory) return false;

    RECT rc;
    GetClientRect(hwnd, &rc);
    const D2D1_SIZE_U size = D2D1::SizeU(
        static_cast<UINT32>(std::max(1L, rc.right - rc.left)),
        static_cast<UINT32>(std::max(1L, rc.bottom - rc.top)));

    // Sync render target DPI with the window's current DPI so D2D DIP
    // coordinates match the physical pixel layout.
    const float dpiScale = DpiScaleForWindow(hwnd);
    const float dpi = dpiScale * 96.0f;

    if (!g_hudRenderTarget) {
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_IGNORE),
            dpi,
            dpi);
        const D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps =
            D2D1::HwndRenderTargetProperties(hwnd, size, D2D1_PRESENT_OPTIONS_NONE);
        if (FAILED(g_d2dFactory->CreateHwndRenderTarget(props, hwndProps, &g_hudRenderTarget))) {
            return false;
        }
    } else {
        if (g_hudRenderTarget->GetPixelSize().width != size.width ||
            g_hudRenderTarget->GetPixelSize().height != size.height) {
            g_hudRenderTarget->Resize(size);
        }
        // Keep DPI in sync — critical when the window moves between monitors.
        g_hudRenderTarget->SetDpi(dpi, dpi);
    }

    if (!g_hudBrush && g_hudRenderTarget) {
        if (FAILED(g_hudRenderTarget->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &g_hudBrush))) {
            return false;
        }
    }

    if (!g_hudBarGradientStopsRec && g_hudRenderTarget) {
        D2D1_GRADIENT_STOP stopsRec[] = {
            { 0.0f, D2D1::ColorF(0.102f, 0.420f, 0.541f, 1.0f) },
            { 1.0f, D2D1::ColorF(0.357f, 0.878f, 1.000f, 1.0f) },
        };
        if (FAILED(g_hudRenderTarget->CreateGradientStopCollection(stopsRec, 2, &g_hudBarGradientStopsRec))) {
            return false;
        }
        if (FAILED(g_hudRenderTarget->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)),
                g_hudBarGradientStopsRec, &g_hudBarGradientRec))) {
            return false;
        }
    }

    if (!g_hudBarGradientStopsIdle && g_hudRenderTarget) {
        D2D1_GRADIENT_STOP stopsIdle[] = {
            { 0.0f, D2D1::ColorF(0.290f, 0.306f, 0.329f, 0.72f) },
            { 1.0f, D2D1::ColorF(0.616f, 0.639f, 0.671f, 0.72f) },
        };
        if (FAILED(g_hudRenderTarget->CreateGradientStopCollection(stopsIdle, 2, &g_hudBarGradientStopsIdle))) {
            return false;
        }
        if (FAILED(g_hudRenderTarget->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)),
                g_hudBarGradientStopsIdle, &g_hudBarGradientIdle))) {
            return false;
        }
    }

    return g_hudRenderTarget && g_hudBrush && g_hudBarGradientRec && g_hudBarGradientIdle && g_hudTextFormat;
}

void DrawHudDirect2D(HWND hwnd) {
    if (!EnsureHudRenderTarget(hwnd)) {
        ValidateRect(hwnd, nullptr);
        return;
    }

    RECT rc;
    GetClientRect(hwnd, &rc);
    const D2D1_SIZE_F renderSize = g_hudRenderTarget->GetSize();
    const float width = renderSize.width;
    const float height = renderSize.height;
    const float radius = height / 2.0f;

    g_hudRenderTarget->BeginDraw();
    const D2D1_COLOR_F bgColor = D2D1::ColorF(0.105f, 0.118f, 0.145f, 0.96f);
    g_hudRenderTarget->Clear(bgColor);

    D2D1_ROUNDED_RECT capsule = D2D1::RoundedRect(
        D2D1::RectF(0.5f, 0.5f, width - 0.5f, height - 0.5f),
        radius,
        radius);

    g_hudBrush->SetColor(bgColor);
    g_hudRenderTarget->FillRoundedRectangle(capsule, g_hudBrush);
    const float borderAlpha = (g_hudAction.kind != HudActionKind::None)
        ? (g_hudHovered ? 0.24f : 0.15f)
        : 0.11f;
    g_hudBrush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, borderAlpha));
    g_hudRenderTarget->DrawRoundedRectangle(capsule, g_hudBrush, 1.0f);

    const float level = g_recording ? CurrentHudLevel() : 0.18f;
    const float kAudioThreshold = 0.02f;
    const bool hasAudio = (level > kAudioThreshold);
    if (g_recording && (hasAudio || g_vadDetectedVoice.load())) g_hudHasSpoken = true;
    if (!g_recording) { g_hudHasSpoken = false; g_vadDetectedVoice.store(false); }
    const float centerY = height / 2.0f;
    const float barWidth = 6.5f;
    const float barGap = 4.0f;
    const float barAreaHeight = std::min(54.0f, height - 8.0f);
    const float barStartX = kHudLeftPad + 2.0f;
    const float weights[] = { 0.5f, 0.8f, 1.0f, 0.75f, 0.55f };
    const float minFraction = 0.24f;
    const double tick = static_cast<double>(GetTickCount64());

    for (int i = 0; i < 5; ++i) {
        const float motion = (g_recording && hasAudio) ? static_cast<float>(std::sin(tick * 0.012 + i * 1.9) * 0.035) : 0.0f;
        const float fraction = std::clamp(minFraction + (1.0f - minFraction) * level * weights[i] + motion,
                                          minFraction, 1.0f);
        const float h = barAreaHeight * fraction;
        const float x = barStartX + i * (barWidth + barGap);

        const float sweep = std::fmod(static_cast<float>(tick) * 0.0008f + i * 0.15f, 1.0f);
        const float gradTop = centerY - h / 2.0f - sweep * h * 0.3f;
        const float gradBottom = centerY + h / 2.0f + (1.0f - sweep) * h * 0.3f;

        auto* brush = (g_recording && g_hudHasSpoken) ? g_hudBarGradientRec : g_hudBarGradientIdle;
        brush->SetStartPoint(D2D1::Point2F(x, gradBottom));
        brush->SetEndPoint(D2D1::Point2F(x, gradTop));

        const D2D1_ROUNDED_RECT bar = D2D1::RoundedRect(
            D2D1::RectF(x, centerY - h / 2.0f, x + barWidth, centerY + h / 2.0f),
            barWidth / 2.0f,
            barWidth / 2.0f);
        g_hudRenderTarget->FillRoundedRectangle(bar, brush);
    }

    if (g_hudAction.kind != HudActionKind::None) {
        const bool isRetry = g_hudAction.kind == HudActionKind::RetryAsr;
        const D2D1_COLOR_F statusColor = isRetry
            ? D2D1::ColorF(1.0f, 0.56f, 0.45f, 0.96f)
            : D2D1::ColorF(0.98f, 0.78f, 0.34f, 0.96f);
        g_hudBrush->SetColor(statusColor);
        g_hudRenderTarget->DrawTextW(
            g_hudAction.statusText.c_str(),
            static_cast<UINT32>(g_hudAction.statusText.size()),
            g_hudStatusTextFormat ? g_hudStatusTextFormat : g_hudTextFormat,
            ToD2DRect(g_hudActionLayout.statusRect),
            g_hudBrush,
            D2D1_DRAW_TEXT_OPTIONS_CLIP,
            DWRITE_MEASURING_MODE_NATURAL);

        if (!g_hudText.empty()) {
            g_hudBrush->SetColor(D2D1::ColorF(0.965f, 0.975f, 0.99f, 0.98f));
            g_hudRenderTarget->DrawTextW(
                g_hudText.c_str(),
                static_cast<UINT32>(g_hudText.size()),
                g_hudPreviewTextFormat ? g_hudPreviewTextFormat : g_hudTextFormat,
                ToD2DRect(g_hudActionLayout.previewRect),
                g_hudBrush,
                D2D1_DRAW_TEXT_OPTIONS_CLIP,
                DWRITE_MEASURING_MODE_NATURAL);
        }

        const D2D1_RECT_F btnRect = ToD2DRect(g_hudActionLayout.buttonRect);
        const float btnRadius = g_hudActionLayout.buttonRect.Height() * 0.5f;
        const D2D1_ROUNDED_RECT btnPill = D2D1::RoundedRect(btnRect, btnRadius, btnRadius);
        const bool btnPressed = (g_hudPressedTarget == HudHitTarget::Button) ||
            (g_hudPressedTarget == HudHitTarget::Body && g_hudAction.clickBodyTriggersAction);
        const bool btnHovered = (g_hudHoverTarget == HudHitTarget::Button);
        const bool bodyHovered = (g_hudHoverTarget == HudHitTarget::Body && g_hudAction.clickBodyTriggersAction);

        D2D1_COLOR_F btnFill;
        D2D1_COLOR_F btnBorder;
        if (isRetry) {
            if (btnPressed) {
                btnFill = D2D1::ColorF(0.98f, 0.57f, 0.24f, 0.52f);
                btnBorder = D2D1::ColorF(1.0f, 0.85f, 0.65f, 0.96f);
            } else if (btnHovered) {
                btnFill = D2D1::ColorF(0.98f, 0.57f, 0.24f, 0.38f);
                btnBorder = D2D1::ColorF(1.0f, 0.78f, 0.52f, 0.88f);
            } else {
                btnFill = D2D1::ColorF(0.98f, 0.57f, 0.24f, 0.20f);
                btnBorder = D2D1::ColorF(0.99f, 0.70f, 0.42f, 0.54f);
            }
        } else {
            if (btnPressed) {
                btnFill = D2D1::ColorF(0.22f, 0.74f, 0.97f, 0.50f);
                btnBorder = D2D1::ColorF(0.65f, 0.95f, 1.0f, 0.96f);
            } else if (btnHovered) {
                btnFill = D2D1::ColorF(0.22f, 0.74f, 0.97f, 0.36f);
                btnBorder = D2D1::ColorF(0.49f, 0.91f, 1.0f, 0.88f);
            } else if (bodyHovered) {
                btnFill = D2D1::ColorF(0.22f, 0.74f, 0.97f, 0.26f);
                btnBorder = D2D1::ColorF(0.36f, 0.88f, 1.0f, 0.66f);
            } else {
                btnFill = D2D1::ColorF(0.22f, 0.74f, 0.97f, 0.18f);
                btnBorder = D2D1::ColorF(0.36f, 0.88f, 1.0f, 0.48f);
            }
        }

        g_hudBrush->SetColor(btnFill);
        g_hudRenderTarget->FillRoundedRectangle(btnPill, g_hudBrush);
        g_hudBrush->SetColor(btnBorder);
        g_hudRenderTarget->DrawRoundedRectangle(btnPill, g_hudBrush, 1.0f);

        g_hudBrush->SetColor(D2D1::ColorF(0.97f, 0.98f, 1.0f, 0.98f));
        g_hudRenderTarget->DrawTextW(
            g_hudAction.buttonText.c_str(),
            static_cast<UINT32>(g_hudAction.buttonText.size()),
            g_hudButtonTextFormat ? g_hudButtonTextFormat : g_hudTextFormat,
            btnRect,
            g_hudBrush,
            D2D1_DRAW_TEXT_OPTIONS_CLIP,
            DWRITE_MEASURING_MODE_NATURAL);
    } else {
        g_hudBrush->SetColor(g_hudIsRefining
            ? D2D1::ColorF(0.6f, 0.6f, 0.6f, 0.96f)
            : D2D1::ColorF(0.965f, 0.975f, 0.99f, 0.96f));
        const float textX = kHudLeftPad + kHudWaveWidth + kHudGap;
        const D2D1_RECT_F textRect = D2D1::RectF(textX, 0.0f, width - kHudRightPad, height);
        g_hudRenderTarget->DrawTextW(
            g_hudText.c_str(),
            static_cast<UINT32>(g_hudText.size()),
            g_hudTextFormat,
            textRect,
            g_hudBrush,
            D2D1_DRAW_TEXT_OPTIONS_CLIP,
            DWRITE_MEASURING_MODE_NATURAL);
    }

    const HRESULT hr = g_hudRenderTarget->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        SafeRelease(g_hudBrush);
        SafeRelease(g_hudBarGradientRec);
        SafeRelease(g_hudBarGradientIdle);
        SafeRelease(g_hudBarGradientStopsRec);
        SafeRelease(g_hudBarGradientStopsIdle);
        SafeRelease(g_hudRenderTarget);
    }
    ValidateRect(hwnd, nullptr);
}

LRESULT CALLBACK HudWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && g_hudAction.kind != HudActionKind::None) {
            POINT pt;
            if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
                const float scale = DpiScaleForWindow(hwnd);
                const HudHitTarget target = HitTestHudAction(
                    g_hudActionLayout,
                    g_hudAction.clickBodyTriggersAction,
                    static_cast<float>(pt.x) / scale,
                    static_cast<float>(pt.y) / scale);
                SetCursor(LoadCursorW(nullptr, target != HudHitTarget::None ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    case WM_MOUSEMOVE: {
        if (g_hudAction.kind == HudActionKind::None) return 0;
        if (!g_hudTrackingLeave) {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 };
            if (TrackMouseEvent(&tme)) {
                g_hudTrackingLeave = true;
            }
        }
        bool needsRepaint = false;
        if (!g_hudHovered) {
            g_hudHovered = true;
            ScheduleHudHide(hwnd, kHudHoverMaxHoldMs);
            needsRepaint = true;
        }
        const float scale = DpiScaleForWindow(hwnd);
        const float xDip = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
        const float yDip = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
        const HudHitTarget target = HitTestHudAction(
            g_hudActionLayout, g_hudAction.clickBodyTriggersAction, xDip, yDip);
        if (target != g_hudHoverTarget) {
            g_hudHoverTarget = target;
            needsRepaint = true;
        }
        if (needsRepaint) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE: {
        g_hudTrackingLeave = false;
        const bool wasHovered = g_hudHovered || g_hudHoverTarget != HudHitTarget::None;
        g_hudHovered = false;
        g_hudHoverTarget = HudHitTarget::None;
        if (wasHovered && g_hudAction.kind != HudActionKind::None && !g_recording.load() &&
            g_hudPressedTarget == HudHitTarget::None) {
            ScheduleHudHide(hwnd, kHudHoverLeaveHideMs);
        }
        if (wasHovered) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (g_hudAction.kind == HudActionKind::None) return 0;
        const float scale = DpiScaleForWindow(hwnd);
        const float xDip = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
        const float yDip = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
        const HudHitTarget target = HitTestHudAction(
            g_hudActionLayout, g_hudAction.clickBodyTriggersAction, xDip, yDip);
        if (target != HudHitTarget::None) {
            g_hudPressedTarget = target;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (g_hudPressedTarget == HudHitTarget::None) return 0;
        const HudHitTarget pressed = g_hudPressedTarget;
        g_hudPressedTarget = HudHitTarget::None;
        if (GetCapture() == hwnd) {
            ReleaseCapture();
        }
        const int xPx = GET_X_LPARAM(lParam);
        const int yPx = GET_Y_LPARAM(lParam);
        const float scale = DpiScaleForWindow(hwnd);
        const HudHitTarget released = HitTestHudAction(
            g_hudActionLayout,
            g_hudAction.clickBodyTriggersAction,
            static_cast<float>(xPx) / scale,
            static_cast<float>(yPx) / scale);
        const bool trigger = (g_hudAction.kind != HudActionKind::None) &&
            ShouldTriggerHudActionOnRelease(pressed, released, g_hudAction.clickBodyTriggersAction);
        const UINT commandId = g_hudAction.commandId;
        if (trigger && commandId != 0 && g_mainWindow && IsWindow(g_mainWindow)) {
            SendMessageW(g_mainWindow, WM_COMMAND, MAKEWPARAM(commandId, 0), 0);
            return 0;
        }
        RECT clientRc = {};
        GetClientRect(hwnd, &clientRc);
        const POINT pt = { xPx, yPx };
        if (!PtInRect(&clientRc, pt)) {
            g_hudHovered = false;
            g_hudTrackingLeave = false;
            g_hudHoverTarget = HudHitTarget::None;
            if (g_hudAction.kind != HudActionKind::None && !g_recording.load()) {
                ScheduleHudHide(hwnd, kHudHoverLeaveHideMs);
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (g_hudPressedTarget != HudHitTarget::None) {
            g_hudPressedTarget = HudHitTarget::None;
            if (!g_hudHovered && g_hudAction.kind != HudActionKind::None && !g_recording.load()) {
                ScheduleHudHide(hwnd, kHudHoverLeaveHideMs);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_RBUTTONUP:
        if (g_hudAction.kind != HudActionKind::None) {
            HideHud();
        }
        return 0;
    case WM_TIMER:
        if (wParam == kHudAnimationTimer) {
            if (!g_recording.load()) {
                KillTimer(hwnd, kHudAnimationTimer);
                return 0;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wParam == kHudHideTimer && g_hideDeadline.due) {
            // KillTimer cannot retract an already queued message for an older HUD.
            const auto now = GetTickCount64();
            if (!g_hideDeadline.Expired(now)) {
                SetTimer(hwnd, kHudHideTimer, static_cast<UINT>(g_hideDeadline.due - now), nullptr);
            } else if (g_recording.load()) {
                ScheduleHudHide(hwnd, 0);
            } else {
                HideHud();
            }
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_DPICHANGED: {
        // Window DPI changed (e.g. moved to a different-DPI monitor).
        // Re-apply our own layout logic (PositionHud uses monitor DPI directly).
        PositionHud(hwnd);
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }
    case WM_SIZE:
        if (g_hudRenderTarget) {
            const UINT width = LOWORD(lParam);
            const UINT height = HIWORD(lParam);
            if (width > 0 && height > 0) {
                g_hudRenderTarget->Resize(D2D1::SizeU(width, height));
            }
        }
        return 0;
    case WM_PAINT:
        DrawHudDirect2D(hwnd);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}
