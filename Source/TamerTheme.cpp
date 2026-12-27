#include "TamerTheme.h"

#include <atomic>

namespace tamer
{

namespace
{
    std::atomic<int> gTheme { (int) ThemeId::Sakura };

    juce::File& settingsFileOverride()
    {
        static juce::File f;
        return f;
    }

    // the last scale and view in this process (like gTheme for the theme): they outlive the window
    std::atomic<float> gScale { 1.0f };
    std::atomic<int> gView { (int) ViewId::Simple };
    bool gKnown = false;    // this process has read the settings file, or chosen something itself (message thread)

    juce::Rectangle<int>& screenAreaOverride()
    {
        static juce::Rectangle<int> r;
        return r;
    }

    juce::PropertiesFile::Options settingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Tamer";
        o.filenameSuffix = ".settings";
        o.folderName = "Tamer";
        o.osxLibrarySubFolder = "Application Support";
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        o.millisecondsBeforeSaving = -1;   // saved explicitly in ThemeManager::save()
        return o;
    }

    juce::Colour c (juce::uint32 argb) { return juce::Colour (argb); }

    // Both palettes: text has a contrast of at least 4.5 : 1 against what it stands on (text on a control that is switched
    // off 3 : 1), and so have lines and shapes that tell something (3 : 1). The window test measures it.

    // The original Tamer look; the alternative to Sakura since 1.3.1.
    Palette makeDark()
    {
        Palette p;
        p.light = false;
        p.bg = c (0xff0a0c12);
        p.bar = c (0xff10131b);
        p.field = c (0xff10131b);
        p.line = c (0xff343b4a);
        p.grid = c (0xff232937);
        p.text = c (0xffe2e6ee);
        p.textDim = c (0xffa0a8b6);
        p.textOff = c (0xff747c8b);
        p.title = c (0xfff2a93b);
        p.accent = c (0xfff2a93b);
        p.accentText = c (0xfff2a93b);
        p.knobTrack = c (0xff262b36);
        p.knobTop = c (0xff2c313d);
        p.knobBottom = c (0xff14171e);
        p.knobRim = c (0xff3a404d);
        p.knobPointer = juce::Colours::white.withAlpha (0.9f);
        p.knobShadow = juce::Colours::transparentBlack;
        p.sliderThumb = juce::Colours::white;
        p.sliderThumbRim = juce::Colours::transparentBlack;
        p.buttonOn = c (0xff2f6f4a);
        p.buttonOnText = juce::Colours::white;
        p.bypassOn = c (0xffa83c3c);
        p.bypassOnText = juce::Colours::white;
        p.listenOn = c (0xffb3322a);
        p.listenOnText = juce::Colours::white;
        p.popupBg = c (0xff151924);
        p.popupHighlight = c (0xff2a3040);
        p.popupHighlightText = juce::Colours::white;
        p.editorBg = c (0xff151924);
        p.thresh = c (0xfff5c518);
        p.threshText = c (0xfff5c518);
        p.reduction = c (0xff7bd88f);
        p.reductionText = c (0xff7bd88f);
        p.curve = c (0xffe6e6e6);
        p.sensCurve = c (0xff6cc6ff);
        p.spectrumTop = c (0xff474d5c).withAlpha (0.85f);
        p.spectrumBottom = c (0xff474d5c).withAlpha (0.25f);
        p.spectrumLine = c (0xff7d8598);
        p.nodeRing = juce::Colours::white;
        p.nodeOutline = juce::Colours::transparentBlack;
        p.readoutBg = c (0xf0151924);
        p.readoutLine = c (0xff343b4a);
        p.meterWell = c (0xff10131b);
        p.meterLow = c (0xff3fbf5f);
        p.meterHigh = c (0xffe0483e);
        p.meterClip = c (0xffff7468);
        p.meterClipText = c (0xff0a0c12);
        p.overlayVeil = juce::Colours::black.withAlpha (0.55f);
        p.overlayBox = c (0xff151924);
        const juce::uint32 n[] = { 0xff7ed957, 0xff5ec8e5, 0xffe58ce5, 0xff7aa8f0, 0xfff08a7a, 0xfff0d27a };
        for (int i = 0; i < 6; ++i)
            p.nodes[i] = c (n[i]);
        return p;
    }

