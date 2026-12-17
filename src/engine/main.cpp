#include "engine/chain.hpp"
#include "audio/gain.hpp"
#include "audio/wasapi.hpp"
#include "audio/pipeline.hpp"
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
    Buffer buffer{1440};
    AudioPriority priority;

    HANDLE events[]{stopEvent, input.ready.handle, output.ready.handle};
    std::wcout << (probe ? L"Testing locally with silent cable output.\n" :
                           L"Routing to selected output. Ctrl+C stops.\n");

    Gain inGain, outGain;
    float peak = 0, resultPeak = 0;
    PeakMeter inputWindow, outputWindow;
    unsigned renderFrames = 0;
    unsigned blocks = 0;
    auto queue = std::make_unique<Pipeline<Block::limit>>();
    Event work;
    auto process = [&](auto& packet, unsigned frames) { chain.process(packet.data(), frames); };
    std::jthread dsp([&](std::stop_token stop) {
        AudioPriority dspPriority;
        while (!stop.stop_requested()) {
            if (!queue->processOne(process)) WaitForSingleObject(work.handle, 50);
        }
    });
    std::array<float, Block::limit * 2> scratch{};
    unsigned lost = 0;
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
        queue->drain([&](float* samples, unsigned n, size_t startFrame) {
            buffer.complete(startFrame, samples, n);
            InterlockedIncrement(&state.completed);
        });
        capture(source.Get(), [&](const float* samples, unsigned n) {
            while (n) {
                unsigned chunk = std::min(n, Block::limit);
                if (samples) std::copy_n(samples, 2*chunk, scratch.data());
                else std::fill_n(scratch.data(), 2*chunk, 0.f);
                inGain.apply(scratch.data(), chunk, state.inputGain);
                inputWindow.observe(scratch.data(), chunk);
                if (state.mute) std::fill_n(scratch.data(), 2*chunk, 0.f);
                auto startFrame = buffer.position();
                buffer.push(scratch.data(), chunk, 2);
                InterlockedIncrement(&state.captured);
                if (queue->submit(scratch.data(), chunk, startFrame)) SetEvent(work.handle);
                else lost += chunk;
                if (samples) samples += chunk*2;
                n -= chunk;
            }
        });
        if (result != WAIT_OBJECT_0 + 2) continue;
        UINT32 padding;
        check(output.client->GetCurrentPadding(&padding));
        UINT32 frames = output.capacity - padding;
        if (!frames) continue;
        if (frames > Block::limit) throw E_BOUNDS;
        buffer.render(scratch.data(), frames, 2, state.bypass != 0);
        InterlockedExchange(&state.fallbackFrames, LONG(buffer.fallback));
        InterlockedExchange(&state.underruns, LONG(buffer.underruns));
        outGain.apply(scratch.data(), frames, state.outputGain);
        outputWindow.observe(scratch.data(), frames);
        peak = std::max(peak, inputWindow.amplitude());
        resultPeak = std::max(resultPeak, outputWindow.amplitude());
        renderFrames += frames;
        if (renderFrames >= PeakMeter::interval) {
            state.inputDb = inputWindow.readAndResetDb();
            state.outputDb = outputWindow.readAndResetDb();
            renderFrames = 0;
        }
        BYTE* bytes;
        check(sink->GetBuffer(frames, &bytes));
        const bool silent = probe || state.test || state.mute || state.stop;
        if (!silent) std::copy_n(scratch.data(), frames * 2, reinterpret_cast<float*>(bytes));
        check(sink->ReleaseBuffer(frames, silent ? AUDCLNT_BUFFERFLAGS_SILENT : 0));
        state.active = 1;
        state.heartbeat = LONG(++blocks);
    }
    dsp.request_stop();
    SetEvent(work.handle);
    dsp.join();
    std::wcout << L"Dry fallback frames: " << buffer.fallback << L", DSP queue drops: " << lost << L" frames. ";
    std::wcout << L"Underruns: " << buffer.underruns << L", dropped frames: " << buffer.drops << L'\n';
    std::wcout << L"Blocks: " << blocks << L", input peak: " << peak << L", output peak: " << resultPeak << L'\n';
    bool ok = !lost && blocks && peak > 0 && resultPeak > 0 && !buffer.underruns && !buffer.drops && !buffer.fallback;
    ok = chain.report() && ok;
    return probe && !ok ? 2 : 0;
}

int run(int argc, wchar_t** argv) {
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
    auto session = loadSettings();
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
        status = 4;
    } catch (HRESULT error) {
        std::wcerr << L"Audio error 0x" << std::hex << unsigned(error) << L'\n';
    }
    if (SUCCEEDED(init)) RoUninitialize();
    return status;
}
