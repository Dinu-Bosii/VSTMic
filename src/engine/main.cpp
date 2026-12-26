#include "engine/chain.hpp"
#include "engine/output.hpp"
#include "platform/windows/wasapi.hpp"
#include "vstmic/version.h"
using namespace vstmic;

HANDLE stopEvent;
BOOL WINAPI onStop(DWORD type) {
    return type == CTRL_C_EVENT && SetEvent(stopEvent);
}

int route(IMMDevice* mic, IMMDevice* cable, unsigned probe, bool effects, State& state, const Session& settings) {
    SignalChain chain(state, settings, effects);
    if (probe) chain.waitForProbe();
    Stream input(mic), output(cable);
    ComPtr<IAudioCaptureClient> source;
    ComPtr<IAudioRenderClient> sink;
    check(input.client->GetService(IID_PPV_ARGS(&source)));
    check(output.client->GetService(IID_PPV_ARGS(&sink)));
    auto audio = std::make_unique<AudioTransport>(state);
    AudioPriority priority;

    HANDLE events[]{stopEvent, input.ready.handle, output.ready.handle};
    std::wcout << (probe ? L"Testing locally with silent output.\n" :
                           L"Routing to selected output. Ctrl+C stops.\n");

    unsigned blocks = 0;
    Event work;
    auto process = [&](auto& packet, unsigned frames, auto submitted) { return chain.process(packet.data(), frames, submitted); };
    std::jthread dsp([&](std::stop_token stop) {
        AudioPriority dspPriority;
        std::stop_callback wakeOnStop(stop, [&] { SetEvent(work.handle); });
        while (!stop.stop_requested()) {
            if (!audio->processOne(process)) WaitForSingleObject(work.handle, INFINITE);
        }
    });
    check(input.client->Start());
    check(output.client->Start());
    const auto start = GetTickCount64();
    for (;;) {
        if (state.stop) break;
        if (probe && GetTickCount64() - start >= probe) break;
        DWORD result = WaitForMultipleObjects(3, events, FALSE, 3000);
        if (result == WAIT_OBJECT_0) break;
        if (result == WAIT_FAILED) throw HRESULT_FROM_WIN32(GetLastError());
        if (result == WAIT_TIMEOUT) throw HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        audio->drain();
        capture(source.Get(), [&](const float* samples, unsigned n) {
            audio->submit(samples, n, [&] { SetEvent(work.handle); });
        });
        if (result != WAIT_OBJECT_0 + 2) continue;
        UINT32 padding;
        check(output.client->GetCurrentPadding(&padding));
        UINT32 frames = output.capacity - padding;
        if (!frames) continue;
        while (frames) {
            UINT32 chunk = std::min<UINT32>(frames, Block::limit);
            check(writeOutput(*sink.Get(), *audio, state, chunk, probe != 0));
            frames -= chunk;
        }
        state.active = 1;
        state.heartbeat = LONG(++blocks);
    }
    output.client->Stop();
    input.client->Stop();
    dsp.request_stop();
    SetEvent(work.handle);
    dsp.join();
    const auto stats = audio->stats();
    std::wcout << L"Dry fallback frames: " << stats.fallback << L", DSP queue drops: " << stats.lost
               << L", expired frames: " << stats.expired << L'\n';
    std::wcout << L"Underruns: " << stats.underruns << L", dropped frames: " << stats.drops << L'\n';
    std::wcout << L"Blocks: " << blocks << L", input peak: " << stats.inputPeak
               << L", output peak: " << stats.outputPeak << L'\n';
    bool ok = chain.report() && blocks && stats.healthy();
    return probe && !ok ? 2 : 0;
}

int run(int argc, wchar_t** argv) {
    if (argc == 2 && (argv[1] == L"--version"sv || argv[1] == L"-v"sv)) {
        std::wcout << L"VSTMic " VSTMIC_VERSION_WSTR L"\n";
        return 0;
    }
    ComPtr<IMMDeviceEnumerator> enumerator;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                           IID_PPV_ARGS(&enumerator)));
    auto inputs = endpoints(enumerator.Get(), eCapture);
    auto outputs = endpoints(enumerator.Get(), eRender);

    if (argc == 1 || (argc == 2 && argv[1] == L"--list"sv)) {
        for (auto& e : inputs) std::wcout << L"Capture: " << e.name << L'\n';
        for (auto& e : outputs) std::wcout << L"Render: " << e.name << L'\n';
        std::wcout << L"Use --probe or --stress for a silent test, --chain for the full chain, or --route for raw audio. Supply the exact mic name.\n";
        return 0;
    }
    unsigned probe = argv[1] == L"--stress"sv ? 30000 : argv[1] == L"--probe"sv ? 5000 : 0;
    bool managed = argv[1] == L"--managed"sv;
    bool effects = managed || probe || argv[1] == L"--chain"sv;
    if (argc != (managed ? 4 : 3) || (!effects && argv[1] != L"--route"sv) || !*argv[2])
        throw E_INVALIDARG;
    State local{};
    std::unique_ptr<Control> control;
    if (managed) control = std::make_unique<Control>(argv[3], false);
    Handle single(CreateMutexW(nullptr, FALSE, L"Local\\VSTMic.AudioEngine"));
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        std::wcerr << L"VSTMic is already processing. Quit it before starting another stream.\n";
        return 3;
    }
    Event stop;
    stopEvent = stop.handle;
    if (!SetConsoleCtrlHandler(onStop, TRUE)) throw HRESULT_FROM_WIN32(GetLastError());
    Session session;
    try { session = loadSettings(); }
    catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 4;
    }
    if (session.output.empty() || (managed && session.input.empty())) {
        std::wcerr << L"Select input and output devices in VSTMic and save changes first.\n";
        return 4;
    }
    local.inputGain = LONG(std::lround(session.inputGain * 10));
    local.outputGain = LONG(std::lround(session.outputGain * 10));
    auto input = selectDevice(inputs, managed ? session.input.c_str() : argv[2]);
    auto output = selectDevice(outputs, session.output);
    for (auto& i : inputs) for (auto& o : outputs)
        if (i.device.Get() == input && o.device.Get() == output && feedback(i.name, o.name))
            throw E_INVALIDARG;
    int status = route(input, output, probe, effects, managed ? *control->state : local, session);
    SetConsoleCtrlHandler(onStop, FALSE);
    return status;
}

int wmain(int argc, wchar_t** argv) {
    HRESULT init = RoInitialize(RO_INIT_MULTITHREADED);
    int status = 1;
    try {
        check(init);
        status = run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        status = 1;
    } catch (HRESULT error) {
        std::wcerr << L"Audio error 0x" << std::hex << unsigned(error) << L'\n';
    }
    if (SUCCEEDED(init)) RoUninitialize();
    return status;
}
