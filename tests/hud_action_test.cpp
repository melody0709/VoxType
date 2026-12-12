#ifdef NDEBUG
#undef NDEBUG
#endif
#include "hud.h"
#include "app_messages.h"

#include <cassert>
#include <cmath>
#include <iostream>
#include <string>

namespace {

constexpr bool NearlyEqual(float a, float b, float eps = 0.01f) {
    return (a > b ? a - b : b - a) <= eps;
}

void TestSanitizePreviewText() {
    assert(SanitizeHudPreviewText(L"").empty());
    assert(SanitizeHudPreviewText(L"   \r\n\t  ").empty());
    assert(SanitizeHudPreviewText(L"  hello\r\n\tworld   foo  ") == L"hello world foo");

    std::wstring withControl = L"abc";
    withControl.push_back(L'\x01');
    withControl.push_back(L'\x7F');
    withControl += L"def";
    assert(SanitizeHudPreviewText(withControl) == L"abc def");

    assert(SanitizeHudPreviewText(L"abcdef", 4) == L"abcd\x2026");

    // Do not split a UTF-16 surrogate pair (U+1F600 = 0xD83D 0xDE00) at cut boundary.
    std::wstring emoji = L"ab";
    emoji.push_back(static_cast<wchar_t>(0xD83D));
    emoji.push_back(static_cast<wchar_t>(0xDE00));
    emoji += L"cd";
    const std::wstring cutOnHigh = SanitizeHudPreviewText(emoji, 3);
    assert(cutOnHigh == L"ab\x2026");
    const std::wstring cutAfterPair = SanitizeHudPreviewText(emoji, 4);
    assert(cutAfterPair.size() == 5);
    assert(cutAfterPair[2] == static_cast<wchar_t>(0xD83D));
    assert(cutAfterPair[3] == static_cast<wchar_t>(0xDE00));
    assert(cutAfterPair[4] == L'\x2026');
}

void TestHudLifetime() {
    // A message-only window keeps the real HUD transitions off the desktop.
    g_hudWindow = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                 nullptr, GetModuleHandleW(nullptr), nullptr);
    assert(g_hudWindow);
    std::wstring tray = L"B\r\n" + std::wstring(240, L'x');
    const auto original = tray;
    HudActionSpec action;
    action.kind = HudActionKind::CopyTranscript;
    action.content = tray;
    action.commandId = ID_HUD_COPY_TRANSCRIPT;
    action.autoHideMs = kHudHoverMaxHoldMs;
    ShowHudAction(action);
    tray = L"A";
    assert(CurrentHudCopyText() == original && CurrentHudCopyText() != tray);
    assert(CurrentHudCopyText() != SanitizeHudPreviewText(original));
    HudWndProc(g_hudWindow, WM_TIMER, kHudHideTimer, 0);
    assert(CurrentHudActionKind() == HudActionKind::CopyTranscript);
    action.kind = HudActionKind::RetryAsr;
    ShowHudAction(action);
    assert(CurrentHudCopyText().empty());
    ShowHud(L"Retrying");
    assert(CurrentHudCopyText().empty());
    assert(CurrentHudActionKind() == HudActionKind::None);
    action.kind = HudActionKind::CopyTranscript;
    ShowHudAction(action);
    HideHud();
    assert(CurrentHudCopyText().empty());
    DestroyWindow(g_hudWindow);
    g_hudWindow = nullptr;

    HudHideDeadline timer;
    timer.Set(1000, 200);
    assert(!timer.Expired(1199) && timer.Expired(1200));
    timer.Set(1100, 5000);
    assert(!timer.Expired(1200) && timer.Expired(6100));
    timer.Set(1300, 0);
    assert(!timer.Expired(6100));
}

