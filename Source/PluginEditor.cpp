#include "PluginEditor.h"

namespace
{
    const juce::Colour bgTop    { 0xff0b1630 };
    const juce::Colour bgBottom { 0xff130d33 };
    const juce::Colour cyan     { 0xff38bdf8 };
    const juce::Colour purple   { 0xff8b5cf6 };
    const juce::Colour panel    { 0x22ffffff };
    const juce::Colour dim      { 0xff94a3b8 };
}

//==============================================================================
void StutterBackEditor::DragZone::paint(juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(panel);
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(cyan.withAlpha(0.7f));
    const float dashes[] = { 5.0f, 4.0f };
    juce::Path p;
    p.addRoundedRectangle(r, 6.0f);
    juce::PathStrokeType stroke(1.2f);
    juce::Path dashed;
    stroke.createDashedStroke(dashed, p, dashes, 2);
    g.fillPath(dashed);
    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(14.0f));
    g.drawText("Drag to DAW", getLocalBounds(), juce::Justification::centred);
}

void StutterBackEditor::DragZone::mouseDrag(const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() < 6 || ! getFile)
        return;

    const auto file = getFile();
    if (! file.existsAsFile())
        return;

    dragging = true;
    juce::DragAndDropContainer::performExternalDragDropOfFiles(
        juce::StringArray { file.getFullPathName() }, false, this, [this] { dragging = false; });
}

//==============================================================================
StutterBackEditor::StutterBackEditor(StutterBackProcessor& p)
    : AudioProcessorEditor(&p), proc(p)
{
    laf.setColour(juce::Slider::rotarySliderFillColourId, cyan);
    laf.setColour(juce::Slider::rotarySliderOutlineColourId, juce::Colour(0x33ffffff));
    laf.setColour(juce::Slider::thumbColourId, juce::Colours::white);
    laf.setColour(juce::Slider::textBoxTextColourId, juce::Colours::white);
    laf.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    laf.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e3a8a));
    laf.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xffdc2626));
    laf.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    laf.setColour(juce::TextButton::textColourOnId, juce::Colours::white);
    laf.setColour(juce::ToggleButton::textColourId, juce::Colours::white);
    laf.setColour(juce::ToggleButton::tickColourId, cyan);
    laf.setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff1e3a8a));
    laf.setColour(juce::ComboBox::textColourId, juce::Colours::white);
    laf.setColour(juce::Label::textColourId, juce::Colours::white);
    setLookAndFeel(&laf);

    // --- transport-style buttons ---
    captureButton.setClickingTogglesState(true);
    captureButton.onClick = [this] { proc.setCapturing(captureButton.getToggleState()); };

    playButton.onClick = [this]
    {
        if (proc.isPreviewing()) proc.stopPreview();
        else                     proc.startPreview();
    };

    saveButton.onClick = [this]
    {
        auto* pr = &proc;
        chooser = std::make_unique<juce::FileChooser>(
            "Save WAV",
            juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getChildFile("StutterBack.wav"),
            "*.wav");

        chooser->launchAsync(juce::FileBrowserComponent::saveMode
                                 | juce::FileBrowserComponent::canSelectFiles
                                 | juce::FileBrowserComponent::warnAboutOverwriting,
                             [pr](const juce::FileChooser& fc)
                             {
                                 const auto f = fc.getResult();
                                 if (f != juce::File())
                                     pr->saveWavTo(f.withFileExtension("wav"));
                             });
    };

    dragZone.getFile = [this] { return proc.exportTempWav(); };

    for (auto* c : std::initializer_list<juce::Component*> { &captureButton, &playButton, &saveButton, &dragZone })
        addAndMakeVisible(c);

    // --- stutter section ---
    addAndMakeVisible(stutterToggle);
    stutterAtt = std::make_unique<APVTS::ButtonAttachment>(proc.apvts, "stutterOn", stutterToggle);

    rateBox.addItemList({ "1/4", "1/8", "1/16", "1/32" }, 1);
    addAndMakeVisible(rateBox);
    rateAtt = std::make_unique<APVTS::ComboBoxAttachment>(proc.apvts, "rate", rateBox);

    setupKnob(repeatsKnob, "Repeats", "repeats", "");
    setupKnob(fadeKnob,    "Fade In", "fadeIn",  " %");

    // --- backverb section ---
    addAndMakeVisible(verbToggle);
    verbAtt = std::make_unique<APVTS::ButtonAttachment>(proc.apvts, "verbOn", verbToggle);

    setupKnob(sizeKnob, "Size", "size", " %");
    setupKnob(mixKnob,  "Mix",  "mix",  " %");

    // --- output ---
    setupKnob(outKnob, "Output", "output", " dB");

    setSize(600, 400);
    proc.addChangeListener(this);
    refreshPeaks();
    startTimerHz(30);
}

StutterBackEditor::~StutterBackEditor()
{
    stopTimer();
    proc.removeChangeListener(this);
    setLookAndFeel(nullptr);
}

void StutterBackEditor::setupKnob(Knob& k, const juce::String& text, const juce::String& paramId, const juce::String& suffix)
{
    k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 18);
    k.slider.setTextValueSuffix(suffix);
    addAndMakeVisible(k.slider);

    k.label.setText(text, juce::dontSendNotification);
    k.label.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(k.label);

    k.attachment = std::make_unique<APVTS::SliderAttachment>(proc.apvts, paramId, k.slider);
}

