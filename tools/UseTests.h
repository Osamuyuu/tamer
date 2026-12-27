// Checks of using the window: how large it opens, dragging, wheel, buttons, meters, messages. Included by TamerUiShot.cpp.
#pragma once

#include "ViewTests.h"

#if ! JUCE_WINDOWS
 #include <sys/stat.h>
#endif

#ifndef TAMER_OLD_WINDOW

namespace viewtests
{

//======================================================================================================================
// the mouse

inline ModifierKeys leftWith (int more = 0) { return ModifierKeys (ModifierKeys::leftButtonModifier | more); }

/** Press, move in steps, let go. The keys are held while it moves (on a Mac Ctrl + press on a node opens its menu). */
inline void dragOn (Component& c, Point<float> from, Point<float> to, int keys = 0, int steps = 8)
{
    c.mouseDown (mouseAt (c, from, from, 1, false, leftWith()));
    for (int i = 1; i <= steps; ++i)
        c.mouseDrag (mouseAt (c, from + (to - from) * ((float) i / (float) steps), from, 1, true, leftWith (keys)));
    c.mouseUp (mouseAt (c, to, from, 1, true, leftWith (keys)));
}

/** The letters of a Mac's font are wider than those of Windows: what fits here must have room for them. */
#if JUCE_MAC
constexpr float kWider = 1.0f;
#else
constexpr float kWider = 1.12f;
#endif

/** One message of a wheel or touchpad: 120 units are a notch. */
inline void wheelOn (Component& c, Point<float> at, float units, ModifierKeys mods = {})
{
    MouseWheelDetails w {};
    w.deltaY = 0.5f * units / 256.0f;
    w.isSmooth = true;
    c.mouseWheelMove (mouseAt (c, at, at, 0, false, mods), w);
}

inline Point<float> middleOf (const Component& c) { return c.getLocalBounds().getCentre().toFloat(); }

/** Another program holds the file for as long as this lives: it is there, but cannot be read. */
struct HeldFile
{
   #if JUCE_WINDOWS
    explicit HeldFile (const File& f) : mapped (f, MemoryMappedFile::readOnly, true) {}
    MemoryMappedFile mapped;
   #else
    explicit HeldFile (const File& f) : path (f.getFullPathName()) { ::chmod (path.toRawUTF8(), 0); }
    ~HeldFile() { ::chmod (path.toRawUTF8(), 0644); }
    const String path;
   #endif
};

/** The clock the displays go by, moved by the test. */
struct TestClock
{
    TestClock()  { tamer::setUiClockForTesting ([this] { return now; }); }
    ~TestClock() { tamer::setUiClockForTesting (nullptr); }
    double now = Time::getMillisecondCounterHiRes();
};

template <typename T>
T* notInAKnob (Component& window)
{
    for (auto* c : all<T> (window))
        if (dynamic_cast<Knob*> (c->getParentComponent()) == nullptr)
            return c;
    return nullptr;
}

inline Label* labelNamed (Component& window, const String& text)
{
    for (auto* l : all<Label> (window))
        if (l->getText() == text)
            return l;
    return nullptr;
}

inline std::unique_ptr<TamerAudioProcessor> instance (const Rig& rig, int channels = 2)
{
    auto p = std::make_unique<TamerAudioProcessor>();
    p->setPlayConfigDetails (channels, channels, rig.proc.getSampleRate(), rig.block);
    p->prepareToPlay (rig.proc.getSampleRate(), rig.block);
    return p;
}

inline String sizeOf (const Component& c) { return String (c.getWidth()) + " x " + String (c.getHeight()); }

//======================================================================================================================
inline void sizeWhenItOpens (Report& r, Rig& rig)
{
    r.line ("the size a window opens with:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Simple);
    look->setScale (1.0f);
    const auto screen = tamer::screenArea (Component());
    auto open = [] (TamerAudioProcessor& p) { return std::unique_ptr<AudioProcessorEditor> (p.createEditor()); };

    auto one = instance (rig);
    {
        auto e = open (*one);
        r.expect ("size: the first window (" + sizeOf (*e) + ")", sizeOf (*e) == "1120 x 680");
        e->setSize (1500, 860);
    }
    r.expect ("size: pulled to 1500 x 860, closed and opened (" + sizeOf (*open (*one)) + ")", sizeOf (*open (*one)) == "1500 x 860");
    MemoryBlock project;
    one->getStateInformation (project);
    auto two = instance (rig);
    two->setStateInformation (project.getData(), (int) project.getSize());
    r.expect ("size: ... and in a project that is saved and loaded (" + sizeOf (*open (*two)) + ")", sizeOf (*open (*two)) == "1500 x 860");
    // what 1.4.1 saved: 900 x 560 nearly always, whatever the window had been pulled to
    struct Access : AudioProcessor { using AudioProcessor::getXmlFromBinary; using AudioProcessor::copyXmlToBinary; };
    auto saved = [&] (int w, int h, bool by141)
    {
        two->uiWidth = w;
        two->uiHeight = h;
        MemoryBlock state;
        two->getStateInformation (state);
        auto xml = Access::getXmlFromBinary (state.getData(), (int) state.getSize());
        if (by141)
            xml->removeAttribute ("uiKept");
        Access::copyXmlToBinary (*xml, state);
        auto three = instance (rig);
        three->setStateInformation (state.getData(), (int) state.getSize());
        return sizeOf (*open (*three));
    };
    r.expect ("size: a project of 1.4.1 with the smallest size, which it gave every window, opens with the usual one (" + saved (900, 560, true) + ")", saved (900, 560, true) == "1120 x 680");
    r.expect ("size: ... another size saved by it is kept (" + saved (1300, 700, true) + ")", saved (1300, 700, true) == "1300 x 700");
    r.expect ("size: ... and the smallest one chosen in this version (" + saved (900, 560, false) + ")", saved (900, 560, false) == "900 x 560");

    // screens with less room: the window gets smaller, then the scale, and what was chosen stays
    struct Screen { int w, h; float scale; const char* want; };
    for (auto& s : { Screen { 1920, 1040, 1.0f, "1500 x 860" }, { 1366, 728, 1.0f, "1366 x 648" }, { 1280, 680, 0.75f, "1125 x 600" },
                     { 1920, 1040, 2.0f, "" }, { 1366, 728, 1.5f, "" }, { 1366, 728, 2.0f, "" }, { 1024, 560, 1.0f, "" }, { 2560, 1400, 1.5f, "2250 x 1290" } })
    {
        tamer::setScreenAreaForTesting ({ 0, 0, s.w, s.h });
        look->setScale (s.scale);
        auto e = open (*one);
        auto* t = dynamic_cast<TamerAudioProcessorEditor*> (e.get());
        const auto& inside = t->getContent();
        r.expect ("size: 1500 x 860 at " + String (roundToInt (s.scale * 100.0f)) + " % on a screen of " + String (s.w) + " x " + String (s.h) + " opens with " + sizeOf (*e),
                  e->getWidth() <= s.w && e->getHeight() <= s.h - 80 && inside.getWidth() >= 900 && inside.getHeight() >= 560
                      && (String (s.want).isEmpty() ? e->getWidth() > s.w * 6 / 10 || e->getHeight() > (s.h - 80) * 9 / 10 : sizeOf (*e) == s.want));
        t->testTick();
        r.expect ("size: ... what was chosen stays (" + String (one->uiWidth) + " x " + String (one->uiHeight) + ", " + String (look->getScale(), 2) + ")",
                  one->uiWidth == 1500 && one->uiHeight == 860 && std::abs (look->getScale() - s.scale) < 0.001f && std::abs (ThemeManager::loadSavedScale() - s.scale) < 0.001f);
    }
    {
        tamer::setScreenAreaForTesting ({ 0, 0, 1366, 728 });
        look->setScale (2.0f);
        auto e = open (*one);
        auto* t = dynamic_cast<TamerAudioProcessorEditor*> (e.get());
        String ticked, notes;
        const auto menu = t->createSettingsMenu();   // (the iterator keeps a reference to it)
        for (PopupMenu::MenuItemIterator it (menu); it.next();)
        {
            if (it.getItem().isTicked)
                ticked << it.getItem().text << "|";
            if (! it.getItem().isEnabled)
                notes << it.getItem().text << "|";
        }
        r.expect ("size: the menu ticks what was chosen and says what the screen allows (" + ticked + " " + notes + ")",
                  ticked.contains ("200 %") && notes.contains (utf8 (u8"화면")));
        e->setSize (1100, 648);
        r.expect ("size: pulled there, it is the user's size (" + String (one->uiWidth) + " x " + String (one->uiHeight) + ")", one->uiWidth != 1500 && one->uiHeight != 860);
        one->uiWidth = 1500;
        one->uiHeight = 860;
    }
    {
        // the screen of the computer this runs on, whatever it is
        tamer::setScreenAreaForTesting ({});
        const auto real = tamer::screenArea (Component());
        auto e = open (*one);
        r.expect ("size: at 200 % on this computer's own screen (" + String (real.getWidth()) + " x " + String (real.getHeight()) + ") it opens with " + sizeOf (*e),
                  real.isEmpty() || (e->getWidth() <= real.getWidth() && e->getHeight() <= real.getHeight() - 80));
    }
    tamer::setScreenAreaForTesting (screen);
    r.expect ("size: on a large screen it is what was chosen again (" + sizeOf (*open (*one)) + ")", sizeOf (*open (*one)) == "3000 x 1720");
    look->setScale (1.0f);
}

//----------------------------------------------------------------------------------------------------------------------
inline void savingSaysWhy (Report& r, Rig& rig)
{
    r.line ("saving a preset:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Full);
    Window w (rig.proc, 900, 560);
    buttonNamed (*w.editor, "Save")->onClick();
    auto dialogs = all<SaveOverlay> (*w.editor);
    if (dialogs.empty())
        return r.expect ("save: the dialog opens", false);
    auto& dialog = *dialogs.front();
    auto& title = *all<Label> (dialog).front();
    auto says = [&] (const String& name)
    {
        dialog.trySave (name);
        pump (20);
        return all<SaveOverlay> (*w.editor).empty() ? String ("(closed)") : title.getText();
    };
    const auto before = title.getText();
    auto fits = [&] (const String& t) { return (float) tamer::textWidth (title.getFont(), t) * kWider <= (float) title.getWidth(); };
    const auto empty = says ("");
    r.expect ("save: an empty name: " + empty, empty != before && empty != "(closed)" && fits (empty));
    const auto signs = says ("???");
    r.expect ("save: a name of ???: " + signs, signs != before && signs != "(closed)" && fits (signs));
    const auto folder = tamer::PresetManager::getUserDirectory();
    const auto file = folder.getSiblingFile ("a_file");
    file.replaceWithText ("no folder");
    tamer::PresetManager::setUserDirectoryForTesting (file.getChildFile ("Presets"));
    const auto locked = says ("Mine");
    r.expect ("save: a folder that cannot be written: " + locked, locked != before && locked != signs && locked != "(closed)" && fits (locked));
    tamer::PresetManager::setUserDirectoryForTesting (folder);
    const auto saved = says ("Mine");
    r.expect ("save: then it works, and the dialog goes (" + saved + ")", saved == "(closed)" && rig.proc.presets.getCurrentName() == "Mine");
    folder.getChildFile ("Mine.xml").deleteFile();
    rig.proc.presets.load (0);
}

//----------------------------------------------------------------------------------------------------------------------
inline void dragging (Report& r, Rig& rig)
{
    r.line ("dragging:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Full);
    Window w (rig.proc, 1120, 680);
    auto& g = *w.spectrum;
    const auto plot = g.testPlot();
    auto reset = [&] { rig.proc.presets.load (0); for (auto* id : { "s0_on", "s0_type", "s0_freq", "s0_amt", "s0_width", "link" }) rig.toDefault (id); };

    // handles whose corner lies outside the plot stand at its edge: taken there, nothing may change by itself
    rig.set ("n0_type", 1.0f);
    rig.set ("n0_width", 1.0f);
    rig.set ("n0_freq", 16000.0f);
    auto p = g.testNodePos (0);
    dragOn (g, p, p.translated (0.0f, 1.0f));
    r.expect ("drag: a cut at the edge of the plot, taken and moved 1 px down: 16000 Hz -> " + String (rig.get ("n0_freq"), 0), std::abs (rig.get ("n0_freq") - 16000.0f) < 20.0f);
    reset();
    g.setCurve (SpectrumView::Curve::Sens);
    for (auto [id, v] : { std::pair<const char*, float> { "s0_on", 1.0f }, { "s0_type", 2.0f }, { "s0_width", 2.0f }, { "s0_freq", 12000.0f }, { "s0_amt", 30.0f } })
        rig.set (id, v);
    p = g.testSensNodePos (0);
    dragOn (g, p, p.translated (0.0f, 1.0f));
    r.expect ("drag: a shelf at the edge, the same: 12000 Hz -> " + String (rig.get ("s0_freq"), 0), std::abs (rig.get ("s0_freq") - 12000.0f) < 20.0f);
    g.setCurve (SpectrumView::Curve::Amount);
    reset();

    // taken beside its middle
    for (auto [id, v] : { std::pair<const char*, float> { "n2_on", 1.0f }, { "n2_type", 0.0f }, { "n2_freq", 1000.0f }, { "n2_amt", 150.0f }, { "n2_width", 1.0f } })
        rig.set (id, v);
    p = g.testNodePos (2);
    dragOn (g, p.translated (6.0f, 5.0f), p.translated (6.0f, 6.0f));
    r.expect ("drag: a node taken 8 px beside its middle does not jump (" + String (rig.get ("n2_freq"), 0) + " Hz, " + String (rig.get ("n2_amt"), 1) + " %)",
              std::abs (rig.get ("n2_freq") - 1000.0f) < 2.0f && std::abs (rig.get ("n2_amt") - 150.0f) < 1.0f);
    const float perPx = 120.0f / plot.getHeight();
    const Point<float> line (plot.getX() + 60.0f, g.testYForDb (-90.0f));
    dragOn (g, line.translated (0.0f, 6.0f), line.translated (0.0f, 7.0f));
    r.expect ("drag: the threshold line taken 6 px below it, 1 px down: -90 -> " + String (rig.get ("thresh"), 1), std::abs (rig.get ("thresh") + 90.0f + perPx) < 0.1f);
    rig.toDefault ("thresh");
    dragOn (g, line.translated (0.0f, 6.0f), { line.x, plot.getY() - 40.0f });
    r.expect ("drag: ... it reaches the top (" + String (rig.get ("thresh"), 1) + ")", rig.get ("thresh") > -0.05f);
    const Point<float> top (line.x, g.testYForDb (0.0f) + 2.0f);
    dragOn (g, top, { line.x, plot.getBottom() + 40.0f });
    r.expect ("drag: ... and the bottom (" + String (rig.get ("thresh"), 1) + ")", rig.get ("thresh") < -119.95f);
    reset();

    // Shift, Ctrl or Cmd: a tenth of the way
    const std::pair<const char*, int> keys[] = { { "Shift", ModifierKeys::shiftModifier }, { "Ctrl", ModifierKeys::ctrlModifier }, { "Cmd", ModifierKeys::commandModifier } };
    auto* link = notInAKnob<Slider> (*w.editor);
    for (auto& [name, key] : keys)
    {
        const String with = String (name) + ": ";
        auto& depth = w.slider (0);
        const auto m = middleOf (depth);
        rig.set ("depth", 6.0f);
        dragOn (depth, m, m.translated (0.0f, -50.0f));
        const float far = rig.get ("depth") - 6.0f;
        rig.set ("depth", 6.0f);
        dragOn (depth, m, m.translated (0.0f, -50.0f), key);
        r.expect ("fine: " + with + "50 px on Depth are " + String (rig.get ("depth") - 6.0f, 2) + " dB instead of " + String (far, 2),
                  std::abs ((rig.get ("depth") - 6.0f) - 0.1f * far) < 0.03f && far > 3.0f);
        // pressed in the middle of a drag: from there on slower, no jump
        rig.set ("depth", 6.0f);
        depth.mouseDown (mouseAt (depth, m, m, 1, false, leftWith()));
        depth.mouseDrag (mouseAt (depth, m.translated (0.0f, -50.0f), m, 1, true, leftWith()));
        const float reached = rig.get ("depth");
        depth.mouseDrag (mouseAt (depth, m.translated (0.0f, -51.0f), m, 1, true, leftWith (key)));
        const float slower = rig.get ("depth");
        depth.mouseUp (mouseAt (depth, m.translated (0.0f, -51.0f), m, 1, true, leftWith (key)));
        r.expect ("fine: " + with + "pressed in the middle of a drag, no jump (" + String (reached, 2) + " -> " + String (slower, 2) + ")", std::abs (slower - reached) < 0.03f && reached > 9.0f);

        rig.toDefault ("thresh");
        dragOn (g, line, line.translated (0.0f, -50.0f), key);
        r.expect ("fine: " + with + "50 px on the threshold line are " + String (rig.get ("thresh") + 90.0f, 2) + " dB", std::abs (rig.get ("thresh") + 90.0f - 5.0f * perPx) < 0.1f);
        for (auto [id, v] : { std::pair<const char*, float> { "n2_on", 1.0f }, { "n2_type", 0.0f }, { "n2_freq", 1000.0f }, { "n2_amt", 150.0f }, { "n2_width", 1.0f } })
            rig.set (id, v);
        p = g.testNodePos (2);
        dragOn (g, p, p.translated (50.0f, 0.0f), key);
        const float want = 1000.0f * std::pow (1000.0f, 5.0f / plot.getWidth());
        r.expect ("fine: " + with + "50 px on a node are 1000 -> " + String (rig.get ("n2_freq"), 0) + " Hz (" + String (want, 0) + ")", std::abs (rig.get ("n2_freq") - want) < 3.0f);
        if (link != nullptr)
        {
            rig.set ("link", 50.0f);
            const float x = (float) link->getPositionOfValue (50.0), y = middleOf (*link).y;
            dragOn (*link, { x, y }, { x + 30.0f, y }, key);
            const float wantLink = 50.0f + 3.0f * 100.0f / (float) (link->getPositionOfValue (100.0) - link->getPositionOfValue (0.0));
            r.expect ("fine: " + with + "30 px on Link are 50 -> " + String (rig.get ("link"), 1) + " % (" + String (wantLink, 1) + ")", std::abs (rig.get ("link") - wantLink) < 0.7f);
        }
        reset();
    }
    rig.set ("depth", 19.0f);
    {
        // far past the end, then fine: it comes back at once
        auto& depth = w.slider (0);
        const auto m = middleOf (depth);
        depth.mouseDown (mouseAt (depth, m, m, 1, false, leftWith()));
        depth.mouseDrag (mouseAt (depth, m.translated (0.0f, -200.0f), m, 1, true, leftWith()));
        depth.mouseDrag (mouseAt (depth, m.translated (0.0f, -150.0f), m, 1, true, leftWith (ModifierKeys::shiftModifier)));
        const float back = rig.get ("depth");
        depth.mouseUp (mouseAt (depth, m.translated (0.0f, -150.0f), m, 1, true, leftWith (ModifierKeys::shiftModifier)));
        r.expect ("fine: from past the end the way back begins at once (" + String (back, 2) + " dB)", std::abs (back - 19.6f) < 0.05f);
    }
    reset();
}

//----------------------------------------------------------------------------------------------------------------------
inline void thresholdText (Report& r, Rig& rig)
{
    r.line ("the threshold's text:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Full);
    for (auto size : { Point<int> (900, 560), Point<int> (1120, 680) })
        for (const bool sens : { false, true })
        {
            Window w (rig.proc, size.x, size.y);
            auto& g = *w.spectrum;
            if (sens)
            {
                for (auto [id, v] : { std::pair<const char*, float> { "s0_on", 1.0f }, { "s0_type", 0.0f }, { "s0_freq", 600.0f }, { "s0_amt", 60.0f }, { "s0_width", 1.0f } })
                    rig.set (id, v);
                g.setCurve (SpectrumView::Curve::Sens);
            }
            const auto plot = g.testPlot();
            const float grLine = plot.getY() + plot.getHeight() * 0.07f;
            StringArray bad;
            for (int db = -120; db <= 0; db += 2)
            {
                rig.set ("thresh", (float) db);
                w.editor->createComponentSnapshot (w.editor->getLocalBounds());
                const auto area = g.testThreshLabelArea();
                if (area.isEmpty() || ! plot.contains (area))
                    bad.add (String (db) + " dB: not in the plot");
                if (grLine > area.getY() && grLine < area.getBottom())
                    bad.add (String (db) + " dB: the line of the cut runs through it");
                for (int i = 0; i < (sens ? tamer::kNumSensNodes : tamer::kNumNodes); ++i)
                    if (rig.get (sens ? tamer::pid::sensNode (i, "on") : tamer::pid::node (i, "on")) > 0.5f)
                    {
                        const auto node = sens ? g.testSensNodePos (i) : g.testNodePos (i);
                        if (area.getConstrainedPoint (node).getDistanceFrom (node) < SpectrumView::testNodeRadius())
                            bad.add (String (db) + " dB: under a node");
                    }
                float over = 1.0e9f, under = -1.0e9f;
                for (float x = area.getX(); x <= area.getRight(); x += 2.0f)
                {
                    over = jmin (over, g.testCurveYAt (x));
                    under = jmax (under, g.testCurveYAt (x));
                }
                if (under > area.getY() && over < area.getBottom())
                    bad.add (String (db) + " dB: the curve runs through it");
            }
            r.expect ("threshold text: -120 to 0 dB at " + String (size.x) + " x " + String (size.y) + (sens ? ", Sensitivity" : ", Amount")
                          + ": in the plot, clear of curve, nodes and lines", bad.isEmpty());
            listUpTo (r, bad, 8);
            g.setCurve (SpectrumView::Curve::Amount);
            for (auto* id : { "s0_on", "s0_type", "s0_freq", "s0_amt", "s0_width", "thresh" })
                rig.toDefault (id);
        }
}

//----------------------------------------------------------------------------------------------------------------------
inline void sidechainLine (Report& r, Rig& rig)
{
    r.line ("sidechain, before the first block of audio:");
    TestClock clock;
    using St = SpectrumView::ScStatus;
    auto p = std::make_unique<TamerAudioProcessor>();
    auto layout = p->getBusesLayout();
    if (layout.inputBuses.size() < 2)
        return r.expect ("sidechain: a bus for it", false);
    layout.inputBuses.getReference (0) = layout.outputBuses.getReference (0) = AudioChannelSet::stereo();
    layout.inputBuses.getReference (1) = AudioChannelSet::stereo();
    const bool set = p->setBusesLayout (layout);
    p->setRateAndBufferSizeDetails (rig.proc.getSampleRate(), rig.block);
    p->prepareToPlay (rig.proc.getSampleRate(), rig.block);
    Rig own { *p, rig.audio, rig.block };
    own.set ("sc", 1.0f);
    {
        Window w (*p);
        clock.now += 1000.0;
        w.tick();
        r.expect ("sidechain: connected and nothing played yet: no signal, not \"not connected\"", set && w.spectrum->getSidechainStatus() == St::Silent);
    }
    {
        // audio with a sidechain signal, 0.8 s of it at a time
        Window w (*p);
        AudioBuffer<float> buf (p->getTotalNumInputChannels(), rig.block);
        MidiBuffer midi;
        int silent = 0;
        for (int burst = 0; burst < 6; ++burst)
        {
            for (int left = roundToInt (0.8 * p->getSampleRate()); left > 0; left -= rig.block)
            {
                for (int c = 0; c < buf.getNumChannels(); ++c)
                    for (int i = 0; i < rig.block; ++i)
                        buf.setSample (c, i, 0.2f * (float) std::sin (0.1 * i));
                p->processBlock (buf, midi);
            }
            for (int k = 0; k < 40; ++k)
            {
                clock.now += 20.0;
                w.tick();
                silent += burst > 0 && w.spectrum->getSidechainStatus() != St::Active ? 1 : 0;
            }
        }
        r.expect ("sidechain: a signal that comes 0.8 s at a time is one signal (" + String (silent) + " of 200 ticks said something else)", silent == 0);
        for (int k = 0; k < 150; ++k)
        {
            clock.now += 20.0;
            w.tick();
        }
        r.expect ("sidechain: ... until it stops", w.spectrum->getSidechainStatus() == St::Silent);
    }
    layout.inputBuses.getReference (1) = AudioChannelSet::disabled();
    p->setBusesLayout (layout);
    p->prepareToPlay (rig.proc.getSampleRate(), rig.block);
    {
        Window w (*p);
        clock.now += 1000.0;
        w.tick();
        r.expect ("sidechain: not connected and nothing played yet", w.spectrum->getSidechainStatus() == St::NotConnected);
    }
}

//----------------------------------------------------------------------------------------------------------------------
inline void otherMouseButtons (Report& r, Rig& rig)
{
    r.line ("right and middle button:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Full);
    Window w (rig.proc, 1120, 680);
    auto& g = *w.spectrum;
    const auto plot = g.testPlot();
    HostSide host;
    rig.proc.addListener (&host);
    int clicked = 0;
    auto buttons = all<Button> (*w.editor);
    for (auto* b : buttons)
        b->onClick = [&clicked] { ++clicked; };   // nothing is opened or loaded by this
    auto nodesOn = [&] { int n = 0; for (int i = 0; i < tamer::kNumNodes; ++i) n += rig.get (tamer::pid::node (i, "on")) > 0.5f ? 1 : 0; return n; };

    for (auto [name, flag] : { std::pair<const char*, int> { "right", ModifierKeys::rightButtonModifier }, { "middle", ModifierKeys::middleButtonModifier } })
    {
        const ModifierKeys mods (flag);
        auto press = [&] (Component& c, Point<float> at, Point<float> by)
        {
            c.mouseDown (mouseAt (c, at, at, 1, false, mods));
            if (! by.isOrigin())
                c.mouseDrag (mouseAt (c, at + by, at, 1, true, mods));
            c.mouseUp (mouseAt (c, at + by, at, 1, true, mods));
        };
        const Point<float> spot { g.testXForFreq (300.0f), g.testYForW (1.6f) };
        const int nodes = nodesOn();
        g.mouseDown (mouseAt (g, spot, spot, 1, false, mods));
        g.mouseUp (mouseAt (g, spot, spot, 1, false, mods));
        g.mouseDoubleClick (mouseAt (g, spot, spot, 2, false, mods));
        r.expect (String (name) + " button: a double-click on an empty spot adds no node (" + String (nodes) + " -> " + String (nodesOn()) + ")", nodesOn() == nodes);
        const auto handle = g.testNodePos (0);
        g.mouseDoubleClick (mouseAt (g, handle, handle, 2, false, mods));
        r.expect (String (name) + " button: ... and removes none", nodesOn() == nodes);
        rig.proc.presets.load (0);
        host.begins = host.changes = 0;
        clicked = 0;
        for (auto* k : w.knobs)
        {
            auto& s = *all<Slider> (*k).front();
            press (s, middleOf (s), { 0.0f, -30.0f });
            s.setValue (s.proportionOfLengthToValue (0.3), dontSendNotification);
            s.mouseDoubleClick (mouseAt (s, middleOf (s), middleOf (s), 2, false, mods));
        }
        r.expect (String (name) + " button: on the nine knobs nothing moves (" + String (host.changes) + " changes)", host.changes == 0 && host.begins == 0);
        host.begins = host.changes = 0;
        auto* link = notInAKnob<Slider> (*w.editor);
        press (*link, middleOf (*link), { 20.0f, 0.0f });
        r.expect (String (name) + " button: nor Link", host.changes == 0 && host.begins == 0);
        if (flag == ModifierKeys::middleButtonModifier)
        {
            press (g, handle, { 40.0f, 0.0f });
            const Point<float> line (plot.getX() + 60.0f, g.testYForDb (rig.get ("thresh")));
            press (g, line, { 0.0f, -40.0f });
            r.expect (String (name) + " button: nor a node or the threshold line", host.changes == 0 && host.begins == 0);
        }
        for (auto* b : buttons)
            press (*b, middleOf (*b), {});
        r.expect (String (name) + " button: on the " + String ((int) buttons.size()) + " buttons (" + String (clicked) + " clicks, " + String (host.changes) + " changes)",
                  clicked == 0 && host.changes == 0);
        rig.proc.presets.load (0);
        for (auto* id : { "link", "delta", "bypass", "autogain", "sc", "sclisten" })
            rig.toDefault (id);
    }
    clicked = 0;
    Component& delta = *buttonNamed (*w.editor, "Delta");
    delta.mouseDown (mouseAt (delta, middleOf (delta), middleOf (delta), 1, false, leftWith()));
    delta.mouseUp (mouseAt (delta, middleOf (delta), middleOf (delta), 1, false, leftWith()));
    r.expect ("left button: a click counts", clicked == 1);
    rig.toDefault ("delta");
    rig.proc.removeListener (&host);
    rig.proc.presets.load (0);
}

//----------------------------------------------------------------------------------------------------------------------
inline void monoTrack (Report& r, Rig& rig)
{
    r.line ("a mono track:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Full);
    for (const int channels : { 1, 2 })
    {
        auto p = instance (rig, channels);
        Window w (*p, 900, 560);
        w.tick();
        const bool mono = channels == 1;
        const String tag = mono ? "mono: " : "stereo: ";
        auto* link = notInAKnob<Slider> (*w.editor);
        auto boxes = all<ComboBox> (*w.editor);   // presets, Stereo, Process
        std::vector<std::pair<const char*, Component*>> parts { { "Stereo", labelNamed (*w.editor, "Stereo") }, { "Process", labelNamed (*w.editor, "Process") },
                                                                { "Link", labelNamed (*w.editor, "Link") }, { "Link's slider", link }, { "Link's value", labelNamed (*w.editor, "100 %") } };
        for (auto* b : boxes)
            if (b->getNumItems() == 2 || b->getNumItems() == 3)
                parts.push_back ({ b->getNumItems() == 2 ? "Stereo's list" : "Process's list", b });
        r.expect (tag + "the seven parts are found", parts.size() == 7);
        for (auto& [name, c] : parts)
        {
            if (c == nullptr)
            {
                r.expect (tag + name + " found", false);
                continue;
            }
            const auto hint = w.hintOver (c);
            r.expect (tag + name + (mono ? " is switched off and says why: " : " works: ") + hint, c->isEnabled() != mono && hint.contains (utf8 (u8"모노 트랙")) == mono);
        }
    }
}

//----------------------------------------------------------------------------------------------------------------------
inline void meterNumbers (Report& r, Rig& rig)
{
    r.line ("numbers of the meters, audio in bursts:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Simple);
    TestClock clock;
    auto p = instance (rig);
    Rig own { *p, rig.audio, rig.block };
    Window w (*p);
    auto& m = *all<MeterView> (*w.editor).front();
    auto& g = *w.spectrum;
    auto tick = [&] (double ms) { clock.now += ms; w.tick(); };
    auto peak = [&] (float gain) { for (int c = 0; c < 2; ++c) { p->inPeak[c].store (gain); p->outPeak[c].store (gain); } p->blockCount.fetch_add (1); };
    {
        // 0 dBFS once, -3 dB 1.4 s later, else -40 dB
        float at15 = 0.0f, at16 = 0.0f;
        for (int i = 1; i <= 170; ++i)
        {
            peak (i == 2 ? 1.0f : i == 142 ? 0.70795f : 0.01f);
            tick (10.0);
            if (i == 140) at15 = m.testHold (2);
            if (i == 161) at16 = m.testHold (2);
        }
        r.expect ("meter: 0 dBFS is still told 1.38 s later (" + String (at15, 1) + ")", std::abs (at15) < 0.05f);
        r.expect ("meter: 1.59 s later the largest of the last 1.5 s, which is -3.0 (" + String (at16, 1) + ")", std::abs (at16 + 3.0f) < 0.05f);
        for (int i = 0; i < 160; ++i)
        {
            peak (0.01f);
            tick (10.0);
        }
        r.expect ("meter: then -40.0 (" + String (m.testHold (2), 1) + ")", std::abs (m.testHold (2) + 40.0f) < 0.05f);
    }
    {
        // 0 dBFS, reached exactly, with Bypass
        auto red = [&]
        {
            const auto img = m.createComponentSnapshot (m.getLocalBounds(), true, 1.0f);
            const auto want = tamer::pal().meterClip;
            int out = 0;
            for (int x = m.getWidth() / 2 + 4; x < m.getWidth() - 4; ++x)
                for (int y = 0; y < 44; ++y)
                    out += img.getPixelAt (x, y) == want ? 1 : 0;
            return out;
        };
        const int quiet = red();
        own.set ("bypass", 1.0f);
        AudioBuffer<float> full (2, rig.block);
        MidiBuffer midi;
        for (int k = 0; k < 60; ++k)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < rig.block; ++i)
                    full.setSample (c, i, (i / 32) % 2 == 0 ? 1.0f : -1.0f);
            p->processBlock (full, midi);
        }
        tick (16.0);
        r.expect ("meter: 0 dBFS at the output turns its number red, with Bypass too (" + String (quiet) + " -> " + String (red()) + " px, " + String (m.testHold (2), 2) + " dB)",
                  quiet == 0 && red() > 300);
        own.toDefault ("bypass");
        for (int k = 0; k < 200; ++k)
        {
            peak (0.98f);
            tick (16.0);
        }
        r.expect ("meter: ... and -0.2 dB does not", red() == 0);
    }
    {
        // a broken sample, a number but no sound
        peak (1.0e7f);
        tick (16.0);
        const float told = m.testHold (2);
        int ms = 0;
        for (; ms < 20000 && m.testLevel (2) > -39.0f; ms += 16)
        {
            peak (0.01f);
            tick (16.0);
        }
        r.expect ("meter: after a broken sample (" + String (told, 0) + " dB) the bars are back at -40 dB in " + String (ms) + " ms", std::abs (told - 140.0f) < 0.1f && ms < 2200);
    }
    {
        // a steady tone that arrives every half second (a large buffer, or a DAW that works ahead)
        const double sr = p->getSampleRate();
        AudioBuffer<float> buf (2, rig.block);
        MidiBuffer midi;
        int64 n = 0;
        std::vector<float> level, spec;
        for (int burst = 0; burst < 14; ++burst)
        {
            for (int left = (int) (0.5 * sr); left > 0; left -= rig.block)
            {
                for (int i = 0; i < rig.block; ++i, ++n)
                    for (int c = 0; c < 2; ++c)
                        buf.setSample (c, i, 0.25f * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * (double) n / sr));
                p->processBlock (buf, midi);
            }
            for (int k = 0; k < 30; ++k)
            {
                tick (500.0 / 30.0);
                if (burst >= 8)
                {
                    level.push_back (m.testLevel (0));
                    spec.push_back (g.testSpecAt (1000.0f));
                }
            }
        }
        auto range = [] (const std::vector<float>& v) { return *std::max_element (v.begin(), v.end()) - *std::min_element (v.begin(), v.end()); };
        r.expect ("bursts: half a second apart, the meter holds still (" + String (range (level), 2) + " dB)", range (level) < 0.2f);
        r.expect ("bursts: ... and the spectrum (" + String (range (spec), 2) + " dB)", range (spec) < 0.6f);
        const float before = m.testLevel (0);
        for (int k = 0; k < 150; ++k)
            tick (20.0);
        r.expect ("bursts: when the audio stops both fall (" + String (before, 1) + " -> " + String (m.testLevel (0), 1) + ")", m.testLevel (0) < before - 30.0f);
    }
}

/** "지금 최대": a cut that was, for a second and a half. */
inline void largestCutOfNow (Report& r, Rig& rig)
{
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Simple);
    TestClock clock;
    auto p = instance (rig);
    Rig own { *p, rig.audio, rig.block };
    own.set ("depth", 12.0f);
    own.set ("sens", 100.0f);
    Window w (*p);
    auto& g = *w.spectrum;
    const double sr = p->getSampleRate();
    AudioBuffer<float> buf (2, rig.block);
    MidiBuffer midi;
    int64 n = 0;
    Random noise (5);
    auto run = [&] (double seconds, float tone)
    {
        for (int left = (int) (seconds * sr); left > 0; left -= rig.block)
        {
            for (int i = 0; i < rig.block; ++i, ++n)
            {
                const float x = 0.02f * (noise.nextFloat() - 0.5f) * (tone > 0.0f ? 1.0f : 0.0f) + tone * (float) std::sin (2.0 * MathConstants<double>::pi * 6000.0 * (double) n / sr);
                for (int c = 0; c < 2; ++c)
                    buf.setSample (c, i, x);
            }
            p->processBlock (buf, midi);
            clock.now += 1000.0 * rig.block / sr;
            w.tick();
        }
    };
    run (1.0, 0.3f);
    run (0.4, 0.0f);     // (until the cut has let go)
    const float most = g.testNowDb();
    run (0.95, 0.0f);
    const float later = g.testNowDb();
    run (1.0, 0.0f);     // (it lets go slowly: what is left after half a second counts too)
    const float gone = g.testNowDb();
    r.expect ("now: the largest cut is told for a second and a half (" + String (most, 1) + ", 1.3 s later " + String (later, 1) + ", 2.3 s later " + String (gone, 1) + " dB)",
              most > 3.0f && std::abs (later - most) < 0.05f && gone < 0.1f);
}

//----------------------------------------------------------------------------------------------------------------------
inline void wheelAndTouchpad (Report& r, Rig& rig)
{
    r.line ("wheel and touchpad:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Full);
    TestClock clock;
    Window w (rig.proc, 1120, 680);
    auto& g = *w.spectrum;
    auto* link = notInAKnob<Slider> (*w.editor);
    std::vector<std::pair<String, Slider*>> sliders;
    for (int i = 0; i < (int) w.knobs.size(); ++i)
        sliders.push_back ({ all<Label> (*w.knobs[(size_t) i])[1]->getText(), &w.slider (i) });
    sliders.push_back ({ "Link", link });

    // a Mac turns the wheel sideways while Shift is held: up is up all the same, and fine
    {
        auto shifted = [] (Component& c, Point<float> at)
        {
            MouseWheelDetails d {};
            d.deltaX = 0.5f * 120.0f / 256.0f;
            d.isSmooth = true;
            c.mouseWheelMove (mouseAt (c, at, at, 0, false, ModifierKeys (ModifierKeys::shiftModifier)), d);
        };
        rig.set ("depth", 8.0f);
        rig.set ("n0_width", 1.0f);
        shifted (w.slider (0), middleOf (w.slider (0)));
        shifted (g, g.testNodePos (0));
        r.expect ("wheel: turned sideways by Shift, as on a Mac: Depth 8.00 -> " + String (rig.get ("depth"), 2) + ", a node's width 1.000 -> " + String (rig.get ("n0_width"), 3),
                  std::abs (rig.get ("depth") - 8.07f) < 0.011f && std::abs (rig.get ("n0_width") - 0.986f) < 0.006f);
        clock.now += 2000.0;
    }

    // Windows sometimes delivers a notch twice, with the same time; parts of one may well come at the same time
    {
        MouseWheelDetails d {};
        d.deltaY = 0.5f * 120.0f / 256.0f;
        rig.set ("depth", 8.0f);
        rig.set ("n0_width", 1.0f);
        const auto onKnob = mouseAt (w.slider (0), middleOf (w.slider (0)), middleOf (w.slider (0)), 0), onNode = mouseAt (g, g.testNodePos (0), g.testNodePos (0), 0);
        for (int twice = 0; twice < 2; ++twice)
        {
            w.slider (0).mouseWheelMove (onKnob, d);
            g.mouseWheelMove (onNode, d);
        }
        r.expect ("wheel: a notch delivered twice is one: Depth 8.00 -> " + String (rig.get ("depth"), 2) + ", a node's width 1.000 -> " + String (rig.get ("n0_width"), 3),
                  std::abs (rig.get ("depth") - 8.70f) < 0.011f && std::abs (rig.get ("n0_width") - 0.870f) < 0.006f);
        clock.now += 2000.0;
        rig.set ("depth", 8.0f);
        const auto parts = mouseAt (w.slider (0), middleOf (w.slider (0)), middleOf (w.slider (0)), 0);
        d.deltaY *= 0.5f;
        d.isSmooth = true;
        for (int half = 0; half < 2; ++half)
            w.slider (0).mouseWheelMove (parts, d);
        r.expect ("wheel: two halves of a notch at the same time are a whole one: 8.00 -> " + String (rig.get ("depth"), 2), std::abs (rig.get ("depth") - 8.70f) < 0.011f);
        clock.now += 2000.0;
    }

    // one notch, in one message or in many
    StringArray bad;
    for (auto& slider : sliders)
        for (const float way : { 1.0f, -1.0f })
        {
            const String name = slider.first;
            Slider* const s = slider.second;
            const double from = s->proportionOfLengthToValue (0.4);
            auto turned = [&] (int messages, float units)
            {
                s->setValue (from, sendNotificationSync);
                clock.now += 2000.0;
                for (int k = 0; k < messages; ++k)
                {
                    wheelOn (*s, middleOf (*s), way * units);
                    clock.now += 5.0;
                }
                return s->getValue();
            };
            const double whole = turned (1, 120.0f), thirds = turned (40, 3.0f), units = turned (120, 1.0f);
            const double step = jmax (0.011, 1.01 * s->getInterval());
            if (std::abs (thirds - whole) > step || std::abs (units - whole) > step || std::abs (whole - from) < step)
                bad.add (name + (way > 0.0f ? " up" : " down") + " from " + String (from, 2) + ": 1 x 120 = " + String (whole, 2) + ", 40 x 3 = " + String (thirds, 2) + ", 120 x 1 = " + String (units, 2));
            if (std::abs (s->valueToProportionOfLength (whole) - (0.4 + way * 0.0352)) > 0.003)
                bad.add (name + ": a notch is no longer 3.5 % of the way");
        }
    r.expect ("wheel: a notch in one message, in 40 or in 120 turns a knob by the same", bad.isEmpty());
    listUpTo (r, bad, 20);
    {
        auto turned = [&] (int messages, float units)
        {
            rig.set ("n0_width", 1.0f);
            clock.now += 2000.0;
            const auto at = g.testNodePos (0);
            for (int k = 0; k < messages; ++k)
            {
                wheelOn (g, at, -units);
                clock.now += 5.0;
            }
            return rig.get ("n0_width");
        };
        const float whole = turned (1, 120.0f), thirds = turned (40, 3.0f), units = turned (120, 1.0f);
        r.expect ("wheel: ... and the width of a node (1 -> " + String (whole, 3) + ", " + String (thirds, 3) + ", " + String (units, 3) + ")",
                  std::abs (whole - 1.15f) < 0.006f && std::abs (thirds - whole) < 0.006f && std::abs (units - whole) < 0.006f);
    }
    rig.proc.presets.load (0);
    rig.toDefault ("link");
    pump (20);

    // a run of steps is one step for Undo, until a pause
    auto runs = [&] (const String& name, Component& c, Point<float> at, const String& id, const std::function<Point<float>()>& where)
    {
        ignoreUnused (at);
        clock.now += 5000.0;
        const float v0 = rig.get (id);
        for (int k = 0; k < 3; ++k) { wheelOn (c, where(), 120.0f); clock.now += 300.0; }
        const float v1 = rig.get (id);
        clock.now += 500.0;      // 0.8 s after the last one
        for (int k = 0; k < 2; ++k) { wheelOn (c, where(), 120.0f); clock.now += 300.0; }
        const float v2 = rig.get (id);
        rig.proc.undoManager.undo();
        const float u1 = rig.get (id);
        rig.proc.undoManager.undo();
        const float u2 = rig.get (id);
        const float tol = 0.002f * jmax (1.0f, std::abs (v0));
        r.expect ("wheel: " + name + ": three steps, a pause of 0.8 s, two steps: two steps for Undo (" + String (v0, 2) + ", " + String (v1, 2) + ", " + String (v2, 2)
                      + "; back: " + String (u1, 2) + ", " + String (u2, 2) + ")",
                  std::abs (v1 - v0) > tol && std::abs (v2 - v1) > tol && std::abs (u1 - v1) < tol && std::abs (u2 - v0) < tol);
    };
    runs ("Depth", w.slider (0), {}, "depth", [&] { return middleOf (w.slider (0)); });
    rig.set ("link", 40.0f);
    runs ("Link", *link, {}, "link", [&] { return middleOf (*link); });
    rig.toDefault ("link");
    const auto handle = g.testNodePos (0);
    runs ("a node", g, {}, "n0_width", [&] { return handle; });
    rig.proc.presets.load (0);
    pump (20);
    {
        // two knobs in one go are two steps
        const float d0 = rig.get ("depth"), m0 = rig.get ("mix");
        clock.now += 5000.0;
        rig.set ("mix", 50.0f);
        wheelOn (w.slider (0), middleOf (w.slider (0)), 120.0f);
        const float d1 = rig.get ("depth");
        wheelOn (w.slider (7), middleOf (w.slider (7)), 120.0f);
        wheelOn (w.slider (0), middleOf (w.slider (0)), 120.0f);
        rig.proc.undoManager.undo();
        r.expect ("wheel: Depth, Mix and Depth again are three steps", std::abs (rig.get ("depth") - d1) < 0.02f && d1 > d0 && rig.get ("mix") > 50.5f);
        ignoreUnused (m0);
        rig.proc.presets.load (0);
        rig.toDefault ("mix");
        pump (20);
    }

    // while something is held
    {
        auto& s = w.slider (0);
        const auto m = middleOf (s);
        s.mouseDown (mouseAt (s, m, m, 1, false, leftWith()));
        s.mouseDrag (mouseAt (s, m.translated (0.0f, -20.0f), m, 1, true, leftWith()));
        const float held = rig.get ("depth");
        wheelOn (s, m, 120.0f, leftWith());
        r.expect ("wheel: does nothing to a knob in the hand", std::abs (rig.get ("depth") - held) < 0.001f);
        s.mouseUp (mouseAt (s, m.translated (0.0f, -20.0f), m, 1, true, leftWith()));

        const auto p = g.testNodePos (0);
        g.mouseDown (mouseAt (g, p, p, 1, false, leftWith()));
        g.mouseDrag (mouseAt (g, p.translated (10.0f, 0.0f), p, 1, true, leftWith()));
        const float width = rig.get ("n0_width");
        wheelOn (g, p.translated (10.0f, 0.0f), 120.0f, leftWith());
        r.expect ("wheel: nor to a node in the hand (" + String (width, 3) + " -> " + String (rig.get ("n0_width"), 3) + ")", std::abs (rig.get ("n0_width") - width) < 0.0001f);
        g.mouseUp (mouseAt (g, p.translated (10.0f, 0.0f), p, 1, true, leftWith()));
        rig.proc.presets.load (0);
        const auto q = g.testNodePos (0);
        const Point<float> line (q.x, g.testYForDb (-90.0f));
        g.mouseDown (mouseAt (g, line, line, 1, false, leftWith()));
        g.mouseDrag (mouseAt (g, q, line, 1, true, leftWith()));     // the line is over a node now
        const float before = rig.get ("n0_width");
        wheelOn (g, q, 120.0f, leftWith());
        r.expect ("wheel: nor while the threshold line is in the hand", std::abs (rig.get ("n0_width") - before) < 0.0001f);
        g.mouseUp (mouseAt (g, q, line, 1, true, leftWith()));
        rig.proc.presets.load (0);
    }
    {
        // what goes on after the fingers have left a touchpad, and a scroll to the side
        auto& s = w.slider (0);
        clock.now += 5000.0;
        const float d = rig.get ("depth");
        MouseWheelDetails glide {};
        glide.deltaY = 0.1f;
        glide.isSmooth = glide.isInertial = true;
        for (int k = 0; k < 20; ++k)
            s.mouseWheelMove (mouseAt (s, middleOf (s), middleOf (s), 0), glide);
        r.expect ("wheel: a touchpad's glide does not turn a knob on (" + String (d, 2) + " -> " + String (rig.get ("depth"), 2) + ")", std::abs (rig.get ("depth") - d) < 0.001f);
        rig.proc.presets.load (0);
    }
    pump (20);
}

//----------------------------------------------------------------------------------------------------------------------
/** Call it while nothing holds the settings (no window, no SharedResourcePointer): each window then reads the file. */
inline void settingsThatCannotBeRead (Report& r, Rig& rig)
{
   #if JUCE_WINDOWS
    constexpr bool windows = true;
   #else
    constexpr bool windows = false;      // (there a read-only file is replaced all the same)
   #endif
    r.line ("a settings file that cannot be read:");
    const auto file = ThemeManager::getSettingsFile();
    {
        SharedResourcePointer<ThemeManager> look;
        look->setTheme (ThemeId::Dark);
        look->setScale (1.5f);
        look->setView (ViewId::Full);
    }
    file.replaceWithText ("");
    {
        SharedResourcePointer<ThemeManager> look;
        std::unique_ptr<AudioProcessorEditor> e (rig.proc.createEditor());
        auto* t = dynamic_cast<TamerAudioProcessorEditor*> (e.get());
        r.expect ("settings: one failed read changes nothing on screen (" + String (tamer::themeName (tamer::currentTheme())) + ", " + String (look->getScale(), 2) + ", "
                      + (t->getView() == ViewId::Full ? "Full" : "Simple") + ")",
                  tamer::currentTheme() == ThemeId::Dark && std::abs (look->getScale() - 1.5f) < 0.001f && t->getView() == ViewId::Full);
        look->setView (ViewId::Simple);
        r.expect ("settings: the next change writes all of them again", ThemeManager::loadSaved() == ThemeId::Dark
                      && std::abs (ThemeManager::loadSavedScale() - 1.5f) < 0.001f && ThemeManager::loadSavedView() == ViewId::Simple);
        look->setTheme (ThemeId::Dark);
        look->setView (ViewId::Full);
    }
    auto shown = [] (ThemeManager& m)
    {
        return String (tamer::themeName (tamer::currentTheme())) + ", " + String (m.getScale(), 2) + ", " + (m.getView() == ViewId::Full ? "Full" : "Simple");
    };
    auto saved = []
    {
        return String (tamer::themeName (ThemeManager::loadSaved())) + ", " + String (ThemeManager::loadSavedScale(), 2) + ", " + (ThemeManager::loadSavedView() == ViewId::Full ? "Full" : "Simple");
    };
    for (const bool chosenMeanwhile : { false, true })
    {
        ThemeManager::setSettingsFileForTesting (file);   // a process that has not read it yet
        auto held = std::make_unique<HeldFile> (file);
        SharedResourcePointer<ThemeManager> look;
        std::unique_ptr<AudioProcessorEditor> e (rig.proc.createEditor());
        auto* t = dynamic_cast<TamerAudioProcessorEditor*> (e.get());
        const int width = e->getWidth();
        const auto first = shown (*look);
        if (chosenMeanwhile)
            look->setScale (1.25f);
        look->readAgain();
        const auto still = shown (*look);
        held.reset();
        look->readAgain();
        if (chosenMeanwhile)
            r.expect ("settings: ... chosen meanwhile: " + shown (*look) + "; the file keeps " + saved(), shown (*look) == "Sakura, 1.25, Simple" && saved() == "Dark, 1.50, Full");
        else
            r.expect ("settings: held by another program when the first window opens: " + first + ", a second later " + still + "; let go: " + shown (*look)
                          + ", the window " + String (width) + " -> " + String (e->getWidth()) + " px wide",
                      first == "Sakura, 1.00, Simple" && still == first && shown (*look) == "Dark, 1.50, Full" && t->getView() == ViewId::Full && e->getWidth() == roundToInt (1.5 * width));
    }
    {
        ThemeManager::setSettingsFileForTesting (file);
        SharedResourcePointer<ThemeManager> look;
        std::unique_ptr<AudioProcessorEditor> e (rig.proc.createEditor());
        auto* t = dynamic_cast<TamerAudioProcessorEditor*> (e.get());
        file.setReadOnly (true);
        const double start = Time::getMillisecondCounterHiRes();
        look->setView (ViewId::Simple);
        const double ms = Time::getMillisecondCounterHiRes() - start;
        file.setReadOnly (false);
        r.expect ("settings: read-only: Simple is there after " + String (roundToInt (ms)) + " ms (want under 400), the file has " + saved(),
                  ms < 400.0 && t->getView() == ViewId::Simple && (! windows || saved() == "Dark, 1.50, Full"));
    }
    {
        SharedResourcePointer<ThemeManager> look;
        look->setTheme (ThemeId::Sakura);
        look->setScale (1.0f);
        look->setView (ViewId::Simple);
    }
    file.deleteFile();
    {
        SharedResourcePointer<ThemeManager> look;
        r.expect ("settings: no file is no failed read: Sakura, 100 %, Simple", tamer::currentTheme() == ThemeId::Sakura && look->getScale() == 1.0f && look->getView() == ViewId::Simple);
    }
}

//----------------------------------------------------------------------------------------------------------------------
inline void copyAndUndo (Report& r, Rig& rig)
{
    r.line ("Copy:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Full);
    auto p = instance (rig);
    Rig own { *p, rig.audio, rig.block };
    Window w (*p);
    auto* copy = buttonNamed (*w.editor, "Copy");
    auto* undo = buttonNamed (*w.editor, "Undo");
    w.tick();
    own.set ("depth", 13.0f);
    r.expect ("copy: the hint says that Undo takes it back: " + w.hintOver (copy), w.hintOver (copy).contains ("Undo"));
    p->undoManager.clearUndoHistory();
    w.tick();
    const bool before = undo->isEnabled();
    copy->onClick();
    r.expect ("copy: the Undo button lights up at once", ! before && undo->isEnabled());
    undo->onClick();
    r.expect ("copy: ... and goes out with the Undo, Redo lights up", ! undo->isEnabled() && buttonNamed (*w.editor, "Redo")->isEnabled());
}

//----------------------------------------------------------------------------------------------------------------------
inline void everythingHasAHint (Report& r, Rig& rig)
{
    r.line ("hints:");
    SharedResourcePointer<ThemeManager> look;
    for (const auto view : { ViewId::Simple, ViewId::Full })
        for (const auto theme : { ThemeId::Sakura, ThemeId::Dark })
        {
            look->setView (view);
            look->setTheme (theme);
            const String tag = String (view == ViewId::Simple ? "Simple" : "Full") + (theme == ThemeId::Dark ? ", Dark: " : ", Sakura: ");
            for (const int channels : { 2, 1 })
            {
                auto p = instance (rig, channels);
                Rig own { *p, rig.audio, rig.block };
                own.set ("sc", 1.0f);
                own.set ("delta", 1.0f);
                own.play (0.6);
                Window w (*p, 900, 560);
                w.tick();
                auto& bar = w.hintLabel();
                const auto idle = w.hintOver (&w.tamed->getContent());
                StringArray without, tooLong;
                int n = 0;
                auto tryOne = [&] (const String& name, const String& hint)
                {
                    ++n;
                    if (hint.isEmpty() || hint == idle)
                        without.add (name);
                    // (what the bar says about nothing in particular is chosen by its width while it runs)
                    if (hint != idle && (float) tamer::textWidth (bar.getFont(), hint) * kWider > (float) bar.getWidth())
                        tooLong.add (String (roundToInt ((float) tamer::textWidth (bar.getFont(), hint) * kWider)) + " of " + String (bar.getWidth()) + " px: " + hint);
                };
                if (view == ViewId::Full)
                    buttonNamed (*w.editor, "Save")->onClick();   // (its dialog too)
                for (auto* c : all<Component> (*w.editor))
                {
                    const bool control = dynamic_cast<Button*> (c) != nullptr || dynamic_cast<Label*> (c) != nullptr || dynamic_cast<Slider*> (c) != nullptr
                                         || dynamic_cast<ComboBox*> (c) != nullptr || dynamic_cast<MeterView*> (c) != nullptr || dynamic_cast<TextEditor*> (c) != nullptr;
                    if (control && isShown (*c, *w.editor) && c != &bar)
                    {
                        String name = c->getName();
                        if (auto* l = dynamic_cast<Label*> (c))    name = l->getText();
                        if (auto* b = dynamic_cast<Button*> (c))   name = b->getButtonText().isNotEmpty() ? b->getButtonText() : name;
                        tryOne (name, w.hintOver (c));
                    }
                }
                auto& g = *w.spectrum;
                const auto plot = g.testPlot();
                w.editor->createComponentSnapshot (w.editor->getLocalBounds());   // (drawing puts the texts in their places)
                std::vector<std::pair<const char*, Point<float>>> places { { "Low Cut node", g.testNodePos (0) }, { "SC state", g.testScArea().getCentre() } };
                if (view == ViewId::Full)
                    places.push_back ({ "threshold line", { plot.getX() + 60.0f, g.testYForDb (-90.0f) } });
                if (! g.testGrLabelArea().isEmpty())
                    places.push_back ({ "Max", g.testGrLabelArea().getCentre() });
                if (view == ViewId::Simple)
                    places.push_back ({ "graph", { plot.getX() + 40.0f, plot.getBottom() - 30.0f } });
                for (auto& [name, at] : places)
                {
                    g.mouseMove (mouseAt (g, at, at, 0));
                    tryOne (name, w.hintOver (&g));
                }
                const String which = tag + (channels == 1 ? "mono: " : "stereo: ");
                r.expect (which + "each of the " + String (n) + " controls, captions and displays has a hint of its own", without.isEmpty());
                listUpTo (r, without, 12);
                r.expect (which + "the hints fit at 900 px, also with letters " + String (kWider, 2) + " times as wide", tooLong.isEmpty());
                listUpTo (r, tooLong, 12);
            }
        }
    look->setTheme (ThemeId::Sakura);
    look->setView (ViewId::Simple);
}

//----------------------------------------------------------------------------------------------------------------------
/** What one hears is not the result: said the same way in both themes and in the sibling plug-ins. */
inline void listeningMark (Report& r, Rig& rig)
{
    r.line ("the mark for listening:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Simple);
    for (const auto theme : { ThemeId::Sakura, ThemeId::Dark })
    {
        look->setTheme (theme);
        Window w (rig.proc);
        rig.set ("delta", 1.0f);
        w.tick();
        auto* mark = buttonNamed (*w.editor, "LISTEN");
        const String tag = String (tamer::themeName (theme)) + ": ";
        if (mark == nullptr)
        {
            r.expect (tag + "the mark is there", false);
            continue;
        }
        const auto ground = mark->findColour (TextButton::buttonColourId), letters = mark->findColour (TextButton::textColourOffId);
        const auto font = mark->getLookAndFeel().getTextButtonFont (*mark, mark->getHeight());
        const bool red = ground.getRed() > 150 && ground.getGreen() < 90 && ground.getBlue() < 100;
        r.expect (tag + "red ground (" + ground.toDisplayString (false) + "), white bold letters, contrast " + String (contrastOf (ground, letters), 2),
                  red && letters == Colours::white && font.isBold() && contrastOf (ground, letters) >= 4.5f);
        r.expect (tag + "its text fits: " + mark->getButtonText(), mark->getButtonText() == utf8 (u8"LISTEN: DELTA — 누르면 끕니다")
                      && tamer::textWidth (font, mark->getButtonText()) + 12 <= mark->getWidth());
        rig.toDefault ("delta");
    }
    look->setTheme (ThemeId::Sakura);
}

//----------------------------------------------------------------------------------------------------------------------
/** The middle of a capital letter is the middle of the line: on a Mac, whose font does not have it there. */
inline void lettersInTheMiddle (Report& r)
{
    r.line ("letters in the middle of buttons and boxes:");
    // where the middle of an "H" lies in a box, above (-) or below its middle, in sizes of the letters. (A large box: JUCE
    // puts a line on a whole pixel.) raised: the letter is drawn that much higher than the font has it.
    static constexpr int box = 400;
    auto middle = [] (const Font& font, float raised = 0.0f)
    {
        Image img (SoftwareImageType().create (Image::RGB, box, box, true));
        {
            Graphics g (img);
            g.setColour (Colours::white);
            g.setFont (font);
            g.addTransform (AffineTransform::translation (0.0f, -raised * font.getHeightInPoints()));
            g.drawText ("H", img.getBounds(), Justification::centred, false);
        }
        const Image::BitmapData d (img, Image::BitmapData::readOnly);
        int top = box, bottom = 0;
        for (int y = 0; y < box; ++y)
            for (int x = 0; x < box; ++x)
                if (d.getPixelColour (x, y).getRed() > 128)
                {
                    top = jmin (top, y);
                    bottom = jmax (bottom, y + 1);
                }
        return 0.5f * (float) (top + bottom - box) / font.getHeightInPoints();
    };
    for (const bool bold : { false, true })
    {
        const auto options = FontOptions (tamer::uiTypefaceName(), 0.8f * box, bold ? Font::bold : Font::plain);
        const auto capital = tamer::capitalOf (options);
        const Font plain (options), centred (tamer::centredOnCapitals (options, capital)), used (tamer::uiFont (0.8f * box, bold));
        const String tag = String (bold ? "bold" : "plain") + ": ";
        r.expect (tag + "an H is " + String (middle (centred), 3) + " of its size off the middle (as the font comes: " + String (middle (plain), 3) + ")", std::abs (middle (centred)) < 0.012f);
        r.expect (tag + "... and as large as before (" + String (centred.getHeightInPoints(), 2) + ", " + String (plain.getHeightInPoints(), 2) + ")", std::abs (centred.getHeightInPoints() - plain.getHeightInPoints()) < 0.01f);
        // the font of a Mac has its capitals about 0.04 above the baseline
        for (const float raised : { 0.04f, -0.04f })
        {
            const float off = middle (Font (tamer::centredOnCapitals (options, capital.translated (0.0f, -raised))), raised);
            r.expect (tag + "... an H that stands " + String (raised, 2) + " above the baseline: " + String (off, 3), std::abs (off) < 0.012f);
        }
       #if JUCE_MAC
        r.expect (tag + "... in the window's font (" + String (middle (used), 3) + ")", std::abs (middle (used)) < 0.012f);
       #else
        r.expect (tag + "... the window's font is the system's as it comes", approximatelyEqual (used.getAscent(), plain.getAscent()));
       #endif
    }
}

/** Call it with no window open. Returns how many checks failed. */
inline int runUse (TamerAudioProcessor& proc, const AudioBuffer<float>& audio, int block)
{
    Report r;
    Rig rig { proc, audio, block };
    proc.presets.load (0);
    pump (20);
    settingsThatCannotBeRead (r, rig);
    sizeWhenItOpens (r, rig);
    savingSaysWhy (r, rig);
    dragging (r, rig);
    thresholdText (r, rig);
    sidechainLine (r, rig);
    otherMouseButtons (r, rig);
    monoTrack (r, rig);
    meterNumbers (r, rig);
    largestCutOfNow (r, rig);
    wheelAndTouchpad (r, rig);
    copyAndUndo (r, rig);
    everythingHasAHint (r, rig);
    listeningMark (r, rig);
    lettersInTheMiddle (r);
    {
        SharedResourcePointer<ThemeManager> look;
        look->setView (ViewId::Simple);
        look->setTheme (ThemeId::Sakura);
    }
    proc.presets.load (0);
    r.line (r.fails == 0 ? "USING IT: ALL PASS" : "USING IT: " + String (r.fails) + " FAILED");
    return r.fails;
}

} // namespace viewtests

#endif