    // White and cherry-blossom pink, the default since 1.3.1. The threshold stays gold as in Dark; the gain reduction
    // is sky blue (green in Dark) and the sensitivity curve violet, deepened so they read on a light background.
    Palette makeSakura()
    {
        Palette p;
        p.light = true;
        p.bg = c (0xfffffafc);
        p.bar = c (0xfffbe4ec);
        p.field = c (0xffffffff);
        p.line = c (0xffe3b9c9);
        p.grid = c (0xfff0d6e0);
        p.text = c (0xff4a2633);
        p.textDim = c (0xff7a5264);
        p.textOff = c (0xff9a7282);
        p.title = c (0xffb23360);
        p.accent = c (0xffd94f80);
        p.accentText = c (0xffb03462);
        p.knobTrack = c (0xfff8e4eb);
        p.knobTop = c (0xffffffff);
        p.knobBottom = c (0xfff9e6ed);
        p.knobRim = c (0xffebc6d4);
        p.knobPointer = c (0xffb03462);
        p.knobShadow = c (0x2a8c4766);
        p.sliderThumb = juce::Colours::white;
        p.sliderThumbRim = c (0xffc4507c);
        p.buttonOn = c (0xfff6b5ca);
        p.buttonOnText = c (0xff4a2633);
        p.bypassOn = c (0xffef8396);   // clearly deeper than the other "on" buttons: bypass must not go unnoticed
        p.bypassOnText = c (0xff4a1428);
        p.listenOn = c (0xffc22c4a);
        p.listenOnText = juce::Colours::white;
        p.popupBg = c (0xfffff7fa);
        p.popupHighlight = c (0xfff9d6e2);
        p.popupHighlightText = c (0xff4a2633);
        p.editorBg = c (0xffffffff);
        p.thresh = c (0xff966800);
        p.threshText = c (0xff7a5400);
        p.reduction = c (0xff1c78bd);       // sky blue
        p.reductionText = c (0xff155d94);   // deeper sky blue for the GR numbers
        p.curve = c (0xff7d3a58);
        p.sensCurve = c (0xff5f40b2);       // violet: stays clear of the sky-blue reduction
        p.spectrumTop = c (0x99f29cb7);
        p.spectrumBottom = c (0x47f9c8d7);
        p.spectrumLine = c (0xffc96a8d);
        p.nodeRing = c (0xff7d3a58);
        p.nodeOutline = juce::Colours::white;
        p.readoutBg = c (0xf5ffffff);
        p.readoutLine = c (0xffe3b9c9);
        p.meterWell = c (0xfff8e7ee);
        p.meterLow = c (0xffd6547f);
        p.meterHigh = c (0xffb0204c);
        p.meterClip = c (0xffc01f48);
        p.meterClipText = juce::Colours::white;
        p.overlayVeil = c (0x4d3d2530);
        p.overlayBox = c (0xffffffff);
        const juce::uint32 n[] = { 0xff2f8a3c, 0xff1a7ba6, 0xffad3fa0, 0xff4863c0, 0xffc8472f, 0xff8f6600 };
        for (int i = 0; i < 6; ++i)
            p.nodes[i] = c (n[i]);
        return p;
    }
}

const Palette& paletteFor (ThemeId id) noexcept
{
    static const Palette dark = makeDark();
    static const Palette sakura = makeSakura();
    return id == ThemeId::Sakura ? sakura : dark;
}

const char* themeName (ThemeId id) noexcept
{
    return id == ThemeId::Sakura ? "Sakura" : "Dark";
}

ThemeId currentTheme() noexcept
{
    return gTheme.load() == (int) ThemeId::Sakura ? ThemeId::Sakura : ThemeId::Dark;
}

const Palette& pal() noexcept
{
    return paletteFor (currentTheme());
}

juce::Rectangle<int> screenArea (const juce::Component& window)
{
    if (! screenAreaOverride().isEmpty())
        return screenAreaOverride();
    auto& desktop = juce::Desktop::getInstance();
    const auto& displays = desktop.getDisplays();
    const auto* d = window.isShowing() ? displays.getDisplayForRect (window.getScreenBounds())
                                       : displays.getDisplayForPoint (desktop.getMainMouseSource().getScreenPosition());
    return d != nullptr ? d->userBounds.toNearestInt() : juce::Rectangle<int>();
}

