#pragma once

#include "PluginProcessor.h"

//==============================================================================
/** Dark hardware-style look and feel for the knobs, selector and meter. */
class OrganicGlueLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    OrganicGlueLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle, float rotaryEndAngle,
                           juce::Slider&) override;

    static juce::Colour accent() noexcept { return juce::Colour (0xffe8a33d); }
};

//==============================================================================
/** Gain reduction meter, 0 dB (left) to -12 dB (right). Display only. */
class GainReductionMeter final : public juce::Component
{
public:
    /** @param newReductionDb  0.0 .. -12.0 */
    void setReduction (float newReductionDb);
    void paint (juce::Graphics&) override;

private:
    float reductionDb = 0.0f;
};

//==============================================================================
class OrganicGlueAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                              private juce::Timer
{
public:
    explicit OrganicGlueAudioProcessorEditor (OrganicGlueAudioProcessor&);
    ~OrganicGlueAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    struct KnobWithLabel
    {
        juce::Slider slider;
        juce::Label  label;
    };

    void setupKnob (KnobWithLabel&, const juce::String& name, const juce::String& suffix, int decimals);

    OrganicGlueAudioProcessor& audioProcessor;
    OrganicGlueLookAndFeel     lookAndFeel;

    KnobWithLabel thresholdKnob, driveKnob, hpfKnob, mixKnob, trimKnob;

    // 3-way release selector
    juce::Label        releaseLabel;
    juce::TextButton   fastButton { "FAST" }, autoButton { "AUTO" }, slowButton { "SLOW" };

    GainReductionMeter meter;
    juce::Label        meterLabel;

    // Smoothed meter display value (UI thread only)
    float displayedReductionDb = 0.0f;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;

    std::unique_ptr<SliderAttachment> thresholdAttachment, driveAttachment, hpfAttachment, mixAttachment, trimAttachment;

    // The release choice parameter is driven through a ParameterAttachment so the three
    // buttons stay in sync with host automation and presets.
    std::unique_ptr<juce::ParameterAttachment> releaseAttachment;
    void setReleaseIndex (int index);
    void updateReleaseButtons (int index);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OrganicGlueAudioProcessorEditor)
};
