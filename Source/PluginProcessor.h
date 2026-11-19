#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

//==============================================================================
// Parameter IDs (plain C strings so no juce::String is built on the audio thread)
namespace ParamIDs
{
    inline constexpr const char* threshold   = "threshold";
    inline constexpr const char* inputDrive  = "inputDrive";
    inline constexpr const char* releaseMode = "releaseMode";
    inline constexpr const char* scHpf       = "scHpf";
    inline constexpr const char* mix         = "mix";
    inline constexpr const char* outputTrim  = "outputTrim";
}

//==============================================================================
// Pure DSP building blocks. Nothing in here touches the UI or the APVTS, and
// nothing allocates after prepare() so it is all safe to call from processBlock().
namespace OrganicGlueDSP
{
    inline constexpr float kMaxDriveDb  = 18.0f;   // top of the inputDrive range
    inline constexpr float kRatio       = 3.5f;    // 3.5:1
    inline constexpr float kKneeDb      = 8.0f;    // soft-knee width
    inline constexpr float kMaxMeterDb  = 12.0f;   // gain reduction that maps to full saturation scaling

    //==========================================================================
    /** 2nd-order Butterworth high-pass (Q = 1/sqrt(2)) built on juce::dsp::IIR::Filter.
        Coefficients are rewritten in place, so retuning never allocates. */
    class SidechainHighPass
    {
    public:
        static constexpr int maxChannels = 2;

        void prepare (double newSampleRate, float initialCutoffHz)
        {
            sampleRate = newSampleRate;

            // Constructing from coefficients sizes the filter state up front (prepare time),
            // and gives each channel its own Coefficients object so setCutoff() can edit in place.
            for (auto& f : filters)
                f = juce::dsp::IIR::Filter<float> (
                        juce::dsp::IIR::Coefficients<float>::makeHighPass (sampleRate, initialCutoffHz, butterworthQ));

            reset();
        }

        void reset() noexcept
        {
            for (auto& f : filters)
                f.reset();
        }

        /** Real-time safe: only overwrites five floats per channel. */
        void setCutoff (float cutoffHz) noexcept
        {
            const auto fc = std::clamp (cutoffHz, 5.0f, (float) (sampleRate * 0.45));

            const auto w0    = juce::MathConstants<double>::twoPi * (double) fc / sampleRate;
            const auto cosW0 = std::cos (w0);
            const auto sinW0 = std::sin (w0);
            const auto alpha = sinW0 / (2.0 * (double) butterworthQ);

            const auto a0 = 1.0 + alpha;
            const auto b0 = (1.0 + cosW0) * 0.5 / a0;
            const auto b1 = -(1.0 + cosW0) / a0;
            const auto b2 = b0;
            const auto a1 = -2.0 * cosW0 / a0;
            const auto a2 = (1.0 - alpha) / a0;

            // JUCE layout: { b0, b1, b2, a1, a2 }, already normalised by a0
            for (auto& f : filters)
            {
                auto* c = f.coefficients->getRawCoefficients();
                c[0] = (float) b0;
                c[1] = (float) b1;
                c[2] = (float) b2;
                c[3] = (float) a1;
                c[4] = (float) a2;
            }
        }

        float processSample (int channel, float x) noexcept
        {
            return filters[(size_t) channel].processSample (x);
        }

    private:
        static constexpr float butterworthQ = 0.70710678f;

        std::array<juce::dsp::IIR::Filter<float>, maxChannels> filters;
        double sampleRate = 44100.0;
    };

    //==========================================================================
    /** Smooth RMS / peak hybrid detector feeding a 3.5:1 soft-knee gain computer and an
        opto-style release stage. In "Auto" the release is dual-stage: a quick stage handles
        transients while a slow stage, which only builds up under sustained reduction, holds
        the gain back for a program-dependent release.

        process() returns the gain reduction as a POSITIVE number of dB. */
    class OpticalEnvelope
    {
    public:
        enum class ReleaseMode { fast = 0, autoOpto = 1, slow = 2 };

        void prepare (double sampleRate)
        {
            rmsCoef         = timeCoef (sampleRate, 15.0f);    // RMS averaging window
            peakDecayCoef   = timeCoef (sampleRate, 40.0f);    // peak follower decay

            attackCoef      = timeCoef (sampleRate, 10.0f);    // opto cells are never instant
            fastRelease     = timeCoef (sampleRate, 100.0f);
            slowRelease     = timeCoef (sampleRate, 600.0f);

            autoFastAttack  = timeCoef (sampleRate, 10.0f);
            autoFastRelease = timeCoef (sampleRate, 60.0f);
            autoSlowAttack  = timeCoef (sampleRate, 250.0f);   // builds only on sustained reduction
            autoSlowRelease = timeCoef (sampleRate, 1500.0f);

            reset();
        }

        void reset() noexcept
        {
            rmsPower = 0.0f;
            peakEnv  = 0.0f;
            stage1Db = 0.0f;
            stage2Db = 0.0f;
        }

