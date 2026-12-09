#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "ui_types.h"

enum class HudActionKind {
    None,
    CopyTranscript,
    RetryAsr,
};

enum class HudHitTarget {
    None,
    Body,
    Button,
};

struct HudActionSpec {
    HudActionKind kind = HudActionKind::None;
    std::wstring statusText;
    std::wstring previewText;
    std::wstring buttonText;
    UINT autoHideMs = kHudUnconfirmedAutoHideMs;
    bool clickBodyTriggersAction = false;
    UINT commandId = 0;
};

struct HudRectDip {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    [[nodiscard]] constexpr float Width() const noexcept {
        return right > left ? right - left : 0.0f;
    }

    [[nodiscard]] constexpr float Height() const noexcept {
        return bottom > top ? bottom - top : 0.0f;
    }

    [[nodiscard]] constexpr bool Contains(float x, float y) const noexcept {
        return x >= left && x <= right && y >= top && y <= bottom;
    }
};

struct HudActionLayout {
    float widthDip = kHudMinWidthDip;
    float heightDip = kHudActionHeightDip;
    HudRectDip statusRect;
    HudRectDip previewRect;
    HudRectDip buttonRect;
    HudRectDip bodyHitRect;
};

// Collapse newlines, tabs, and control characters into single spaces so multi-line
// transcripts render cleanly inside the compact HUD preview row. Truncates on a
// valid UTF-16 code point boundary (never splitting a surrogate pair).
std::wstring SanitizeHudPreviewText(std::wstring_view raw, size_t maxChars = 160);

// Pure DIP layout for the interactive actionable HUD capsule.
// Guarantees the text area never overlaps the right action button at any DPI
// or monitor width, keeping concentric outer/button pill radii.
HudActionLayout ComputeHudActionLayout(float workWidthDip,
                                       float statusWidthDip,
                                       float previewWidthDip,
                                       float buttonTextWidthDip,
                                       bool hasPreview = true);

HudHitTarget HitTestHudAction(const HudActionLayout& layout,
                              bool clickBodyTriggersAction,
                              float xDip,
                              float yDip) noexcept;

bool ShouldTriggerHudActionOnRelease(HudHitTarget pressedTarget,
                                     HudHitTarget releaseTarget,
                                     bool clickBodyTriggersAction) noexcept;
