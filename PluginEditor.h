#pragma once

#include "PluginProcessor.h"
#include <functional>
#include <memory>
#include <vector>

class StutterBackEditor : public juce::AudioProcessorEditor,
                          private juce::ChangeListener,
                          private juce::Timer
{
public:
    explicit StutterBackEditor(StutterBackProcessor&);
    ~StutterBackEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    using APVTS = juce::AudioProcessorValueTreeState;

    // A box you can drag straight into a DAW track / playlist (writes a temp WAV).
    struct DragZone : public juce::Component
    {
        std::function<juce::File()> getFile;
        void paint(juce::Graphics& g) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent&) override { dragging = false; }
        bool dragging = false;
    };

    struct Knob
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label  label;
        std::unique_ptr<APVTS::SliderAttachment> attachment;
    };

    void setupKnob(Knob&, const juce::String& text, const juce::String& paramId, const juce::String& suffix);
    void changeListenerCallback(juce::ChangeBroadcaster*) override { refreshPeaks(); }
    void timerCallback() override;
    void refreshPeaks();

    StutterBackProcessor& proc;
    juce::LookAndFeel_V4  laf;

    juce::TextButton captureButton { "Capture" }, playButton { "Play" }, saveButton { "Save WAV" };
    DragZone         dragZone;
    juce::ToggleButton stutterToggle { "Stutter" }, verbToggle { "Backverb" };
    juce::ComboBox     rateBox;
    Knob repeatsKnob, fadeKnob, sizeKnob, mixKnob, outKnob;

    std::unique_ptr<APVTS::ButtonAttachment>   stutterAtt, verbAtt;
    std::unique_ptr<APVTS::ComboBoxAttachment> rateAtt;
    std::unique_ptr<juce::FileChooser>         chooser;

    juce::Rectangle<int> waveArea;
    std::vector<float>   peaks;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StutterBackEditor)
};
