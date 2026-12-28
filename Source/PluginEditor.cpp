#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ParameterIDs.hpp"
#include "BinaryData.h"
#include <memory>

//==============================================================================
namespace
{
std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url)
{
    const auto path = url == "/" ? juce::String ("index.html")
                                 : url.fromFirstOccurrenceOf ("/", false, false);

    // JUCE's binary-data builder names a source by its file name with '.' -> '_'
    // and every other non-alphanumeric character REMOVED ("apc-core.css" becomes
    // "apccore_css").
    auto nameFor = [] (const juce::String& p)
    {
        return p.replaceCharacter ('.', '_')
                .retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
    };

    const char* data = nullptr;
    int size = 0;
    if ((data = BinaryData::getNamedResource (nameFor (path).toRawUTF8(), size)) == nullptr)
        data = BinaryData::getNamedResource (nameFor (juce::File (path).getFileName()).toRawUTF8(), size);

    if (data == nullptr)
        return std::nullopt;

    juce::String mime = "text/html";
    if (path.endsWithIgnoreCase (".css"))        mime = "text/css";
    else if (path.endsWithIgnoreCase (".js"))    mime = "text/javascript";
    else if (path.endsWithIgnoreCase (".woff2")) mime = "font/woff2";
    else if (path.endsWithIgnoreCase (".json"))  mime = "application/json";
    else if (path.endsWithIgnoreCase (".svg"))   mime = "image/svg+xml";

    return juce::WebBrowserComponent::Resource {
        std::vector<std::byte> ((const std::byte*) data, (const std::byte*) data + size),
        mime };
}
}

