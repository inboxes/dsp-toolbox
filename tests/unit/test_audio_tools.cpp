#include <doctest/doctest.h>

#include <MeterBallistics.h>
#include <dsptb/core/analysis.hpp>
#include <dsptb/core/audio_io.hpp>
#include <dsptb/core/chain.hpp>
#include <dsptb/core/levels.hpp>
#include <dsptb/core/signal_gen.hpp>

#include <cmath>
#include <filesystem>

namespace fs = std::filesystem;
using namespace dsptb;

namespace {
fs::path tempFile(const char* name) {
    const fs::path dir = fs::temp_directory_path() / "dsptb_test_audio";
    fs::create_directories(dir);
    return dir / name;
}
} // namespace

TEST_CASE("generator: 1 kHz sine at -6 dBFS measures -6.00 peak and -9.01 RMS") {
    GenParams p;
    p.type = SignalType::Sine;
    p.freq = 1000.0;
    p.dbfs = -6.0;
    const PcmAudio a = generateSignal(p);
    CHECK(a.channels == 2);
    CHECK(a.frames() == 5 * 48000);
    const AnalysisResult r = analyze(a);
    CHECK(std::fabs(r.peakDbfs - (-6.0)) < 0.01);
    CHECK(std::fabs(r.rmsDbfs - (-9.01)) < 0.02);
    CHECK(std::fabs(r.perChannel[0].dc) < 1e-6);
    CHECK(r.perChannel[0].onsetSample == 1); // sin(0) = 0, so the first non-zero frame is 1
}

TEST_CASE("generator: noise and pink hit the requested RMS and are deterministic") {
    GenParams p;
    p.dbfs = -20.0;
    p.seconds = 4.0;
    p.type = SignalType::Noise;
    const PcmAudio n1 = generateSignal(p);
    const PcmAudio n2 = generateSignal(p);
    CHECK(n1.samples == n2.samples);
    CHECK(std::fabs(analyze(n1).rmsDbfs - (-20.0)) < 0.1);
    p.seed = 2;
    CHECK(generateSignal(p).samples != n1.samples);

    p.type = SignalType::Pink;
    CHECK(std::fabs(analyze(generateSignal(p)).rmsDbfs - (-20.0)) < 0.001);
}

TEST_CASE("generator: impulse, clicks, silence, sweep and channel count") {
    GenParams p;
    p.type = SignalType::Impulse;
    p.dbfs = 0.0;
    p.seconds = 1.0;
    p.channels = 1;
    PcmAudio imp = generateSignal(p);
    CHECK(imp.channels == 1);
    const AnalysisResult ir = analyze(imp);
    CHECK(ir.perChannel[0].onsetSample == 4800);
    CHECK(ir.perChannel[0].peakDbfs == doctest::Approx(0.0));

    p.type = SignalType::Clicks;
    p.bpm = 120.0; // every 0.5 s
    p.seconds = 2.0;
    PcmAudio clicks = generateSignal(p);
    int count = 0;
    for (size_t i = 0; i < clicks.frames(); ++i)
        count += clicks.at(i, 0) != 0.0f;
    CHECK(count == 4);
    CHECK(clicks.at(0, 0) != 0.0f);
    CHECK(clicks.at(24000, 0) != 0.0f);

    p.type = SignalType::Silence;
    const AnalysisResult sr = analyze(generateSignal(p));
    CHECK(sr.peakDbfs == kDbfsFloor);
    CHECK(sr.perChannel[0].onsetSample == -1);

    p.type = SignalType::Sweep;
    p.freq = 100.0;
    p.freqEnd = 10000.0;
    p.dbfs = -3.0;
    p.seconds = 1.0;
    CHECK(std::fabs(analyze(generateSignal(p)).peakDbfs - (-3.0)) < 0.05);

    SignalType t;
    CHECK(parseSignalType("pink", t));
    CHECK(t == SignalType::Pink);
    CHECK_FALSE(parseSignalType("banana", t));
}

