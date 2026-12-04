#include "applicationmenu.h"

#ifdef Q_OS_WIN
#include <QScopeGuard>
#include <qt_windows.h>
#include <oleacc.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <string>

#pragma comment(lib, "oleacc.lib")

namespace {
using ApplicationMenu::Item;
using Microsoft::WRL::ComPtr;

struct AutomationThread {
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~AutomationThread() { if (SUCCEEDED(initialized)) CoUninitialize(); }
};

bool belongsToProcess(HWND window, quint32 process) {
    DWORD actual = 0;
    return window && process && GetWindowThreadProcessId(window, &actual) && actual == process;
}

QString takeString(BSTR value) {
    const auto release = qScopeGuard([value] { SysFreeString(value); });
    return value ? QString::fromWCharArray(value, SysStringLen(value)).trimmed() : QString{};
}

Item nativeItem(HMENU menu, int position) {
    MENUITEMINFOW info{sizeof(info)};
    info.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_STRING;
    if (!GetMenuItemInfoW(menu, position, TRUE, &info) || (info.fType & MFT_SEPARATOR) || !info.cch)
        return {};
    std::wstring label(info.cch + 1, L'\0');
    info.dwTypeData = label.data();
    info.cch = UINT(label.size());
    if (!GetMenuItemInfoW(menu, position, TRUE, &info))
        return {};
    const QString title = QString::fromWCharArray(label.c_str()).section(QLatin1Char('\t'), 0, 0);
    QString visible;
    for (qsizetype i = 0; i < title.size(); ++i) {
        if (title.at(i) == QLatin1Char('&'))
            ++i;
        if (i < title.size())
            visible += title.at(i);
    }
    return {visible.trimmed(), !(info.fState & MFS_DISABLED), position, {}};
}

template<class Pattern>
ComPtr<Pattern> pattern(IUIAutomationElement *element, PATTERNID id) {
    ComPtr<Pattern> result;
    element->GetCurrentPatternAs(id, IID_PPV_ARGS(result.GetAddressOf()));
    return result;
}

QList<int> runtimeId(IUIAutomationElement *element) {
    SAFEARRAY *id = nullptr;
    if (FAILED(element->GetRuntimeId(&id)) || !id)
        return {};
    const auto destroy = qScopeGuard([id] { SafeArrayDestroy(id); });
    int *values = nullptr;
    if (FAILED(SafeArrayAccessData(id, reinterpret_cast<void **>(&values))))
        return {};
    const auto unlock = qScopeGuard([id] { SafeArrayUnaccessData(id); });
    return values ? QList<int>(values, values + id->rgsabound[0].cElements) : QList<int>{};
}

bool activateControl(IUIAutomationElement *element, bool activate) {
    if (auto expand = pattern<IUIAutomationExpandCollapsePattern>(element, UIA_ExpandCollapsePatternId)) {
        ExpandCollapseState state = ExpandCollapseState_LeafNode;
        if (SUCCEEDED(expand->get_CurrentExpandCollapseState(&state)) && state != ExpandCollapseState_LeafNode)
            return !activate || SUCCEEDED(state == ExpandCollapseState_Expanded
                ? expand->Collapse() : expand->Expand());
    }
    if (auto invoke = pattern<IUIAutomationInvokePattern>(element, UIA_InvokePatternId))
        return !activate || SUCCEEDED(invoke->Invoke());
    if (auto toggle = pattern<IUIAutomationTogglePattern>(element, UIA_TogglePatternId))
        return !activate || SUCCEEDED(toggle->Toggle());
    if (auto legacy = pattern<IUIAutomationLegacyIAccessiblePattern>(element, UIA_LegacyIAccessiblePatternId)) {
        BSTR action = nullptr;
        legacy->get_CurrentDefaultAction(&action);
        if (!takeString(action).isEmpty())
            return !activate || SUCCEEDED(legacy->DoDefaultAction());
    }
    return false;
}

ComPtr<IUIAutomationCondition> controlType(IUIAutomation *automation, CONTROLTYPEID type) {
    VARIANT value{};
    value.vt = VT_I4;
    value.lVal = type;
    ComPtr<IUIAutomationCondition> condition;
    automation->CreatePropertyCondition(UIA_ControlTypePropertyId, value, &condition);
    return condition;
}

// Query only menu/title bars near the top of the window and their direct controls.
QList<Item> automationItems(HWND window, quint32 process, bool nativeMenu, const Item *target = nullptr) {
    ComPtr<IUIAutomation2> automation;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(automation.GetAddressOf()))))
        return {};
    automation->put_ConnectionTimeout(500);
    automation->put_TransactionTimeout(500);
    ComPtr<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(window, &root)) || !root)
        return {};
    RECT bounds{};
    if (!GetWindowRect(window, &bounds))
        return {};
    const int headerBottom = bounds.top + MulDiv(112, GetDpiForWindow(window), 96);
    POINT clientOrigin{};
    const bool hasNativeCaption = (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) == WS_CAPTION &&
                                  ClientToScreen(window, &clientOrigin);
    auto titleBar = controlType(automation.Get(), UIA_TitleBarControlTypeId);
    auto menuBar = controlType(automation.Get(), UIA_MenuBarControlTypeId);
    ComPtr<IUIAutomationCondition> bars = titleBar;
    if (!titleBar || !menuBar || (!nativeMenu &&
        FAILED(automation->CreateOrCondition(titleBar.Get(), menuBar.Get(), &bars))))
        return {};
    ComPtr<IUIAutomationCondition> all;
    ComPtr<IUIAutomationElementArray> containers;
    if (FAILED(automation->CreateTrueCondition(&all)) ||
        FAILED(root->FindAll(TreeScope_Descendants, bars.Get(), &containers)) || !containers)
        return {};

    QList<Item> items;
    int count = 0;
    containers->get_Length(&count);
    for (int i = 0; i < count && i < 16; ++i) {
        ComPtr<IUIAutomationElement> bar;
        if (FAILED(containers->GetElement(i, &bar)) || !bar)
            continue;
        RECT rect{};
        BOOL offscreen = TRUE;
        CONTROLTYPEID type = 0;
        if (FAILED(bar->get_CurrentIsOffscreen(&offscreen)) || offscreen ||
            FAILED(bar->get_CurrentBoundingRectangle(&rect)) || rect.top >= headerBottom ||
            rect.bottom <= bounds.top || FAILED(bar->get_CurrentControlType(&type)))
            continue;
        // GetMenu covers traditional menus in the non-client area. Leave the
        // system caption and its window management controls in the app itself.
        BSTR automationId = nullptr;
        bar->get_CurrentAutomationId(&automationId);
        if (takeString(automationId) == "SystemMenuBar" ||
            (hasNativeCaption && rect.bottom <= clientOrigin.y))
            continue;
        ComPtr<IUIAutomationElementArray> children;
        if (FAILED(bar->FindAll(TreeScope_Children, all.Get(), &children)) || !children)
            continue;
        int length = 0;
        children->get_Length(&length);
        for (int j = 0; j < length && j < 32; ++j) {
            ComPtr<IUIAutomationElement> child;
            if (FAILED(children->GetElement(j, &child)) || !child)
                continue;
            CONTROLTYPEID childType = 0;
            int childProcess = 0;
            if (FAILED(child->get_CurrentProcessId(&childProcess)) || quint32(childProcess) != process ||
                FAILED(child->get_CurrentIsOffscreen(&offscreen)) || offscreen ||
                FAILED(child->get_CurrentControlType(&childType)) ||
                (childType != UIA_MenuItemControlTypeId && childType != UIA_ButtonControlTypeId &&
                 childType != UIA_SplitButtonControlTypeId && childType != UIA_MenuControlTypeId))
                continue;
            if (type == UIA_TitleBarControlTypeId) {
                BSTR automationId = nullptr;
                child->get_CurrentAutomationId(&automationId);
                const auto id = takeString(automationId);
                if (id == "Close" || id == "Maximize" || id == "Minimize" || id == "Restore" || id == "SystemMenu")
                    continue;
            }
            Item item;
            item.runtimeId = runtimeId(child.Get());
            if (item.runtimeId.isEmpty() || (target && item.runtimeId != target->runtimeId))
                continue;
            BSTR name = nullptr;
            child->get_CurrentName(&name);
            item.title = takeString(name);
            BOOL enabled = FALSE;
            child->get_CurrentIsEnabled(&enabled);
            item.enabled = enabled;
            if (target) {
                // Focus and the element's identity can both change while the provider is queried.
                if (enabled && item.title == target->title &&
                    ApplicationMenu::hasForeground(reinterpret_cast<quintptr>(window), process))
                    activateControl(child.Get(), true);
                return {};
            }
            if (!item.title.isEmpty() && activateControl(child.Get(), false) && !items.contains(item))
                items.append(std::move(item));
        }
    }
    return items;
}
}

