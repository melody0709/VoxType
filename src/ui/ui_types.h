#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// HUD layout constants — all in DIP; convert to physical pixels via DipToPx().
constexpr float kHudMinWidthDip = 300.0f;
constexpr float kHudMinHeightDip = 56.0f;
constexpr float kHudScreenMarginXDip = 80.0f;
constexpr float kHudScreenMarginYDip = 96.0f;
constexpr float kHudBottomMarginDip = 32.0f;
constexpr float kHudLeftPad = 22.0f;
constexpr float kHudWaveWidth = 52.0f;
constexpr float kHudGap = 14.0f;
constexpr float kHudRightPad = 22.0f;
constexpr float kHudTextSlack = 18.0f;

// Actionable HUD layout constants (all in DIP; concentric right pill geometry:
// capsule radius = 32 DIP, button radius = 17 DIP, uniform 15 DIP margin).
constexpr float kHudActionHeightDip = 64.0f;
constexpr float kHudActionMaxWidthDip = 760.0f;
constexpr float kHudActionMaxScreenFraction = 0.68f;
constexpr float kHudActionButtonHeightDip = 34.0f;
constexpr float kHudActionButtonMinWidthDip = 68.0f;
constexpr float kHudActionButtonPadXDip = 16.0f;
constexpr float kHudActionButtonGapDip = 14.0f;
constexpr float kHudActionRightPadDip = 15.0f;
constexpr float kHudActionTextMinWidthDip = 120.0f;
constexpr float kHudActionStatusTopDip = 10.0f;
constexpr float kHudActionStatusHeightDip = 18.0f;
constexpr float kHudActionPreviewTopDip = 29.0f;
constexpr float kHudActionPreviewHeightDip = 25.0f;

// Actionable HUD timers (ms).
constexpr UINT kHudUnconfirmedAutoHideMs = 3500;
constexpr UINT kHudActionCopyAutoHideMs = 5000;
constexpr UINT kHudActionRetryAutoHideMs = 5500;
constexpr UINT kHudHoverLeaveHideMs = 1200;
constexpr UINT kHudHoverMaxHoldMs = 30000;
constexpr UINT kHudCopiedToastMs = 1100;

struct HudSize {
    float widthDip = kHudMinWidthDip;
    float heightDip = kHudMinHeightDip;
};

