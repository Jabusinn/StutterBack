#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <memory>
#include <vector>
#include "Dsp.h"

// StutterBack: capture a vocal word, stutter it, add a reverse-reverb swell,
// preview it, and drag / save the result into your DAW.
class StutterBackProcessor : public juce::AudioProcessor,
                             public juce::ChangeBroadcaster,
                             private juce::AudioProcessorValueTreeState::Listener,
                             private juce::AsyncUpdater
{
public:
    StutterBackProcessor();
    ~StutterBackProcessor() override;

    // --- AudioProcessor ------------------------------------------------------
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "StutterBack"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // --- API used by the editor (message thread) -----------------------------
    void   setCapturing(bool shouldCapture);
    bool   isCapturing() const              { return capturing.load(); }
    double getCaptureSeconds() const        { return (double) capturePos.load() / sampleRate.load(); }

    void   startPreview();
    void   stopPreview()                    { previewing.store(false); }
    bool   isPreviewing() const             { return previewing.load(); }
    float  getPreviewProgress() const;      // 0..1, or -1 when not previewing

    bool   hasResult() const;
    double getLeadInFraction() const;       // where the word starts inside the clip, 0..1
    double getResultSeconds() const;
    std::vector<float> getWaveformPeaks(int numBins) const;

    juce::File exportTempWav();             // used by the "Drag to DAW" box
    bool       saveWavTo(const juce::File&);

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    void parameterChanged(const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override { rebuild(); }

    void  rebuild();                        // re-renders the clip from the capture + current settings
    void  rebuildIfTempoChanged();
    float param(const char* id) const       { return apvts.getRawParameterValue(id)->load(); }

    // capture (audio thread writes, message thread reads under captureLock)
    juce::SpinLock               captureLock;
    juce::AudioBuffer<float>     captureBuf;
    std::atomic<int>             capturePos { 0 };
    std::atomic<bool>            capturing  { false };

    // rendered clip
    mutable juce::SpinLock              resultLock;
    std::shared_ptr<const sb::Audio>    result;
    size_t                              wordStart  = 0;
    double                              resultRate = 44100.0;
    double                              renderedBpm = 120.0;

    // preview playback
    std::atomic<bool> previewing  { false };
    std::atomic<int>  previewPos  { 0 };

    std::atomic<double> sampleRate { 44100.0 };
    std::atomic<double> hostBpm    { 120.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StutterBackProcessor)
};
