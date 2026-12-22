#include "platform/windows/devices.hpp"
#include "ipc/control.hpp"
#include <algorithm>
#include <cmath>
#include <winrt/base.h>
#include "config/settings.hpp"
#include "tray/icon.hpp"
#include "tray/diagnostics.hpp"
#include "tray/retry.hpp"
#include "tray/relaunch.hpp"
#include <shellapi.h>
#include <wrl/implements.h>
#include <filesystem>
#include <memory>

namespace {
using namespace vstmic;
constexpr auto windowClass = L"VSTMic.Tray.1";
constexpr UINT trayEvent = WM_APP + 1, devicesChanged = WM_APP + 2, showMenu = WM_APP + 3;
enum Command { mute = 1, bypass, restart, quit, settings, startup, copyReport, shortcuts, refreshDevices };

bool copyText(HWND owner, const std::wstring& text) {
    auto bytes = (text.size() + 1) * sizeof(wchar_t);
    auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    auto data = GlobalLock(memory);
    if (data) {
        memcpy(data, text.c_str(), bytes);
        GlobalUnlock(memory);
        if (OpenClipboard(owner)) {
            bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
            if (copied) return true;
        }
    }
    GlobalFree(memory);
    return false;
}

constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
std::wstring startupCommand() {
    wchar_t path[260]{};
    auto length = GetModuleFileNameW(nullptr, path, 260);
    if (!length || length >= 260) return {};
    auto command = L"\"" + std::wstring(path) + L"\" --background";
    return command.size() < 260 ? command : std::wstring{};
}

LONG readStartup(std::wstring& value) {
    wchar_t data[261]{};
    DWORD bytes = sizeof(data);
    auto result = RegGetValueW(HKEY_CURRENT_USER, runKey, L"VSTMic", RRF_RT_REG_SZ,
                               nullptr, data, &bytes);
    if (result == ERROR_SUCCESS) value = data;
    return result;
}

const UINT explorerStarted = RegisterWindowMessageW(L"TaskbarCreated");

class Notifications final : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient> {
    HWND window;
    HRESULT notify() { PostMessageW(window, devicesChanged, 0, 0); return S_OK; }
public:
    explicit Notifications(HWND target) : window(target) {}
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return notify(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return notify(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return notify(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
};

class Tray {
    HWND window;
    bool testing;
    bool preview;
    bool replacing;
    ULONGLONG started = GetTickCount64();
    std::wstring name = L"Local\\VSTMic.Control." + std::to_wstring(GetCurrentProcessId());
    Control control{name.c_str(), true};
    State& state = *control.state;
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<Notifications> listener;
    NOTIFYICONDATAW icon{};
    std::wstring status, previousReport;
    unsigned launches = 0;
    HANDLE child = nullptr;
    std::unique_ptr<Handle> ui;
    DWORD uiId = 0;
    ULONGLONG uiStarted = 0;
    bool checkingUI = false;

    bool showExistingUI() {
        HWND hwnd = nullptr;
        struct Search { DWORD pid; HWND& result; } search{uiId, hwnd};
        EnumWindows([](HWND candidate, LPARAM context) -> BOOL {
            auto& target = *reinterpret_cast<Search*>(context);
            DWORD owner = 0;
            GetWindowThreadProcessId(candidate, &owner);
            if (owner != target.pid || !GetPropW(candidate, L"VSTMic.Settings")) return TRUE;
            target.result = candidate;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&search));
        if (!hwnd) return false;
        DWORD_PTR reply{};
        if (!SendMessageTimeoutW(hwnd, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT,
                                 250, &reply)) return false;
        if (!IsWindowVisible(hwnd)) ShowWindowAsync(hwnd, SW_SHOW);
        if (IsIconic(hwnd)) ShowWindowAsync(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        return true;
    }

    void openSettings() {
        if (testing && !preview) return;
        if (checkingUI) return;
        if (ui && WaitForSingleObject(ui->value, 0) == WAIT_TIMEOUT) {
            if (showExistingUI()) return;
            // Recheck asynchronously so slow startup or a busy message pump
            // cannot immediately trigger a destructive recovery prompt.
            checkingUI = true;
            auto elapsed = GetTickCount64() - uiStarted;
            if (!SetTimer(window, 3, elapsed < 8000 ? UINT(10000 - elapsed) : 2000, nullptr))
                checkingUI = false;
            return;
        }
        wchar_t path[32768]{};
        GetModuleFileNameW(nullptr, path, 32768);
        auto exe = std::filesystem::path(path).parent_path() / L"VSTMic.UI.exe";
        auto command = L"\"" + exe.wstring() + L"\" " + name;
        STARTUPINFOW startup{sizeof(STARTUPINFOW)};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                            nullptr, nullptr, &startup, &pi)) {
            MessageBoxW(nullptr, L"Could not open VSTMic.UI.exe.", L"VSTMic", MB_ICONERROR);
            return;
        }
        CloseHandle(pi.hThread);
        uiId = pi.dwProcessId;
        uiStarted = GetTickCount64();
        ui = std::make_unique<Handle>(pi.hProcess);
    }
    void recheckUI() {
        KillTimer(window, 3);
        if (!checkingUI || !ui) return;
        if (WaitForSingleObject(ui->value, 0) == WAIT_TIMEOUT && !showExistingUI()) {
            int answer = MessageBoxW(nullptr,
                L"Settings is not responding. Reopen it? Unsaved edits will be lost. Audio will keep running.",
                L"VSTMic", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
            if (answer != IDYES || showExistingUI()) {
                checkingUI = false;
                return;
            }
            // Only the handle returned by our UI launch can be terminated.
            if (WaitForSingleObject(ui->value, 0) == WAIT_TIMEOUT &&
                (!TerminateProcess(ui->value, 1) || WaitForSingleObject(ui->value, 500) != WAIT_OBJECT_0)) {
                checkingUI = false;
                return;
            }
        }
        checkingUI = false;
        if (WaitForSingleObject(ui->value, 0) == WAIT_OBJECT_0) openSettings();
    }

    std::unique_ptr<Handle> job;
    Progress progress{};
    unsigned reconcileTicks = 0;
    LONG heartbeat = 0;
    unsigned idleTicks = 0;
    EngineRetry recovery;
    bool paused = false;
    bool connected = false;

    void display(const std::wstring& text, DWORD color, bool add = false) {
        if (!add && status == text) return;
        status = text;
        if (auto next = chainIcon(color)) {
            if (icon.hIcon) DestroyIcon(icon.hIcon);
            icon.hIcon = next;
        }
        wcsncpy_s(icon.szTip, (L"VSTMic  |  " + text).c_str(), _TRUNCATE);
        if (!Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &icon) && !add)
            Shell_NotifyIconW(NIM_ADD, &icon);
    }

    void update() {
        auto current = audioStatus(state);
        display(current.text, current.rgb);
    }

    void phase(Phase next, bool add = false) {
        state.phase = next;
        auto current = audioStatus(state);
        display(current.text, current.rgb, add);
    }

    void launch() {
        if (state.phase != Phase::restarting) phase(Phase::loading);
        wchar_t path[32768]{};
        GetModuleFileNameW(nullptr, path, 32768);
        auto exe = std::filesystem::path(path).parent_path() / L"VSTMic.Engine.exe";
        auto command = L"\"" + exe.wstring() + L"\" --managed saved " + name;
        job = std::make_unique<Handle>(CreateJobObjectW(nullptr, nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job->value, JobObjectExtendedLimitInformation, &limits, sizeof limits))
            throw E_FAIL;
        auto finished = state.captured ? Diagnostics(state).text() : std::wstring{};
        PROCESS_INFORMATION pi{};
        STARTUPINFOW startup{sizeof(STARTUPINFOW)};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW |
                            CREATE_SUSPENDED, nullptr, nullptr, &startup, &pi)) throw E_FAIL;
        Handle thread(pi.hThread);
        auto abortLaunch = [&] {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            throw E_FAIL;
        };
        if (!AssignProcessToJobObject(job->value, pi.hProcess)) abortLaunch();
        if (!finished.empty()) previousReport.swap(finished);
        state.active = 0;
        state.engineGeneration.increment();
        state.resetDiagnostics();
        heartbeat = 0;
        state.stateWarning = 0;
        state.heartbeat = 0;
        progress = {};
        state.stop = 0;
        state.test = testing;
        state.inputDb = -96;
        state.outputDb = -96;
        idleTicks = 0;
        if (ResumeThread(thread.value) == DWORD(-1)) abortLaunch();
        child = pi.hProcess;
        ++launches;
        update();
    }