void TestActionLayoutAcrossDpiWorkWidths() {
    // Representative logical work widths across 96 / 144 / 192 / 288 DPI screens.
    const float workWidths[] = { 1920.0f, 1280.0f, 960.0f, 640.0f, 420.0f };
    for (float workWidth : workWidths) {
        const HudActionLayout longLayout = ComputeHudActionLayout(
            workWidth, 240.0f, 2400.0f, 42.0f, true);
        assert(NearlyEqual(longLayout.heightDip, kHudActionHeightDip));
        assert(longLayout.widthDip >= kHudMinWidthDip);
        assert(longLayout.widthDip <= kHudActionMaxWidthDip + 0.01f);
        assert(NearlyEqual(longLayout.buttonRect.Height(), kHudActionButtonHeightDip));
        assert(longLayout.buttonRect.Width() >= kHudActionButtonMinWidthDip - 0.01f);
        // Concentric pill margin: top = bottom = right = 15 DIP inside 64 DIP capsule.
        assert(NearlyEqual(longLayout.buttonRect.top, kHudActionRightPadDip));
        assert(NearlyEqual(longLayout.heightDip - longLayout.buttonRect.bottom, kHudActionRightPadDip));
        assert(NearlyEqual(longLayout.widthDip - longLayout.buttonRect.right, kHudActionRightPadDip));
        // Zero overlap between text rows and action button.
        assert(longLayout.statusRect.right <= longLayout.buttonRect.left - kHudActionButtonGapDip + 0.01f);
        assert(longLayout.previewRect.right <= longLayout.buttonRect.left - kHudActionButtonGapDip + 0.01f);
        assert(longLayout.statusRect.bottom <= longLayout.previewRect.top + 0.01f);
        assert(longLayout.previewRect.bottom <= longLayout.heightDip);
        assert(longLayout.statusRect.Width() > 0.0f);
        assert(longLayout.previewRect.Width() > 0.0f);
    }

    // Short text stays compact instead of always stretching to max width.
    const HudActionLayout compactLayout = ComputeHudActionLayout(1920.0f, 120.0f, 90.0f, 36.0f, true);
    assert(compactLayout.widthDip >= kHudMinWidthDip);
    assert(compactLayout.widthDip < kHudActionMaxWidthDip);

    // Without preview text, status uses full vertical band cleanly.
    const HudActionLayout noPreview = ComputeHudActionLayout(1280.0f, 180.0f, 0.0f, 36.0f, false);
    assert(noPreview.previewRect.Width() == 0.0f);
    assert(noPreview.statusRect.Height() > kHudActionStatusHeightDip);
}

void TestHitTestingAndClickSemantics() {
    const HudActionLayout layout = ComputeHudActionLayout(1280.0f, 180.0f, 220.0f, 40.0f, true);
    const float btnX = (layout.buttonRect.left + layout.buttonRect.right) * 0.5f;
    const float btnY = (layout.buttonRect.top + layout.buttonRect.bottom) * 0.5f;
    const float bodyX = (layout.previewRect.left + layout.previewRect.right) * 0.5f;
    const float bodyY = (layout.previewRect.top + layout.previewRect.bottom) * 0.5f;

    // Copy mode: both button and body are clickable.
    assert(HitTestHudAction(layout, true, btnX, btnY) == HudHitTarget::Button);
    assert(HitTestHudAction(layout, true, bodyX, bodyY) == HudHitTarget::Body);
    assert(HitTestHudAction(layout, true, -5.0f, bodyY) == HudHitTarget::None);
    assert(HitTestHudAction(layout, true, layout.widthDip + 5.0f, btnY) == HudHitTarget::None);

    // Retry mode: only explicit button triggers, body clicks are ignored.
    assert(HitTestHudAction(layout, false, btnX, btnY) == HudHitTarget::Button);
    assert(HitTestHudAction(layout, false, bodyX, bodyY) == HudHitTarget::None);

    // Release semantics.
    assert(ShouldTriggerHudActionOnRelease(HudHitTarget::Button, HudHitTarget::Button, false));
    assert(!ShouldTriggerHudActionOnRelease(HudHitTarget::Button, HudHitTarget::None, false));
    assert(!ShouldTriggerHudActionOnRelease(HudHitTarget::Button, HudHitTarget::Body, false));
    assert(!ShouldTriggerHudActionOnRelease(HudHitTarget::None, HudHitTarget::Button, true));
    assert(ShouldTriggerHudActionOnRelease(HudHitTarget::Body, HudHitTarget::Body, true));
    assert(ShouldTriggerHudActionOnRelease(HudHitTarget::Body, HudHitTarget::Button, true));
    assert(ShouldTriggerHudActionOnRelease(HudHitTarget::Button, HudHitTarget::Body, true));
    assert(!ShouldTriggerHudActionOnRelease(HudHitTarget::Body, HudHitTarget::None, true));
    assert(!ShouldTriggerHudActionOnRelease(HudHitTarget::Body, HudHitTarget::Body, false));
}

} // namespace

int main() {
    TestSanitizePreviewText();
    TestHudLifetime();
    TestActionLayoutAcrossDpiWorkWidths();
    TestHitTestingAndClickSemantics();
    std::cout << "hud_action_test: PASS\n";
    return 0;
}
