#include "hud_action.h"

#include <algorithm>
#include <cwctype>

namespace {

constexpr bool IsHighSurrogate(wchar_t ch) noexcept {
    return ch >= 0xD800 && ch <= 0xDBFF;
}

constexpr bool IsLowSurrogate(wchar_t ch) noexcept {
    return ch >= 0xDC00 && ch <= 0xDFFF;
}

} // namespace

std::wstring SanitizeHudPreviewText(std::wstring_view raw, size_t maxChars) {
    std::wstring collapsed;
    collapsed.reserve(std::min(raw.size(), maxChars + 4));

    bool lastWasSpace = true;
    for (wchar_t ch : raw) {
        const bool isControlOrSpace =
            (ch < 0x20 || ch == 0x7F || std::iswspace(ch) != 0);
        if (isControlOrSpace) {
            if (!lastWasSpace) {
                collapsed.push_back(L' ');
                lastWasSpace = true;
            }
            continue;
        }
        collapsed.push_back(ch);
        lastWasSpace = false;
    }

    while (!collapsed.empty() && collapsed.back() == L' ') {
        collapsed.pop_back();
    }

    if (maxChars == 0 || collapsed.size() <= maxChars) {
        return collapsed;
    }

    size_t cut = maxChars;
    if (cut > 0 && IsHighSurrogate(collapsed[cut - 1])) {
        --cut;
    } else if (cut < collapsed.size() && IsLowSurrogate(collapsed[cut])) {
        if (cut > 0 && IsHighSurrogate(collapsed[cut - 1])) {
            --cut;
        }
    }
    while (cut > 0 && collapsed[cut - 1] == L' ') {
        --cut;
    }
    collapsed.resize(cut);
    collapsed.push_back(L'\x2026'); // '…'
    return collapsed;
}

HudActionLayout ComputeHudActionLayout(float workWidthDip,
                                       float statusWidthDip,
                                       float previewWidthDip,
                                       float buttonTextWidthDip,
                                       bool hasPreview) {
    HudActionLayout layout;
    layout.heightDip = kHudActionHeightDip;

    const float safeWorkWidth = std::max(kHudMinWidthDip, workWidthDip);
    const float maxByMargin = std::max(kHudMinWidthDip, safeWorkWidth - kHudScreenMarginXDip);
    const float maxByFraction = std::max(kHudMinWidthDip, safeWorkWidth * kHudActionMaxScreenFraction);
    const float maxWidthDip = std::max(
        kHudMinWidthDip,
        std::min({kHudActionMaxWidthDip, maxByMargin, maxByFraction}));

    const float textX = kHudLeftPad + kHudWaveWidth + kHudGap;
    const float safeButtonTextWidth = std::max(0.0f, buttonTextWidthDip);
    const float rawButtonWidth = std::max(
        kHudActionButtonMinWidthDip,
        safeButtonTextWidth + 2.0f * kHudActionButtonPadXDip);
    // Reserve at least kHudActionTextMinWidthDip for text even on narrow displays.
    const float maxButtonWidth = std::max(
        kHudActionButtonMinWidthDip,
        maxWidthDip - textX - kHudActionButtonGapDip - kHudActionRightPadDip - kHudActionTextMinWidthDip);
    const float buttonWidth = std::min(rawButtonWidth, maxButtonWidth);

    const float desiredTextWidth = std::max(
        kHudActionTextMinWidthDip,
        std::max(std::max(0.0f, statusWidthDip), hasPreview ? std::max(0.0f, previewWidthDip) : 0.0f) +
            kHudTextSlack);
    const float desiredWidthDip =
        textX + desiredTextWidth + kHudActionButtonGapDip + buttonWidth + kHudActionRightPadDip;
    layout.widthDip = std::clamp(desiredWidthDip, kHudMinWidthDip, maxWidthDip);

    const float buttonRight = layout.widthDip - kHudActionRightPadDip;
    const float buttonLeft = std::max(textX + kHudActionButtonGapDip, buttonRight - buttonWidth);
    const float buttonTop = (layout.heightDip - kHudActionButtonHeightDip) * 0.5f;
    layout.buttonRect = {
        buttonLeft,
        buttonTop,
        buttonRight,
        buttonTop + kHudActionButtonHeightDip,
    };

    const float textRight = std::max(textX, layout.buttonRect.left - kHudActionButtonGapDip);
    if (hasPreview) {
        layout.statusRect = {
            textX,
            kHudActionStatusTopDip,
            textRight,
            kHudActionStatusTopDip + kHudActionStatusHeightDip,
        };
        layout.previewRect = {
            textX,
            kHudActionPreviewTopDip,
            textRight,
            kHudActionPreviewTopDip + kHudActionPreviewHeightDip,
        };
    } else {
        layout.statusRect = {
            textX,
            kHudActionStatusTopDip,
            textRight,
            kHudActionPreviewTopDip + kHudActionPreviewHeightDip,
        };
        layout.previewRect = {textX, 0.0f, textX, 0.0f};
    }

    layout.bodyHitRect = {
        0.0f,
        0.0f,
        std::max(0.0f, layout.buttonRect.left),
        layout.heightDip,
    };
    return layout;
}

HudHitTarget HitTestHudAction(const HudActionLayout& layout,
                              bool clickBodyTriggersAction,
                              float xDip,
                              float yDip) noexcept {
    if (layout.buttonRect.Contains(xDip, yDip)) {
        return HudHitTarget::Button;
    }
    if (clickBodyTriggersAction && layout.bodyHitRect.Contains(xDip, yDip)) {
        return HudHitTarget::Body;
    }
    return HudHitTarget::None;
}

bool ShouldTriggerHudActionOnRelease(HudHitTarget pressedTarget,
                                     HudHitTarget releaseTarget,
                                     bool clickBodyTriggersAction) noexcept {
    if (pressedTarget == HudHitTarget::None || releaseTarget == HudHitTarget::None) {
        return false;
    }
    if (pressedTarget == HudHitTarget::Button) {
        return releaseTarget == HudHitTarget::Button ||
               (clickBodyTriggersAction && releaseTarget == HudHitTarget::Body);
    }
    return clickBodyTriggersAction &&
           (releaseTarget == HudHitTarget::Body || releaseTarget == HudHitTarget::Button);
}