    void stop() {
        if (!child) return;
        state.stop = 1;
        if (WaitForSingleObject(child, 1200) != WAIT_OBJECT_0) {
            job.reset();
            WaitForSingleObject(child, 1000);
        }
        CloseHandle(child);
        job.reset();
        child = nullptr;
        state.active = 0;
    }

    void retry() {
        phase(Phase::restarting);
        stop();
        recovery.schedule(GetTickCount64());
    }

    void refresh() {
        KillTimer(window, 2);
        if (preview) { phase(Phase::preview); return; }
        Session selected;
        try { selected = loadSettings(); }
        catch (...) { stop(); recovery.reset(); paused = true; phase(Phase::invalidSettings); return; }
        if (selected.input.empty() || selected.output.empty()) {
            stop();
            recovery.reset();
            connected = false;
            phase(Phase::setup);
            if (testing) PostQuitMessage(2);
            return;
        }
        auto available = [&](EDataFlow flow, const std::wstring& expected) {
            auto list = endpoints(devices.Get(), flow);
            return std::count_if(list.begin(), list.end(), [&](auto& e) { return e.id == expected || e.name == expected; }) == 1;
        };
        bool input, output;
        try {
            input = available(eCapture, selected.input);
            output = available(eRender, selected.output);
        } catch (HRESULT) {
            // Device churn can invalidate a collection while it is being read.
            // Keep a working engine alive until we have a definitive result.
            if (!child) {
                phase(Phase::deviceError);
                if (recovery.due(GetTickCount64())) recovery.schedule(GetTickCount64());
            }
            SetTimer(window, 2, 2000, nullptr);
            return;
        }
        if (!input || !output) {
            stop();
            recovery.reset();
            connected = false;
            phase(input ? Phase::disconnectedOutput : output ? Phase::disconnectedInput : Phase::disconnectedBoth);
            return;
        }
        if (!connected) { recovery.reset(); paused = false; }
        connected = true;
        if (child || paused) return;
        if (recovery.pending() && !recovery.due(GetTickCount64())) return;
        recovery.attempted();
        try { launch(); }
        catch (HRESULT) { retry(); }
        catch (const std::exception&) { retry(); }
    }

