#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "tab_vocabulary.h"
#include "settings_controls.h"
#include "settings.h"
#include "ui_types.h"
#include "ui_strings.h"
#include "ui_theme.h"
#include "vocabulary_manager.h"
#include "injection_ledger.h"
#include "path_service.h"
#include "utils.h"

#include <windowsx.h>
#include <shellapi.h>
#include <vector>

namespace ui_tab {

void TabVocabulary::UpdateStatusFromText(HWND parent, std::wstring_view text) {
    HWND statusLabel = GetDlgItem(parent, IDC_VOCAB_TAB_STATUS);
    if (!statusLabel) return;
    const auto& uiText = ui_strings::UiText();

    const std::wstring trimmed(text);
    if (trimmed.empty()) {
        SetWindowTextW(statusLabel, uiText.vocabStatusEmpty);
        return;
    }

    auto parsed = vocabulary_manager::ParseVocabularyText(trimmed);
    if (parsed) {
        const size_t count = parsed->size();
        size_t superCount = 0;
        for (const auto& entry : *parsed) {
            if (vocabulary_manager::IsSuperHotword(entry.weight)) superCount++;
        }
        std::wstring status = ui_strings::Format(
            uiText.vocabStatusCounts,
            count, superCount, vocabulary_manager::kQwenMaxSuperHotwords);
        SetWindowTextW(statusLabel, status.c_str());
    } else {
        std::wstring status = ui_strings::Format(uiText.vocabStatusSyntaxError, parsed.error());
        SetWindowTextW(statusLabel, status.c_str());
    }
}

void TabVocabulary::CreateControls(HWND parent) {
    m_controls.clear();
    const auto& text = ui_strings::UiText();

    const int topY = S(UiStyle::RowInputY(0));
    HWND btnEdit = CreateButton(parent, IDC_VOCAB_TAB_EDIT_FILE, S(30), topY, S(200), S(UiStyle::ActionBtnH), text.vocabEditInEditorBtn);
    AddVocabControl(btnEdit);

    HWND btnReload = CreateButton(parent, IDC_VOCAB_TAB_RELOAD, S(240), topY, S(150), S(UiStyle::ActionBtnH), text.vocabReloadBtn);
    AddVocabControl(btnReload);

    HWND btnFormat = CreateButton(parent, IDC_VOCAB_TAB_FORMAT, S(400), topY, S(120), S(UiStyle::ActionBtnH), text.vocabFormatJsonBtn);
    AddVocabControl(btnFormat);

    HWND btnOpenFolder = CreateButton(parent, IDC_VOCAB_TAB_OPEN_FOLDER, S(530), topY, S(140), S(UiStyle::ActionBtnH), text.vocabOpenFolderBtn);
    AddVocabControl(btnOpenFolder);

    const int groupBoxY = topY + S(UiStyle::ActionBtnH) + S(10);
    const int groupH = S(UiStyle::VocabEditorGroupH);
    HWND vocabGroup = CreateWindowW(L"BUTTON", text.vocabGroupTitle, WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                                    S(30), groupBoxY, S(788), groupH, parent,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_VOCAB_TAB_GROUP)),
                                    GetParentInstance(parent), nullptr);
    ApplyUiFont(vocabGroup);
    AddVocabControl(vocabGroup);

    const int editY = groupBoxY + S(26);
    const int editW = S(764);
    const int editH = groupH - S(38);
    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", nullptr,
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN,
                                S(42), editY, editW, editH, parent,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_VOCAB_TAB_TEXT)),
                                GetParentInstance(parent), nullptr);
    SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(ui_theme::MonospaceFontForDpi(GetDpiForWindow(parent))), TRUE);
    AddVocabControl(edit);

    const int footerY = groupBoxY + groupH + S(8);
    HWND statusLabel = CreateWindowW(L"STATIC", text.vocabStatusReady, WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                     S(30), footerY, S(788), S(24), parent,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_VOCAB_TAB_STATUS)),
                                     GetParentInstance(parent), nullptr);
    ApplyUiFont(statusLabel);
    AddVocabControl(statusLabel);

    HWND hintLabel = CreateHint(parent, S(30), footerY + S(24), S(788), S(UiStyle::LabelH),
                                text.vocabFormatHint);
    AddVocabControl(hintLabel);

    const int learnedY = footerY + S(UiStyle::VocabLearnedRowOffsetY);
    const int comboX = UiStyle::ContentLeft + UiStyle::VocabLearnedLabelW;
    AddVocabControl(CreateLabel(parent, S(UiStyle::ContentLeft), learnedY,
        S(UiStyle::VocabLearnedLabelW), S(UiStyle::LabelH), text.vocabLearnedLabel));
    AddVocabControl(CreateCombo(parent, IDC_VOCAB_LEARNED, S(comboX), learnedY,
        S(UiStyle::VocabLearnedComboW), S(UiStyle::ComboH)));
    AddVocabControl(CreateButton(parent, IDC_VOCAB_LEARNED_DELETE,
        S(comboX + UiStyle::VocabLearnedComboW + UiStyle::VocabLearnedActionGap), learnedY,
        S(UiStyle::VocabLearnedDeleteW), S(UiStyle::ActionBtnH), text.vocabLearnedRemove));
}

