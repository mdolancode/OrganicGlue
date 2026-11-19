#include "PluginEditor.h"

namespace
{
    const juce::Colour bgTop      { 0xff26282b };
    const juce::Colour bgBottom   { 0xff141517 };
    const juce::Colour panelEdge  { 0xff3a3d42 };
    const juce::Colour textDim    { 0xff9aa0a8 };
    const juce::Colour knobBody   { 0xff32353a };
}

//==============================================================================
OrganicGlueLookAndFeel::OrganicGlueLookAndFeel()
{
    setColour (juce::Slider::textBoxTextColourId,       juce::Colours::white.withAlpha (0.85f));
    setColour (juce::Slider::textBoxOutlineColourId,    juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::textColourId,               textDim);
    setColour (juce::TextButton::buttonColourId,        juce::Colour (0xff202225));
    setColour (juce::TextButton::buttonOnColourId,      accent());
    setColour (juce::TextButton::textColourOffId,       textDim);
    setColour (juce::TextButton::textColourOnId,        juce::Colour (0xff141517));
}

void OrganicGlueLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                               float pos, float startAngle, float endAngle, juce::Slider&)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (6.0f);
    const auto radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const auto angle  = startAngle + pos * (endAngle - startAngle);

    // Value arc
    const auto arcRadius = radius;
    juce::Path track, value;
    track.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, endAngle, true);
    value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, angle, true);

    g.setColour (juce::Colour (0xff0e0f10));
    g.strokePath (track, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (accent());
    g.strokePath (value, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Knob body
    const auto bodyRadius = radius - 8.0f;
    g.setGradientFill (juce::ColourGradient (knobBody.brighter (0.25f), centre.x, centre.y - bodyRadius,
                                             knobBody.darker (0.6f),    centre.x, centre.y + bodyRadius, false));
    g.fillEllipse (centre.x - bodyRadius, centre.y - bodyRadius, bodyRadius * 2.0f, bodyRadius * 2.0f);
    g.setColour (panelEdge);
    g.drawEllipse (centre.x - bodyRadius, centre.y - bodyRadius, bodyRadius * 2.0f, bodyRadius * 2.0f, 1.2f);

    // Pointer
    juce::Path pointer;
    pointer.addRoundedRectangle (-1.5f, -bodyRadius + 3.0f, 3.0f, bodyRadius * 0.45f, 1.5f);
    g.setColour (juce::Colours::white.withAlpha (0.92f));
    g.fillPath (pointer, juce::AffineTransform::rotation (angle).translated (centre.x, centre.y));
}

//==============================================================================
void GainReductionMeter::setReduction (float newReductionDb)
{
    newReductionDb = juce::jlimit (-12.0f, 0.0f, newReductionDb);

    if (std::abs (newReductionDb - reductionDb) > 0.01f)
    {
        reductionDb = newReductionDb;
        repaint();
    }
}

void GainReductionMeter::paint (juce::Graphics& g)
{
    // Scale labels are centred on their tick marks, so the bar is inset horizontally by
    // half a label width. This keeps the outermost "0" and "-12" labels fully inside the
    // component instead of being clipped at its edges.
    constexpr float labelWidth  = 28.0f;
    constexpr float labelHeight = 14.0f;

    const auto area = getLocalBounds().toFloat();
    const auto bar  = area.withTrimmedBottom (labelHeight).reduced (labelWidth * 0.5f, 0.0f);

    g.setColour (juce::Colour (0xff0b0c0d));
    g.fillRoundedRectangle (bar, 3.0f);

    // Reduction grows from the left edge: 0 dB = empty, -12 dB = full
    const auto fraction = juce::jlimit (0.0f, 1.0f, -reductionDb / 12.0f);
    auto fill = bar.reduced (2.0f);
    fill.setWidth (fill.getWidth() * fraction);

    g.setGradientFill (juce::ColourGradient (OrganicGlueLookAndFeel::accent().darker (0.3f), bar.getX(), 0.0f,
                                             juce::Colour (0xffe5533d), bar.getRight(), 0.0f, false));
    g.fillRoundedRectangle (fill, 2.0f);

    g.setColour (panelEdge);
    g.drawRoundedRectangle (bar, 3.0f, 1.0f);

    // Scale: 0 .. -12 dB
    g.setFont (juce::FontOptions (10.0f));
    for (int db = 0; db <= 12; db += 3)
    {
        const auto tx = bar.getX() + 2.0f + (bar.getWidth() - 4.0f) * (float) db / 12.0f;

        g.setColour (textDim.withAlpha (0.6f));
        g.drawLine (tx, bar.getBottom() - 5.0f, tx, bar.getBottom() - 1.0f, 1.0f);

        const auto text  = db == 0 ? juce::String ("0") : "-" + juce::String (db);
        const auto labelBounds = juce::Rectangle<float> (labelWidth, labelHeight)
                                     .withCentre ({ tx, bar.getBottom() + labelHeight * 0.5f });
        g.setColour (textDim);
        g.drawText (text, labelBounds.toNearestInt(), juce::Justification::centred, false);
    }
}

//==============================================================================
OrganicGlueAudioProcessorEditor::OrganicGlueAudioProcessorEditor (OrganicGlueAudioProcessor& p)
    : juce::AudioProcessorEditor (&p), audioProcessor (p)
{
    setLookAndFeel (&lookAndFeel);
    setSize (600, 270);
    setResizable (false, false);

    thresholdAttachment = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::threshold, thresholdKnob.slider);
    driveAttachment = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::inputDrive, driveKnob.slider);
    hpfAttachment   = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::scHpf,      hpfKnob.slider);
    mixAttachment   = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::mix,        mixKnob.slider);
    trimAttachment  = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::outputTrim, trimKnob.slider);

    setupKnob (thresholdKnob, "THRESHOLD", " dB", 1);
    setupKnob (driveKnob, "DRIVE",  " dB", 1);
    setupKnob (hpfKnob,   "SC HPF", " Hz", 0);
    setupKnob (mixKnob,   "MIX",    " %",  0);
    setupKnob (trimKnob,  "OUTPUT", " dB", 1);

    // 3-way release selector (radio group of buttons)
    releaseLabel.setText ("RELEASE", juce::dontSendNotification);
    releaseLabel.setJustificationType (juce::Justification::centredLeft);
    releaseLabel.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    addAndMakeVisible (releaseLabel);

    juce::TextButton* buttons[] = { &fastButton, &autoButton, &slowButton };
    for (int i = 0; i < 3; ++i)
    {
        auto& b = *buttons[i];
        b.setClickingTogglesState (false);
        b.setConnectedEdges ((i > 0 ? juce::Button::ConnectedOnLeft : 0)
                             | (i < 2 ? juce::Button::ConnectedOnRight : 0));
        b.onClick = [this, i] { setReleaseIndex (i); };
        addAndMakeVisible (b);
    }

    auto* releaseParam = audioProcessor.apvts.getParameter (ParamIDs::releaseMode);
    jassert (releaseParam != nullptr);

    releaseAttachment = std::make_unique<juce::ParameterAttachment> (
        *releaseParam,
        [this] (float newValue) { updateReleaseButtons ((int) (newValue + 0.5f)); });
    releaseAttachment->sendInitialUpdate();

    // Gain reduction meter
    meterLabel.setText ("GAIN REDUCTION (dB)", juce::dontSendNotification);
    meterLabel.setJustificationType (juce::Justification::centredLeft);
    meterLabel.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    addAndMakeVisible (meterLabel);
    addAndMakeVisible (meter);

    startTimerHz (30);
}