    void tick() {
        if (preview) {
            if (GetTickCount64() - started > 30000 || (ui && WaitForSingleObject(ui->value, 0) != WAIT_TIMEOUT))
                PostQuitMessage(0);
            return;
        }
        if (testing && GetTickCount64() - started > 75000) { PostQuitMessage(1); return; }
        if (!child) {
            if (recovery.pending()) {
                if (recovery.due(GetTickCount64())) refresh();
                return;
            }
            if (!paused && !connected && ++reconcileTicks >= 5) {
                reconcileTicks = 0;
                refresh();
            }
            return;
        }
        DWORD code;
        if (WaitForSingleObject(child, 0) == WAIT_OBJECT_0 && GetExitCodeProcess(child, &code)) {
            if (code == 3 && replacing && GetTickCount64() - started < 10000) {
                // The old engine job may still be releasing the device mutex.
                retry();
            } else if (code == 3 || code == 4) {
                stop();
                paused = true;
                phase(code == 3 ? Phase::duplicate : Phase::invalidSettings);
            } else retry();
            if (testing) PostQuitMessage(2);
            return;
        }
        if (heartbeat == state.heartbeat) {
            recovery.interrupted();
            if (state.active && idleTicks >= 1) phase(Phase::stalled);
            if (++idleTicks > (state.active ? 5u : 70u)) retry();
            return;
        }
        replacing = false;
        auto health = progress.sample(state);
        if (progress.silentTicks >= 3) {
            retry();
            return;
        }
        state.phase = testing && health == Phase::streaming ? Phase::test : health;
        heartbeat = state.heartbeat;
        idleTicks = 0;
        if (progress.silentTicks) recovery.interrupted();
        else recovery.progress(GetTickCount64());
        if (testing) {
            // The test flag forces silence independently of both user controls.
            if (heartbeat > 500) PostQuitMessage(state.faults ? 3 : 0);
            else {
                state.mute = heartbeat < 200;
                state.bypass = heartbeat >= 100 && heartbeat < 300;
            }
        }
        update();
    }