TEST_CASE("analysis: ranges and per-window RMS") {
    PcmAudio a;
    a.channels = 1;
    a.sampleRate = 1000;
    a.samples.assign(1000, 0.0f);
    for (size_t i = 500; i < 1000; ++i)
        a.samples[i] = 0.5f; // second half is -6 dBFS DC
    AnalysisOptions o;
    o.windowMs = 500.0;
    const AnalysisResult r = analyze(a, o);
    REQUIRE(r.windowRmsDbfs.size() == 2);
    CHECK(r.windowRmsDbfs[0][0] == kDbfsFloor);
    CHECK(std::fabs(r.windowRmsDbfs[1][0] - (-6.02)) < 0.01);
    CHECK(r.perChannel[0].onsetSample == 500);

    AnalysisOptions range;
    range.startSeconds = 0.5;
    const AnalysisResult tail = analyze(a, range);
    CHECK(tail.frames == 500);
    CHECK(tail.perChannel[0].onsetSample == 0);
    CHECK(std::fabs(tail.perChannel[0].dc - 0.5) < 1e-9);
}

TEST_CASE("wav round trip: f32 exact, s24 and s16 within one LSB, dither is deterministic") {
    GenParams p;
    p.seconds = 0.5;
    p.dbfs = -3.0;
    p.channels = 2;
    const PcmAudio src = generateSignal(p);
    std::string err;

    const fs::path f32 = tempFile("rt_f32.wav");
    REQUIRE(writeWav(f32, src, WavFormat::F32, err));
    PcmAudio back;
    REQUIRE(readPcm(f32, back, err));
    CHECK(back.channels == 2);
    CHECK(back.sampleRate == 48000);
    CHECK(back.samples == src.samples); // bit exact

    const fs::path s24 = tempFile("rt_s24.wav");
    REQUIRE(writeWav(s24, src, WavFormat::S24, err));
    REQUIRE(readPcm(s24, back, err));
    CHECK(compareAudio(src, back).maxAbsDiff < 2.0 / 8388608.0);

    const fs::path s16 = tempFile("rt_s16.wav");
    REQUIRE(writeWav(s16, src, WavFormat::S16, err));
    REQUIRE(readPcm(s16, back, err));
    CHECK(compareAudio(src, back).maxAbsDiff < 2.0 / 32768.0);

    const fs::path d1 = tempFile("rt_d1.wav"), d2 = tempFile("rt_d2.wav");
    REQUIRE(writeWav(d1, src, WavFormat::S16, err, true));
    REQUIRE(writeWav(d2, src, WavFormat::S16, err, true));
    PcmAudio da, db;
    REQUIRE(readPcm(d1, da, err));
    REQUIRE(readPcm(d2, db, err));
    CHECK(da.samples == db.samples);
    CHECK(da.samples != back.samples); // dither actually changed something
    // Noise shaping moves the dither up in frequency, so single samples may be off by several steps.
    CHECK(compareAudio(src, da).maxAbsDiff < 12.0 / 32768.0);

    WavFormat f;
    CHECK(parseWavFormat("s24", f));
    CHECK_FALSE(parseWavFormat("mp3", f));
}

TEST_CASE("decode: mono is duplicated, rate is converted, missing file reports an error") {
    GenParams p;
    p.channels = 1;
    p.sampleRate = 44100;
    p.seconds = 1.0;
    p.dbfs = -6.0;
    const PcmAudio mono = generateSignal(p);
    std::string err;
    const fs::path f = tempFile("mono44.wav");
    REQUIRE(writeWav(f, mono, WavFormat::F32, err));

    AudioBuffer same;
    REQUIRE(decodeToStereo(f, 0, same, err));
    CHECK(same.sampleRate == 44100);
    CHECK(same.frames() == 44100);
    bool identical = true;
    for (size_t i = 0; i < same.frames(); ++i)
        if (same.ch[0][i] != mono.samples[i] || same.ch[1][i] != mono.samples[i])
            identical = false;
    CHECK(identical); // duplicated at unity gain, no -3 dB pan law

    AudioBuffer up;
    REQUIRE(decodeToStereo(f, 48000, up, err));
    CHECK(up.sampleRate == 48000);
    CHECK(std::llabs(static_cast<long long>(up.frames()) - 48000) <= 2);
    float peak = 0.0f;
    for (float v : up.ch[0])
        peak = std::max(peak, std::fabs(v));
    CHECK(std::fabs(20.0 * std::log10(peak) - (-6.0)) < 0.2); // resampling keeps the level

    AudioBuffer none;
    CHECK_FALSE(decodeToStereo(tempFile("does_not_exist.wav"), 0, none, err));
    CHECK_FALSE(err.empty());
}

