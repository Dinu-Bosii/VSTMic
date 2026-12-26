#include "platform/windows/priority.hpp"
#include "ipc/channel.hpp"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "plugin/editor.hpp"
#include <thread>
#include <filesystem>
#include <iostream>

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace vstmic;

static void requireSuccess(tresult result) {
    if (result != kResultOk) throw std::runtime_error("Plugin rejected processing configuration");
}

static void serve(Channel& ipc, IComponent* component, Editor& editor) {
    FUnknownPtr<IAudioProcessor> processor(component);
    if (!processor) throw std::runtime_error("No audio processor");
    SpeakerArrangement layout = SpeakerArr::kStereo;
    requireSuccess(processor->setBusArrangements(&layout, 1, &layout, 1));
    requireSuccess(component->activateBus(kAudio, kInput, 0, true));
    requireSuccess(component->activateBus(kAudio, kOutput, 0, true));
    ProcessSetup setup{kRealtime, kSample32, Block::limit, 48000};
    requireSuccess(processor->setupProcessing(setup));
    requireSuccess(component->setActive(true));
    // Activation and latency queries belong to the controller thread.
    InterlockedExchange(&ipc.block->latency, LONG(processor->getLatencySamples()));
    Handle requestChange(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    Handle resumed(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    std::atomic<bool> activated{true};
    ipc.block->editor = editor.handle();
    Handle finished(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    std::jthread audio([&] {
        ParameterChanges params(256);
        float samples[4][Block::limit]{};
        float* in[]{samples[0], samples[1]};
        float* out[]{samples[2], samples[3]};
        AudioBusBuffers input, output;
        input.numChannels = output.numChannels = 2;
        input.channelBuffers32 = in;
        output.channelBuffers32 = out;
        ProcessData data;
        data.inputs = &input;
        data.outputs = &output;
        data.numInputs = data.numOutputs = 1;
        auto& block = *ipc.block;
        processor->setProcessing(true);
        AudioPriority priority;
        SetEvent(ipc.ready.value);
        while (WaitForSingleObject(ipc.request.value, INFINITE) == WAIT_OBJECT_0) {
            auto n = block.frames;
            if (!n) {
                editor.parameterChanged.store(false);
                params.clearQueue();
                editor.changes.transferChangesTo(params);
                if (params.getParameterCount() > 0) {
                    constexpr unsigned flushFrames = 64;
                    data.numSamples = flushFrames;
                    input.silenceFlags = output.silenceFlags = 0;
                    std::fill_n(in[0], flushFrames, 0.f);
                    std::fill_n(in[1], flushFrames, 0.f);
                    std::fill_n(out[0], flushFrames, 0.f);
                    std::fill_n(out[1], flushFrames, 0.f);
                    data.inputParameterChanges = &params;
                    processor->process(data);
                }
                break;
            }
            if (n > Block::limit) break;
            if (editor.takeLatencyChange()) {
                processor->setProcessing(false);
                SetEvent(requestChange.value);
                if (WaitForSingleObject(resumed.value, INFINITE) != WAIT_OBJECT_0 || !activated) {
                    SetEvent(finished.value);
                    return;
                }
                processor->setProcessing(true);
            }
            data.numSamples = int32(n);
            input.silenceFlags = output.silenceFlags = 0;
            for (unsigned i = 0; i < n; ++i) {
                in[0][i] = block.input[i * 2];
                in[1][i] = block.input[i * 2 + 1];
                out[0][i] = out[1][i] = 0;
            }
            params.clearQueue();
            if (editor.parameterChanged.exchange(false)) InterlockedIncrement(&block.parameterRevision);
            editor.changes.transferChangesTo(params);
            data.inputParameterChanges = &params;
            if (processor->process(data) != kResultOk) break;
            for (unsigned i = 0; i < n; ++i) {
                block.output[i * 2] = out[0][i];
                block.output[i * 2 + 1] = out[1][i];
            }
            SetEvent(ipc.ready.value);
        }
        processor->setProcessing(false);
        SetEvent(finished.value);
    });
    HANDLE events[]{finished.value, requestChange.value};
    for (;;) {
        auto wake = MsgWaitForMultipleObjects(2, events, FALSE, INFINITE, QS_ALLINPUT);
        if (wake == WAIT_OBJECT_0) break;
        if (wake == WAIT_OBJECT_0 + 1) {
            activated = component->setActive(false) == kResultOk && component->setActive(true) == kResultOk;
            if (activated) {
                InterlockedExchange(&ipc.block->latency, LONG(processor->getLatencySamples()));
                InterlockedIncrement(&ipc.block->latencyRevision);
            }
            SetEvent(resumed.value);
            continue;
        }
        if (wake != WAIT_OBJECT_0 + 2) std::terminate();
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    audio.join();
    editor.shutdown();
    if (activated) component->setActive(false);
}

static void run(Channel& channel, const wchar_t* path, const wchar_t* id) {
    auto host = owned(new HostApplication);
    PluginContextFactory::instance().setPluginContext(host.get());
    std::string error;
    auto utf8 = std::filesystem::path(path).u8string();
    auto module = VST3::Hosting::Module::create(reinterpret_cast<const char*>(utf8.c_str()), error);
    if (!module) throw std::runtime_error(error);
    auto& factory = module->getFactory();
    for (auto& info : factory.classInfos()) {
        if (info.category() != kVstAudioEffectClass) continue;
        PlugProvider provider(factory, info);
        if (!provider.initialize()) throw std::runtime_error("Plugin initialization failed");
        Snapshot snapshot(id, provider.getComponentPtr().get(), provider.getControllerPtr().get(),
                          &channel.block->stateWarning);
        if (!snapshot.restore()) std::cerr << "Plugin rejected saved settings. Original snapshot preserved.\n";
        auto editor = owned(new Editor(provider.getControllerPtr().get(),
                                       std::filesystem::path(path).stem().wstring() + L"  |  VSTMic", snapshot,
                                       &channel.block->editorBusy, &channel.block->editorActivity));
        serve(channel, provider.getComponentPtr().get(), *editor);
        return;
    }
    throw std::runtime_error("No VST3 effect found");
}

int wmain(int argc, wchar_t** argv) {
    if ((argc != 3 && argc != 4) || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    int status = 0;
    try {
        Channel channel(argv[1], false);
        run(channel, argv[2], argc == 4 ? argv[3] : L"");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        status = 1;
    }
    CoUninitialize();
    return status;
}
