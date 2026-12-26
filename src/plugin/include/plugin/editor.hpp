#pragma once
#include "ipc/messages.hpp"
#include "plugin/snapshot.hpp"
#include <atomic>
#include "pluginterfaces/gui/iplugview.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"

namespace vstmic {
using namespace Steinberg;
using namespace Steinberg::Vst;

// Controller and view stay on the worker's STA. Only the parameter queue
// crosses into the processor thread.
class Editor final : public U::Implements<U::Directly<IComponentHandler, IPlugFrame>> {
    Snapshot& snapshot;
    volatile LONG* busy;
    volatile LONG* activity;
    bool edited = false;
    std::atomic<bool> latencyChanged{false};
    IEditController* controller;
    IPtr<IPlugView> view;
    HWND hwnd{};
    static constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;

    static LRESULT CALLBACK dispatch(HWND window, UINT msg, WPARAM w, LPARAM l) {
        auto self = reinterpret_cast<Editor*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self && msg == ipc::openEditorMessage) {
            self->open();
            self->edited = true;
            return 0;
        }
        if (self && msg == ipc::discardEditorStateMessage) {
            KillTimer(window, 1);
            self->edited = false;
            self->snapshot.discard();
            ShowWindow(window, SW_HIDE);
            self->detach();
            return 0;
        }
        if (self && msg == WM_TIMER && w == 1) {
            KillTimer(window, 1);
            self->snapshot.save();
            return 0;
        }
        if (self && msg == WM_CLOSE) {
            ShowWindow(window, SW_HIDE);
            self->snapshot.save();
            self->detach();
            return 0;
        }
        return DefWindowProcW(window, msg, w, l);
    }
    void size(const ViewRect& r) {
        RECT rect{0,0,r.right-r.left,r.bottom-r.top};
        AdjustWindowRect(&rect, style, FALSE);
        SetWindowPos(hwnd, nullptr, 0, 0, rect.right-rect.left, rect.bottom-rect.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    struct BusyGuard {
        volatile LONG* flag;
        volatile LONG* counter;
        BusyGuard(volatile LONG* f, volatile LONG* c) : flag(f), counter(c) {
            if (counter) InterlockedIncrement(counter);
            if (flag) InterlockedExchange(flag, 1);
        }
        ~BusyGuard() {
            if (flag) InterlockedExchange(flag, 0);
            if (counter) InterlockedIncrement(counter);
        }
    };
    void detach() {
        if (!view) return;
        BusyGuard guard(busy, activity);
        view->removed();
        view->setFrame(nullptr);
        view = nullptr;
    }
    void open() {
        BusyGuard guard(busy, activity);
        if (!view) {
            view = owned(controller->createView(ViewType::kEditor));
            if (view) {
                ViewRect r{};
                view->setFrame(this);
                if (view->getSize(&r) == kResultOk) size(r);
                if (view->attached(hwnd, kPlatformTypeHWND) != kResultOk) {
                    view->setFrame(nullptr);
                    view = nullptr;
                } else if (view->getSize(&r) == kResultOk) size(r);
            }
            if (!view) {
                MessageBoxW(hwnd, L"This plugin has no compatible Windows editor.", L"VSTMic", MB_ICONINFORMATION);
                return;
            }
        }
        ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
    }
public:
    ParameterChangeTransfer changes{4096};
    Editor(IEditController* ctrl, const std::wstring& title, Snapshot& state,
           volatile LONG* opening = nullptr, volatile LONG* revision = nullptr)
        : snapshot(state), busy(opening), activity(revision), controller(ctrl) {
        if (!ctrl) return;
        WNDCLASSW cls{};
        cls.lpfnWndProc = dispatch;
        cls.lpszClassName = L"VSTMic.PluginEditor";
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&cls);
        hwnd = CreateWindowW(cls.lpszClassName, title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
                             640, 420, nullptr, nullptr, cls.hInstance, nullptr);
        if (!hwnd) return;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        ctrl->setComponentHandler(this);
    }
    LONG handle() const { return HandleToLong(hwnd); }
    void shutdown() {
        if (edited) snapshot.save();
        detach();
        if (controller) controller->setComponentHandler(nullptr);
        if (hwnd) DestroyWindow(hwnd);
    }
    tresult PLUGIN_API resizeView(IPlugView* v, ViewRect* r) override {
        if (!r || !view || v != view.get()) return kInvalidArgument;
        size(*r);
        return v->onSize(r);
    }
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue value) override {
        changes.addChange(id, value, 0);
        parameterChanged.store(true);
        edited = true;
        if (hwnd) SetTimer(hwnd, 1, 500, nullptr);
        return kResultOk;
    }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    std::atomic<bool> parameterChanged{false};
    bool takeLatencyChange() { return latencyChanged.exchange(false); }
    tresult PLUGIN_API restartComponent(int32 flags) override {
        if (flags & kLatencyChanged) latencyChanged.store(true);
        return flags == kLatencyChanged ? kResultOk : kNotImplemented;
    }
};
}
