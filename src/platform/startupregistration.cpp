#include "startupregistration.h"
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStringList>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <taskschd.h>
#include <sddl.h>
#include <wrl/client.h>
#include <vector>
#pragma comment(lib, "taskschd.lib")
#pragma comment(lib, "advapi32.lib")
namespace {
using Microsoft::WRL::ComPtr;
struct String {
    BSTR value;
    explicit String(const QString &text) : value(SysAllocString(reinterpret_cast<const OLECHAR *>(text.utf16()))) {}
    ~String() { SysFreeString(value); }
    operator BSTR() const { return value; }
};
QString userSid() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    DWORD bytes = 0; GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
    std::vector<BYTE> data(bytes);
    const bool found = GetTokenInformation(token, TokenUser, data.data(), bytes, &bytes);
    CloseHandle(token);
    LPWSTR text = nullptr;
    if (!found || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(data.data())->User.Sid, &text)) return {};
    const QString result = QString::fromWCharArray(text); LocalFree(text); return result;
}
struct Scheduler {
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ComPtr<ITaskService> service;
    ComPtr<ITaskFolder> folder;
    QString sid = userSid();
    QString name = QStringLiteral("macdowsOS Desktop - ") + sid;
    HRESULT status = E_FAIL;
    Scheduler() {
        if (sid.isEmpty()) return;
        status = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service));
        VARIANT empty{};
        if (SUCCEEDED(status)) status = service->Connect(empty, empty, empty, empty);
        if (SUCCEEDED(status)) status = service->GetFolder(String(QStringLiteral("\\")), &folder);
    }
    ~Scheduler() { folder.Reset(); service.Reset(); if (SUCCEEDED(apartment)) CoUninitialize(); }
};
QSettings legacy() {
    return QSettings(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"), QSettings::NativeFormat);
}
const QStringList names{QStringLiteral("macdowsOS Desktop"), QStringLiteral("macdowsOS Widget"), QStringLiteral("macdowsOSBattery")};
}
#endif
bool StartupRegistration::enabled() {
#ifdef Q_OS_WIN
    Scheduler scheduler;
    ComPtr<IRegisteredTask> task;
    VARIANT_BOOL enabled = VARIANT_FALSE;
    if (SUCCEEDED(scheduler.status) && SUCCEEDED(scheduler.folder->GetTask(String(scheduler.name), &task))
        && SUCCEEDED(task->get_Enabled(&enabled)) && enabled) return true;
    auto keys = legacy();
    for (const auto &name : names) if (keys.contains(name)) return true;
#endif
    return false;
}
bool StartupRegistration::configure(bool enabled, const QString &executable, QString *error) {
#ifdef Q_OS_WIN
    Scheduler scheduler;
    HRESULT status = scheduler.status;
    const QString path = QDir::toNativeSeparators(QFileInfo(executable).absoluteFilePath());
    if (SUCCEEDED(status) && enabled) {
        ComPtr<ITaskDefinition> task;
        ComPtr<IPrincipal> principal;
        ComPtr<ITaskSettings> settings;
        ComPtr<ITriggerCollection> triggers;
        ComPtr<ITrigger> trigger;
        ComPtr<ILogonTrigger> logon;
        ComPtr<IActionCollection> actions;
        ComPtr<IAction> action;
        ComPtr<IExecAction> execute;
        ComPtr<IRegisteredTask> registered;
        status = scheduler.service->NewTask(0, &task);
        if (SUCCEEDED(status)) status = task->get_Principal(&principal);
        if (SUCCEEDED(status)) status = principal->put_UserId(String(scheduler.sid));
        if (SUCCEEDED(status)) status = principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
        if (SUCCEEDED(status)) status = principal->put_RunLevel(TASK_RUNLEVEL_HIGHEST);
        if (SUCCEEDED(status)) status = task->get_Settings(&settings);
        if (SUCCEEDED(status)) status = settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE);
        if (SUCCEEDED(status)) status = settings->put_StopIfGoingOnBatteries(VARIANT_FALSE);
        if (SUCCEEDED(status)) status = settings->put_ExecutionTimeLimit(String(QStringLiteral("PT0S")));
        if (SUCCEEDED(status)) status = settings->put_StartWhenAvailable(VARIANT_TRUE);
        if (SUCCEEDED(status)) status = settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        if (SUCCEEDED(status)) status = task->get_Triggers(&triggers);
        if (SUCCEEDED(status)) status = triggers->Create(TASK_TRIGGER_LOGON, &trigger);
        if (SUCCEEDED(status)) status = trigger.As(&logon);
        if (SUCCEEDED(status)) status = logon->put_UserId(String(scheduler.sid));
        if (SUCCEEDED(status)) status = task->get_Actions(&actions);
        if (SUCCEEDED(status)) status = actions->Create(TASK_ACTION_EXEC, &action);
        if (SUCCEEDED(status)) status = action.As(&execute);
        if (SUCCEEDED(status)) status = execute->put_Path(String(path));
        if (SUCCEEDED(status)) status = execute->put_WorkingDirectory(String(QDir::toNativeSeparators(QFileInfo(path).absolutePath())));
        VARIANT user{}, empty{}; String sid(scheduler.sid);
        user.vt = VT_BSTR; user.bstrVal = sid.value;
        if (SUCCEEDED(status)) status = scheduler.folder->RegisterTaskDefinition(String(scheduler.name), task.Get(),
            TASK_CREATE_OR_UPDATE, user, empty, TASK_LOGON_INTERACTIVE_TOKEN, empty, &registered);
    } else if (SUCCEEDED(status)) {
        status = scheduler.folder->DeleteTask(String(scheduler.name), 0);
        if (status == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) status = S_OK;
    }
    if (FAILED(status)) {
        if (error) *error = QStringLiteral("无法更新管理员自启动任务（0x%1）").arg(quint32(status), 8, 16, QLatin1Char('0'));
        return false;
    }
    auto keys = legacy();
    for (const auto &name : names) keys.remove(name);
    keys.sync();
    return true;
#else
    Q_UNUSED(enabled); Q_UNUSED(executable); Q_UNUSED(error); return false;
#endif
}
bool StartupRegistration::migrateLegacy(const QString &executable, QString *error) {
#ifdef Q_OS_WIN
    const QString path = QDir::toNativeSeparators(QFileInfo(executable).absoluteFilePath());
    auto keys = legacy();
    for (const auto &name : names) {
        const QString value = keys.value(name).toString().trimmed();
        if (value.compare(path, Qt::CaseInsensitive) == 0 || value.compare(QStringLiteral("\"%1\"").arg(path), Qt::CaseInsensitive) == 0)
            return configure(true, executable, error);
    }
#else
    Q_UNUSED(executable); Q_UNUSED(error);
#endif
    return true;
}
