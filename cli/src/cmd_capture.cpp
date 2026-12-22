// capture: record a microphone to WAV the way the app hears it, next to plain WASAPI references, so
// differences in level, noise or processing can be measured. Shared-mode captures run side by side on the
// same sound.
#include "commands.hpp"

#include <dsptb/core/analysis.hpp>
#include <dsptb/core/audio_io.hpp>
#include <dsptb/core/engine.hpp>
#include <dsptb/core/miniaudio_backend.hpp>
#include <dsptb/core/paths.hpp>

#include <nlohmann/json.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <audioclient.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propsys.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <iostream>
#include <thread>

namespace dsptb::cli {

namespace {

using Microsoft::WRL::ComPtr;

// PKEY_Device_FriendlyName, spelled out so no extra GUID library is needed.
const PROPERTYKEY kFriendlyName{
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

struct ComScope {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComScope() {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};

struct CaptureOptions {
    std::string modes = "shared,raw,app";
    std::string device; // part of the microphone's name; empty = Windows default
    std::string outDir = "capture";
    uint32_t seconds = 25;
    uint32_t quietSeconds = 10;
    uint32_t block = 256;
};

struct Take {
    std::string mode;
    PcmAudio audio;
    std::string detail; // format or backend description
    std::string error;
};

std::string narrow(const wchar_t* w) {
    return toUtf8(std::filesystem::path(w ? w : L""));
}

std::wstring lower(std::wstring s) {
    for (auto& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring friendlyName(IMMDevice* dev) {
    ComPtr<IPropertyStore> props;
    std::wstring name;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) &&
        SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR)
        name = v.pwszVal;
    PropVariantClear(&v);
    return name;
}

// The microphone whose name contains `part` (any case), or the Windows default one.
ComPtr<IMMDevice> findMicrophone(const std::string& part, std::wstring& name, std::string& error) {
    ComPtr<IMMDeviceEnumerator> en;
    ComPtr<IMMDevice> dev;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) {
        error = "cannot list audio devices";
        return dev;
    }
    if (part.empty()) {
        if (FAILED(en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev))) {
            error = "there is no default microphone";
            return dev;
        }
        name = friendlyName(dev.Get());
        return dev;
    }
    const std::wstring want = lower(fromUtf8(part).wstring());
    ComPtr<IMMDeviceCollection> all;
    UINT count = 0;
    if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &all)))
        all->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> d;
        if (FAILED(all->Item(i, &d)))
            continue;
        const std::wstring n = friendlyName(d.Get());
        if (lower(n).find(want) != std::wstring::npos) {
            name = n;
            return d;
        }
    }
    error = "no active microphone matches '" + part + "'";
    return dev;
}

// The Windows input level of the device. Another app can move it, which changes every capture.
nlohmann::json endpointLevel(IMMDevice* dev) {
    nlohmann::json j;
    ComPtr<IAudioEndpointVolume> vol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void**>(vol.GetAddressOf()))))
        return j;
    float db = 0.0f, scalar = 0.0f;
    BOOL mute = FALSE;
    vol->GetMasterVolumeLevel(&db);
    vol->GetMasterVolumeLevelScalar(&scalar);
    vol->GetMute(&mute);
    j["db"] = db;
    j["percent"] = std::lround(scalar * 100.0f);
    j["muted"] = mute != FALSE;
    return j;
}

