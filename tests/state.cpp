#include "audio/priority.hpp"
#include "plugin/channel.hpp"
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
        for (int pass = 0; pass < 2; ++pass) {
            PlugProvider provider(factory, info);
            if (!provider.initialize()) return 2;
            auto component = provider.getComponentPtr();
            auto ctrl = provider.getControllerPtr();
            if (!ctrl) return 3;
            Snapshot snapshot(id, component.get(), ctrl.get());
            if (pass) {
                if (!snapshot.restore()) return 4;
                auto actual = ctrl->getParamNormalized(param.id);
                std::cout << info.name() << " parameter " << param.id << " expected " << target << " restored " << actual << std::endl;
                return std::abs(actual - target) < .02 ? 0 : 5;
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
