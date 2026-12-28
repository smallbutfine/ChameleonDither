#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "apc/juce/ApcApvtsParams.h"

//==============================================================================
ChameleonDitherAudioProcessor::ChameleonDitherAudioProcessor()
#ifndef JucePlugin_PreferredChannelConfigurations
     : juce::AudioProcessor (BusesProperties()
#if ! JucePlugin_IsMidiEffect
#if ! JucePlugin_IsSynth
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
#endif
#endif
                          ),
       apvts (*this, nullptr, "Parameters", createParameterLayout())
#endif
{
    // Parameter help table — the ONE place help text lives (ui-kit-native.md §3)
    static const char* const paramTableJson = R"JSON({
  "chmd_mode":    { "name": "Mode", "unit": "", "group": "Dither",
    "help": { "what": "Dither algorithm: Benford Wide (Benford rounding + noise shaping, no added random noise, decorrelated channels) or TPDF Wide.", "effect": "Benford Wide gates toward silence and tracks the signal level; TPDF Wide adds a constant shaped noise floor.", "how": "Click the switch: on = Benford Wide, off = TPDF Wide." } },
  "chmd_bits":    { "name": "Target Bits", "unit": "bit", "group": "Dither",
    "help": { "what": "Bit depth the signal is quantized to, simulating the final file format.", "effect": "16 bit is the classic CD/mastering target; 24 bit adds almost no audible dither noise.", "how": "Click the switch: off = 16 bit, on = 24 bit. Default is 24 bit." } },
  "chmd_shaping": { "name": "Noise Shaping", "unit": "", "group": "Dither",
    "help": { "what": "2nd-order error-feedback noise shaping (1.5/-0.5 coefficients, from TaraDSP). TPDF Wide mode only; Benford Wide always shapes internally.", "effect": "Pushes quantization noise up toward the top octave where hearing is least sensitive.", "how": "Off by default; turn on for 16 bit masters to push the TPDF noise floor up." } },
  "chmd_bypass":  { "name": "Bypass", "unit": "", "group": "Output",
    "help": { "what": "Hard bypass of all processing.", "effect": "The signal passes through unquantized.", "how": "Click the switch." } }
})JSON";
    if (auto parsed = apc::web::ParamTable::fromJsonText (paramTableJson))
        paramTable = std::move (parsed.value);

    // Preset store (APC preset standards P-03: per-user layout, flat hierarchy)
    const auto layout = apc::makeHostLayout (apc::DataScope::PerUser, "smallbutfine", "ChameleonDither");
    if (layout.valid)
    {
        apc::presets::StoreConfig cfg;
        cfg.layout = layout;
        cfg.flat = true;
        cfg.presetExt = ".preset";
        cfg.pluginName = "ChameleonDither";
        cfg.appVersion = JucePlugin_VersionString;
        cfg.engineInChunk = true;
        presets = std::make_unique<apc::presets::Store> (cfg);
    }
    else
    {
        DBG ("ChameleonDither: preset layout invalid: " + layout.error);
        juce::Logger::writeToLog ("ChameleonDither: preset layout invalid: " + layout.error);
    }

    apcParams = std::make_unique<apc::web::ApvtsParams> (apvts, paramTable);

    if (presets != nullptr)
    {
        auto live = apcParams->liveState();
        live.getEngine = [] { auto* o = new juce::DynamicObject(); o->setProperty ("algorithm", "taradsp-tpdf"); return juce::var (o); };
        live.setEngine = [] (const juce::var&) {};
        presets->setLiveState (std::move (live));
    }

    apcBackend.info.product = "ChameleonDither";
    apcBackend.info.manufacturer = "smallbutfine";
    apcBackend.info.version = JucePlugin_VersionString;
    {
        auto* features = new juce::DynamicObject();
        features->setProperty ("themeEnabled", false);
        features->setProperty ("helpMode", false);
        features->setProperty ("presetHierarchy", "flat");
        apcBackend.info.features = juce::var (features);
    }
    apcBackend.params = apcParams.get();
    apcBackend.presets = presets.get();
    apcBackend.engineGet = [] (const juce::var&) { auto* o = new juce::DynamicObject(); o->setProperty ("algorithm", "taradsp-tpdf"); return juce::var (o); };
    apcBackend.engineSet = [] (const juce::var&) { auto* o = new juce::DynamicObject(); o->setProperty ("algorithm", "taradsp-tpdf"); return juce::var (o); };
}

ChameleonDitherAudioProcessor::~ChameleonDitherAudioProcessor()
{
}

//==============================================================================
const juce::String ChameleonDitherAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool ChameleonDitherAudioProcessor::acceptsMidi() const
{
#if JucePlugin_WantsMidiInput
    return true;
#else
    return false;
#endif
}

bool ChameleonDitherAudioProcessor::producesMidi() const
{
#if JucePlugin_ProducesMidiOutput
    return true;
#else
    return false;
#endif
}

bool ChameleonDitherAudioProcessor::isMidiEffect() const
{
#if JucePlugin_IsMidiEffect
    return true;
#else
    return false;
#endif
}

double ChameleonDitherAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int ChameleonDitherAudioProcessor::getNumPrograms()
{
    return 1;
}

int ChameleonDitherAudioProcessor::getCurrentProgram()
{
    return 0;
}

void ChameleonDitherAudioProcessor::setCurrentProgram (int /*index*/)
{
}

const juce::String ChameleonDitherAudioProcessor::getProgramName (int /*index*/)
{
    return {};
}

