#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    constexpr double smoothingTimeSeconds = 0.05;
    constexpr int    hpfUpdateInterval    = 16; // samples between sidechain HPF coefficient refreshes
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout OrganicGlueAudioProcessor::createParameterLayout()
{
    using namespace juce;

    std::vector<std::unique_ptr<RangedAudioParameter>> params;

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::threshold, 1 }, "Threshold",
        NormalisableRange<float> (-36.0f, 0.0f, 0.1f), -18.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::inputDrive, 1 }, "Input Drive",
        NormalisableRange<float> (0.0f, 18.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    params.push_back (std::make_unique<AudioParameterChoice> (
        ParameterID { ParamIDs::releaseMode, 1 }, "Release Mode",
        StringArray { "Fast (100ms)", "Auto (Program-Dependent Opto)", "Slow (600ms)" }, 1));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::scHpf, 1 }, "Sidechain HPF",
        NormalisableRange<float> (20.0f, 150.0f, 1.0f, 0.7f), 80.0f,
        AudioParameterFloatAttributes().withLabel ("Hz")));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::mix, 1 }, "Mix",
        NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
        AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::outputTrim, 1 }, "Output Trim",
        NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    return { params.begin(), params.end() };
}

//==============================================================================
OrganicGlueAudioProcessor::OrganicGlueAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParam   = apvts.getRawParameterValue (ParamIDs::threshold);
    inputDriveParam  = apvts.getRawParameterValue (ParamIDs::inputDrive);
    releaseModeParam = apvts.getRawParameterValue (ParamIDs::releaseMode);
    scHpfParam       = apvts.getRawParameterValue (ParamIDs::scHpf);
    mixParam         = apvts.getRawParameterValue (ParamIDs::mix);
    outputTrimParam  = apvts.getRawParameterValue (ParamIDs::outputTrim);
}

//==============================================================================
void OrganicGlueAudioProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    const auto thresholdDb = thresholdParam->load();
    const auto driveDb     = inputDriveParam->load();
    const auto outputGain  = juce::Decibels::decibelsToGain (outputTrimParam->load());
    const auto hpfFreq     = scHpfParam->load();
    const auto mixAmount   = mixParam->load() * 0.01f;

    thresholdDbSmoothed.reset (sampleRate, smoothingTimeSeconds);
    driveDbSmoothed.reset (sampleRate, smoothingTimeSeconds);
    outputGainSmoothed.reset (sampleRate, smoothingTimeSeconds);
    hpfFreqSmoothed.reset (sampleRate, smoothingTimeSeconds);
    mixSmoothed.reset (sampleRate, smoothingTimeSeconds);

    thresholdDbSmoothed.setCurrentAndTargetValue (thresholdDb);
    driveDbSmoothed.setCurrentAndTargetValue (driveDb);
    outputGainSmoothed.setCurrentAndTargetValue (outputGain);
    hpfFreqSmoothed.setCurrentAndTargetValue (hpfFreq);
    mixSmoothed.setCurrentAndTargetValue (mixAmount);

    sidechainHpf.prepare (sampleRate, hpfFreq);
    envelope.prepare (sampleRate);

    gainReductionDb.store (0.0f);
}

void OrganicGlueAudioProcessor::releaseResources()
{
    sidechainHpf.reset();
    envelope.reset();
}

bool OrganicGlueAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainOut = layouts.getMainOutputChannelSet();

    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    return mainOut == layouts.getMainInputChannelSet();
}

//==============================================================================
void OrganicGlueAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    constexpr int maxCh = OrganicGlueDSP::SidechainHighPass::maxChannels;

    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxCh);
    const auto numSamples  = buffer.getNumSamples();

    for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);

    if (numChannels == 0 || numSamples == 0)
        return;

    // Pull the latest parameter values into the smoothers (no allocation, no locks)
    thresholdDbSmoothed.setTargetValue (thresholdParam->load());
    driveDbSmoothed.setTargetValue (inputDriveParam->load());
    outputGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (outputTrimParam->load()));
    hpfFreqSmoothed.setTargetValue (scHpfParam->load());
    mixSmoothed.setTargetValue (mixParam->load() * 0.01f);

    const auto mode = static_cast<OrganicGlueDSP::OpticalEnvelope::ReleaseMode> (
        juce::jlimit (0, 2, (int) (releaseModeParam->load() + 0.5f)));

    float* channelData[maxCh] = {};
    for (int ch = 0; ch < numChannels; ++ch)
        channelData[ch] = buffer.getWritePointer (ch);

    float maxReductionDb = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto thresholdDb = thresholdDbSmoothed.getNextValue();
        const auto driveDb     = driveDbSmoothed.getNextValue();
        const auto driveGain   = juce::Decibels::decibelsToGain (driveDb);
        const auto outputGain  = outputGainSmoothed.getNextValue();
        const auto hpfFreq    = hpfFreqSmoothed.getNextValue();
        const auto mixAmount  = mixSmoothed.getNextValue();

        if ((i % hpfUpdateInterval) == 0)
            sidechainHpf.setCutoff (hpfFreq);

        float dry[maxCh]    = {};
        float driven[maxCh] = {};
        float linkedLevel   = 0.0f;

        // Drive stage + filtered, channel-linked sidechain
        for (int ch = 0; ch < numChannels; ++ch)
        {
            dry[ch]    = channelData[ch][i];
            driven[ch] = dry[ch] * driveGain;

            const auto sc = sidechainHpf.processSample (ch, driven[ch]);
            linkedLevel   = juce::jmax (linkedLevel, std::abs (sc));
        }

        const auto reductionDb = envelope.process (linkedLevel, thresholdDb, mode);
        maxReductionDb         = juce::jmax (maxReductionDb, reductionDb);

        const auto reductionGain = juce::Decibels::decibelsToGain (-reductionDb);

        // Compress -> saturate -> parallel blend -> output trim
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const auto compressed = driven[ch] * reductionGain;
            const auto wet        = OrganicGlueDSP::AnalogSaturator::process (compressed, reductionDb, driveDb);
            const auto blended    = dry[ch] + mixAmount * (wet - dry[ch]);

            channelData[ch][i] = blended * outputGain;
        }
    }

    gainReductionDb.store (-maxReductionDb, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* OrganicGlueAudioProcessor::createEditor()
{
    return new OrganicGlueAudioProcessorEditor (*this);
}

void OrganicGlueAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void OrganicGlueAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new OrganicGlueAudioProcessor();
}
