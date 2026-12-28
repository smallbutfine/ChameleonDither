#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"
#include "ParameterIDs.hpp"

#if APC_UI_KIT
 #include "apc/juce/ApcWebBridge.h"
#endif

//==============================================================================
/**
    ChameleonDitherAudioProcessorEditor — WebView2-based editor.
    Member declaration order is CRITICAL: Relays → WebView → Attachments
    (prevents DAW crashes on unload).
*/
class ChameleonDitherAudioProcessorEditor  : public juce::AudioProcessorEditor
{
public:
    ChameleonDitherAudioProcessorEditor (ChameleonDitherAudioProcessor&);
    ~ChameleonDitherAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    ChameleonDitherAudioProcessor& audioProcessor;

    // Plate: 48 x 8 cells at 16 px/rem, aspect locked (0.5x–3.0x)
    static constexpr int    kPlateW      = 768;
    static constexpr int    kPlateH      = 128;
    static constexpr double kAspect      = (double) kPlateW / (double) kPlateH;
    static constexpr double kMinUiScale  = 0.5;
    static constexpr double kMaxUiScale  = 3.0;

    void snapWindowToAspect();
    void setUiScaleAndSize (double s);

    int gripStartW = 0;
    int gripStartH = 0;

    // ══════════════════════════════════════════════════════════════════════
    // CRITICAL: Member Declaration Order (Prevents DAW Crashes)
    // CORRECT ORDER: Relays → WebView → Attachments
    // ══════════════════════════════════════════════════════════════════════

    // 1. PARAMETER RELAYS FIRST (destroyed last)
    juce::WebSliderRelay modeRelay    { ParameterIDs::mode };
    juce::WebSliderRelay bitsRelay    { ParameterIDs::bits };
    juce::WebSliderRelay shapingRelay { ParameterIDs::shaping };
    juce::WebSliderRelay bypassRelay  { ParameterIDs::bypass };

#if APC_UI_KIT
    // 1b. UI KIT BRIDGE: after the relays, BEFORE the webView (destroyed after
    // the webView whose native-function lambdas call into it). The backend
    // itself lives in the processor.
    apc::web::ApcBridge apcBridge { audioProcessor.apcBackend };
#endif

    // 2. WEBVIEW SECOND (destroyed middle)
    std::unique_ptr<juce::WebBrowserComponent> webView;

    // 3. PARAMETER ATTACHMENTS LAST (destroyed first)
    std::unique_ptr<juce::WebSliderParameterAttachment> modeAttachment;
    std::unique_ptr<juce::WebSliderParameterAttachment> bitsAttachment;
    std::unique_ptr<juce::WebSliderParameterAttachment> shapingAttachment;
    std::unique_ptr<juce::WebSliderParameterAttachment> bypassAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChameleonDitherAudioProcessorEditor)
};