void ChameleonDitherAudioProcessor::changeProgramName (int /*index*/, const juce::String& /*newName*/)
{
}

//==============================================================================
void ChameleonDitherAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ScopedNoDenormals noDenormals;
    juce::ignoreUnused (sampleRate);

    engines.clear();
    engines.resize ((size_t) juce::jmax (1, getTotalNumInputChannels()));
    for (size_t ch = 0; ch < engines.size(); ++ch)
        engines[ch].reset ((uint32_t) ch);

    benfordEngines.clear();
    benfordEngines.resize ((size_t) juce::jmax (1, getTotalNumInputChannels()));
    for (size_t ch = 0; ch < benfordEngines.size(); ++ch)
        benfordEngines[ch].reset (0x2545F491u * (uint32_t) (ch + 1) | 1u);

    juce::ignoreUnused (samplesPerBlock);
}

void ChameleonDitherAudioProcessor::releaseResources()
{
    engines.clear();
    benfordEngines.clear();
}

//==============================================================================
void ChameleonDitherAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midiMessages*/)
{
    juce::ScopedNoDenormals noDenormals;

    const bool bypass = apvts.getRawParameterValue (ParameterIDs::bypass)->load() > 0.5f;
    if (bypass)
        return;

    const int bits = juce::jlimit (8, 24, juce::roundToInt (apvts.getRawParameterValue (ParameterIDs::bits)->load()));
    const bool shaping = apvts.getRawParameterValue (ParameterIDs::shaping)->load() > 0.5f;

    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    const bool useBenfordWide = apvts.getRawParameterValue (ParameterIDs::mode)->load() > 0.5f;

    if (useBenfordWide)
    {
        // Benford Wide mode: sample-outer loop so the PaulWide-style decorrelation
        // can compare channels per sample. When a channel's input and
        // quantized output are identical to channel 0's (the deterministic
        // Benford decision would otherwise produce correlated noise), flip
        // that channel to its alternate quantization step.
        constexpr int maxDecorrelatedChannels = 16;
        const int decorrelated = juce::jmin (numChannels, maxDecorrelatedChannels);

        for (int i = 0; i < numSamples; ++i)
        {
            float dry[maxDecorrelatedChannels] {};
            for (int ch = 0; ch < decorrelated; ++ch)
                dry[ch] = buffer.getReadPointer (ch)[i];

            float firstOut = 0.0f;
            for (int ch = 0; ch < decorrelated; ++ch)
            {
                auto& engine = benfordEngines[(size_t) ch];
                float out = engine.process (dry[ch], bits);

                if (ch == 0)
                    firstOut = out;
                else if (dry[ch] == dry[0] && out == firstOut)
                    out = engine.applyFlip();

                buffer.getWritePointer (ch)[i] = out;
            }

            for (int ch = decorrelated; ch < numChannels; ++ch)
            {
                auto* channelData = buffer.getWritePointer (ch);
                channelData[i] = benfordEngines[(size_t) ch].process (channelData[i], bits);
            }
        }

        return;
    }

    // TPDF Wide mode: always the technically correct TPDF amount (1.0 LSB
    // triangular) - an Amount control would only invite under/over-dithering.

    for (int ch = 0; ch < numChannels; ++ch)
    {
        auto* channelData = buffer.getWritePointer (ch);
        auto& engine = engines[(size_t) ch];

        for (int i = 0; i < numSamples; ++i)
            channelData[i] = engine.process (channelData[i], 1.0f, bits, shaping);
    }
}

//==============================================================================
bool ChameleonDitherAudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* ChameleonDitherAudioProcessor::createEditor()
{
    return new ChameleonDitherAudioProcessorEditor (*this);
}

//==============================================================================
void ChameleonDitherAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (presets != nullptr)
    {
        if (auto r = presets->serializeChunk())
        {
            destData.append (r.value.data(), r.value.size());
            return;
        }
        else
        {
            juce::Logger::writeToLog ("ChameleonDither: serializeChunk failed: " + r.error.message);
        }
    }

    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void ChameleonDitherAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (presets != nullptr && apc::presets::Store::looksLikeChunk (data, (size_t) sizeInBytes))
    {
        if (auto r = presets->restoreChunk (data, (size_t) sizeInBytes))
            return;

        juce::Logger::writeToLog ("ChameleonDither: restoreChunk failed");
        return;
    }

    std::unique_ptr<juce::XmlElement> xmlState (getXmlFromBinary (data, sizeInBytes));

    if (xmlState != nullptr && xmlState->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xmlState));
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout ChameleonDitherAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // Mode - 0 = TPDF Wide, 1 = Benford Wide (default), stepped
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        ParameterIDs::mode, "Mode",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        1.0f));

    // Target Bits - switch between 16 and 24 via stepped float, default 24
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        ParameterIDs::bits, "Target Bits",
        juce::NormalisableRange<float> (16.0f, 24.0f, 8.0f),
        24.0f));

    // Noise Shaping - 2nd-order error feedback on/off, default off (TPDF Wide only)
    layout.add (std::make_unique<juce::AudioParameterBool> (
        ParameterIDs::shaping, "Noise Shaping", false));

    // Bypass - default off
    layout.add (std::make_unique<juce::AudioParameterBool> (
        ParameterIDs::bypass, "Bypass", false));

    return layout;
}

//==============================================================================
// This creates new instances of the plugin.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ChameleonDitherAudioProcessor();
}