bool isFloat32(const WAVEFORMATEX& f) {
    if (f.wBitsPerSample != 32)
        return false;
    if (f.wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        return true;
    // The shared-mode mix format is normally "extensible" with the float subtype, whose first field is 3.
    return f.wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
           reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(f).SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT;
}

// Plain WASAPI shared capture at the device's own format, with no conversion. `raw` asks Windows to leave out
// the driver's signal processing.
void captureDirect(IMMDevice* dev, bool raw, const std::atomic<bool>& stop, Take& take) {
    const ComScope com;
    auto fail = [&take](const char* what, HRESULT hr) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s failed (0x%08lX)", what, static_cast<unsigned long>(hr));
        take.error = buf;
    };
    ComPtr<IAudioClient2> client;
    HRESULT hr = dev->Activate(__uuidof(IAudioClient2), CLSCTX_ALL, nullptr,
                               reinterpret_cast<void**>(client.GetAddressOf()));
    if (FAILED(hr))
        return fail("opening the device", hr);
    if (raw) {
        AudioClientProperties p{};
        p.cbSize = sizeof(p);
        p.eCategory = AudioCategory_Other;
        p.Options = AUDCLNT_STREAMOPTIONS_RAW;
        hr = client->SetClientProperties(&p);
        if (FAILED(hr))
            return fail("asking for the raw stream", hr);
    }
    WAVEFORMATEX* mix = nullptr;
    hr = client->GetMixFormat(&mix);
    if (FAILED(hr))
        return fail("reading the device format", hr);
    const WAVEFORMATEX format = *mix;
    const bool isFloat = isFloat32(*mix);
    hr = isFloat ? client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 10'000'000 /* 1 s */, 0, mix, nullptr)
                 : E_FAIL;
    CoTaskMemFree(mix);
    if (!isFloat) {
        take.error = "the shared mix format is not 32-bit float";
        return;
    }
    if (FAILED(hr))
        return fail("starting the stream", hr);
    ComPtr<IAudioCaptureClient> capture;
    hr = client->GetService(IID_PPV_ARGS(&capture));
    if (SUCCEEDED(hr))
        hr = client->Start();
    if (FAILED(hr))
        return fail("starting the stream", hr);

    take.audio.channels = format.nChannels;
    take.audio.sampleRate = format.nSamplesPerSec;
    uint32_t gaps = 0;
    bool first = true;
    while (!stop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        UINT32 next = 0;
        while (SUCCEEDED(hr = capture->GetNextPacketSize(&next)) && next > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr)))
                break;
            const size_t n = static_cast<size_t>(frames) * format.nChannels;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                take.audio.samples.insert(take.audio.samples.end(), n, 0.0f);
            } else {
                const auto* f = reinterpret_cast<const float*>(data);
                take.audio.samples.insert(take.audio.samples.end(), f, f + n);
            }
            if ((flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) && !first)
                ++gaps;
            first = false;
            capture->ReleaseBuffer(frames);
        }
        if (FAILED(hr)) {
            fail("reading the stream", hr);
            break;
        }
    }
    client->Stop();
    take.detail = std::to_string(format.nSamplesPerSec) + " Hz, " + std::to_string(format.nChannels) +
                  " ch, 32-bit float, " + std::to_string(gaps) + " gaps";
}

// The app's own path: the engine with the microphone as source, gate off, monitoring off (silent output),
// read from the PRE tap.
struct AppCapture {
    Engine engine;
    std::unique_ptr<TapRing> pre;

    bool start(BackendKind backend, const std::wstring& deviceName, uint32_t block, Take& take) {
        AudioConfig cfg;
        cfg.backend = backend;
        cfg.bufferFrames = block;
        cfg.capture = true;
        std::vector<DeviceInfo> devices;
        std::string error;
        if (!MiniaudioBackend::enumerate(devices, error)) {
            take.error = error;
            return false;
        }
        const std::string wanted = narrow(deviceName.c_str());
        for (const DeviceInfo& d : devices)
            if (d.isInput && d.name == wanted)
                cfg.inputDeviceId = d.id;
        if (cfg.inputDeviceId.empty()) {
            take.error = "the app does not list '" + wanted + "'";
            return false;
        }
        if (!engine.open(cfg, take.error) || !engine.start(take.error))
            return false;
        pre = std::make_unique<TapRing>(engine.sampleRate() * 2);
        auto snap = std::make_unique<ChainSnapshot>();
        snap->preTaps.push_back(pre.get());
        engine.publishChain(std::move(snap));
        engine.setMonitorMic(false);
        engine.setSource(SourceKind::Mic);
        take.audio.channels = 2;
        take.audio.sampleRate = engine.sampleRate();
        return true;
    }

    void drain(Take& take) {
        float buf[4096];
        for (size_t n; (n = pre->ring.read(buf, std::size(buf))) > 0;)
            take.audio.samples.insert(take.audio.samples.end(), buf, buf + n);
        engine.collectGarbage();
    }

    void finish(Take& take) {
        drain(take);
        take.detail = engine.describeBackend() + "; tap dropped " + std::to_string(pre->droppedFrames.load());
        engine.close();
    }
};

// Levels over 50 ms windows. The quiet tenth of the windows stands for the noise floor.
nlohmann::json levels(const PcmAudio& a) {
    nlohmann::json j;
    const size_t frames = a.frames(), ch = a.channels;
    const size_t window = a.sampleRate / 20;
    if (frames < window || window == 0)
        return j;
    double peak = 0.0, maxChannelDiff = 0.0;
    std::vector<double> rms;
    for (size_t start = 0; start + window <= frames; start += window) {
        double sum = 0.0;
        for (size_t i = start; i < start + window; ++i) {
            for (size_t c = 0; c < ch; ++c) {
                const double v = a.samples[i * ch + c];
                sum += v * v;
                peak = std::max(peak, std::fabs(v));
                maxChannelDiff = std::max(maxChannelDiff, std::fabs(v - a.samples[i * ch]));
            }
        }
        rms.push_back(std::sqrt(sum / static_cast<double>(window * ch)));
    }
    std::sort(rms.begin(), rms.end());
    j["seconds"] = static_cast<double>(frames) / a.sampleRate;
    j["peakDbfs"] = linearToDbfs(peak);
    j["floorDbfs"] = linearToDbfs(rms[rms.size() / 10]);
    j["medianDbfs"] = linearToDbfs(rms[rms.size() / 2]);
    j["loudDbfs"] = linearToDbfs(rms[rms.size() * 9 / 10]);
    j["channelsDiffer"] = maxChannelDiff > 1e-6;
    return j;
}