TEST_CASE("decode: 44.1 to 48 kHz keeps the level up to 20 kHz and adds nothing audible") {
    for (const double freq : {1000.0, 10000.0, 15000.0, 18000.0, 20000.0}) {
        CAPTURE(freq);
        GenParams p;
        p.sampleRate = 44100;
        p.seconds = 1.0;
        p.dbfs = -6.0;
        p.freq = freq;
        std::string err;
        const fs::path f = tempFile("tone44.wav");
        REQUIRE(writeWav(f, generateSignal(p), WavFormat::F32, err));
        AudioBuffer out;
        REQUIRE(decodeToStereo(f, 48000, out, err));
        REQUIRE(out.frames() == 48000);

        // Least-squares fit of a sine at that frequency, away from the ends; what is left over is error.
        constexpr size_t kBegin = 4800, kEnd = 43200;
        const double w = 2.0 * 3.14159265358979323846 * freq / 48000.0;
        double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0;
        for (size_t i = kBegin; i < kEnd; ++i) {
            const double s = std::sin(w * i), c = std::cos(w * i), y = out.ch[0][i];
            ss += s * s;
            cc += c * c;
            sc += s * c;
            ys += y * s;
            yc += y * c;
        }
        const double det = ss * cc - sc * sc;
        const double a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
        double residual = 0;
        for (size_t i = kBegin; i < kEnd; ++i) {
            const double r = out.ch[0][i] - a * std::sin(w * i) - b * std::cos(w * i);
            residual += r * r;
        }
        const double level = 20.0 * std::log10(std::hypot(a, b));
        const double error = 10.0 * std::log10(residual / (kEnd - kBegin) + 1e-30);
        CHECK(std::fabs(level - (-6.0)) < 0.1);
        CHECK(error < -90.0);
    }
}

TEST_CASE("downmix: 5.1 puts the centre at -3 dB in both ears and drops the LFE") {
    PcmAudio six;
    six.channels = 6;
    six.sampleRate = 48000;
    six.samples.assign(6 * 4, 0.0f);
    // frame 0: centre only; frame 1: LFE only; frame 2: back-left only; frame 3: back-right only
    six.samples[0 * 6 + 2] = 1.0f;
    six.samples[1 * 6 + 3] = 1.0f;
    six.samples[2 * 6 + 4] = 1.0f;
    six.samples[3 * 6 + 5] = 1.0f;
    const AudioBuffer st = pcmToStereo(six);
    CHECK(st.ch[0][0] == doctest::Approx(0.70710678f));
    CHECK(st.ch[1][0] == doctest::Approx(0.70710678f));
    CHECK(st.ch[0][1] == 0.0f);
    CHECK(st.ch[1][1] == 0.0f);
    CHECK(st.ch[0][2] == doctest::Approx(0.70710678f));
    CHECK(st.ch[1][2] == 0.0f);
    CHECK(st.ch[0][3] == 0.0f);
    CHECK(st.ch[1][3] == doctest::Approx(0.70710678f));
}

TEST_CASE("compare: reports shape mismatches and the largest difference") {
    PcmAudio a;
    a.channels = 1;
    a.sampleRate = 48000;
    a.samples = {0.0f, 0.5f, -0.25f};
    PcmAudio b = a;
    CHECK(compareAudio(a, b).maxAbsDiff == 0.0);
    CHECK(compareAudio(a, b).shapeMatches);
    b.samples[2] = 0.25f;
    const CompareResult r = compareAudio(a, b);
    CHECK(r.maxAbsDiff == doctest::Approx(0.5));
    CHECK(r.firstDiffFrame == 2);
    b.samples.push_back(0.0f);
    CHECK_FALSE(compareAudio(a, b).shapeMatches);
}

