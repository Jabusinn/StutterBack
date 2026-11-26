#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    constexpr double maxCaptureSeconds = 10.0;

    const char* const paramIds[] = { "stutterOn", "repeats", "rate", "fadeIn",
                                     "verbOn", "size", "mix", "output" };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout StutterBackProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "stutterOn", 1 }, "Stutter", true));

    layout.add(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "repeats", 1 }, "Repeats", 1, 16, 3));

    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ "rate", 1 }, "Rate",
        juce::StringArray{ "1/4", "1/8", "1/16", "1/32" }, 2));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "fadeIn", 1 }, "Fade In",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 0.0f));

    layout.add(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "verbOn", 1 }, "Backverb", true));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "size", 1 }, "Size",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 60.0f));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "mix", 1 }, "Mix",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 70.0f));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "output", 1 }, "Output",
        juce::NormalisableRange<float>(-24.0f, 6.0f, 0.1f), 0.0f));

    return layout;
}

StutterBackProcessor::StutterBackProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput ("Input",  juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "STATE", createLayout())
{
    for (auto* id : paramIds)
        apvts.addParameterListener(id, this);
}

StutterBackProcessor::~StutterBackProcessor()
{
    cancelPendingUpdate();
    for (auto* id : paramIds)
        apvts.removeParameterListener(id, this);
}

//==============================================================================
void StutterBackProcessor::prepareToPlay(double sr, int)
{
    sampleRate.store(sr);

    const int needed = (int) (sr * maxCaptureSeconds);
    const juce::SpinLock::ScopedLockType lock(captureLock);
    if (captureBuf.getNumSamples() != needed)          // don't wipe a capture on a plain transport restart
    {
        captureBuf.setSize(2, needed, false, true, false);
        capturePos.store(0);
    }
}

bool StutterBackProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    return layouts.getMainInputChannelSet()  == juce::AudioChannelSet::stereo()
        && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void StutterBackProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();

    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto bpm = pos->getBpm())
                hostBpm.store(*bpm);

    // 1) Capture: record what's flowing through (audio still passes through untouched).
    if (capturing.load())
    {
        const juce::SpinLock::ScopedTryLockType lock(captureLock);
        if (lock.isLocked())
        {
            const int wp   = capturePos.load();
            const int room = captureBuf.getNumSamples() - wp;
            const int m    = juce::jmin(n, room);

            for (int ch = 0; ch < 2; ++ch)
                if (m > 0)
                    captureBuf.copyFrom(ch, wp, buffer.getReadPointer(juce::jmin(ch, buffer.getNumChannels() - 1)), m);

            capturePos.store(wp + juce::jmax(0, m));

            if (m < n)                                  // buffer full: stop automatically
            {
                capturing.store(false);
                triggerAsyncUpdate();
            }
        }
    }

    // 2) Preview: mix the rendered clip on top of the input.
    if (previewing.load())
    {
        std::shared_ptr<const sb::Audio> res;
        {
            const juce::SpinLock::ScopedTryLockType lock(resultLock);
            if (lock.isLocked())
                res = result;
        }

        if (res != nullptr)
        {
            const int pos   = previewPos.load();
            const int total = (int) res->size();
            const int m     = juce::jmax(0, juce::jmin(n, total - pos));

            for (int i = 0; i < m; ++i)
            {
                buffer.addSample(0, i, res->l[(size_t) (pos + i)]);
                buffer.addSample(1, i, res->r[(size_t) (pos + i)]);
            }

            previewPos.store(pos + m);
            if (pos + m >= total)
                previewing.store(false);
        }
        else
        {
            previewing.store(false);
        }
    }
}

//==============================================================================
void StutterBackProcessor::setCapturing(bool shouldCapture)
{
    if (shouldCapture)
    {
        previewing.store(false);
        {
            const juce::SpinLock::ScopedLockType lock(captureLock);
            capturePos.store(0);
        }
        capturing.store(true);
    }
    else if (capturing.exchange(false))
    {
        triggerAsyncUpdate();                           // renders the clip on the message thread
    }
}

void StutterBackProcessor::startPreview()
{
    if (capturing.load())
        return;

    rebuildIfTempoChanged();
    if (! hasResult())
        return;

    previewPos.store(0);
    previewing.store(true);
}

float StutterBackProcessor::getPreviewProgress() const
{
    if (! previewing.load())
        return -1.0f;

    const juce::SpinLock::ScopedLockType lock(resultLock);
    if (result == nullptr || result->empty())
        return -1.0f;

    return (float) previewPos.load() / (float) result->size();
}

