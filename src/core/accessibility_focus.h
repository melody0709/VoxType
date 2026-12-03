#pragma once

#include "browser_target.h"
#include <uiautomation.h>
#include <utility>
#include <wrl/client.h>

namespace accessibility_focus {

// Resolve only the captured HWND. Global focus and screen-point queries can
// activate Chrome accessibility if the user switches apps while a worker runs.
inline HRESULT ElementFromWindow(IUIAutomation* automation, HWND anchor,
                                  IUIAutomationElement** element) {
    if (!element) return E_POINTER;
    *element = nullptr;
    if (!automation || !IsWindow(anchor) || browser_target::IdentifyTopLevel(anchor).IsBrowser()) {
        return E_ACCESSDENIED;
    }
    return automation->ElementFromHandle(anchor, element);
}

namespace detail {

template <typename Element>
HRESULT FindFocusInTree(Element* root, IUIAutomationCondition* condition, Element** focused) {
    // A native host and its virtual editable descendant can both report focus.
    const HRESULT hr = root->FindFirst(TreeScope_Descendants, condition, focused);
    if (FAILED(hr) || *focused) return hr;

    BOOL hasFocus = FALSE;
    if (root->get_CurrentHasKeyboardFocus(&hasFocus) == S_OK && hasFocus) {
        root->AddRef();
        *focused = root;
    }
    return hr;
}

} // namespace detail

inline HRESULT FocusedElementWithinWindow(IUIAutomation* automation, HWND anchor,
                                          IUIAutomationElement** focused) {
    if (!focused) return E_POINTER;
    *focused = nullptr;
    Microsoft::WRL::ComPtr<IUIAutomationElement> root;
    const HRESULT hr = ElementFromWindow(automation, anchor, root.GetAddressOf());
    if (FAILED(hr) || !root) return FAILED(hr) ? hr : E_FAIL;

    VARIANT value{};
    value.vt = VT_BOOL;
    value.boolVal = VARIANT_TRUE;
    Microsoft::WRL::ComPtr<IUIAutomationCondition> condition;
    const HRESULT created = automation->CreatePropertyCondition(
        UIA_HasKeyboardFocusPropertyId, value, condition.GetAddressOf());
    if (FAILED(created) || !condition) return FAILED(created) ? created : E_FAIL;

    Microsoft::WRL::ComPtr<IUIAutomationElement> candidate;
    const HRESULT found = detail::FindFocusInTree(root.Get(), condition.Get(), candidate.GetAddressOf());
    if (FAILED(found) || !candidate) return found;
    DWORD owner = 0;
    GetWindowThreadProcessId(anchor, &owner);
    int candidateOwner = 0;
    if (!owner || candidate->get_CurrentProcessId(&candidateOwner) != S_OK ||
        candidateOwner <= 0 || static_cast<DWORD>(candidateOwner) != owner) {
        return E_ACCESSDENIED;
    }
    *focused = candidate.Detach();
    return found;
}

// Virtual editors may omit NativeWindowHandle. Resolve their first real
// window through same-process control ancestors, without reading ancestor text.
inline HWND BackingWindow(IUIAutomation* automation, IUIAutomationElement* element, HWND anchor) {
    DWORD owner = 0;
    if (!GetWindowThreadProcessId(anchor, &owner) || !owner) return nullptr;
    Microsoft::WRL::ComPtr<IUIAutomationElement> current = element;
    Microsoft::WRL::ComPtr<IUIAutomationTreeWalker> walker;
    for (int depth = 0; current && depth <= 32; ++depth) {
        int candidateOwner = 0;
        if (current->get_CurrentProcessId(&candidateOwner) != S_OK || candidateOwner <= 0 ||
            static_cast<DWORD>(candidateOwner) != owner) return nullptr;
        UIA_HWND nativeWindow = nullptr;
        if (current->get_CurrentNativeWindowHandle(&nativeWindow) != S_OK) return nullptr;
        if (nativeWindow) return static_cast<HWND>(nativeWindow);
        if (!walker && (FAILED(automation->get_ControlViewWalker(walker.GetAddressOf())) || !walker)) {
            return nullptr;
        }
        Microsoft::WRL::ComPtr<IUIAutomationElement> parent;
        if (FAILED(walker->GetParentElement(current.Get(), parent.GetAddressOf()))) return nullptr;
        current = std::move(parent);
    }
    return nullptr;
}

inline bool IsVirtualEditor(IUIAutomationElement* element, CONTROLTYPEID type) {
    UIA_HWND nativeWindow = nullptr;
    return (type == UIA_EditControlTypeId || type == UIA_DocumentControlTypeId) &&
        (element->get_CurrentNativeWindowHandle(&nativeWindow) != S_OK || !nativeWindow);
}

inline bool IsReadOnlyVirtualDocument(IUIAutomationElement* element, CONTROLTYPEID type) {
    if (type != UIA_DocumentControlTypeId || !IsVirtualEditor(element, type)) return false;
    Microsoft::WRL::ComPtr<IUIAutomationValuePattern> value;
    BOOL readOnly = FALSE;
    return SUCCEEDED(element->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(value.GetAddressOf()))) &&
        value && value->get_CurrentIsReadOnly(&readOnly) == S_OK && readOnly;
}

} // namespace accessibility_focus