namespace UiStyle {
constexpr int SettingsWindowW = 850;
constexpr int SettingsWindowH = 740;
// Conservative caption/frame allowance used by the static layout validator.
constexpr int SettingsWindowNonClientReserveH = 48;
// Secondary dialogs (Advanced / Manage popups) anchor to the side of the
// Settings window instead of centering on top of it. The gap must always be
// converted through S(); never use it as a raw pixel constant.
constexpr int DialogAnchorGap = 12;
constexpr int Margin = 12;
constexpr int ContentLeft = 42;
constexpr int InputLeft = 188;
constexpr int LabelWidth = 130;
constexpr int RowHeight = 52;
constexpr int FirstRowY = 76;
constexpr int LabelYOffset = 6;
constexpr int LabelH = 30;
constexpr int EditH = 32;
constexpr int ComboH = 150;
constexpr int BtnH = 34;
constexpr int ActionBtnH = 36;
constexpr int CheckH = 26;
constexpr int HotkeyEditH = 38;
constexpr int GeneralGroupX = 30;
constexpr int GeneralGroupW = 788;
// Merged "Shortcut & Startup" group (variant 2 of the language-switch plan):
// hotkey row + single-line hint + startup checkbox. Folding the old standalone
// Startup group in (and dropping its Portable hint) frees the 112 DIP the
// Language group needs at the bottom of the page.
constexpr int GeneralShortcutStartupGroupH = 146;
constexpr int GeneralShortcutRowOffsetY = 20;
constexpr int GeneralShortcutLabelOffsetY = 28;
constexpr int GeneralShortcutHintOffsetY = 68;
constexpr int GeneralStartupCheckInShortcutOffsetY = 104;
constexpr int GeneralStartupCheckInShortcutW = 430;
// Hotkey field width (absolute design px from the tab's left edge, same column as
// InputLeft). The CapsLock long-press threshold sits on the same row, to its right.
constexpr int GeneralHotkeyEditW = 300;
constexpr int GeneralLongPressLabelX = 500;
constexpr int GeneralLongPressLabelW = 170;
constexpr int GeneralLongPressEditX = 678;
constexpr int GeneralLongPressEditW = 90;
// 组内单行 hint 的宽度：组内可用宽 = GeneralGroupW − (ContentLeft − GeneralGroupX) = 788 − 12
// = 776，取 770 让英文整句（~82 字符，96 DPI 约 450 px）还留余量；中文更短。
constexpr int GeneralGroupHintW = 770;
constexpr int GeneralInputGroupGap = 10;
// Two rows: the input-preview toggles, then the voice text cleanup row
// (punctuation mode + spacing). Keeping both inside the existing group lets the
// static layout validator derive the tab bottom from the same constants.
constexpr int GeneralInputGroupH = 142;
constexpr int GeneralInputCheckOffsetY = 26;
constexpr int GeneralInputCheckW = 200;
constexpr int GeneralRestoreClipboardOffsetX = 220;
constexpr int GeneralRestoreClipboardW = 340;
constexpr int GeneralMicTestOffsetX = 566;
constexpr int GeneralMicTestW = 194;
constexpr int VocabEditorGroupH = 368;
constexpr int VocabLearnedRowOffsetY = 62;
constexpr int VocabLearnedLabelW = 158;
constexpr int VocabLearnedComboW = 420;
constexpr int VocabLearnedDeleteW = 151;
constexpr int VocabLearnedActionGap = 10;
constexpr int GeneralCleanupRowOffsetY = 64;
constexpr int GeneralCleanupLabelW = 130;
constexpr int GeneralCleanupComboOffsetX = 148;
constexpr int GeneralCleanupComboW = 232;
constexpr int GeneralCleanupCheckOffsetX = 400;
constexpr int GeneralCleanupCheckW = 360;
// Third row: local learning loop toggle plus its data reset button.
// The toggle label carries the cloud synchronization note ("Learn from manual corrections (cloud sync)").
// Sized against the rendered width of that string in the 9pt UI font: at 96 DPI the box is 440 * 96/144 = 293 px
// and the BS_AUTOCHECKBOX indicator takes ~20 px, leaving ample slack for the string.
// The text and the control both scale linearly with DPI, so the slack is the same at 96/144/192/288.
constexpr int GeneralLearningRowOffsetY = 102;
constexpr int GeneralLearningCheckW = 440;
// Offset from ContentLeft; keeps a 40 px gap after the widened toggle and ends
// the button at 742, inside the group's ~806 usable right edge.
constexpr int GeneralLearningClearOffsetX = 480;
constexpr int GeneralLearningClearW = 220;
constexpr int GeneralBrowserGroupGap = 10;
constexpr int GeneralBrowserGroupH = 118;
// Rows inside this group are stacked without overlapping: the hint and the status
// line each occupy LabelH (30), and the action row occupies ActionBtnH (36), so
// 20 + 30 = 50 and 50 + 30 = 80, leaving 118 as the group bottom. These stay
// plain integers because the layout validator reads them with a numeric regex,
// and it now asserts each bottom edge explicitly: a box-level overlap here is
// invisible at 150% DPI and only surfaces as clipped descenders at 96 DPI.
constexpr int GeneralBrowserHintOffsetY = 20;
constexpr int GeneralBrowserHintW = 740;
constexpr int GeneralBrowserStatusOffsetY = 50;
constexpr int GeneralBrowserStatusW = 740;
constexpr int GeneralBrowserActionsOffsetY = 80;
constexpr int GeneralBrowserBtnW = 190;
constexpr int GeneralBrowserFolderBtnW = 210;
constexpr int GeneralBrowserGuideBtnW = 140;
constexpr int GeneralBrowserRevokeBtnW = 150;
constexpr int GeneralBrowserButtonGap = 16;
// Language group (bottom of Tab 1): label + combo row, then one hint line.
// Group bottom = 512 + 102 = 614, inside the 616 work-area hard limit.
constexpr int GeneralLanguageGroupGap = 10;
constexpr int GeneralLanguageGroupH = 102;
constexpr int GeneralLanguageRowOffsetY = 20;
constexpr int GeneralLanguageHintOffsetY = 56;
// Tab 5 (Audio & Advanced): VAD group owns the top of the page, the recording
// diagnostics block moves here from Tab 1 and keeps its internal geometry.
constexpr int AdvancedVadGroupH = 260;
constexpr int AdvancedVadEnableOffsetY = 24;
constexpr int AdvancedVadModelOffsetY = 54;
constexpr int AdvancedVadParamsGroupOffsetY = 92;
constexpr int AdvancedVadParamsGroupH = 156;
constexpr int AdvancedVadParamRowOffset1 = 26;
constexpr int AdvancedVadParamRowOffset2 = 70;
constexpr int AdvancedVadParamRowOffset3 = 114;
constexpr int AdvancedDiagnosticsGroupGap = 16;
constexpr int AdvancedDiagnosticsGroupH = 166;
constexpr int AdvancedDiagnosticsModeOffsetY = 24;
constexpr int AdvancedDiagnosticsActionsOffsetY = 70;
constexpr int AdvancedDiagnosticsHintOffsetY = 116;
constexpr int AdvancedDiagnosticsModeLabelW = 128;
constexpr int AdvancedDiagnosticsModeW = 260;
constexpr int AdvancedDiagnosticsOpenButtonW = 230;
constexpr int AdvancedDiagnosticsDeleteButtonW = 250;
constexpr int AdvancedDiagnosticsButtonGap = 12;
constexpr int AdvancedDiagnosticsHintW = 730;
constexpr int InputW = 480;
constexpr int InputWFull = 580;
constexpr int ComboW = 250;
constexpr int PrimaryBackendComboW = 258;
constexpr int FallbackLabelX = 472;
constexpr int FallbackComboX = 548;
constexpr int FallbackComboW = 210;
constexpr int SideBtnW = 92;
constexpr int SideBtnX = 682;
constexpr int SmallBtnW = 88;
constexpr int SmallBtnX = 532;
constexpr int ActionBtnW = 140;
constexpr int FooterBtnW = 84;
constexpr int FooterHeight = 68;
constexpr int FooterMinTop = 632;
constexpr int CloudAsrHintY = 48;
constexpr int CloudAsrHintW = 740;
constexpr int QwenHintH = 24;
constexpr int QwenHint2LineH = 48;
constexpr int QwenHintW = 562;
// Tab 2 compact grid shared by the Qwen and Volcano Engine panels. The rows are
// tighter than RowHeight on purpose: every hint collapsed to a single 24px line
// (QwenHintH), so the panel ends far above the tab work-area limit.
constexpr int QwenKeyY = 124;
constexpr int QwenKeyEditW = 480;
constexpr int QwenShowBtnX = 680;
constexpr int QwenShowBtnW = 70;
constexpr int QwenUrlY = 168;
constexpr int QwenUrlEditW = 562;
constexpr int QwenModelY = 212;
constexpr int QwenModelComboW = 430;
constexpr int QwenLogBtnX = 630;
constexpr int QwenLogBtnW = 120;
constexpr int QwenLanguageY = 256;
constexpr int QwenLanguageComboW = 180;
constexpr int QwenHintsLabelX = 380;
constexpr int QwenHintsLabelW = 42;
constexpr int QwenHintsEditX = 430;
constexpr int QwenHintsEditW = 230;
constexpr int QwenHintsResetX = 672;
constexpr int QwenHintsResetW = 78;
constexpr int QwenLanguageHintY = 288;
constexpr int QwenChunkY = 316;
constexpr int QwenChunkEditW = 70;
constexpr int QwenChunkHintY = 352;
constexpr int QwenInputContextY = 380;
constexpr int QwenInputContextX = 188;
constexpr int QwenInputContextW = 460;
constexpr int QwenInputContextHintY = 410;
// Multi-turn history context: its own labelled row (checkbox + round budget),
// mirroring the input-context row above it. The action row moves down by one
// row + hint so the panel keeps the documented row order.
constexpr int QwenHistoryContextY = 442;
constexpr int QwenHistoryContextX = 188;
constexpr int QwenHistoryContextW = 360;
constexpr int QwenHistoryRoundsLabelX = 566;
constexpr int QwenHistoryRoundsLabelW = 60;
constexpr int QwenHistoryRoundsEditX = 632;
constexpr int QwenHistoryRoundsEditW = 60;
constexpr int QwenHistoryContextHintY = 476;
constexpr int QwenAdvancedButtonY = 512;
constexpr int QwenAdvancedBtnW = 140;
constexpr int QwenAdvancedHintY = 552;
constexpr int QwenTestBtnX = 340;
constexpr int QwenTestBtnW = 160;
// Tab 2 Volcano Engine panel: same compact grid, five rows plus one hint line.
constexpr int VolcKeyY = 124;
constexpr int VolcKeyEditW = 480;
constexpr int VolcModelY = 168;
constexpr int VolcModelComboW = 430;
constexpr int VolcLogBtnX = 630;
constexpr int VolcLogBtnW = 120;
constexpr int VolcModeY = 212;
constexpr int VolcModeComboW = 200;
constexpr int VolcLanguageLabelX = 410;
constexpr int VolcLanguageLabelW = 70;
constexpr int VolcLanguageComboX = 490;
constexpr int VolcLanguageComboW = 300;
constexpr int VolcContextY = 256;
constexpr int VolcReuseVocabW = 460;
constexpr int VolcInputContextY = 300;
constexpr int VolcInputContextX = 188;
constexpr int VolcInputContextW = 560;
constexpr int VolcActionY = 344;
constexpr int VolcAdvancedBtnW = 140;
constexpr int VolcTestBtnX = 340;
constexpr int VolcTestBtnW = 160;
constexpr int VolcHintY = 388;
// Tab 2 MiMo panel controls
constexpr int MimoPresetComboW = 150;
constexpr int MimoUrlEditGap = 10;
constexpr int MimoUrlEditW = 420;
constexpr int QwenAdvancedDialogW = 780;
constexpr int QwenAdvancedDialogH = 900;
// QwenAdvancedDialogH is the outer window height. Reserve room for the
// caption/frame before validating client-area controls.
constexpr int QwenAdvancedDialogNonClientReserveH = 48;
constexpr int QwenAdvancedDialogLeft = 24;
constexpr int QwenAdvancedDialogGroupW = 732;
// Single-line trailing label at the left edge of the two rows above the group
// box ("Vocabulary ID" / "Inline vocabulary").
constexpr int QwenAdvancedDialogTagLabelW = 140;
constexpr int QwenAdvancedDialogInputLeft = 170;
constexpr int QwenAdvancedDialogInputW = 570;
constexpr int QwenAdvancedDialogVocabIdLabelY = 28;
constexpr int QwenAdvancedDialogVocabIdY = 56;
constexpr int QwenAdvancedDialogVocabIdHintY = 92;
constexpr int QwenAdvancedDialogVocabJsonLabelY = 146;
constexpr int QwenAdvancedDialogVocabJsonHintY = 146;
constexpr int QwenAdvancedDialogStreamingGroupY = 210;
constexpr int QwenAdvancedDialogStreamingGroupH = 568;
// Two-column grid inside the group box. Both columns keep the same inner
// padding to the frame (Col1X - Left and Left + GroupW - (Col2X + SpecialW)
// are both QwenAdvancedDialogColPadX) so the grid stays centred and symmetric;
// validate_settings_layout.ps1 asserts this at every supported DPI.
constexpr int QwenAdvancedDialogColPadX = 24;
constexpr int QwenAdvancedDialogCol1X = 48;
constexpr int QwenAdvancedDialogCol2X = 412;
// Hint lines below a row span both columns.
constexpr int QwenAdvancedDialogHintW = 660;
// Per-row control widths. "Dx" is the offset from the row's column origin:
// the label sits at the column origin, the field follows at origin + Dx.
constexpr int QwenAdvancedDialogSemanticW = 260;
constexpr int QwenAdvancedDialogSilenceLabelW = 145;
constexpr int QwenAdvancedDialogSilenceEditDx = 152;
constexpr int QwenAdvancedDialogSilenceEditW = 108;
constexpr int QwenAdvancedDialogMultiW = 220;
constexpr int QwenAdvancedDialogHeartbeatW = 180;
constexpr int QwenAdvancedDialogNoiseEnableW = 240;
constexpr int QwenAdvancedDialogNoiseEditDx = 248;
constexpr int QwenAdvancedDialogNoiseEditW = 84;
constexpr int QwenAdvancedDialogNoiseUnitW = 135;
constexpr int QwenAdvancedDialogContinueW = 330;
constexpr int QwenAdvancedDialogSystemFilterW = 260;
constexpr int QwenAdvancedDialogVadLabelW = 100;
constexpr int QwenAdvancedDialogVadComboDx = 108;
constexpr int QwenAdvancedDialogVadComboW = 180;
constexpr int QwenAdvancedDialogKeepDialectW = 220;
constexpr int QwenAdvancedDialogDisfluencyW = 460;
constexpr int QwenAdvancedDialogStreamingRow1Y = 242;
constexpr int QwenAdvancedDialogStreamingHint1Y = 276;
constexpr int QwenAdvancedDialogStreamingRow2Y = 328;
constexpr int QwenAdvancedDialogStreamingHint2Y = 362;
constexpr int QwenAdvancedDialogNoiseY = 414;
constexpr int QwenAdvancedDialogNoiseHintY = 448;
constexpr int QwenAdvancedDialogContinueY = 484;
constexpr int QwenAdvancedDialogContinueHintY = 512;
// Audio 3.1 generation: near/far-field VAD model (3.1 duplex only) plus dialect
// retention (the whole 3.1 generation). The row stays disabled for 3.0, which
// rejects both fields.
constexpr int QwenAdvancedDialogDialectY = 566;
// Audio 3.1 message generation only: native disfluency removal.
constexpr int QwenAdvancedDialogMessageY = 612;
// The label box is LabelH tall, so this must stay at SpecialY - LabelH or less
// or the label rectangle overlaps the multiline edit box below it.
constexpr int QwenAdvancedDialogSpecialLabelY = 650;
constexpr int QwenAdvancedDialogSpecialY = 680;
constexpr int QwenAdvancedDialogSpecialW = 320;
constexpr int QwenAdvancedDialogSpecialH = 76;
constexpr int QwenAdvancedDialogFooterY = 788;
constexpr int QwenAdvancedDialogOkBtnX = 568;
constexpr int QwenAdvancedDialogCancelBtnX = 668;
constexpr int InputDlgW = 440;
constexpr int InputDlgH = 190;
constexpr int InputDlgEditW = 390;
constexpr int InputDlgBtnY = 68;
constexpr int VolcAdvancedDialogW = 810;
constexpr int VolcAdvancedDialogH = 800;
// VolcAdvancedDialogH is the outer window height. Reserve room for the
// caption/frame before validating client-area controls.
constexpr int VolcAdvancedDialogNonClientReserveH = 48;
constexpr int VolcAdvancedDlgMarginX = 30;
constexpr int VolcAdvancedDlgGroupW = 750;
constexpr int VolcAdvancedDlgLabelX = 48;
constexpr int VolcAdvancedDlgLabelW = 180;
constexpr int VolcAdvancedDlgInputX = 236;
constexpr int VolcAdvancedDlgIdEditW = 300;
constexpr int VolcAdvancedDlgNameLabelX = 544;
constexpr int VolcAdvancedDlgNameLabelW = 44;
constexpr int VolcAdvancedDlgNameEditX = 596;
constexpr int VolcAdvancedDlgNameEditW = 176;
constexpr int VolcAdvancedDlgSwitchCol1X = 48;
constexpr int VolcAdvancedDlgSwitchCol2X = 404;
constexpr int VolcAdvancedDlgSwitchW = 340;
constexpr int VolcAdvancedDlgGroup1Y = 18;
constexpr int VolcAdvancedDlgGroup1H = 124;
constexpr int VolcAdvancedDlgGroup2Y = 154;
constexpr int VolcAdvancedDlgGroup2H = 176;
constexpr int VolcAdvancedDlgGroup3Y = 342;
constexpr int VolcAdvancedDlgGroup3H = 110;
constexpr int VolcAdvancedDlgGroup4Y = 464;
constexpr int VolcAdvancedDlgGroup4H = 202;
constexpr int VolcAdvancedDlgJsonLabelOffsetY = 4;
constexpr int VolcAdvancedDlgJsonLabelW = 280;
constexpr int VolcAdvancedDlgJsonLabelH = 30;
constexpr int VolcAdvancedDlgSnippetBtnX = 320;
constexpr int VolcAdvancedDlgSnippetBtnW = 120;
constexpr int VolcAdvancedDlgResetBtnX = 584;
constexpr int VolcAdvancedDlgResetBtnW = 100;
constexpr int VolcAdvancedDlgJsonEditOffsetY = 36;
constexpr int VolcAdvancedDlgJsonEditH = 160;
constexpr int VolcAdvancedDlgBtnY = 678;
constexpr int PromptDlgW = 760;
constexpr int PromptDlgH = 580;
constexpr int PromptDlgMarginX = 30;
constexpr int PromptDlgPresetLabelW = 70;
constexpr int PromptDlgPresetComboW = 200;
constexpr int PromptDlgPresetDescW = 410;
constexpr int PromptDlgPresetY = 22;
constexpr int PromptDlgEditY = 68;
constexpr int PromptDlgEditW = 700;
constexpr int PromptDlgEditH = 380;
constexpr int PromptDlgBtnY = 468;
constexpr int PromptDlgResetBtnW = 160;
// LLM tab: the vocabulary-injection switch shares Row 0 with the master switch,
// the only row that has free space to its right.
constexpr int LlmVocabularyInjectOffsetX = 340;
constexpr int LlmVocabularyInjectW = 300;
constexpr int QwenFreeShellPathW = 400;
constexpr int QwenFreeShellBrowseGap = 12;
constexpr int QwenFreeOptionCheckW = 200;
constexpr int QwenFreeOptionGap = 12;
constexpr int QwenFreeRewriteCheckW = 280;
constexpr int QwenFreeDebugCheckW = 150;
constexpr COLORREF BgColor = RGB(246, 248, 251);
constexpr COLORREF ControlBgColor = RGB(255, 255, 255);
constexpr COLORREF TextColor = RGB(30, 41, 59);
constexpr COLORREF InputTextColor = RGB(17, 24, 39);
constexpr COLORREF DividerColor = RGB(226, 232, 240);
constexpr COLORREF HintTextColor = RGB(120, 130, 145);
constexpr int RowInputY(int row) { return FirstRowY + row * RowHeight; }
constexpr int RowLabelY(int row) { return FirstRowY + LabelYOffset + row * RowHeight; }
constexpr int GeneralShortcutStartupGroupY = RowInputY(0);
constexpr int GeneralInputGroupY = GeneralShortcutStartupGroupY + GeneralShortcutStartupGroupH + GeneralInputGroupGap;
constexpr int GeneralBrowserGroupY = GeneralInputGroupY + GeneralInputGroupH + GeneralBrowserGroupGap;
constexpr int GeneralLanguageGroupY = GeneralBrowserGroupY + GeneralBrowserGroupH + GeneralLanguageGroupGap;
constexpr int AdvancedVadGroupY = RowInputY(0);
constexpr int AdvancedDiagnosticsGroupY = AdvancedVadGroupY + AdvancedVadGroupH + AdvancedDiagnosticsGroupGap;
// UiStyle constants are designed for 150% DPI (144 dpi).
// Scale = DpiScaleForWindow * 96/144; S() converts design px to physical px.
extern float Scale;
} // namespace UiStyle