    static std::wstring level(LONG db) {
        if (db <= -96) return L"silent";
        return std::to_wstring(db) + L" dB" + (db >= 0 ? L" (peak)" : L"");
    }

    bool hotkeys = false;
    void setHotkeys(bool enable) {
        constexpr UINT modifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT;
        if (enable && RegisterHotKey(window, mute, modifiers, 'M') &&
            RegisterHotKey(window, bypass, modifiers, 'B') &&
            RegisterHotKey(window, settings, modifiers, 'V')) {
            hotkeys = true;
            return;
        }
        for (auto key : {mute, bypass, settings}) UnregisterHotKey(window, key);
        hotkeys = false;
        if (enable) {
            auto warning = icon;
            warning.uFlags = NIF_INFO;
            warning.dwInfoFlags = NIIF_WARNING;
            wcscpy_s(warning.szInfoTitle, L"VSTMic");
            wcscpy_s(warning.szInfo, L"Shortcut already in use. No global shortcuts enabled.");
            Shell_NotifyIconW(NIM_MODIFY, &warning);
        }
    }

    void menu() {
        auto popup = CreatePopupMenu();
        AppendMenuW(popup, MF_DISABLED, 0, status.c_str());
        if (child && state.active) {
            auto levels = L"Mic  " + level(state.inputDb) + L"     Output  " +
                          ((state.mute || testing) ? L"silent" : level(state.outputDb));
            AppendMenuW(popup, MF_DISABLED, 0, levels.c_str());
        }
        Diagnostics snapshot(state);
        auto report = L"VSTMic  |  " + status + L"\r\nEngine launches    " + std::to_wstring(launches) +
                      L"\r\nLatest engine\r\n" + snapshot.text();
        if (!previousReport.empty()) report += L"\r\nPrevious engine with audio\r\n" + previousReport;

        auto submenu = [](HMENU parent, const wchar_t* title) {
            auto menu = CreatePopupMenu();
            if (menu && !AppendMenuW(parent, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), title)) {
                DestroyMenu(menu);
                return HMENU{};
            }
            return menu;
        };
        if (auto diagnostics = submenu(popup, L"Audio &diagnostics")) {
            for (auto& line : snapshot.metrics) AppendMenuW(diagnostics, MF_DISABLED, 0, line.c_str());
            for (auto& plugin : snapshot.plugins) {
                if (auto detail = submenu(diagnostics, plugin.front().c_str()))
                    for (size_t i = 1; i < plugin.size(); ++i)
                        AppendMenuW(detail, MF_DISABLED, 0, plugin[i].c_str());
            }
            AppendMenuW(diagnostics, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(diagnostics, 0, copyReport, L"&Copy diagnostics report");
        }
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(popup, 0, settings, hotkeys ? L"&Open VSTMic\tCtrl+Alt+Shift+V" : L"&Open VSTMic");
        AppendMenuW(popup, state.mute ? MF_CHECKED : 0, mute, hotkeys ? L"&Mute microphone\tCtrl+Alt+Shift+M" : L"&Mute microphone");
        AppendMenuW(popup, state.bypass ? MF_CHECKED : 0, bypass, hotkeys ? L"&Bypass all effects\tCtrl+Alt+Shift+B" : L"&Bypass all effects");
        AppendMenuW(popup, hotkeys ? MF_CHECKED : 0, shortcuts, L"Global shortcuts for this session");
        AppendMenuW(popup, 0, refreshDevices, L"Refresh audio devices");
        AppendMenuW(popup, 0, restart, L"&Restart audio and reload settings");
        AppendMenuW(popup, MF_SEPARATOR, 0, nullptr);
        auto command = startupCommand();
        std::wstring registered;
        auto result = readStartup(registered);
        bool enabled = result == ERROR_SUCCESS && !_wcsicmp(registered.c_str(), command.c_str());
        bool moved = !enabled && registered.starts_with(L'"') &&
                     registered.ends_with(L"\\VSTMic.exe\" --background") &&
                     registered.find(L'"', 1) == registered.size() - std::wstring_view(L"\" --background").size();
        bool available = !command.empty() && (enabled || moved || result == ERROR_FILE_NOT_FOUND);
        AppendMenuW(popup, available ? 0 : MF_GRAYED, startup,
                    enabled ? L"Remove sign-&in registration" :
                    moved ? L"Update sign-&in registration to this copy" : L"Start in tray at sign-&in");
        AppendMenuW(popup, 0, quit, L"&Quit VSTMic");
        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(window);
        int action = TrackPopupMenu(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, window, nullptr);
        DestroyMenu(popup);
        PostMessageW(window, WM_NULL, 0, 0);
        if (action == copyReport && !copyText(window, report)) MessageBeep(MB_ICONWARNING);
        if (action == shortcuts) setHotkeys(!hotkeys);
        if (action == refreshDevices && !preview) {
            state.devicesChanged.increment();
            recovery.reset();
            refresh();
        }
        if (action == settings) openSettings();
        if (action == quit) PostQuitMessage(0);
        if (action == mute) state.mute.toggle();
        if (action == bypass) state.bypass.toggle();
        if (action == startup && available) {
            std::wstring current;
            auto check = readStartup(current);
            if (check == result && current == registered) {
                check = enabled ? RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"VSTMic")
                                : RegSetKeyValueW(HKEY_CURRENT_USER, runKey, L"VSTMic", REG_SZ,
                                                  command.c_str(), DWORD((command.size() + 1) * sizeof(wchar_t)));
            } else check = ERROR_RETRY;
            if (check != ERROR_SUCCESS) {
                auto warning = icon;
                warning.uFlags = NIF_INFO;
                warning.dwInfoFlags = NIIF_WARNING;
                wcscpy_s(warning.szInfoTitle, L"VSTMic");
                wcscpy_s(warning.szInfo, L"Could not change sign-in registration. Check Windows startup settings.");
                Shell_NotifyIconW(NIM_MODIFY, &warning);
            }
        }
        if (action == restart) {
            phase(Phase::restarting);
            stop();
            recovery.reset();
            paused = false;
            refresh();
        }
        if (child) update();
    }

public:
    Tray(HWND target, bool test, bool previewOnly, bool takeover)
        : window(target), testing(test), preview(previewOnly), replacing(takeover) {
        state.mute = takeover;
        check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices)));
        try {
            auto initial = loadSettings();
            state.inputGain = LONG(std::lround(initial.inputGain * 10));
            state.outputGain = LONG(std::lround(initial.outputGain * 10));
        } catch (...) { /* refresh reports invalid settings */ }
        listener = Microsoft::WRL::Make<Notifications>(window);
        check(devices->RegisterEndpointNotificationCallback(listener.Get()));
        icon.cbSize = sizeof(icon);
        icon.hWnd = window;
        icon.uID = 1;
        icon.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
        icon.uCallbackMessage = trayEvent;
        phase(preview ? Phase::preview : Phase::starting, true);
        SetTimer(window, 1, 1000, nullptr);
        PostMessageW(window, devicesChanged, 0, 0);
    }

    ~Tray() {
        if (hotkeys) setHotkeys(false);
        devices->UnregisterEndpointNotificationCallback(listener.Get());
        Shell_NotifyIconW(NIM_DELETE, &icon);
        if (icon.hIcon) DestroyIcon(icon.hIcon);
        stop();
    }

    LRESULT handle(UINT msg, WPARAM w, LPARAM l) {
        if (msg == explorerStarted) Shell_NotifyIconW(NIM_ADD, &icon);
        else if (msg == WM_HOTKEY && hotkeys) {
            if (w == settings) openSettings();
            if (w == mute) state.mute.toggle();
            if (w == bypass) state.bypass.toggle();
            update();
        }
        else if (msg == WM_POWERBROADCAST && w == PBT_APMRESUMEAUTOMATIC) {
            stop();
            paused = false;
            recovery.reset();
            phase(Phase::restarting);
            SetTimer(window, 2, 500, nullptr);
            return TRUE;
        }
        else if (msg == devicesChanged) SetTimer(window, 2, 300, nullptr);
        else if (msg == WM_TIMER && w == 3) recheckUI();
        else if (msg == WM_TIMER && w == 2) { state.devicesChanged.increment(); refresh(); }
        else if (msg == WM_TIMER && w == 1) tick();
        else if (msg == WM_CLOSE || (msg == WM_ENDSESSION && w)) PostQuitMessage(0);
        else if (msg == showMenu || (msg == trayEvent && l == WM_LBUTTONUP)) openSettings();
        else if (msg == trayEvent && l == WM_RBUTTONUP) menu();
        else if (msg == WM_APP + 4) {
            phase(Phase::restarting);
            stop();
            recovery.reset();
            paused = false;
            refresh();
        }
        else return DefWindowProcW(window, msg, w, l);
        return 0;
    }
};