void TabVocabulary::DestroyControls() {
    for (HWND c : m_controls) {
        if (c && IsWindow(c)) DestroyWindow(c);
    }
    m_controls.clear();
    m_learned.clear();
}

void TabVocabulary::Show(bool visible) {
    for (HWND c : m_controls) {
        ShowWindow(c, visible ? SW_SHOW : SW_HIDE);
    }
    if (visible && !m_controls.empty()) RefreshLearnedCorrections(GetParent(m_controls.front()));
}

void TabVocabulary::RefreshLearnedCorrections(HWND parent) {
    HWND combo = GetDlgItem(parent, IDC_VOCAB_LEARNED);
    if (!combo) return;
    m_learned = learning_store::Load();
    ComboBox_ResetContent(combo);
    const auto& text = ui_strings::UiText();
    if (m_learned.empty()) ComboBox_AddString(combo, text.vocabLearnedEmpty);
    for (const auto& entry : m_learned) {
        const auto label = entry.hits >= learning_store::kRequiredObservations
            ? ui_strings::Format(text.vocabLearnedActive, entry.original, entry.corrected)
            : ui_strings::Format(text.vocabLearnedCandidate, entry.original, entry.corrected,
                                 entry.hits, learning_store::kRequiredObservations);
        ComboBox_AddString(combo, label.c_str());
    }
    ComboBox_SetCurSel(combo, 0);
    EnableWindow(GetDlgItem(parent, IDC_VOCAB_LEARNED_DELETE), !m_learned.empty());
}

void TabVocabulary::LoadControls(HWND parent, const Config& cfg) {
    vocabulary_manager::EnsureVocabularyFileTemplate();

    auto fileContent = vocabulary_manager::ReadVocabularyFile();
    std::wstring textToDisplay;
    if (fileContent && !fileContent->empty()) {
        textToDisplay = *fileContent;
    } else if (!cfg.qwenVocabulary.empty()) {
        textToDisplay = cfg.qwenVocabulary;
    }

    HWND edit = GetDlgItem(parent, IDC_VOCAB_TAB_TEXT);
    if (edit) {
        SetWindowTextW(edit, textToDisplay.c_str());
    }
    UpdateStatusFromText(parent, textToDisplay);
}

void TabVocabulary::SaveControls(HWND parent, Config& cfg) {
    HWND edit = GetDlgItem(parent, IDC_VOCAB_TAB_TEXT);
    if (!edit) return;

    const int len = GetWindowTextLengthW(edit);
    std::wstring text;
    if (len > 0) {
        std::vector<wchar_t> buf(len + 1);
        GetWindowTextW(edit, buf.data(), len + 1);
        text = buf.data();
    }

    cfg.qwenVocabulary = text;

    if (text.empty()) {
        (void)vocabulary_manager::WriteVocabularyFile(L"{}\r\n");
    } else {
        auto parsed = vocabulary_manager::ParseVocabularyText(text);
        if (parsed) {
            std::string formatted = vocabulary_manager::FormatVocabularyJson(*parsed, true);
            (void)vocabulary_manager::WriteVocabularyFile(Utf8ToWide(formatted));
        } else {
            (void)vocabulary_manager::WriteVocabularyFile(text);
        }
    }
}