TEST_CASE("overview: min/max per column of the mono mix") {
    AudioBuffer buf;
    buf.sampleRate = 48000;
    buf.resize(1000);
    for (size_t i = 0; i < 1000; ++i)
        buf.ch[0][i] = buf.ch[1][i] = (i < 500 ? 0.25f : -0.5f);
    const WaveformOverview o = computeOverview(buf, 10);
    REQUIRE(o.minimum.size() == 10);
    CHECK(o.framesPerColumn == 100);
    CHECK(o.maximum[0] == 0.25f);
    CHECK(o.minimum[9] == -0.5f);
}

TEST_CASE("record ring: dropped frames come back as silence, so later audio stays in time") {
    TapRing ring(100);
    ring.fillsGaps = true;
    const size_t room = ring.ring.freeSpace() / 2;
    std::vector<float> ones(room, 1.0f), lost(10, 0.5f), after(10, 0.25f);
    ring.push(ones.data(), ones.data(), static_cast<uint32_t>(room)); // full
    ring.push(lost.data(), lost.data(), 10);                          // dropped
    CHECK(ring.droppedFrames.load() == 10);
    std::vector<float> read(room * 2);
    CHECK(ring.ring.read(read.data(), read.size()) == room * 2);
    ring.push(after.data(), after.data(), 10);
    std::vector<float> next(40);
    REQUIRE(ring.ring.read(next.data(), next.size()) == 40);
    CHECK(next[0] == 0.0f);
    CHECK(next[19] == 0.0f);
    CHECK(next[20] == 0.25f);
}

TEST_CASE("16-bit dither: repeatable, and resolves a signal below one step") {
    PcmAudio quiet;
    quiet.channels = 1;
    quiet.sampleRate = 48000;
    quiet.samples.assign(48000, 0.3f / 32768.0f);
    std::string err;
    const fs::path a = tempFile("dither_a.wav"), b = tempFile("dither_b.wav");
    REQUIRE(writeWav(a, quiet, WavFormat::S16, err, true));
    REQUIRE(writeWav(b, quiet, WavFormat::S16, err, true));
    PcmAudio ra, rb;
    REQUIRE(readPcm(a, ra, err));
    REQUIRE(readPcm(b, rb, err));
    CHECK(ra.samples == rb.samples);
    double mean = 0.0;
    for (float v : ra.samples)
        mean += v;
    CHECK(mean / static_cast<double>(ra.samples.size()) * 32768.0 == doctest::Approx(0.3).epsilon(0.1));
}

TEST_CASE("meter: a level holds for one buffer, then falls 36 dB a second to the floor") {
    audacity::LevelState level;
    audacity::maybeBumpUp(level, 1.0f, 0.01f);
    CHECK(level.db == doctest::Approx(0.0f));
    audacity::decay(level, 0.01f); // held
    CHECK(level.db == doctest::Approx(0.0f));
    audacity::decay(level, 0.5f);
    CHECK(level.db == doctest::Approx(-18.0f));
    audacity::maybeBumpUp(level, 0.01f, 0.01f); // -40 dB does not lower a higher reading
    CHECK(level.db == doctest::Approx(-18.0f));
    audacity::decay(level, 10.0f);
    CHECK(level.db == doctest::Approx(audacity::leastDb));
}

TEST_CASE("meter: the accumulator keeps the loudest block until it is read") {
    dsptb::LevelAccumulator acc;
    const float loud[4] = {0.0f, -0.8f, 0.8f, 0.0f}, quiet[4] = {0.1f, 0.1f, 0.1f, 0.1f};
    acc.add(loud, quiet, 4);
    acc.add(quiet, quiet, 4);
    const dsptb::LevelReading r = acc.take();
    CHECK(r.peak[0] == doctest::Approx(0.8f));
    CHECK(r.peak[1] == doctest::Approx(0.1f));
    CHECK(r.rms[0] == doctest::Approx(std::sqrt(0.32f)));
    CHECK(acc.take().peak[0] == 0.0f);
}
