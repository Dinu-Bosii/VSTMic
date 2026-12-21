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

// Optional integration test. Change a parameter in a disposable instance,
// then load a new instance and ask its controller for the restored value.
static int checkModule(const char* path) {
    auto host = owned(new HostApplication);
    PluginContextFactory::instance().setPluginContext(host.get());
    std::string error;
    auto module = VST3::Hosting::Module::create(path, error);
    if (!module) return 1;
    auto& factory = module->getFactory();
    for (auto& info : factory.classInfos()) {
        if (info.category() != kVstAudioEffectClass) continue;
        auto id = L"abba-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
        ParameterInfo param{};
        double target = 0;
        wchar_t exe[32768]{};
        GetModuleFileNameW(nullptr, exe, 32768);
        auto file = std::filesystem::path(exe).parent_path() / "PluginState" / (id + L".bin");
        auto corrupt = [&] {
            std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
            f.seekg(-1, std::ios::end);
            char byte{};
            if (!f.get(byte)) return false;
            f.seekp(-1, std::ios::end);
            f.put(char(byte ^ 1));
            f.close();
            return bool(f);
        };
        for (int pass = 0; pass < 4; ++pass) {
            PlugProvider provider(factory, info);
            if (!provider.initialize()) return 2;
            auto component = provider.getComponentPtr();
            auto ctrl = provider.getControllerPtr();
            if (!ctrl) return 3;
            LONG warning = 0;
            Snapshot snapshot(id, component.get(), ctrl.get(), &warning);
            if (pass == 3) {
                if (!corrupt() || snapshot.restore() || warning != 3 || snapshot.save()) return 12;
                return 0;
            }
            if (pass) {
                if (!snapshot.restore()) return 4;
                auto actual = ctrl->getParamNormalized(param.id);
                std::cout << info.name() << " parameter " << param.id << " expected " << target << " restored " << actual << std::endl;
                if (!(std::abs(actual - target) < .02)) return 5;
                if (pass == 1) {
                    if (warning || !snapshot.save() || !corrupt()) return 10;
                } else {
                    if (warning != 1) return 11;
                    // Invalidate the backup too to check write protection.
                    file += L".bak";
                }
                continue;
            }
            bool found = false;
            for (int i = 0; i < ctrl->getParameterCount(); ++i) {
                if (ctrl->getParameterInfo(i, param) != kResultOk ||
                    !(param.flags & ParameterInfo::kCanAutomate) || (param.flags & ParameterInfo::kIsBypass)) continue;
                found = true;
                break;
            }
            if (!found) return 6;
            FUnknownPtr<IAudioProcessor> processor(component.get());
            SpeakerArrangement layout = SpeakerArr::kStereo;
            requireSuccess(processor->setBusArrangements(&layout, 1, &layout, 1));
            requireSuccess(component->activateBus(kAudio, kInput, 0, true));
            requireSuccess(component->activateBus(kAudio, kOutput, 0, true));
            ProcessSetup setup{kRealtime, kSample32, Block::limit, 48000};
            requireSuccess(processor->setupProcessing(setup));
            requireSuccess(component->setActive(true));
            auto editor = owned(new Editor(ctrl.get(), L"VSTMic latency test", snapshot));
            if (editor->restartComponent(kLatencyChanged) != kResultOk ||
                !editor->takeLatencyChange() || editor->takeLatencyChange()) return 13;
            requireSuccess(component->setActive(false));
            requireSuccess(component->setActive(true));
            std::cout << "Reactivated latency: " << processor->getLatencySamples() << std::endl;
            processor->setProcessing(true);

            target = ctrl->getParamNormalized(param.id) < .5 ? 1 : 0;
            ctrl->setParamNormalized(param.id, target);
            ParameterChanges changes(1);
            int32 index = 0;
            changes.addParameterData(param.id, index)->addPoint(0, target, index);
            float samples[4][480]{};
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
            data.numSamples = 480;
            data.inputParameterChanges = &changes;
            requireSuccess(processor->process(data));
            processor->setProcessing(false);
            if (!snapshot.save()) return 7;
            editor->shutdown();
            component->setActive(false);
        }
    }
    return 8;
}

int main(int argc, char** argv) {
    if (argc != 2 || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 9;
    int result = checkModule(argv[1]);
    CoUninitialize();
    return result;
}