LRESULT CALLBACK dispatch(HWND window, UINT msg, WPARAM w, LPARAM l) {
    auto tray = reinterpret_cast<Tray*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!tray) return DefWindowProcW(window, msg, w, l);
    try { return tray->handle(msg, w, l); }
    catch (...) { PostQuitMessage(5); return 0; }
}

int run(HINSTANCE instance, bool testing, bool preview, bool background) {
    bool takeover = false;
    Handle mutex(CreateMutexW(nullptr, FALSE, L"Local\\VSTMic.Tray"));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        auto existing = FindWindowW(windowClass, nullptr);
        if (testing) return 6;
        if (background) return 0;
        auto result = reopenSupervisor(existing, showMenu, [] {
            return MessageBoxW(nullptr,
                L"VSTMic is not responding. Restart it? Audio will stop briefly and unsaved edits "
                L"will be lost. The microphone will restart muted.",
                L"VSTMic recovery", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
        });
        if (result == Relaunch::forwarded || result == Relaunch::declined) return 0;
        if (result != Relaunch::replace) throw E_FAIL;
        takeover = true;
    }
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpszClassName = windowClass;
    cls.lpfnWndProc = dispatch;
    if (!RegisterClassW(&cls)) throw E_FAIL;
    auto window = CreateWindowExW(0, windowClass, L"VSTMic", 0, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!window) throw E_FAIL;
    MSG msg{};
    {
        Tray tray(window, testing, preview, takeover);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&tray));
        if (!background && (!testing || preview)) PostMessageW(window, showMenu, 0, 0);
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    DestroyWindow(window);
    return int(msg.wParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR command, int) {
    bool preview = std::wstring_view(command) == L"--preview";
    bool testing = preview || std::wstring_view(command) == L"--test";
    bool background = std::wstring_view(command) == L"--background";
    if (!testing && !background && *command) return 7;
    if (FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) return 8;
    int status = 5;
    try { status = run(instance, testing, preview, background); } catch (...) {}
    if (!testing && status) MessageBoxW(nullptr, L"VSTMic could not start audio. Check the engine files and restart.",
                                       L"VSTMic", MB_ICONERROR);
    RoUninitialize();
    return status;
}
