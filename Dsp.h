// Dsp.h - StutterBack core DSP.
// Pure C++17 with no JUCE dependency, so it can be unit-tested on its own.
//
// Pipeline (all offline, on a captured clip):
//   capture -> trim silence -> stutter -> reverse reverb -> output clip
//
// Output clip layout:  [ reversed reverb swell ][ stuttered word ]
// "wordStart" is the sample index where the stuttered word begins, so the
// swell always lands right before it.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sb
{
using Channel = std::vector<float>;

struct Audio
{
    Channel l, r;
    size_t size() const { return l.size(); }
    bool empty() const { return l.empty(); }
    void resize(size_t n) { l.assign(n, 0.0f); r.assign(n, 0.0f); }
};

struct Settings
{
    double sampleRate = 44100.0;
    double bpm        = 120.0;

    bool   stutterOn  = true;
    int    repeats    = 3;       // 1..16
    int    rateIndex  = 2;       // 0=1/4  1=1/8  2=1/16  3=1/32
    float  fadeIn     = 0.0f;    // 0..1  (first repeat quiet -> last repeat full)

    bool   verbOn     = true;
    float  size       = 0.6f;    // 0..1  reverb length
    float  mix        = 0.7f;    // 0..1  swell level relative to the word

    float  outputGain = 1.0f;    // linear
};

struct Result
{
    Audio  audio;
    size_t wordStart = 0;        // where the (stuttered) word begins in `audio`
};

inline float clamp01(float v) { return std::min(1.0f, std::max(0.0f, v)); }

inline float peakOf(const Audio& a)
{
    float p = 0.0f;
    for (size_t i = 0; i < a.size(); ++i)
        p = std::max(p, std::max(std::fabs(a.l[i]), std::fabs(a.r[i])));
    return p;
}

// ---------------------------------------------------------------- trimming
// Removes silence before/after the captured word (about -50 dBFS threshold),
// keeping a few ms of pre-roll and a little tail so nothing is clipped off.
inline Audio trimSilence(const Audio& in, double sr, float threshold = 0.003f)
{
    size_t first = in.size(), last = 0;
    for (size_t i = 0; i < in.size(); ++i)
    {
        if (std::max(std::fabs(in.l[i]), std::fabs(in.r[i])) > threshold)
        {
            first = std::min(first, i);
            last  = i;
        }
    }
    if (first >= in.size())
        return {};                                   // all silence

    const size_t pre  = (size_t) std::llround(0.005 * sr);
    const size_t post = (size_t) std::llround(0.020 * sr);
    first = first > pre ? first - pre : 0;
    last  = std::min(in.size() - 1, last + post);

    Audio out;
    out.l.assign(in.l.begin() + (long) first, in.l.begin() + (long) last + 1);
    out.r.assign(in.r.begin() + (long) first, in.r.begin() + (long) last + 1);
    return out;
}

// ----------------------------------------------------------------- stutter
inline size_t sliceLengthSamples(const Settings& s, size_t available)
{
    static const double beats[4] = { 1.0, 0.5, 0.25, 0.125 };   // 1/4 1/8 1/16 1/32
    const int    idx = std::min(3, std::max(0, s.rateIndex));
    const double bpm = std::min(300.0, std::max(20.0, s.bpm));
    const size_t len = (size_t) std::llround(60.0 / bpm * beats[idx] * s.sampleRate);
    return std::max<size_t>(1, std::min(len, available));
}

// Repeats the first slice of the word `repeats` times (tempo-synced length),
// then plays the full word. Each repeat has a 3 ms edge fade so it never clicks.
inline Audio stutter(const Audio& in, const Settings& s)
{
    if (in.empty() || !s.stutterOn || s.repeats < 1)
        return in;

    const size_t slice = sliceLengthSamples(s, in.size());
    const size_t reps  = (size_t) std::min(64, s.repeats);
    const size_t edge  = std::min(slice / 4, (size_t) std::llround(0.003 * s.sampleRate));
    const float  fade  = clamp01(s.fadeIn);

    Audio out;
    out.resize(slice * reps + in.size());

    for (size_t k = 0; k < reps; ++k)
    {
        const float t    = reps > 1 ? (float) k / (float) (reps - 1) : 1.0f;
        const float gain = (1.0f - 0.9f * fade) + 0.9f * fade * t;

        for (size_t i = 0; i < slice; ++i)
        {
            float env = 1.0f;
            if (i < edge)                 env = (float) i / (float) edge;
            else if (i >= slice - edge)   env = (float) (slice - 1 - i) / (float) edge;

            out.l[k * slice + i] = in.l[i] * gain * env;
            out.r[k * slice + i] = in.r[i] * gain * env;
        }
    }

    const size_t off = slice * reps;
    for (size_t i = 0; i < in.size(); ++i)
    {
        out.l[off + i] = in.l[i];
        out.r[off + i] = in.r[i];
    }
    return out;
}

// ------------------------------------------------------------------ reverb
// Small Freeverb-style reverb (8 parallel combs + 4 series allpasses per side).
class Comb
{
public:
    void init(size_t n) { buf.assign(n, 0.0f); idx = 0; store = 0.0f; }
    inline float process(float x, float fb, float damp)
    {
        const float y = buf[idx];
        store = y * (1.0f - damp) + store * damp;
        buf[idx] = x + store * fb;
        if (++idx >= buf.size()) idx = 0;
        return y;
    }
private:
    std::vector<float> buf;
    size_t idx = 0;
    float  store = 0.0f;
};

class Allpass
{
public:
    void init(size_t n) { buf.assign(n, 0.0f); idx = 0; }
    inline float process(float x)
    {
        const float b = buf[idx];
        const float y = -x + b;
        buf[idx] = x + b * 0.5f;
        if (++idx >= buf.size()) idx = 0;
        return y;
    }
private:
    std::vector<float> buf;
    size_t idx = 0;
};

// Wet-only reverb of `in` (same length as `in`).
inline Audio reverbWet(const Audio& in, double sr, float feedback, float damp)
{
    static const int combT[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
    static const int apT[4]   = { 556, 441, 341, 225 };
    const int    spread = 23;                       // decorrelates left/right
    const double k      = sr / 44100.0;
    auto len = [&](int t) { return (size_t) std::max(1LL, std::llround((double) t * k)); };

    Audio out;
    out.resize(in.size());
    Channel* outCh[2] = { &out.l, &out.r };

    for (int ch = 0; ch < 2; ++ch)
    {
        std::vector<Comb>    combs(8);
        std::vector<Allpass> aps(4);
        for (int i = 0; i < 8; ++i) combs[(size_t) i].init(len(combT[i] + ch * spread));
        for (int i = 0; i < 4; ++i) aps[(size_t) i].init(len(apT[i] + ch * spread));

        Channel& o = *outCh[ch];
        for (size_t n = 0; n < in.size(); ++n)
        {
            const float x = (in.l[n] + in.r[n]) * 0.015f;
            float sum = 0.0f;
            for (auto& c : combs) sum += c.process(x, feedback, damp);
            for (auto& a : aps)   sum  = a.process(sum);
            o[n] = sum * 3.0f;
        }
    }
    return out;
}

// Rough RT60 of the reverb for a given feedback, in seconds (clamped 0.3..6).
inline double tailSeconds(float feedback)
{
    const double dbPerLoop = -20.0 * std::log10((double) feedback);
    const double loops     = 60.0 / std::max(0.01, dbPerLoop);
    return std::min(6.0, std::max(0.3, loops * 0.0308));
}

// Reverb the clip (plus room for its tail), then reverse the whole thing.
// Result is longer than the input by the tail length and swells *up to* the
// start of the original audio.
inline Audio reverseReverb(const Audio& x, const Settings& s)
{
    const float  fb   = 0.7f + 0.28f * clamp01(s.size);
    const size_t tail = (size_t) std::llround(tailSeconds(fb) * s.sampleRate);

    Audio padded;
    padded.resize(x.size() + tail);
    std::copy(x.l.begin(), x.l.end(), padded.l.begin());
    std::copy(x.r.begin(), x.r.end(), padded.r.begin());

    Audio wet = reverbWet(padded, s.sampleRate, fb, 0.2f);
    std::reverse(wet.l.begin(), wet.l.end());
    std::reverse(wet.r.begin(), wet.r.end());

    const size_t f = std::min((size_t) std::llround(0.02 * s.sampleRate), wet.size());
    for (size_t i = 0; i < f; ++i)                   // 20 ms fade-in, no click
    {
        const float g = (float) i / (float) f;
        wet.l[i] *= g;
        wet.r[i] *= g;
    }
    return wet;
}

// ------------------------------------------------------------------ render
inline Result render(const Audio& captured, const Settings& s)
{
    Result res;

    const Audio word = trimSilence(captured, s.sampleRate);
    if (word.empty())
        return res;

    Audio x = stutter(word, s);

    if (s.verbOn)
    {
        Audio r = reverseReverb(x, s);

        // Level the swell against the word so "mix" behaves the same at any size.
        const float pr = peakOf(r), px = peakOf(x);
        const float g  = pr > 1e-9f ? (px / pr) * clamp01(s.mix) : 0.0f;

        res.wordStart = r.size();
        res.audio.resize(r.size() + x.size());
        for (size_t i = 0; i < r.size(); ++i)
        {
            res.audio.l[i] = r.l[i] * g;
            res.audio.r[i] = r.r[i] * g;
        }
        for (size_t i = 0; i < x.size(); ++i)
        {
            res.audio.l[r.size() + i] = x.l[i];
            res.audio.r[r.size() + i] = x.r[i];
        }
    }
    else
    {
        res.audio     = std::move(x);
        res.wordStart = 0;
    }

    // Output gain, then a safety scale so the clip can never exceed 0 dBFS.
    for (size_t i = 0; i < res.audio.size(); ++i)
    {
        res.audio.l[i] *= s.outputGain;
        res.audio.r[i] *= s.outputGain;
    }
    const float p = peakOf(res.audio);
    if (p > 0.99f)
    {
        const float g = 0.99f / p;
        for (size_t i = 0; i < res.audio.size(); ++i)
        {
            res.audio.l[i] *= g;
            res.audio.r[i] *= g;
        }
    }
    return res;
}

// --------------------------------------------------------------------- WAV
// Encodes stereo 24-bit PCM WAV into memory (caller writes the bytes to disk).
inline std::vector<uint8_t> encodeWav24(const Audio& a, uint32_t sampleRate)
{
    const uint32_t n         = (uint32_t) a.size();
    const uint32_t dataBytes = n * 2u * 3u;

    std::vector<uint8_t> b;
    b.reserve(44u + dataBytes);

    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back((uint8_t) ((v >> (8 * i)) & 0xff)); };
    auto u16 = [&](uint16_t v) { for (int i = 0; i < 2; ++i) b.push_back((uint8_t) ((v >> (8 * i)) & 0xff)); };
    auto tag = [&](const char* t) { for (int i = 0; i < 4; ++i) b.push_back((uint8_t) t[i]); };

    tag("RIFF"); u32(36u + dataBytes); tag("WAVE");
    tag("fmt "); u32(16); u16(1); u16(2); u32(sampleRate); u32(sampleRate * 2u * 3u); u16(6); u16(24);
    tag("data"); u32(dataBytes);

    for (uint32_t i = 0; i < n; ++i)
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            const float v = std::min(1.0f, std::max(-1.0f, ch == 0 ? a.l[i] : a.r[i]));
            const int32_t q = (int32_t) std::lrintf(v * 8388607.0f);
            b.push_back((uint8_t) (q & 0xff));
            b.push_back((uint8_t) ((q >> 8) & 0xff));
            b.push_back((uint8_t) ((q >> 16) & 0xff));
        }
    }
    return b;
}

} // namespace sb
