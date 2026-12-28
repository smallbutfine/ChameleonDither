#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "ParameterIDs.hpp"
#include "DitherEngine.hpp"
#include "apc/juce/ApcWebBridge.h"

namespace apc::web { class ApvtsParams; }

//==============================================================================
/**
    ChameleonDither - mastering dither + quantization.

    TPDF dither with 2nd-order error-feedback noise shaping, ported from
    TaraDSP (UIRCore.pas, ApplyMasteringDither). Intended as the LAST plugin
    in the chain, used when rendering/bouncing to a lower bit depth: it
    turns quantization distortion into shaped, low-level noise. Dither only
    once, at the very end.
*/
class ChameleonDitherAudioProcessor  : public juce::AudioProcessor
{
public:
    //==============================================================================
    ChameleonDitherAudioProcessor();
    ~ChameleonDitherAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    juce::AudioProcessorValueTreeState apvts;

    // APC UI kit backend (preset store + params + bridge state; filled in the
    // constructor, read by the editor's ApcBridge - see ui-kit-native.md)
    apc::web::ApcBackend apcBackend;

private:
    //==============================================================================
    apc::web::ParamTable paramTable;
    std::unique_ptr<apc::web::ApvtsParams> apcParams;
    std::unique_ptr<apc::presets::Store> presets;

    // One dither engine per channel (sized in prepareToPlay; no RT allocation)
    std::vector<DitherEngine> engines;      // TaraDSP TPDF mode
    std::vector<BenfordWideEngine> benfordEngines;    // Benford Wide mode

    //==============================================================================
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    //==============================================================================
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChameleonDitherAudioProcessor)
};