constexpr int IDC_MODEL = 2001;
constexpr int IDC_MODEL_DIR = 2002;
constexpr int IDC_BROWSE = 2003;
constexpr int IDC_THREADS = 2004;
constexpr int IDC_VAD = 2005;
constexpr int IDC_PARTIAL = 2006;
constexpr int IDC_POSTPROCESS = 2007;
constexpr int IDC_HOTKEY = 2008;
constexpr int IDC_SAVE = 2009;
constexpr int IDC_CANCEL = 2010;
constexpr int IDC_STATUS = 2011;
constexpr int IDC_SETTINGS_TAB = 2012;
constexpr int IDC_VAD_MODEL = 2013;
constexpr int IDC_START_WITH_WINDOWS = 2014;
constexpr int IDC_LLM_ENABLE = 2015;
constexpr int IDC_LLM_MANAGE_PROMPT = 2016;
constexpr int IDC_LLM_OPEN_LOG = 2017;
constexpr int IDC_LLM_VOCAB_INJECT = 2018;
constexpr int IDC_LLM_ENDPOINT = 2020;
constexpr int IDC_LLM_KEY = 2021;
constexpr int IDC_LLM_MODEL = 2022;
constexpr int IDC_LLM_TEST = 2023;
constexpr int IDC_LLM_SHOW_KEY = 2024;
constexpr int IDC_LLM_DEBUG = 2025;
constexpr int IDC_LLM_PROMPT = 2026;
constexpr int IDC_LLM_PRESET_COMBO = 2027;
constexpr int IDC_LLM_PRESET_DESC = 2028;
constexpr int IDC_LLM_PROMPT_HINT = 2029;
constexpr int IDC_LLM_PROVIDER = 2030;
constexpr int IDC_LLM_EXTRA = 2031;
constexpr int IDC_LLM_PROVIDER_ADD = 2032;
constexpr int IDC_LLM_PROVIDER_DEL = 2033;
constexpr int IDC_LLM_EXTRA_RESET = 2034;
constexpr int IDC_DOWNLOAD_MODELS = 2035;
constexpr int IDC_ASR_BACKEND = 2036;
constexpr int IDC_ASR_FALLBACK_BACKEND = 2110;
constexpr int IDC_BAIDU_API_KEY = 2037;
constexpr int IDC_BAIDU_SECRET_KEY = 2038;
constexpr int IDC_BAIDU_DEV_PID = 2039;
constexpr int IDC_BAIDU_TEST = 2040;
constexpr int IDC_BAIDU_SHOW_KEY = 2041;
constexpr int IDC_VOLC_API_KEY = 2043;
constexpr int IDC_VOLC_RESOURCE = 2044;
constexpr int IDC_VOLC_LANGUAGE = 2045;
constexpr int IDC_VOLC_TEST = 2046;
constexpr int IDC_VOLC_SHOW_KEY = 2047;
constexpr int IDC_BAIDU_SHOW_API_KEY = 2048;
constexpr int IDC_VOLC_MODE = 2049;
constexpr int IDC_VOLC_ENABLE_NONSTREAM = 2050;
constexpr int IDC_VOLC_END_WINDOW_SIZE = 2051;
constexpr int IDC_VOLC_ENABLE_DDC = 2052;
constexpr int IDC_VOLC_EXTRA_PARAMS = 2053;
constexpr int IDC_VOLC_ENABLE_CONTEXT = 2054;
constexpr int IDC_VOLC_CONTEXT_HISTORY = 2055;
constexpr int IDC_VOLC_ENABLE_INPUT_CONTEXT = 2065;
constexpr int IDC_VOLC_ENABLE_MUSIC_FC = 2056;
constexpr int IDC_VOLC_HOTWORDS_ID = 2057;
constexpr int IDC_VOLC_FORCE_TO_SPEECH_TIME = 2058;
constexpr int IDC_VOLC_ENABLE_POI_FC = 2059;
constexpr int IDC_VOLC_HOTWORDS_NAME = 2062;
constexpr int IDC_VOLC_CORRECT_TABLE_ID = 2063;
constexpr int IDC_VOLC_CORRECT_TABLE_NAME = 2064;
constexpr int IDC_VOLC_REUSE_VOCABULARY = 2066;
constexpr int IDC_VOLC_ADVANCED = 2067;
constexpr int IDC_VAD_THRESHOLD = 2070;
constexpr int IDC_VAD_MIN_SILENCE = 2071;
constexpr int IDC_VAD_MIN_SPEECH = 2072;
constexpr int IDC_VAD_PAD_START = 2073;
constexpr int IDC_VAD_SMOOTH_WINDOW = 2074;
constexpr int IDC_QWEN_API_KEY = 2080;
constexpr int IDC_QWEN_SHOW_KEY = 2081;
constexpr int IDC_QWEN_BASE_URL = 2082;
constexpr int IDC_QWEN_MODEL = 2083;
constexpr int IDC_QWEN_LANGUAGE = 2084;
constexpr int IDC_QWEN_TEST = 2085;
constexpr int IDC_QWEN_CHUNK_MS = 2089;
constexpr int IDC_QWEN_MODEL_COMBO = 2096;
constexpr int IDC_QWEN_HTTP_BASE_URL = 2097;
constexpr int IDC_QWEN_AUDIO_STREAMING_BASE_URL = 2098;
constexpr int IDC_QWEN_VOCABULARY_ID = 2099;
constexpr int IDC_QWEN_VOCABULARY = 2120;
constexpr int IDC_QWEN_SEMANTIC_PUNCTUATION = 2121;
constexpr int IDC_QWEN_MAX_SENTENCE_SILENCE = 2122;
constexpr int IDC_QWEN_MULTI_THRESHOLD = 2123;
constexpr int IDC_QWEN_HEARTBEAT = 2124;
constexpr int IDC_QWEN_SPEECH_NOISE_THRESHOLD = 2125;
constexpr int IDC_QWEN_LANGUAGE_HINTS = 2126;
constexpr int IDC_QWEN_SPEECH_NOISE_ENABLE = 2127;
constexpr int IDC_QWEN_OPEN_LOG = 2128;
constexpr int IDC_VOLC_OPEN_LOG = 2129;
constexpr int IDC_QWEN_INPUT_CONTEXT = 2130;
constexpr int IDC_QWEN_LANGUAGE_HINTS_RESET = 2131;
constexpr int IDC_QWEN_ADVANCED = 2132;
constexpr int IDC_QWEN_CONTINUE_CONTEXT = 2133;
constexpr int IDC_QWEN_SPECIAL_REPLACE = 2134;
constexpr int IDC_QWEN_SPECIAL_EMPTY = 2135;
constexpr int IDC_QWEN_SYSTEM_FILTER = 2136;
constexpr int IDC_QWEN_VAD_MODEL = 2137;
constexpr int IDC_QWEN_KEEP_DIALECT = 2138;
constexpr int IDC_QWEN_DISFLUENCY_REMOVAL = 2139;
constexpr int IDC_QWEN_HISTORY_CONTEXT = 2140;
constexpr int IDC_QWEN_HISTORY_ROUNDS = 2141;
constexpr int IDC_UI_LANGUAGE = 2142;
constexpr int IDC_MIMO_API_KEY = 2090;
constexpr int IDC_MIMO_SHOW_KEY = 2091;
constexpr int IDC_MIMO_BASE_URL = 2092;
constexpr int IDC_MIMO_MODEL = 2093;
constexpr int IDC_MIMO_LANGUAGE = 2094;
constexpr int IDC_MIMO_TEST = 2095;
constexpr int IDC_MIMO_BASE_URL_PRESET = 2096;
constexpr int IDC_DOUBAO_IME_STATUS = 2100;
constexpr int IDC_DOUBAO_IME_TEST = 2101;
constexpr int IDC_DOUBAO_IME_RESET = 2102;
// QwenFree (千问 IME 免费后端，A1 纯协议还原)
constexpr int IDC_QWEN_FREE_ENABLE = 2200;
constexpr int IDC_QWEN_FREE_POLISH = 2202;
constexpr int IDC_QWEN_FREE_PUNCT = 2203;
constexpr int IDC_QWEN_FREE_CORRECT = 2204;
constexpr int IDC_QWEN_FREE_REWRITE = 2205;
constexpr int IDC_QWEN_FREE_DEBUG = 2206;
constexpr int IDC_QWEN_FREE_SHELL_PATH = 2207;
constexpr int IDC_QWEN_FREE_BROWSE = 2208;
constexpr int IDC_QWEN_FREE_STATUS = 2209;
constexpr int IDC_QWEN_FREE_UTDID = 2210;
constexpr int IDC_QWEN_FREE_TEST = 2211;
constexpr int IDC_DIAGNOSTIC_AUDIO_MODE = 2212;
constexpr int IDC_DIAGNOSTIC_AUDIO_OPEN_FOLDER = 2213;
constexpr int IDC_DIAGNOSTIC_AUDIO_DELETE = 2214;
constexpr int IDC_DIAGNOSTIC_AUDIO_HINT = 2215;
constexpr int IDC_MAI_API_PROVIDER = 2220;
constexpr int IDC_MAI_OPENROUTER_API_KEY = 2221;
constexpr int IDC_MAI_SHOW_OPENROUTER_KEY = 2222;
constexpr int IDC_MAI_AZURE_ENDPOINT = 2223;
constexpr int IDC_MAI_AZURE_API_KEY = 2224;
constexpr int IDC_MAI_SHOW_AZURE_KEY = 2225;
constexpr int IDC_MAI_LANGUAGE = 2226;
constexpr int IDC_MAI_TEST = 2227;
constexpr int IDC_MAI_HINT = 2228;