        /** @param sidechainAbs  rectified, channel-linked sidechain sample (linear)
            @param thresholdDb   compressor threshold in dBFS (the `threshold` parameter)
            @return              gain reduction in positive dB */
        float process (float sidechainAbs, float thresholdDb, ReleaseMode mode) noexcept
        {
            // RMS / peak hybrid level detection
            rmsPower = rmsCoef * rmsPower + (1.0f - rmsCoef) * sidechainAbs * sidechainAbs;
            const auto rms = std::sqrt (rmsPower);

            peakEnv = std::max (sidechainAbs, peakEnv * peakDecayCoef);

            const auto level    = 0.6f * rms + 0.4f * peakEnv;
            const auto levelDb  = juce::Decibels::gainToDecibels (level, -120.0f);
            const auto targetDb = computeReductionDb (levelDb, thresholdDb);

            // Opto ballistics, smoothed in the dB domain
            switch (mode)
            {
                case ReleaseMode::fast:
                    stage1Db = smooth (stage1Db, targetDb, attackCoef, fastRelease);
                    stage2Db = smooth (stage2Db, 0.0f, autoSlowAttack, autoSlowRelease); // keep idle stage drained
                    return stage1Db;

                case ReleaseMode::slow:
                    stage1Db = smooth (stage1Db, targetDb, attackCoef, slowRelease);
                    stage2Db = smooth (stage2Db, 0.0f, autoSlowAttack, autoSlowRelease);
                    return stage1Db;

                case ReleaseMode::autoOpto:
                default:
                    stage1Db = smooth (stage1Db, targetDb, autoFastAttack, autoFastRelease);
                    stage2Db = smooth (stage2Db, targetDb, autoSlowAttack, autoSlowRelease);
                    return std::max (stage1Db, stage2Db);
            }
        }

    private:
        static float timeCoef (double sampleRate, float milliseconds) noexcept
        {
            return (float) std::exp (-1.0 / (0.001 * (double) milliseconds * sampleRate));
        }

        static float smooth (float state, float target, float attack, float release) noexcept
        {
            const auto coef = target > state ? attack : release;
            return coef * state + (1.0f - coef) * target;
        }

        /** Soft-knee static curve; returns positive dB of reduction. */
        static float computeReductionDb (float levelDb, float thresholdDb) noexcept
        {
            const auto over  = levelDb - thresholdDb;
            const auto slope = 1.0f - 1.0f / kRatio;

            if (2.0f * over < -kKneeDb)
                return 0.0f;

            if (2.0f * std::abs (over) <= kKneeDb)
            {
                const auto x = over + kKneeDb * 0.5f;
                return slope * x * x / (2.0f * kKneeDb);
            }

            return slope * over;
        }

        float rmsCoef = 0.0f, peakDecayCoef = 0.0f;
        float attackCoef = 0.0f, fastRelease = 0.0f, slowRelease = 0.0f;
        float autoFastAttack = 0.0f, autoFastRelease = 0.0f, autoSlowAttack = 0.0f, autoSlowRelease = 0.0f;

        float rmsPower = 0.0f, peakEnv = 0.0f;
        float stage1Db = 0.0f, stage2Db = 0.0f;
    };

    //==========================================================================
    /** Gentle asymmetric tanh saturation. A small bias skews the curve (even-order warmth);
        the resulting DC offset is removed and the curve is normalised to unity small-signal
        gain. The push into tanh rises gently with gain reduction and with the Drive setting. */
    class AnalogSaturator
    {
    public:
        static float process (float x, float gainReductionDb, float driveDb) noexcept
        {
            const auto grNorm    = std::clamp (gainReductionDb / kMaxMeterDb, 0.0f, 1.0f);
            const auto driveNorm = std::clamp (driveDb / kMaxDriveDb, 0.0f, 1.0f);
            const auto g         = 1.0f + 0.75f * grNorm + 0.5f * driveNorm;  // 1.0 ... 2.25

            const auto slope  = g * (1.0f - biasTanh * biasTanh);           // d/dx at x = 0
            return (std::tanh (g * x + bias) - biasTanh) / slope;
        }

    private:
        static constexpr float bias = 0.12f;
        static inline const float biasTanh = std::tanh (0.12f);
    };
}

//==============================================================================
class OrganicGlueAudioProcessor final : public juce::AudioProcessor
{
public:
    OrganicGlueAudioProcessor();
    ~OrganicGlueAudioProcessor() override = default;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    //==========================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    //==========================================================================
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    //==========================================================================
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    //==========================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==========================================================================
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState apvts;

    /** Current gain reduction in dB for UI metering: 0.0 (none) down to negative values. */
    std::atomic<float> gainReductionDb { 0.0f };

private:
    // Cached raw parameter pointers (no string lookups on the audio thread)
    std::atomic<float>* thresholdParam   = nullptr;
    std::atomic<float>* inputDriveParam  = nullptr;
    std::atomic<float>* releaseModeParam = nullptr;
    std::atomic<float>* scHpfParam       = nullptr;
    std::atomic<float>* mixParam         = nullptr;
    std::atomic<float>* outputTrimParam  = nullptr;

    // Parameter smoothers
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         thresholdDbSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         driveDbSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         outputGainSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> hpfFreqSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         mixSmoothed;

    // DSP
    OrganicGlueDSP::SidechainHighPass sidechainHpf;
    OrganicGlueDSP::OpticalEnvelope   envelope;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OrganicGlueAudioProcessor)
};
