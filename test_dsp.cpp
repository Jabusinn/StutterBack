// Build & run:  g++ -std=c++17 -O2 -Wall -Wextra -I../Source test_dsp.cpp -o test_dsp && ./test_dsp
#include "Dsp.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <random>

static int failures = 0;
#define CHECK(cond, msg)                                                      \
    do { if (!(cond)) { std::printf("FAIL: %s  (%s)\n", msg, #cond); ++failures; } \
         else        { std::printf("ok:   %s\n", msg); } } while (0)

static double rms(const sb::Channel& c, size_t a, size_t b)
{
    double s = 0; for (size_t i = a; i < b; ++i) s += (double) c[i] * c[i];
    return std::sqrt(s / (double) std::max<size_t>(1, b - a));
}

static bool allFinite(const sb::Audio& a)
{
    for (size_t i = 0; i < a.size(); ++i)
        if (!std::isfinite(a.l[i]) || !std::isfinite(a.r[i])) return false;
    return true;
}

// 0.3 s of silence, then a 0.35 s "word" (harmonics + noise, fast attack, decay), then 0.2 s silence
static sb::Audio makeWord(double sr)
{
    std::mt19937 rng(1);
    std::uniform_real_distribution<float> noise(-1.f, 1.f);
    const size_t pre = (size_t) (0.3 * sr), len = (size_t) (0.35 * sr), post = (size_t) (0.2 * sr);
    sb::Audio a; a.resize(pre + len + post);
    for (size_t i = 0; i < len; ++i)
    {
        const double t = (double) i / sr;
        const double env = std::min(1.0, t / 0.01) * std::exp(-t * 5.0);
        const double v = 0.5 * std::sin(2 * M_PI * 220 * t) + 0.25 * std::sin(2 * M_PI * 440 * t)
                       + 0.05 * noise(rng);
        a.l[pre + i] = a.r[pre + i] = (float) (v * env * 0.8);
    }
    return a;
}

int main()
{
    const double sr = 44100.0;
    const sb::Audio cap = makeWord(sr);

    // --- trim ---------------------------------------------------------------
    const sb::Audio trimmed = sb::trimSilence(cap, sr);
    CHECK(trimmed.size() < cap.size(), "trimSilence shortens clip");
    CHECK(trimmed.size() > (size_t) (0.34 * sr), "trimSilence keeps the word");
    CHECK(sb::trimSilence(sb::Audio{}, sr).empty(), "trimSilence handles empty input");
    sb::Audio silent; silent.resize(1000);
    CHECK(sb::trimSilence(silent, sr).empty(), "trimSilence returns empty for pure silence");

    // --- stutter ------------------------------------------------------------
    sb::Settings s; s.sampleRate = sr; s.bpm = 120.0; s.repeats = 3; s.rateIndex = 2;   // 1/16 @120 = 125 ms
    const size_t slice = sb::sliceLengthSamples(s, trimmed.size());
    CHECK(slice == (size_t) std::llround(0.125 * sr), "1/16 note at 120 BPM = 125 ms");
    const sb::Audio st = sb::stutter(trimmed, s);
    CHECK(st.size() == slice * 3 + trimmed.size(), "stutter length = repeats*slice + word");
    CHECK(std::fabs(st.l[slice * 3 + 1000] - trimmed.l[1000]) < 1e-9f, "full word follows the repeats unchanged");
    CHECK(std::fabs(st.l[0]) < 1e-6f, "first repeat starts at zero (edge fade, no click)");

    sb::Settings off = s; off.stutterOn = false;
    CHECK(sb::stutter(trimmed, off).size() == trimmed.size(), "stutter off passes the word through");

    sb::Settings fade = s; fade.fadeIn = 1.0f; fade.repeats = 4;
    const sb::Audio sf = sb::stutter(trimmed, fade);
    const size_t sl = sb::sliceLengthSamples(fade, trimmed.size());
    CHECK(rms(sf.l, 0, sl) < rms(sf.l, 3 * sl, 4 * sl) * 0.4, "fade-in makes early repeats quieter");

    sb::Settings one = s; one.repeats = 1;
    CHECK(sb::stutter(trimmed, one).size() == slice + trimmed.size(), "repeats = 1 works");

    // tempo changes slice length
    sb::Settings fast = s; fast.bpm = 240.0;
    CHECK(sb::sliceLengthSamples(fast, trimmed.size()) < slice, "faster BPM -> shorter slices");

    // --- reverse reverb ------------------------------------------------------
    const sb::Audio rr = sb::reverseReverb(trimmed, s);
    CHECK(rr.size() > trimmed.size(), "reverse reverb adds a tail before the word");
    CHECK(allFinite(rr), "reverse reverb output is finite");
    const size_t q = rr.size() / 4;
    const double early = rms(rr.l, 0, q), late = rms(rr.l, rr.size() - q, rr.size());
    std::printf("      swell RMS: first quarter %.5f, last quarter %.5f (x%.1f)\n", early, late, late / std::max(early, 1e-12));
    CHECK(late > early * 3.0, "swell builds toward the end (reversed tail)");

    sb::Settings bigRoom = s; bigRoom.size = 1.0f;
    sb::Settings smallRoom = s; smallRoom.size = 0.0f;
    CHECK(sb::reverseReverb(trimmed, bigRoom).size() > sb::reverseReverb(trimmed, smallRoom).size(), "bigger size -> longer swell");

    // --- full render --------------------------------------------------------
    const sb::Result res = sb::render(cap, s);
    CHECK(!res.audio.empty(), "render produces audio");
    CHECK(allFinite(res.audio), "render output is finite");
    CHECK(sb::peakOf(res.audio) <= 0.9901f, "render never exceeds 0 dBFS");
    CHECK(res.wordStart > 0 && res.wordStart < res.audio.size(), "wordStart sits inside the clip");
    CHECK(res.audio.size() == res.wordStart + st.size(), "clip = swell + stuttered word");

    sb::Settings noVerb = s; noVerb.verbOn = false;
    const sb::Result rv = sb::render(cap, noVerb);
    CHECK(rv.wordStart == 0 && rv.audio.size() == st.size(), "backverb off -> stutter only");

    sb::Settings loud = s; loud.outputGain = 50.0f;
    CHECK(sb::peakOf(sb::render(cap, loud).audio) <= 0.9901f, "huge output gain is safely limited");

    CHECK(sb::render(sb::Audio{}, s).audio.empty(), "render handles empty capture");
    CHECK(sb::render(silent, s).audio.empty(), "render handles silent capture");

    sb::Audio tiny; tiny.resize(10); tiny.l[5] = tiny.r[5] = 0.5f;
    CHECK(allFinite(sb::render(tiny, s).audio), "render survives a 10-sample capture");

    sb::Settings odd = s; odd.bpm = 0.0; odd.repeats = 99; odd.rateIndex = 77;
    CHECK(allFinite(sb::render(cap, odd).audio), "render survives out-of-range settings");

    sb::Settings sr48 = s; sr48.sampleRate = 48000.0;
    sb::Audio cap48 = makeWord(48000.0);
    CHECK(allFinite(sb::render(cap48, sr48).audio), "render works at 48 kHz");

    // --- WAV ----------------------------------------------------------------
    const auto bytes = sb::encodeWav24(res.audio, 44100);
    CHECK(bytes.size() == 44 + res.audio.size() * 6, "WAV size = header + 6 bytes per frame");
    std::ofstream("/tmp/stutterback_test.wav", std::ios::binary).write((const char*) bytes.data(), (std::streamsize) bytes.size());
    std::printf("      wrote /tmp/stutterback_test.wav (%zu frames)\n", res.audio.size());

    std::printf("\n%s (%d failure%s)\n", failures ? "TESTS FAILED" : "ALL TESTS PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