//==============================================================================
void StutterBackEditor::refreshPeaks()
{
    peaks = proc.getWaveformPeaks(juce::jmax(1, waveArea.getWidth()));
    repaint(waveArea);
}

void StutterBackEditor::timerCallback()
{
    captureButton.setToggleState(proc.isCapturing(), juce::dontSendNotification);
    playButton.setButtonText(proc.isPreviewing() ? "Stop" : "Play");

    if (proc.isCapturing() || proc.isPreviewing())
        repaint(waveArea);
}

void StutterBackEditor::resized()
{
    auto area = getLocalBounds().reduced(20);

    area.removeFromTop(26);                                   // title
    waveArea = area.removeFromTop(130);
    area.removeFromTop(10);

    auto row = area.removeFromTop(30);
    captureButton.setBounds(row.removeFromLeft(110));  row.removeFromLeft(10);
    playButton.setBounds   (row.removeFromLeft(90));   row.removeFromLeft(10);
    saveButton.setBounds   (row.removeFromLeft(100));  row.removeFromLeft(10);
    dragZone.setBounds     (row);

    area.removeFromTop(14);
    auto toggles = area.removeFromTop(24);
    stutterToggle.setBounds(toggles.removeFromLeft(100));
    rateBox.setBounds(toggles.removeFromLeft(80));
    toggles.removeFromLeft(130);
    verbToggle.setBounds(toggles.removeFromLeft(110));

    area.removeFromTop(6);
    auto knobs = area;
    const int kw = 90;
    auto place = [&](Knob& k, int x)
    {
        auto r = juce::Rectangle<int>(knobs.getX() + x, knobs.getY(), kw, knobs.getHeight());
        k.label.setBounds(r.removeFromTop(16));
        k.slider.setBounds(r);
    };
    place(repeatsKnob, 0);
    place(fadeKnob,    95);
    place(sizeKnob,    300);
    place(mixKnob,     395);
    place(outKnob,     490);

    refreshPeaks();
}

//==============================================================================
void StutterBackEditor::paint(juce::Graphics& g)
{
    g.setGradientFill(juce::ColourGradient(bgTop, 0.0f, 0.0f, bgBottom, 0.0f, (float) getHeight(), false));
    g.fillAll();

    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(18.0f, juce::Font::bold));
    g.drawText("STUTTERBACK", 20, 14, 200, 24, juce::Justification::centredLeft);
    g.setColour(dim);
    g.setFont(juce::FontOptions(12.0f));
    g.drawText("vocal stutter + reverse reverb", 190, 14, 250, 24, juce::Justification::centredLeft);

    // --- waveform ---
    g.setColour(panel);
    g.fillRoundedRectangle(waveArea.toFloat(), 6.0f);

    if (proc.isCapturing())
    {
        g.setColour(juce::Colour(0xffef4444));
        g.setFont(juce::FontOptions(15.0f));
        g.drawText("Recording...  " + juce::String(proc.getCaptureSeconds(), 1) + " s  - press Capture again to stop",
                   waveArea, juce::Justification::centred);
    }
    else if (peaks.empty())
    {
        g.setColour(dim);
        g.setFont(juce::FontOptions(13.0f));
        g.drawFittedText("1. Press Capture   2. Play your vocal word in the DAW   3. Press Capture again\n"
                         "Then Play to hear it, and drag the result into your project.",
                         waveArea.reduced(16), juce::Justification::centred, 3);
    }
    else
    {
        const float cy = (float) waveArea.getCentreY();
        const float hh = (float) waveArea.getHeight() * 0.5f - 6.0f;
        const float leadX = (float) waveArea.getX() + (float) proc.getLeadInFraction() * (float) waveArea.getWidth();

        for (size_t i = 0; i < peaks.size(); ++i)
        {
            const float x = (float) waveArea.getX() + (float) i + 0.5f;
            const float h = juce::jmax(1.0f, peaks[i] * hh);
            g.setColour(x < leadX ? purple : cyan);           // purple = reverse swell, cyan = stuttered word
            g.drawLine(x, cy - h, x, cy + h, 1.0f);
        }

        if (proc.getLeadInFraction() > 0.0)
        {
            g.setColour(juce::Colours::white.withAlpha(0.6f));
            g.drawVerticalLine((int) leadX, (float) waveArea.getY() + 4.0f, (float) waveArea.getBottom() - 4.0f);
            g.setFont(juce::FontOptions(11.0f));
            g.drawText("word starts", (int) leadX + 4, waveArea.getY() + 3, 80, 14, juce::Justification::left);
        }

        g.setColour(dim);
        g.setFont(juce::FontOptions(11.0f));
        g.drawText(juce::String(proc.getResultSeconds(), 2) + " s", waveArea.reduced(6),
                   juce::Justification::bottomRight);

        const float prog = proc.getPreviewProgress();
        if (prog >= 0.0f)
        {
            g.setColour(juce::Colours::white);
            g.drawVerticalLine(waveArea.getX() + (int) (prog * (float) waveArea.getWidth()),
                               (float) waveArea.getY(), (float) waveArea.getBottom());
        }
    }
}
