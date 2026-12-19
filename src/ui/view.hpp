#pragma once
#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <windowsx.h>
#include <microsoft.ui.xaml.window.h>
#include "platform/windows/devices.hpp"
#undef GetCurrentTime

#include <algorithm>
#include <cmath>
#include <winrt/Windows.Foundation.Collections.h>
#include "config/settings.hpp"
#include "ipc/client.hpp"
#include <fstream>
#include "layout.hpp"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Input.h>
#include <winrt/Windows.UI.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
namespace {
struct View {
    FrameworkElement root{nullptr};
    vstmic::EngineClient engine;
    bool needsCheck = true;
    template<class T> T get(const wchar_t* id) { return root.FindName(id).as<T>(); }

    std::wstring errorText;
    ULONGLONG errorUntil = 0;
    DWORD lastColor = 0;
    void notifyError(const wchar_t* message) {
        errorText = message;
        errorUntil = GetTickCount64() + 4500;
    }
};
}