bool TabVocabulary::HandleCommand(HWND parent, WORD notifyCode, WORD controlId, HWND control) {
    switch (controlId) {
    case IDC_VOCAB_LEARNED:
        if (notifyCode == CBN_DROPDOWN) RefreshLearnedCorrections(parent);
        return true;
    case IDC_VOCAB_LEARNED_DELETE: {
        const int selected = ComboBox_GetCurSel(GetDlgItem(parent, IDC_VOCAB_LEARNED));
        if (selected < 0 || static_cast<size_t>(selected) >= m_learned.size()) return true;
        const auto& entry = m_learned[static_cast<size_t>(selected)];
        const bool removed = learning_store::Remove(entry.original, entry.corrected);
        if (removed) injection_ledger::Invalidate();
        RefreshLearnedCorrections(parent);
        const auto& text = ui_strings::UiText();
        SetStatus(parent, removed ? text.vocabLearnedRemoved : text.vocabLearnedRemoveFailed);
        return true;
    }
    case IDC_VOCAB_TAB_EDIT_FILE: {
        vocabulary_manager::EnsureVocabularyFileTemplate();
        const std::wstring vocabPath = vocabulary_manager::GetVocabularyFilePath();
        const HINSTANCE res = ShellExecuteW(parent, L"open", vocabPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) <= 32) {
            const std::wstring quotedPath = L"\"" + vocabPath + L"\"";
            ShellExecuteW(parent, L"open", L"notepad.exe", quotedPath.c_str(), nullptr, SW_SHOWNORMAL);
        }
        SetStatus(parent, ui_strings::UiText().vocabOpenedInEditorStatus);
        return true;
    }
    case IDC_VOCAB_TAB_OPEN_FOLDER: {
        vocabulary_manager::EnsureVocabularyFileTemplate();
        const std::wstring vocabPath = vocabulary_manager::GetVocabularyFilePath();
        const size_t slash = vocabPath.find_last_of(L"\\/");
        const std::wstring vocabDir = (slash != std::wstring::npos) ? vocabPath.substr(0, slash) : PathService::AppDataDir();
        HINSTANCE res = ShellExecuteW(parent, L"open", vocabDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) <= 32) {
            res = ShellExecuteW(parent, L"open", L"explorer.exe", vocabDir.c_str(), nullptr, SW_SHOWNORMAL);
        }
        if (reinterpret_cast<INT_PTR>(res) <= 32) {
            SetStatus(parent, ui_strings::UiText().vocabOpenFolderFailedStatus);
        } else {
            SetStatus(parent, ui_strings::UiText().vocabFolderOpenedStatus);
        }
        return true;
    }
    case IDC_VOCAB_TAB_RELOAD: {
        auto res = vocabulary_manager::ReadVocabularyFile();
        if (res) {
            HWND edit = GetDlgItem(parent, IDC_VOCAB_TAB_TEXT);
            if (edit) {
                SetWindowTextW(edit, res->c_str());
            }
            UpdateStatusFromText(parent, *res);
            SetStatus(parent, ui_strings::UiText().vocabReloadedStatus);
        } else {
            std::wstring err = ui_strings::UiText().vocabReadFailedPrefix + res.error();
            MessageBoxW(parent, err.c_str(), ui_strings::UiText().vocabReloadFailedTitle, MB_ICONERROR | MB_OK);
        }
        return true;
    }
    case IDC_VOCAB_TAB_FORMAT: {
        HWND edit = GetDlgItem(parent, IDC_VOCAB_TAB_TEXT);
        if (!edit) return true;

        const int len = GetWindowTextLengthW(edit);
        if (len <= 0) return true;

        std::vector<wchar_t> buf(len + 1);
        GetWindowTextW(edit, buf.data(), len + 1);

        auto parsed = vocabulary_manager::ParseVocabularyText(buf.data());
        if (parsed) {
            std::string formatted = vocabulary_manager::FormatVocabularyJson(*parsed, true);
            std::wstring wideFormatted = Utf8ToWide(formatted);
            SetWindowTextW(edit, wideFormatted.c_str());
            UpdateStatusFromText(parent, wideFormatted);
            SetStatus(parent, ui_strings::UiText().vocabFormattedStatus);
        } else {
            std::wstring err = ui_strings::UiText().vocabFormatInvalidPrefix + parsed.error();
            MessageBoxW(parent, err.c_str(), ui_strings::UiText().vocabFormatErrorTitle, MB_ICONWARNING | MB_OK);
        }
        return true;
    }
    case IDC_VOCAB_TAB_TEXT: {
        if (notifyCode == EN_CHANGE) {
            HWND edit = GetDlgItem(parent, IDC_VOCAB_TAB_TEXT);
            if (edit) {
                const int len = GetWindowTextLengthW(edit);
                std::wstring text;
                if (len > 0) {
                    std::vector<wchar_t> buf(len + 1);
                    GetWindowTextW(edit, buf.data(), len + 1);
                    text = buf.data();
                }
                UpdateStatusFromText(parent, text);
            }
            return true;
        }
        break;
    }
    }
    return false;
}

} // namespace ui_tab
