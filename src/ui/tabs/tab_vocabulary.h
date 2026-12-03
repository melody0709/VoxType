#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "settings_tab_base.h"
#include "learning_store.h"
#include <vector>

namespace ui_tab {

class TabVocabulary : public ISettingsTab {
public:
    void CreateControls(HWND parent) override;
    void DestroyControls() override;
    void Show(bool visible) override;
    void LoadControls(HWND parent, const Config& cfg) override;
    void SaveControls(HWND parent, Config& cfg) override;
    bool HandleCommand(HWND parent, WORD notifyCode, WORD controlId, HWND control) override;

private:
    void AddVocabControl(HWND hwnd) { if (hwnd) m_controls.push_back(hwnd); }
    void UpdateStatusFromText(HWND parent, std::wstring_view text);
    void RefreshLearnedCorrections(HWND parent);

    std::vector<HWND> m_controls;
    std::vector<learning_store::Entry> m_learned;
};

} // namespace ui_tab