//==============================================================================
ChameleonDitherAudioProcessorEditor::ChameleonDitherAudioProcessorEditor (ChameleonDitherAudioProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    setSize (kPlateW, kPlateH);

    // CRITICAL: Create WebBrowserComponent with WebView2 backend
    webView = std::make_unique<juce::WebBrowserComponent> (
#if APC_UI_KIT
        apc::web::addApcNativeFunctions (
#endif
        juce::WebBrowserComponent::Options {}
            .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
            .withWinWebView2Options (
                juce::WebBrowserComponent::Options::WinWebView2 {}
                    .withUserDataFolder (juce::File::getSpecialLocation(juce::File::tempDirectory))
                    .withBackgroundColour (juce::Colour (0x0a0a0aFF)))
            .withNativeIntegrationEnabled()
            .withOptionsFrom (modeRelay)
            .withOptionsFrom (bitsRelay)
            .withOptionsFrom (shapingRelay)
            .withOptionsFrom (bypassRelay)
            .withResourceProvider ([] (const juce::String& url) { return getResource (url); })
            .withNativeFunction ("setUiScale",
                [this] (const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion complete)
                {
                    if (args.size() > 0)
                        setUiScaleAndSize ((double) args[0]);
                    complete ({});
                })
            .withNativeFunction ("resizeGripStart",
                [this] (const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion complete)
                {
                    gripStartW = getWidth();
                    gripStartH = getHeight();
                    complete ({});
                })
            .withNativeFunction ("resizeGrip",
                [this] (const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion complete)
                {
                    if (args.size() >= 1 && gripStartW > 0)
                    {
                        const int lo = juce::roundToInt (kPlateW * kMinUiScale);
                        const int hi = juce::roundToInt (kPlateW * kMaxUiScale);
                        const int newW = juce::jlimit (lo, hi, gripStartW + (int) args[0]);
                        setSize (newW, juce::roundToInt (newW / kAspect));
                    }
                    complete ({});
                })
            .withNativeFunction ("resizeGripEnd",
                [this] (const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion complete)
                {
                    gripStartW = gripStartH = 0;
                    complete ({});
                })
            .withNativeFunction ("getUiPrefs",
                [this] (const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion complete)
                {
                    auto* prefs = new juce::DynamicObject();
                    prefs->setProperty ("uiScale",
                        (double) audioProcessor.apvts.state.getProperty ("uiScale", 1.0));
                    complete (juce::var (prefs));
                })
#if APC_UI_KIT
        , apcBridge)
#endif
    );

    addAndMakeVisible (*webView);

    // CRITICAL: Create parameter attachments AFTER WebBrowserComponent
    modeAttachment    = std::make_unique<juce::WebSliderParameterAttachment> (*audioProcessor.apvts.getParameter (ParameterIDs::mode),    modeRelay,    nullptr);
    bitsAttachment    = std::make_unique<juce::WebSliderParameterAttachment> (*audioProcessor.apvts.getParameter (ParameterIDs::bits),    bitsRelay,    nullptr);
    shapingAttachment = std::make_unique<juce::WebSliderParameterAttachment> (*audioProcessor.apvts.getParameter (ParameterIDs::shaping), shapingRelay, nullptr);
    bypassAttachment  = std::make_unique<juce::WebSliderParameterAttachment> (*audioProcessor.apvts.getParameter (ParameterIDs::bypass),  bypassRelay,  nullptr);

    // Resizable window — corner drag via in-page grip + preset scales, aspect locked
    setResizable (true, true);
    setResizeLimits (juce::roundToInt (kPlateW * kMinUiScale), juce::roundToInt (kPlateH * kMinUiScale),
                     juce::roundToInt (kPlateW * kMaxUiScale), juce::roundToInt (kPlateH * kMaxUiScale));
    if (auto* bc = getConstrainer())
        bc->setFixedAspectRatio (kAspect);

    const double uiScale = juce::jlimit (kMinUiScale, kMaxUiScale,
        (double) audioProcessor.apvts.state.getProperty ("uiScale", 1.0));
    setSize (juce::roundToInt (kPlateW * uiScale), juce::roundToInt (kPlateH * uiScale));

    // Size explicitly: if the setSize above was a no-op, resized() never
    // fires and the WebView would keep 0x0 bounds (blank UI until resize).
    webView->setBounds (getLocalBounds());

    // CRITICAL: Load embedded web content (NOT data URI!)
    webView->goToURL (juce::WebBrowserComponent::getResourceProviderRoot());

#if APC_UI_KIT
    // AFTER goToURL: on some platforms the JUCE JS side does not exist before the first navigation.
    apcBridge.attach (*webView);
    audioProcessor.apcBackend.setScale = [this] (const juce::var& a)
    {
        const double s = juce::jlimit (kMinUiScale, kMaxUiScale, (double) a.getProperty ("scale", 1.0));
        setUiScaleAndSize (s);
        auto* o = new juce::DynamicObject();
        o->setProperty ("scale", s);
        return juce::var (o);
    };
#endif
}

ChameleonDitherAudioProcessorEditor::~ChameleonDitherAudioProcessorEditor()
{
#if APC_UI_KIT
    // the backend outlives the editor: never leave a lambda that captures `this` behind
    audioProcessor.apcBackend.setScale = nullptr;
#endif
}

void ChameleonDitherAudioProcessorEditor::setUiScaleAndSize (double s)
{
    s = juce::jlimit (kMinUiScale, kMaxUiScale, s);
    audioProcessor.apvts.state.setProperty ("uiScale", s, nullptr);
    setSize (juce::roundToInt (kPlateW * s), juce::roundToInt (kPlateH * s));
}

void ChameleonDitherAudioProcessorEditor::snapWindowToAspect()
{
    if (getWidth() <= 0 || getHeight() <= 0)
        return;

    const double current = (double) getWidth() / (double) getHeight();
    if (std::abs (current - kAspect) < 0.001)
        return;

    setSize (getWidth(), juce::roundToInt (getWidth() / kAspect));
}

//==============================================================================
void ChameleonDitherAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (getLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId));
}

void ChameleonDitherAudioProcessorEditor::resized()
{
    if (webView != nullptr)
        webView->setBounds (getLocalBounds());
    snapWindowToAspect();
}