int runCapture(const CaptureOptions& o) {
    bool shared = false, raw = false, app = false, exclusive = false;
    for (size_t pos = 0; pos <= o.modes.size();) {
        const size_t end = std::min(o.modes.find(',', pos), o.modes.size());
        const std::string m = o.modes.substr(pos, end - pos);
        pos = end + 1;
        if (m == "shared")
            shared = true;
        else if (m == "raw")
            raw = true;
        else if (m == "app")
            app = true;
        else if (m == "app-exclusive")
            exclusive = true;
        else {
            std::fprintf(stderr, "error: unknown mode '%s' (shared, raw, app, app-exclusive)\n", m.c_str());
            return 2;
        }
    }
    if (exclusive && (shared || raw || app)) {
        std::fprintf(stderr, "error: app-exclusive takes the device for itself; run it on its own\n");
        return 2;
    }

    const ComScope com;
    std::wstring name;
    std::string error;
    ComPtr<IMMDevice> mic = findMicrophone(o.device, name, error);
    if (!mic) {
        std::fprintf(stderr, "error: %s\n", error.c_str());
        return 2;
    }

    nlohmann::json report;
    report["device"] = narrow(name.c_str());
    report["inputLevelBefore"] = endpointLevel(mic.Get());

    Take sharedTake{"shared"}, rawTake{"raw"}, appTake{exclusive ? "app-exclusive" : "app"};
    std::atomic<bool> stop{false};
    std::vector<std::thread> threads;
    if (shared)
        threads.emplace_back(captureDirect, mic.Get(), false, std::cref(stop), std::ref(sharedTake));
    if (raw)
        threads.emplace_back(captureDirect, mic.Get(), true, std::cref(stop), std::ref(rawTake));
    AppCapture appCapture;
    const bool appRunning = (app || exclusive) && appCapture.start(exclusive ? BackendKind::WasapiExclusive
                                                                             : BackendKind::WasapiShared,
                                                                   name, o.block, appTake);

    std::fprintf(stderr, "Recording from %s. STAY QUIET for %u seconds.\n", narrow(name.c_str()).c_str(),
                 o.quietSeconds);
    const auto begin = std::chrono::steady_clock::now();
    bool prompted = false;
    while (std::chrono::steady_clock::now() - begin < std::chrono::seconds(o.seconds)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (appRunning)
            appCapture.drain(appTake);
        if (!prompted && std::chrono::steady_clock::now() - begin >= std::chrono::seconds(o.quietSeconds)) {
            std::fprintf(stderr, "Now SPEAK.\n");
            prompted = true;
        }
    }
    stop.store(true);
    for (auto& t : threads)
        t.join();
    if (appRunning)
        appCapture.finish(appTake);
    std::fprintf(stderr, "Done.\n");
    report["inputLevelAfter"] = endpointLevel(mic.Get());

    int code = 0;
    const std::filesystem::path dir = fromUtf8(o.outDir);
    std::vector<std::pair<bool, Take*>> takes{
        {shared, &sharedTake}, {raw, &rawTake}, {app || exclusive, &appTake}};
    for (auto& [wanted, take] : takes) {
        if (!wanted)
            continue;
        nlohmann::json j;
        const auto file = dir / (take->mode + ".wav");
        std::string writeError;
        if (take->error.empty() && take->audio.samples.empty())
            take->error = "no audio arrived";
        if (take->error.empty() && !writeWav(file, take->audio, WavFormat::F32, writeError))
            take->error = writeError;
        if (take->error.empty()) {
            j = levels(take->audio);
            j["file"] = toUtf8(file);
            j["detail"] = take->detail;
        } else {
            j["error"] = take->error;
            code = 1;
        }
        report["takes"][take->mode] = j;
    }
    std::cout << report.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
    return code;
}

} // namespace

void addCaptureCommand(CLI::App& app, int& exitCode) {
    auto* cmd = app.add_subcommand(
        "capture",
        "Record a microphone to WAV through the app's path and through plain WASAPI, for comparison");
    auto o = std::make_shared<CaptureOptions>();
    cmd->add_option("--modes", o->modes, "Comma list: shared, raw, app, app-exclusive (alone)")
        ->capture_default_str();
    cmd->add_option("--device", o->device, "Part of the microphone's name (default: the Windows default)");
    cmd->add_option("--out", o->outDir, "Folder for the WAV files")->capture_default_str();
    cmd->add_option("--seconds", o->seconds, "Length of the recording")->capture_default_str();
    cmd->add_option("--quiet", o->quietSeconds, "Quiet time before the prompt to speak")
        ->capture_default_str();
    cmd->add_option("--block", o->block, "Buffer size of the app path, in frames")->capture_default_str();
    cmd->callback([&exitCode, o] { exitCode = runCapture(*o); });
}

} // namespace dsptb::cli