OrganicGlueAudioProcessorEditor::~OrganicGlueAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

//==============================================================================
void OrganicGlueAudioProcessorEditor::setupKnob (KnobWithLabel& knob, const juce::String& name,
                                                 const juce::String& suffix, int decimals)
{
    auto& s = knob.slider;
    s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 18);
    s.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
    s.setNumDecimalPlacesToDisplay (decimals);

    s.textFromValueFunction = [suffix, decimals] (double value)
    {
        return juce::String (value, decimals) + suffix;
    };
    s.updateText();

    knob.label.setText (name, juce::dontSendNotification);
    knob.label.setJustificationType (juce::Justification::centred);
    knob.label.setFont (juce::FontOptions (11.0f, juce::Font::bold));

    addAndMakeVisible (s);
    addAndMakeVisible (knob.label);
}

void OrganicGlueAudioProcessorEditor::setReleaseIndex (int index)
{
    if (releaseAttachment != nullptr)
        releaseAttachment->setValueAsCompleteGesture ((float) index);
}

void OrganicGlueAudioProcessorEditor::updateReleaseButtons (int index)
{
    fastButton.setToggleState (index == 0, juce::dontSendNotification);
    autoButton.setToggleState (index == 1, juce::dontSendNotification);
    slowButton.setToggleState (index == 2, juce::dontSendNotification);
}