// Universal Vocabulary Tab
constexpr int IDC_VOCAB_TAB_EDIT_FILE = 2240;
constexpr int IDC_VOCAB_TAB_RELOAD = 2241;
constexpr int IDC_VOCAB_TAB_FORMAT = 2242;
constexpr int IDC_VOCAB_TAB_TEXT = 2243;
constexpr int IDC_VOCAB_TAB_STATUS = 2244;
constexpr int IDC_VOCAB_TAB_HINT = 2245;
constexpr int IDC_VOCAB_TAB_GROUP = 2246;
constexpr int IDC_VOCAB_TAB_OPEN_FOLDER = 2247;
constexpr int IDC_VOCAB_LEARNED = 2248;
constexpr int IDC_VOCAB_LEARNED_DELETE = 2249;
constexpr int IDC_RESTORE_CLIPBOARD = 2248;
constexpr int IDC_VOICE_PUNCT_MODE = 2249;
constexpr int IDC_VOICE_SPACING = 2250;
constexpr int IDC_LEARNING_ENABLED = 2251;
constexpr int IDC_LEARNING_CLEAR = 2252;
constexpr int IDC_MICROPHONE_TEST = 2263;
constexpr int IDC_DOUBAO_CONTEXT_ENABLED = 2253;
constexpr int IDC_LLM_ORGANIZE = 2254;
constexpr int IDC_BROWSER_OPEN_FOLDER = 2255;
constexpr int IDC_BROWSER_REGISTER_BRIDGE = 2256;
constexpr int IDC_BROWSER_SETUP_GUIDE = 2257;
constexpr int IDC_BROWSER_STATUS = 2258;
constexpr int IDC_BROWSER_REVOKE = 2259;
constexpr int IDC_CAPSLOCK_LONG_PRESS_MS = 2260;
