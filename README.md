# Organic Glue

**by PapaKumaAudio** · v0.2.0

Organic Glue is a native macOS **VST3 / AU** program-dependent optical bus compressor, tuned for Deep Progressive and Organic House drum buses. It is built to hold a kit together with slow, musical gain reduction and a touch of harmonic warmth, rather than to clamp transients.

![Organic Glue UI](docs/screenshot.png)

## Features & DSP Architecture

Signal flow: `input → drive → (sidechain HPF → optical detector → gain computer) → compress → asymmetric tanh saturation → dry/wet mix → output trim`

- **Sidechain Butterworth HPF**: a 2nd-order Butterworth high-pass (Q = 1/√2, 20–150 Hz, default 80 Hz) keeps kick and sub energy from over-driving the detector. Coefficients are rewritten **in place** on the existing `juce::dsp::IIR::Coefficients` objects (every 16 samples, from a smoothed cutoff), so retuning never allocates.
- **RMS/Peak hybrid optical envelope detector**: the detector blends a 15 ms RMS average (60%) with a peak follower (40%, 40 ms decay), on a channel-linked sidechain. The gain computer is 3.5:1 with an 8 dB soft knee, and ballistics are smoothed in the dB domain with a 10 ms opto-style attack.
- **Release modes**:
  - **Fast**: 100 ms
  - **Slow**: 600 ms
  - **Auto**: dual-stage, program-dependent. A fast stage (10 ms attack / 60 ms release) catches transients. A slow stage (250 ms attack / 1.5 s release) only builds under sustained reduction. The larger of the two stages is applied.
- **Asymmetric `tanh` harmonic warmth**: a small bias skews the `tanh` curve for even-order harmonics. The DC offset is removed and the curve is normalised to unity small-signal gain. Saturation push scales with both gain reduction and the Drive setting.
- **Real-time thread-safe `processBlock()`**: there is no allocation, no locking and no I/O on the audio thread. All state is sized in `prepareToPlay()`, parameters are read through cached atomic pointers, and denormals are suppressed.
- **APVTS automation**: every parameter lives in a `juce::AudioProcessorValueTreeState`, so host automation and preset recall work reliably (tested target: Ableton Live 12). Threshold, drive, output trim, mix and HPF frequency are all run through `juce::SmoothedValue` (50 ms) to avoid zipper noise.
- **DSP separation**: the DSP classes (`SidechainHighPass`, `OpticalEnvelope`, `AnalogSaturator`) live in `OrganicGlueDSP` and know nothing about the UI. The editor only reads the `gainReductionDb` atomic and talks to parameters via APVTS attachments.

### Parameters

| Parameter | Range | Default |
|---|---|---|
| Threshold | -36 to 0 dB | -18 dB |
| Input Drive | 0 to 18 dB | 0 dB |
| Release Mode | Fast / Auto / Slow | Auto |
| Sidechain HPF | 20 to 150 Hz | 80 Hz |
| Mix | 0 to 100 % | 100 % |
| Output Trim | -12 to +12 dB | 0 dB |

Mono and stereo layouts are supported. Formats built: VST3, AU and Standalone.

## Build Instructions

Requirements: macOS 11+, Xcode command line tools, CMake ≥ 3.22 and a C++20 compiler. JUCE 8.0.4 is fetched automatically via CMake `FetchContent`.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

`CMakeLists.txt` builds a **universal binary (`arm64` + `x86_64`)** by default. After the build, the plugins are copied to `~/Library/Audio/Plug-Ins/` (`COPY_PLUGIN_AFTER_BUILD`), and the artefacts are also under `build/OrganicGlue_artefacts/`.

## License

Organic Glue is released under the **GNU General Public License v3.0**. See [LICENSE](LICENSE). It is built with [JUCE](https://juce.com/) 8, which is used here under its open-source licence terms.

© PapaKumaAudio