//==============================================================================
void OrganicGlueAudioProcessorEditor::timerCallback()
{
    // Read the audio thread's atomic; fast attack, slower fall for a readable meter.
    const auto target = audioProcessor.gainReductionDb.load (std::memory_order_relaxed);

    if (target < displayedReductionDb)
        displayedReductionDb = target;
    else
        displayedReductionDb += 0.25f * (target - displayedReductionDb);

    meter.setReduction (displayedReductionDb);
}

//==============================================================================
void OrganicGlueAudioProcessorEditor::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();

    g.setGradientFill (juce::ColourGradient (bgTop, 0.0f, 0.0f, bgBottom, 0.0f, bounds.getHeight(), false));
    g.fillAll();

    // Faceplate border
    g.setColour (panelEdge);
    g.drawRect (bounds.reduced (1.0f), 1.0f);

    // Title strip
    g.setColour (juce::Colours::white.withAlpha (0.92f));
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText ("ORGANIC GLUE", 20, 8, 240, 26, juce::Justification::centredLeft);

    // Header, right side: "OPTO BUS COMPRESSOR" followed by a subtle outlined badge.
    constexpr int badgeW = 74, badgeH = 16, badgeGap = 10;
    const auto badge = juce::Rectangle<int> (getWidth() - 20 - badgeW, 8 + (26 - badgeH) / 2, badgeW, badgeH);

    g.setColour (textDim);
    g.setFont (juce::FontOptions (11.0f));
    g.drawText ("OPTO BUS COMPRESSOR", juce::Rectangle<int> (badge.getX() - badgeGap - 170, 8, 170, 26),
                juce::Justification::centredRight, false);

    g.setColour (OrganicGlueLookAndFeel::accent().withAlpha (0.45f));
    g.drawRoundedRectangle (badge.toFloat(), 3.0f, 1.0f);
    g.setColour (OrganicGlueLookAndFeel::accent().withAlpha (0.75f));
    g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
    g.drawText ("PAPA KUMA", badge, juce::Justification::centred, false);

    g.setColour (OrganicGlueLookAndFeel::accent());
    g.fillRect (20, 36, 28, 2);

    // Divider above the lower section
    g.setColour (panelEdge);
    g.drawHorizontalLine (186, 20.0f, (float) getWidth() - 20.0f);
}

void OrganicGlueAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (20, 0);
    area.removeFromTop (44);

    // Knob row
    auto knobRow = area.removeFromTop (138);
    const auto knobW = knobRow.getWidth() / 5;

    KnobWithLabel* knobs[] = { &thresholdKnob, &driveKnob, &hpfKnob, &mixKnob, &trimKnob };
    for (auto* k : knobs)
    {
        auto cell = knobRow.removeFromLeft (knobW);
        k->label.setBounds (cell.removeFromTop (16));
        k->slider.setBounds (cell);
    }

    // Lower section: release selector (left), meter (right)
    area.removeFromTop (12);
    auto lower = area.removeFromTop (54);

    auto left = lower.removeFromLeft (230);
    lower.removeFromLeft (16);
    auto right = lower;

    releaseLabel.setBounds (left.removeFromTop (16));
    left.removeFromTop (4);
    auto buttonRow = left.removeFromTop (28);
    const auto bw = buttonRow.getWidth() / 3;
    fastButton.setBounds (buttonRow.removeFromLeft (bw));
    autoButton.setBounds (buttonRow.removeFromLeft (bw));
    slowButton.setBounds (buttonRow);

    meterLabel.setBounds (right.removeFromTop (16));
    right.removeFromTop (4);
    meter.setBounds (right.removeFromTop (42));
}