bool ApplicationMenu::hasForeground(quintptr id, quint32 process) {
    const auto window = reinterpret_cast<HWND>(id);
    return GetForegroundWindow() == window && belongsToProcess(window, process);
}

QList<ApplicationMenu::Item> ApplicationMenu::readNative(quintptr id, quint32 process) {
    const auto window = reinterpret_cast<HWND>(id);
    if (!belongsToProcess(window, process))
        return {};
    QList<Item> items;
    const HMENU menu = GetMenu(window);
    const int count = GetMenuItemCount(menu);
    for (int i = 0; i < count; ++i) {
        const auto item = nativeItem(menu, i);
        if (!item.title.isEmpty())
            items.append(item);
    }
    return items;
}

QList<ApplicationMenu::Item> ApplicationMenu::read(quintptr id, quint32 process) {
    const auto window = reinterpret_cast<HWND>(id);
    if (!belongsToProcess(window, process))
        return {};
    auto items = readNative(id, process);
    const AutomationThread thread;
    if (SUCCEEDED(thread.initialized))
        items.append(automationItems(window, process, GetMenuItemCount(GetMenu(window)) > 0));
    return items;
}

void ApplicationMenu::trigger(quintptr id, quint32 process, const Item &item) {
    if (!item.enabled || !hasForeground(id, process))
        return;
    const AutomationThread thread;
    if (FAILED(thread.initialized))
        return;
    const auto window = reinterpret_cast<HWND>(id);
    const HMENU menu = GetMenu(window);
    if (item.nativePosition < 0) {
        automationItems(window, process, GetMenuItemCount(menu) > 0, &item);
        return;
    }
    if (!(nativeItem(menu, item.nativePosition) == item))
        return;
    ComPtr<IAccessible> accessible;
    if (FAILED(AccessibleObjectFromWindow(window, OBJID_MENU, IID_PPV_ARGS(accessible.GetAddressOf()))) ||
        !hasForeground(id, process))
        return;
    VARIANT child{};
    child.vt = VT_I4;
    child.lVal = item.nativePosition + 1;
    ComPtr<IDispatch> dispatch;
    ComPtr<IAccessible> entry;
    if (SUCCEEDED(accessible->get_accChild(child, &dispatch)) && dispatch && SUCCEEDED(dispatch.As(&entry))) {
        child.lVal = CHILDID_SELF;
        if (hasForeground(id, process))
            entry->accDoDefaultAction(child);
    } else if (hasForeground(id, process)) {
        accessible->accDoDefaultAction(child);
    }
}

#else
bool ApplicationMenu::hasForeground(quintptr, quint32) { return false; }
QList<ApplicationMenu::Item> ApplicationMenu::readNative(quintptr, quint32) { return {}; }
QList<ApplicationMenu::Item> ApplicationMenu::read(quintptr, quint32) { return {}; }
void ApplicationMenu::trigger(quintptr, quint32, const Item &) {}
#endif