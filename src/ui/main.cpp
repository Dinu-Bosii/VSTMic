#include "settings_view.hpp"
#include "ipc/messages.hpp"
#include <MddBootstrap.h>
#ifdef VSTMIC_UI_TESTS
#include "ui.hpp"
#endif

namespace {
bool testing;
int uiExitCode = 1;
std::wstring controlName;
HWND tray;
DWORD trayPid = 0;
bool sameTray() {
    DWORD pid = 0;
    return tray && GetWindowThreadProcessId(tray, &pid) && pid == trayPid;
}
void fail(hstring message) {
    if (testing) std::wofstream("ui-test.log") << message.c_str();
    else MessageBoxW(nullptr, message.c_str(), L"VSTMic", MB_ICONERROR);
}

// The shell and keyboard also minimize windows. Only a pointer click on
// the caption's minimize button should remove the taskbar entry.
LRESULT CALLBACK caption(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_NCLBUTTONDOWN && w == HTMINBUTTON) {
        ShowWindow(h, SW_HIDE);
        return 0;
    }
    if (msg == WM_SYSCOMMAND && (w & 0xfff0) == SC_MINIMIZE && l != 0 && l != -1) {
        // WinUI draws its own caption buttons. Their strip is in client pixels.
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ScreenToClient(h, &p);
        RECT client{};
        GetClientRect(h, &client);
        auto dpi = GetDpiForWindow(h);
        auto width = MulDiv(46, dpi, 96);
        RECT minimize{client.right - 3*width, 0, client.right - 2*width, MulDiv(32, dpi, 96)};
        if (PtInRect(&minimize, p)) {
            ShowWindow(h, SW_HIDE);
            return 0;
        }
    }
    if (msg == WM_NCDESTROY) {
        RemovePropW(h, vstmic::ipc::settingsWindowProp);
        RemoveWindowSubclass(h, caption, id);
    }
    return DefSubclassProc(h, msg, w, l);
}

void restartAudio() {
    if (!sameTray() || !PostMessageW(tray, vstmic::ipc::restartAudioMessage, 0, 0)) throw hresult_error(E_FAIL);
}

struct App : ApplicationT<App, Markup::IXamlMetadataProvider> {
    XamlTypeInfo::XamlControlsXamlMetaDataProvider provider;
    Window window{nullptr};
    SettingsView view{restartAudio};
    DispatcherTimer timer{nullptr};
    bool hidden = false;

    auto GetXamlType(winrt::Windows::UI::Xaml::Interop::TypeName const& t) { return provider.GetXamlType(t); }
    auto GetXamlType(hstring const& t) { return provider.GetXamlType(t); }
    auto GetXmlnsDefinitions() { return provider.GetXmlnsDefinitions(); }
    void OnLaunched(LaunchActivatedEventArgs const&) {
        try {
            Resources().MergedDictionaries().Append(XamlControlsResources());
            window = Window();
            window.Title(L"VSTMic");
            if (!testing) view.engine.connect(controlName.c_str());
            auto& root = view.root;
            root = Markup::XamlReader::Load(layout).as<FrameworkElement>();
            window.Content(root);
            window.ExtendsContentIntoTitleBar(true);
            window.SetTitleBar(view.get<Grid>(L"Header"));
            window.SystemBackdrop(Media::MicaBackdrop());
            window.AppWindow().Resize({910, 826});
            HWND h{};
            check_hresult(window.as<IWindowNative>()->get_WindowHandle(&h));
            for (int kind : {ICON_SMALL, ICON_BIG}) {
                int size = GetSystemMetricsForDpi(kind == ICON_SMALL ? SM_CXSMICON : SM_CXICON, GetDpiForWindow(h));
                auto icon = LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101),
                                       IMAGE_ICON, size, size, LR_SHARED);
                if (icon) SendMessageW(h, WM_SETICON, kind, reinterpret_cast<LPARAM>(icon));
            }
            check_bool(SetPropW(h, vstmic::ipc::settingsWindowProp, HANDLE(1)));
            check_bool(SetWindowSubclass(h, caption, 1, 0));
#ifdef VSTMIC_UI_TESTS
            view.destination = std::filesystem::temp_directory_path() /
                (L"VSTMic-ui-" + std::to_wstring(GetCurrentProcessId()) + L".json");
            view.bind(vstmic::parseSettings("{}"));
            verifySettings(view);
#else
            view.bind();
#endif
            window.Activated([this, h](auto&&, auto&&) {
                if (!testing && hidden && IsWindowVisible(h) && !IsIconic(h)) {
                    hidden = false;
                    timer.Interval(std::chrono::milliseconds(80));
                    view.refresh();
                }
            });
            timer = DispatcherTimer();
            timer.Interval(std::chrono::milliseconds(80));
            timer.Tick([this, h](auto&&, auto&&) {
                try {
                    if (!testing && !sameTray()) {
                        timer.Stop();
                        window.Close();
                        return;
                    }
                    if (!testing && (!IsWindowVisible(h) || IsIconic(h))) {
                        if (view.saveAt) {
                            view.saveIfDue(GetTickCount64());
                            return;
                        }
                        if (!hidden) {
                            hidden = true;
                            timer.Interval(std::chrono::seconds(2));
                            SetProcessWorkingSetSize(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1));
                        }
                        return;
                    }
                    if (hidden) {
                        hidden = false;
                        timer.Interval(std::chrono::milliseconds(80));
                    }
                    view.refresh();
                    if (testing) {
                        timer.Stop();
                        window.Close();
                    }
                } catch (...) { uiExitCode = 2; Exit(); }
            });
            timer.Start();
            window.Closed([this](auto&&, auto&&) {
                timer.Stop();
                if (!testing) view.flushOnClose();
                if (!testing && sameTray()) PostMessageW(tray, WM_CLOSE, 0, 0);
                Exit();
            });
            if (!testing) window.Activate();
            uiExitCode = 0;
        } catch (...) { fail(to_message()); Exit(); }
    }

};
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR command, int) {
#ifdef VSTMIC_UI_TESTS
    testing = std::wstring_view(command) == L"--test";
#endif
    try {
        check_hresult(MddBootstrapInitialize(0x00010007, nullptr, {}));
        init_apartment(apartment_type::single_threaded);
        if (!testing) {
            tray = FindWindowW(vstmic::ipc::trayWindowClass, nullptr);
            if (tray) GetWindowThreadProcessId(tray, &trayPid);
            if (!trayPid || !*command) throw hresult_error(E_FAIL, L"Open VSTMic.exe to start the tray app.");
            controlName = command;
        }
        Application::Start([](auto&&) { make<App>(); });
        MddBootstrapShutdown();
    } catch (...) { fail(to_message()); }
    return uiExitCode;
}