//==============================================================================
void StutterBackProcessor::rebuild()
{
    sb::Audio cap;
    {
        const juce::SpinLock::ScopedLockType lock(captureLock);
        const int len = capturePos.load();
        if (len <= 0)
            return;

        cap.l.assign(captureBuf.getReadPointer(0), captureBuf.getReadPointer(0) + len);
        cap.r.assign(captureBuf.getReadPointer(1), captureBuf.getReadPointer(1) + len);
    }

    sb::Settings s;
    s.sampleRate = sampleRate.load();
    s.bpm        = hostBpm.load();
    s.stutterOn  = param("stutterOn") > 0.5f;
    s.repeats    = (int) std::lround(param("repeats"));
    s.rateIndex  = (int) std::lround(param("rate"));
    s.fadeIn     = param("fadeIn") / 100.0f;
    s.verbOn     = param("verbOn") > 0.5f;
    s.size       = param("size") / 100.0f;
    s.mix        = param("mix") / 100.0f;
    s.outputGain = juce::Decibels::decibelsToGain(param("output"));

    sb::Result rendered = sb::render(cap, s);
    auto shared = std::make_shared<const sb::Audio>(std::move(rendered.audio));

    {
        const juce::SpinLock::ScopedLockType lock(resultLock);
        result      = std::move(shared);
        wordStart   = rendered.wordStart;
        resultRate  = s.sampleRate;
        renderedBpm = s.bpm;
    }

    sendChangeMessage();
}

void StutterBackProcessor::rebuildIfTempoChanged()
{
    double rendered;
    {
        const juce::SpinLock::ScopedLockType lock(resultLock);
        rendered = renderedBpm;
    }
    if (std::abs(rendered - hostBpm.load()) > 0.01)
        rebuild();
}

bool StutterBackProcessor::hasResult() const
{
    const juce::SpinLock::ScopedLockType lock(resultLock);
    return result != nullptr && ! result->empty();
}

double StutterBackProcessor::getLeadInFraction() const
{
    const juce::SpinLock::ScopedLockType lock(resultLock);
    if (result == nullptr || result->empty())
        return 0.0;
    return (double) wordStart / (double) result->size();
}

double StutterBackProcessor::getResultSeconds() const
{
    const juce::SpinLock::ScopedLockType lock(resultLock);
    if (result == nullptr || result->empty())
        return 0.0;
    return (double) result->size() / resultRate;
}

std::vector<float> StutterBackProcessor::getWaveformPeaks(int numBins) const
{
    std::shared_ptr<const sb::Audio> res;
    {
        const juce::SpinLock::ScopedLockType lock(resultLock);
        res = result;
    }
    if (res == nullptr || res->empty() || numBins < 1)
        return {};

    const size_t n    = res->size();
    const size_t bins = (size_t) numBins;
    std::vector<float> peaks(bins, 0.0f);

    for (size_t b = 0; b < bins; ++b)
    {
        const size_t s0 = b * n / bins;
        const size_t s1 = std::max(s0 + 1, (b + 1) * n / bins);
        float p = 0.0f;
        for (size_t i = s0; i < s1 && i < n; ++i)
            p = std::max(p, std::max(std::abs(res->l[i]), std::abs(res->r[i])));
        peaks[b] = p;
    }
    return peaks;
}

//==============================================================================
bool StutterBackProcessor::saveWavTo(const juce::File& file)
{
    std::shared_ptr<const sb::Audio> res;
    double rate;
    {
        const juce::SpinLock::ScopedLockType lock(resultLock);
        res  = result;
        rate = resultRate;
    }
    if (res == nullptr || res->empty())
        return false;

    const auto bytes = sb::encodeWav24(*res, (uint32_t) std::lround(rate));
    return file.replaceWithData(bytes.data(), bytes.size());
}

juce::File StutterBackProcessor::exportTempWav()
{
    rebuildIfTempoChanged();

    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("StutterBack");
    dir.createDirectory();

    auto file = dir.getNonexistentChildFile("StutterBack", ".wav");
    return saveWavTo(file) ? file : juce::File();
}

//==============================================================================
void StutterBackProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, destData);
}

void StutterBackProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
        if (xml->hasTagName(apvts.state.getType()))
            apvts.replaceState(juce::ValueTree::fromXml(*xml));
}

juce::AudioProcessorEditor* StutterBackProcessor::createEditor()
{
    return new StutterBackEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new StutterBackProcessor();
}