void setScreenAreaForTesting (juce::Rectangle<int> r)
{
    screenAreaOverride() = r;
}

//==============================================================================
juce::File ThemeManager::getSettingsFile()
{
    if (settingsFileOverride() != juce::File())
        return settingsFileOverride();
    return settingsOptions().getDefaultFile();
}

void ThemeManager::setSettingsFileForTesting (const juce::File& f)
{
    settingsFileOverride() = f;
    gTheme = (int) ThemeId::Sakura;     // as in a process that has not read it yet
    gScale = 1.0f;
    gView = (int) ViewId::Simple;
    gKnown = false;
}

ThemeId ThemeManager::loadSaved()
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return ThemeId::Sakura;
    juce::PropertiesFile props (file, settingsOptions());
    return props.getValue ("theme") == themeName (ThemeId::Dark) ? ThemeId::Dark : ThemeId::Sakura;
}

float ThemeManager::loadSavedScale()
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return 1.0f;
    juce::PropertiesFile props (file, settingsOptions());
    const float v = props.getValue ("scale", "1").getFloatValue();
    return v >= 0.75f && v <= 2.0f ? v : 1.0f;   // anything else is no scale this window has
}

ViewId ThemeManager::loadSavedView()
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return ViewId::Simple;
    juce::PropertiesFile props (file, settingsOptions());
    return props.getValue ("view") == "Full" ? ViewId::Full : ViewId::Simple;
}

static bool isHeldByAnother (const juce::File& f) { return f.existsAsFile() && ! juce::FileInputStream (f).openedOk(); }

ThemeManager::ThemeManager()
{
    if (! load() && ! gKnown)
        startTimer (1000);
}

/** False: another program holds the file for the moment. */
bool ThemeManager::load()
{
    const bool held = isHeldByAnother (getSettingsFile());
    if (! held && juce::PropertiesFile (getSettingsFile(), settingsOptions()).isValidFile())   // (no file: that is the defaults)
    {
        gTheme = (int) loadSaved();
        gScale = loadSavedScale();
        gView = (int) loadSavedView();
    }
    gKnown = gKnown || ! held;
    scale = gScale;
    view = (ViewId) gView.load();
    return ! held;
}

void ThemeManager::readAgain()
{
    if (! isTimerRunning() || ! load())
        return;
    stopTimer();
    sendSynchronousChangeMessage();
}

// Only what was changed: another DAW may have changed the rest. A damaged file is written anew, with all of it.
void ThemeManager::save (const juce::String& key, const juce::var& value)
{
    const auto file = getSettingsFile();
    bool leaveIt = isTimerRunning() && isHeldByAnother (file);     // nobody knows yet what it holds
   #if JUCE_WINDOWS
    // read-only: JUCE would try for a second to replace it, the window frozen (on a Mac it is replaced at once)
    leaveIt = leaveIt || (file.existsAsFile() && ! file.hasWriteAccess());
   #endif
    if (leaveIt)
    {
        stopTimer();   // the open windows keep the choice
        gKnown = true;
        return;
    }
    juce::PropertiesFile props (file, settingsOptions());
    if (! props.isValidFile())
    {
        props.setValue ("theme", themeName (currentTheme()));
        props.setValue ("scale", scale);
        props.setValue ("view", view == ViewId::Full ? "Full" : "Simple");
    }
    props.setValue (key, value);
    props.saveIfNeeded();
}

void ThemeManager::setTheme (ThemeId id)
{
    gTheme = (int) id;
    save ("theme", themeName (id));
    sendSynchronousChangeMessage();
}

void ThemeManager::setScale (float s)
{
    scale = juce::jlimit (0.75f, 2.0f, s);
    gScale = scale;
    save ("scale", scale);
    sendSynchronousChangeMessage();
}

void ThemeManager::setView (ViewId v)
{
    view = v;
    gView = (int) v;
    save ("view", v == ViewId::Full ? "Full" : "Simple");
    sendSynchronousChangeMessage();
}

} // namespace tamer
