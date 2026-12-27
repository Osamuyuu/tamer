// Renders the real editor (same sources as the plug-in) to PNG after feeding audio,
// so the GUI can be checked without a DAW.
// usage: TamerUiShot in.wav out_prefix [seconds [pictures | views]]
//        pictures: only the pictures of both views; views: only the checks of ViewTests.h; use: only those of UseTests.h
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"
#include "UseTests.h"
#include "ViewTests.h"

using namespace juce;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

#if JUCE_WINDOWS
std::vector<std::string> toolArguments();     // tools/HostArgs.cpp: the command line as UTF-8 (main()'s argv is in the system code page)
#endif

static StringArray commandLine ([[maybe_unused]] int argc, [[maybe_unused]] char* argv[])
{
    StringArray a;
   #if JUCE_WINDOWS
    for (const auto& s : toolArguments())
        a.add (String::fromUTF8 (s.c_str()));
   #else
    for (int i = 0; i < argc; ++i)
        a.add (String::fromUTF8 (argv[i]));
   #endif
    return a;
}

static int picturesNotWritten = 0;
static void saveImage (const Image& img, const File& f)
{
    f.deleteFile();
    FileOutputStream os (f);
    PNGImageFormat png;
    if (! os.openedOk() || ! png.writeImageToStream (img, os))
    {
        ++picturesNotWritten;
        say ("  FAIL cannot write " + f.getFullPathName());
        return;
    }
    say ("wrote " + f.getFullPathName() + " (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")");
}

// The controls of the window (they sit in a component of their own, which carries the UI scale).
static const Array<Component*>& partsOf (Component& editor)
{
    auto* e = dynamic_cast<TamerAudioProcessorEditor*> (&editor);
    return (e != nullptr ? e->getContent() : editor).getChildren();
}

static void savePng (Component& c, const File& f)
{
    saveImage (c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f), f);
}

// Draws a popup menu with the look-and-feel calls JUCE's menu window uses, without opening a window.
static Image renderMenu (const PopupMenu& menu, LookAndFeel& lf, int highlightedId)
{
    std::vector<PopupMenu::Item> items;
    int w = 120, rowH = 0;
    for (PopupMenu::MenuItemIterator it (menu); it.next();)
    {
        items.push_back (it.getItem());
        int iw = 0, ih = 0;
        lf.getIdealPopupMenuItemSize (items.back().text, items.back().isSeparator, -1, iw, ih);
        w = jmax (w, iw);
        rowH = jmax (rowH, ih);
    }
    const int border = lf.getPopupMenuBorderSize();
    Image img (Image::ARGB, w + 2 * border, (int) items.size() * rowH + 2 * border, true);
    Graphics g (img);
    lf.drawPopupMenuBackground (g, img.getWidth(), img.getHeight());
    int y = border;
    for (auto& item : items)
    {
        const Rectangle<int> r (border, y, w, rowH);
        if (item.isSectionHeader)
            lf.drawPopupMenuSectionHeader (g, r, item.text);
        else
            lf.drawPopupMenuItem (g, r, item.isSeparator, item.isEnabled, item.itemID == highlightedId, item.isTicked,
                                  item.subMenu != nullptr, item.text, item.shortcutKeyDescription, nullptr, nullptr);
        y += rowH;
    }
    return img;
}

// Counts parameter gestures, to catch one that is begun and never ended.
struct GestureCounter : AudioProcessorListener
{
    int begins = 0, ends = 0;
    void audioProcessorParameterChanged (AudioProcessor*, int, float) override {}
    void audioProcessorChanged (AudioProcessor*, const ChangeDetails&) override {}
    void audioProcessorParameterChangeGestureBegin (AudioProcessor*, int) override { ++begins; }
    void audioProcessorParameterChangeGestureEnd (AudioProcessor*, int) override { ++ends; }
};

// Access to the protected state helpers of AudioProcessor.
struct StateAccess : TamerAudioProcessor
{
    using AudioProcessor::copyXmlToBinary;
    using AudioProcessor::getXmlFromBinary;
};

static int presetAndTextChecks();   // at the end of this file

// Labels, text buttons and combo boxes whose text is wider than the room they have
// (JUCE then squashes the letters or cuts the text off). tight: the texts that use most of their room,
// for the log (fonts differ between systems, this shows how much is to spare).
struct Tightness { std::vector<std::pair<int, String>> seen; };
static Tightness tightness;
static void noteTightness (const String& text, int need, int room)
{
    if (room > 0 && text.isNotEmpty())
        tightness.seen.push_back ({ need * 100 / room, text });
}

static void findCrampedText (Component& c, LookAndFeel& lf, StringArray& out)
{
    if (auto* l = dynamic_cast<Label*> (&c))
    {
        // (the label inside a combo box is measured with the box)
        if (dynamic_cast<ComboBox*> (l->getParentComponent()) == nullptr)
        {
            const int room = l->getWidth() - l->getBorderSize().getLeftAndRight();
            const int need = GlyphArrangement::getStringWidthInt (lf.getLabelFont (*l), l->getText());
            noteTightness (l->getText(), need, room);
            if (l->getText().isNotEmpty() && need > room)
                out.add ("label \"" + l->getText() + "\" needs " + String (need) + " px, has " + String (room));
        }
    }
    else if (auto* b = dynamic_cast<TextButton*> (&c))
    {
        const auto font = lf.getTextButtonFont (*b, b->getHeight());
        const int room = b->getWidth() - 2 * 5;   // (the look draws it across the whole button; this much is to stay free)
        const int need = GlyphArrangement::getStringWidthInt (font, b->getButtonText());
        noteTightness (b->getButtonText(), need, room);
        if (need > room)
            out.add ("button \"" + b->getButtonText() + "\" needs " + String (need) + " px, has " + String (room));
    }
    else if (auto* cb = dynamic_cast<ComboBox*> (&c))
    {
        for (auto* child : cb->getChildren())
            if (auto* l = dynamic_cast<Label*> (child))
            {
                const int room = l->getWidth() - l->getBorderSize().getLeftAndRight();
                const auto font = lf.getComboBoxFont (*cb);
                for (int i = 0; i < cb->getNumItems(); ++i)
                {
                    // every entry has to fit; the preset box (the long one) also adds " *" to a changed preset
                    const int need = GlyphArrangement::getStringWidthInt (font, cb->getItemText (i) + (cb->getNumItems() >= 7 ? " *" : ""));
                    noteTightness (cb->getItemText (i), need, room);
                    if (need > room)
                        out.add ("box entry \"" + cb->getItemText (i) + "\" needs " + String (need) + " px, has " + String (room));
                }
            }
    }
    for (auto* child : c.getChildren())
        if (child->isVisible())
            findCrampedText (*child, lf, out);
}

// The pictures of both views, for the README and to look at: both themes at 100 % and 200 %, the smallest window, Simple
// with settings that only Full shows, and what one hears while a listening mode is on.
static void takePictures (TamerAudioProcessor& proc, const AudioBuffer<float>& audio, const String& prefix)
{
    using namespace tamer;
    SharedResourcePointer<ThemeManager> look;
    auto set = [&proc] (const char* id, float v) { auto* p = proc.apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (v)); };
    auto take = [&] (ThemeId theme, ViewId view, float scale, int w, int h, const String& name)
    {
        look->setTheme (theme);
        look->setScale (scale);
        look->setView (view);
        proc.undoManager.clearUndoHistory();
        std::unique_ptr<AudioProcessorEditor> ed (proc.createEditor());
        ed->setSize (roundToInt ((float) w * scale), roundToInt ((float) h * scale));
        AudioBuffer<float> buf;
        MidiBuffer midi;
        constexpr int block = 512;
        for (int pos = 0; pos < audio.getNumSamples(); pos += block)
        {
            const int n = jmin (block, audio.getNumSamples() - pos);
            buf.makeCopyOf (AudioBuffer<float> (const_cast<float* const*> (audio.getArrayOfReadPointers()), audio.getNumChannels(), pos, n));
            proc.processBlock (buf, midi);
            if ((pos / block) % 4 == 0)
                MessageManager::getInstance()->runDispatchLoopUntil (1);
        }
        MessageManager::getInstance()->runDispatchLoopUntil (40);
        savePng (*ed, File (prefix + "_" + name + ".png"));
    };

    for (const auto theme : { ThemeId::Sakura, ThemeId::Dark })
    {
        const String t = theme == ThemeId::Dark ? "_dark" : "";
        take (theme, ViewId::Simple, 1.0f, 1120, 680, "simple" + t);
        take (theme, ViewId::Full, 1.0f, 1120, 680, "full" + t);
        take (theme, ViewId::Simple, 2.0f, 1120, 680, "simple" + t + "_200");
        take (theme, ViewId::Full, 2.0f, 1120, 680, "full" + t + "_200");
        take (theme, ViewId::Simple, 1.0f, 900, 560, "simple" + t + "_min");
        take (theme, ViewId::Full, 1.0f, 900, 560, "full" + t + "_min");
        take (theme, ViewId::Simple, 1.0f, 1700, 1000, "simple" + t + "_large");

        set ("attack", 1.0f);
        set ("slope", 3.0f);
        set ("s0_on", 1.0f);
        set ("s0_amt", 40.0f);
        set ("delta", 1.0f);
        set ("autogain", 1.0f);
        take (theme, ViewId::Simple, 1.0f, 1120, 680, "simple" + t + "_hidden");
        take (theme, ViewId::Simple, 2.0f, 1120, 680, "simple" + t + "_hidden_200");
        set ("delta", 0.0f);
        set ("sc", 1.0f);
        take (theme, ViewId::Simple, 1.0f, 900, 560, "simple" + t + "_sc_min");
        for (auto* id : { "attack", "slope", "s0_on", "s0_amt", "autogain", "sc" })
        {
            auto* p = proc.apvts.getParameter (id);
            p->setValueNotifyingHost (p->getDefaultValue());
        }
    }

    // a number being typed in Simple, and a node in the hand
    for (const auto theme : { ThemeId::Sakura, ThemeId::Dark })
    {
        look->setTheme (theme);
        look->setScale (1.0f);
        look->setView (ViewId::Simple);
        viewtests::Window w (proc);
        viewtests::Rig { proc, audio, 512 }.play (1.0);
        w.box (0).showEditor();
        auto& g = *w.spectrum;
        const auto node = g.testNodePos (0);
        g.mouseDown (viewtests::mouseAt (g, node, node));
        g.mouseDrag (viewtests::mouseAt (g, node.translated (60.0f, 0.0f), node, 1, true));
        w.tamed->testHintFor (&g);
        w.tick();
        savePng (*w.editor, File (prefix + "_simple" + (theme == ThemeId::Dark ? "_dark" : "") + "_typing.png"));
        g.mouseUp (viewtests::mouseAt (g, node.translated (60.0f, 0.0f), node, 1, true));
        w.tamed->testHintFor (nullptr);
        w.box (0).hideEditor (true);
        proc.presets.load (0);
    }

#ifndef TAMER_OLD_WINDOW
    // a mono track; a name that cannot be saved; 200 % on a screen that has no room for it
    for (const auto theme : { ThemeId::Sakura, ThemeId::Dark })
    {
        const String t = theme == ThemeId::Dark ? "_dark" : "";
        look->setTheme (theme);
        look->setScale (1.0f);
        look->setView (ViewId::Full);
        auto mono = std::make_unique<TamerAudioProcessor>();
        mono->setPlayConfigDetails (1, 1, proc.getSampleRate(), 512);
        mono->prepareToPlay (proc.getSampleRate(), 512);
        viewtests::Window w (*mono);
        viewtests::Rig { *mono, audio, 512 }.play (1.0);
        for (auto* l : viewtests::all<Label> (*w.editor))
            if (l->getText() == "Link")
                w.tamed->testHintFor (l);
        w.tick();
        savePng (*w.editor, File (prefix + "_full" + t + "_mono.png"));
        for (auto* b : viewtests::all<TextButton> (*w.editor))
            if (b->getButtonText() == "Save")
                b->onClick();
        for (auto* o : viewtests::all<SaveOverlay> (*w.editor))
            o->trySave ("???");
        savePng (*w.editor, File (prefix + "_full" + t + "_notsaved.png"));
    }
    {
        const auto screen = screenArea (Component());
        setScreenAreaForTesting ({ 0, 0, 1366, 728 });
        look->setTheme (ThemeId::Sakura);
        look->setScale (2.0f);
        look->setView (ViewId::Simple);
        std::unique_ptr<AudioProcessorEditor> ed (proc.createEditor());
        ed->setVisible (true);
        viewtests::Rig { proc, audio, 512 }.play (1.0);
        dynamic_cast<TamerAudioProcessorEditor*> (ed.get())->testTick();
        savePng (*ed, File (prefix + "_simple_small_screen.png"));
        setScreenAreaForTesting (screen);
    }
#endif

    // Band Listen: the band around 6 kHz, held with the mouse
    {
        look->setTheme (ThemeId::Sakura);
        look->setScale (2.0f);
        look->setView (ViewId::Full);
        proc.undoManager.clearUndoHistory();
        viewtests::Window w (proc, 2240, 1360);
        viewtests::Rig rig { proc, audio, 512 };
        auto& g = *w.spectrum;
        const ModifierKeys alt (ModifierKeys::altModifier | ModifierKeys::leftButtonModifier);
        const Point<float> p (g.testXForFreq (6000.0f), g.testYForDb (-74.0f));
        for (int i = 0; i < 20; ++i)
        {
            if (i == 10)
                g.mouseDown (viewtests::mouseAt (g, p, p, 1, false, alt));
            rig.play (0.1);
            w.tick();
        }
        w.hintOver (&g);
        w.tamed->testHintFor (&g);
        w.tick();
        savePng (*w.editor, File (prefix + "_listen_200.png"));
        w.tamed->testHintFor (nullptr);
        g.mouseUp (viewtests::mouseAt (g, p, p, 1, false));
    }
    look->setTheme (ThemeId::Sakura);
    look->setScale (1.0f);
    look->setView (ViewId::Simple);
}

int main (int mainArgc, char* mainArgv[])
{
    ScopedJuceInitialiser_GUI init;
    const auto argv = commandLine (mainArgc, mainArgv);
    const int argc = argv.size();
    if (argc < 3) { say ("usage: TamerUiShot in.wav out_prefix [seconds]"); return 1; }

    // Everything the test saves (user preset, theme choice) goes to a temp folder, never to the user's real files.
    say ("real theme settings file (not touched): " + tamer::ThemeManager::getSettingsFile().getFullPathName());
    const File testRoot = File::getSpecialLocation (File::tempDirectory)
                              .getChildFile ("TamerUiShot_" + String::toHexString (Random::getSystemRandom().nextInt64()));
    tamer::PresetManager::setUserDirectoryForTesting (testRoot.getChildFile ("Presets"));
    tamer::ThemeManager::setSettingsFileForTesting (testRoot.getChildFile ("Tamer.settings"));
#ifndef TAMER_OLD_WINDOW
    tamer::setScreenAreaForTesting ({ 0, 0, 10000, 10000 });   // the sizes of the windows do not depend on this machine's screen
#endif
    say ("test data folder: " + testRoot.getFullPathName());
    const File inFile { File::getCurrentWorkingDirectory().getChildFile (argv[1]) };
    const String prefix (argv[2]);
    const double seconds = argc > 3 ? String (argv[3]).getDoubleValue() : 6.0;

    AudioFormatManager afm;
    afm.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader (afm.createReaderFor (inFile));
    if (reader == nullptr) { say ("cannot read input"); return 2; }
    const int nCh = juce::jmin (2, (int) reader->numChannels);
    const double sr = reader->sampleRate;
    const int len = (int) juce::jmin<int64> (reader->lengthInSamples, (int64) (seconds * sr));
    AudioBuffer<float> in (nCh, len);
    reader->read (&in, 0, len, 0, true, nCh > 1);

    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        const auto grid = tamer::makeGrid (rate);
        for (float q : { 0.0f, 50.0f, 100.0f })
        {
            const double t0 = Time::getMillisecondCounterHiRes();
            auto ks = tamer::makeKernels (grid, q);
            say ("kernel build " + String (rate, 0) + " Hz, Q " + String (q, 0) + ": "
                 + String (Time::getMillisecondCounterHiRes() - t0, 1) + " ms, " + String ((int) ks->sigBank.size()) + " banks, G="
                 + String (grid.G));
        }
    }

    auto proc = std::make_unique<TamerAudioProcessor>();
    const int block = 512;
    proc->setPlayConfigDetails (nCh, nCh, sr, block);
    proc->prepareToPlay (sr, block);

    if (argc > 4)
    {
        const String only (argv[4]);
        int failed = 0;
        if (only == "views")
            failed = viewtests::run (*proc, in, block);
        if (only == "use")
            failed = viewtests::runUse (*proc, in, block);
        if (only == "pictures")
            takePictures (*proc, in, prefix);
        testRoot.deleteRecursively();
        return failed + picturesNotWritten;
    }

    // The checks below are about the Full view, where every control is: chosen as if in an earlier window, and saved.
    {
        SharedResourcePointer<tamer::ThemeManager> look;
        look->setView (tamer::ViewId::Full);
    }

    std::unique_ptr<AudioProcessorEditor> ed (proc->createEditor());
    ed->setSize (1120, 680);

    auto runAudio = [&] (int from, int to)
    {
#ifndef TAMER_OLD_SOURCES
        // every run starts with an empty GR peak hold, so a screenshot shows the hold of the audio it was fed
        for (auto* c : partsOf (*ed))
            if (auto* view = dynamic_cast<SpectrumView*> (c))
                view->testResetGrPeak();
#endif
        AudioBuffer<float> buf (nCh, block);
        MidiBuffer midi;
        for (int pos = from; pos < to; pos += block)
        {
            const int n = juce::jmin (block, to - pos);
            buf.setSize (nCh, n, false, false, true);
            for (int c = 0; c < nCh; ++c)
                buf.copyFrom (c, 0, in, c, pos, n);
            proc->processBlock (buf, midi);
            // let the editor timers run roughly in step with the audio
            if ((pos / block) % 4 == 0)
                MessageManager::getInstance()->runDispatchLoopUntil (1);
        }
    };

    runAudio (0, len);
    MessageManager::getInstance()->runDispatchLoopUntil (50);
    savePng (*ed, File (prefix + "_default.png"));

    // a bell node + changed knobs, to check that the curve/nodes/knob values follow the parameters
    auto setP = [&] (const String& id, float v)
    {
        auto* p = proc->apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (v));
    };
    setP ("n2_on", 1.0f);
    setP ("n2_freq", 3500.0f);
    setP ("n2_amt", 170.0f);
    setP ("n2_width", 0.7f);
    setP ("depth", 9.0f);
    setP ("q", 75.0f);
    setP ("thresh", -60.0f);
    runAudio (0, len);
    MessageManager::getInstance()->runDispatchLoopUntil (50);
    savePng (*ed, File (prefix + "_edited.png"));

    ed->setSize (1500, 860);
    MessageManager::getInstance()->runDispatchLoopUntil (50);
    savePng (*ed, File (prefix + "_large.png"));

    //==========================================================================
    // Interaction test: synthesised mouse events on the real SpectrumView.
    int fails = 0;
    auto get = [&] (const String& id) { auto* p = proc->apvts.getParameter (id); return p->convertFrom0to1 (p->getValue()); };
    auto check = [&] (const String& what, float got, float want, float tol)
    {
        const bool ok = std::abs (got - want) <= tol;
        if (! ok) ++fails;
        say (String (ok ? "  PASS " : "  FAIL ") + what + ": got " + String (got, 3) + ", want " + String (want, 3));
    };
    auto settle = [] { MessageManager::getInstance()->runDispatchLoopUntil (120); };

    // reset to defaults first
    proc->presets.load (0);
    settle();

    SpectrumView* sv = nullptr;
    for (auto* c : partsOf (*ed))
        if (auto* s = dynamic_cast<SpectrumView*> (c))
            sv = s;
    if (sv == nullptr) { say ("FAIL: SpectrumView not found"); return 3; }

    auto src = Desktop::getInstance().getMainMouseSource();
    auto mk = [&] (Point<float> pos, Point<float> down, int clicks, bool dragged, ModifierKeys mods = {})
    {
        return MouseEvent (src, pos, mods, MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
                           MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX, MouseInputSource::defaultTiltY,
                           sv, sv, Time::getCurrentTime(), down, Time::getCurrentTime(), clicks, dragged);
    };
    auto dragFromTo = [&] (Point<float> a, Point<float> b)
    {
        proc->undoManager.beginNewTransaction();
        sv->mouseDown (mk (a, a, 1, false));
        for (int s = 1; s <= 8; ++s)
            sv->mouseDrag (mk (a + (b - a) * ((float) s / 8.0f), a, 1, true));
        sv->mouseUp (mk (b, a, 1, true));
        settle();
    };
    const auto plotR = sv->testPlot();
    say ("interaction tests (plot " + plotR.toString() + "):");

    // 1) drag the threshold line from -90 dB to -70 dB
    dragFromTo ({ plotR.getCentreX(), sv->testYForDb (-90.0f) }, { plotR.getCentreX(), sv->testYForDb (-70.0f) });
    check ("threshold drag -90 -> -70 dB", get ("thresh"), -70.0f, 0.6f);

    // 2) undo restores -90
    proc->undoManager.undo();
    settle();
    check ("undo threshold", get ("thresh"), -90.0f, 0.2f);

    // 3) drag the low-cut corner from (1.7 kHz) to 3.394 kHz -> half point 2.4 kHz
    {
        const auto p0 = sv->testNodePos (0);
        dragFromTo (p0, { sv->testXForFreq (2400.0f * std::sqrt (2.0f)), p0.y });
        check ("low-cut drag -> 2.4 kHz half point", get ("n0_freq"), 2400.0f, 40.0f);
    }

    // 4) double-click on empty area at (2 kHz, 150 %) adds a bell on the first free node (node 3)
    {
        const Point<float> p { sv->testXForFreq (2000.0f), sv->testYForW (1.5f) };
        proc->undoManager.beginNewTransaction();
        sv->mouseDoubleClick (mk (p, p, 2, false));
        settle();
        check ("double-click adds node 3", get ("n2_on"), 1.0f, 0.0f);
        check ("  type Bell", get ("n2_type"), 0.0f, 0.0f);
        check ("  freq 2 kHz", get ("n2_freq"), 2000.0f, 30.0f);
        check ("  amount 150 %", get ("n2_amt"), 150.0f, 2.0f);
    }

    // 5) mouse wheel up on that node narrows it (width / 1.15)
    {
        const auto p = sv->testNodePos (2);
        MouseWheelDetails w {};
        w.deltaY = 0.25f;   // one notch
        sv->mouseWheelMove (mk (p, p, 0, false), w);
        settle();
        check ("wheel up -> width 1/1.15", get ("n2_width"), 1.0f / 1.15f, 0.01f);
    }

    // 6) drag the bell to (5 kHz, 50 %)
    {
        const auto p0 = sv->testNodePos (2);
        dragFromTo (p0, { sv->testXForFreq (5000.0f), sv->testYForW (0.5f) });
        check ("bell drag freq 5 kHz", get ("n2_freq"), 5000.0f, 80.0f);
        check ("bell drag amount 50 %", get ("n2_amt"), 50.0f, 2.0f);
    }

    // 7) double-click on the bell removes it
    {
        const auto p = sv->testNodePos (2);
        sv->mouseDoubleClick (mk (p, p, 2, false));
        settle();
        check ("double-click removes node 3", get ("n2_on"), 0.0f, 0.0f);
    }

    // 8) A/B: B gets depth 12, A keeps 6
    {
        proc->presets.load (0);
        settle();
        proc->selectSlot (1);
        auto* d = proc->apvts.getParameter ("depth");
        d->setValueNotifyingHost (d->convertTo0to1 (12.0f));
        settle();
        proc->selectSlot (0);
        settle();
        check ("A/B: slot A depth", get ("depth"), 6.0f, 0.01f);
        proc->selectSlot (1);
        settle();
        check ("A/B: slot B depth", get ("depth"), 12.0f, 0.01f);
        proc->selectSlot (0);
        settle();
    }

    // 9) factory preset values
    {
        proc->presets.load (3);
        settle();
        check ("preset 4 (sibilance) depth", get ("depth"), 7.0f, 0.01f);
        check ("preset 4 low-cut freq", get ("n0_freq"), 4200.0f, 1.0f);
        proc->presets.load (0);
        settle();
        check ("preset 1 restores low-cut 1.2 kHz", get ("n0_freq"), 1200.0f, 0.5f);
    }

    // 10) user preset save / load / delete (test file removed afterwards)
    {
        auto* d = proc->apvts.getParameter ("depth");
        d->setValueNotifyingHost (d->convertTo0to1 (11.5f));
        settle();
        const bool saved = proc->presets.saveUser ("__tamer_selftest__");
        check ("user preset saved", saved ? 1.0f : 0.0f, 1.0f, 0.0f);
        proc->presets.load (0);
        settle();
        const int idx = proc->presets.getNames().indexOf ("__tamer_selftest__");
        proc->presets.load (idx);
        settle();
        check ("user preset reload depth", get ("depth"), 11.5f, 0.01f);
        tamer::PresetManager::getUserDirectory().getChildFile ("__tamer_selftest__.xml").deleteFile();
        proc->presets.refresh();
        proc->presets.load (0);
        settle();
    }

    // 11) presets must not touch Auto Gain / Bypass / Delta; Auto Gain readout follows the engine
    {
        auto setB = [&] (const String& id, bool v)
        {
            auto* p = proc->apvts.getParameter (id);
            p->setValueNotifyingHost (v ? 1.0f : 0.0f);
        };
        setB ("autogain", true);
        settle();
        proc->presets.load (2);
        settle();
        check ("preset load keeps Auto Gain on", get ("autogain"), 1.0f, 0.0f);
        proc->presets.load (0);
        settle();
        runAudio (0, len);
        settle();
        const float agDb = proc->engine.getAutoGainDb();
        check ("auto gain estimate is positive after audio", agDb > 0.05f && agDb < 3.0f ? 1.0f : 0.0f, 1.0f, 0.0f);
        say ("    (auto gain now " + String (agDb, 2) + " dB)");
        savePng (*ed, File (prefix + "_autogain.png"));
        setB ("autogain", false);
        settle();
    }

    auto findView = [&]() -> SpectrumView*
    {
        for (auto* c : partsOf (*ed))
            if (auto* s = dynamic_cast<SpectrumView*> (c))
                return s;
        return nullptr;
    };
    auto findButton = [&] (const String& text) -> TextButton*
    {
        for (auto* c : partsOf (*ed))
            if (auto* b = dynamic_cast<TextButton*> (c); b != nullptr && b->getButtonText() == text)
                return b;
        return nullptr;
    };
    auto ok = [] (bool b) { return b ? 1.0f : 0.0f; };

    // 12) sensitivity curve: edited through the Sensitivity tab, independent of the amount nodes
    {
        using Curve = SpectrumView::Curve;
        proc->presets.load (0);
        settle();
        sv->testCurveButton (Curve::Sens).triggerClick();
        settle();
        check ("sens tab selects the sensitivity curve", ok (sv->getCurve() == Curve::Sens), 1.0f, 0.0f);

        const Point<float> p { sv->testXForFreq (2000.0f), sv->testYForSens (50.0f) };
        proc->undoManager.beginNewTransaction();
        sv->mouseDoubleClick (mk (p, p, 2, false));
        settle();
        check ("sens: double-click adds sens node 1", get ("s0_on"), 1.0f, 0.0f);
        check ("sens:   type Bell", get ("s0_type"), 0.0f, 0.0f);
        check ("sens:   freq 2 kHz", get ("s0_freq"), 2000.0f, 30.0f);
        check ("sens:   offset +50 %", get ("s0_amt"), 50.0f, 1.5f);
        check ("sens: amount node 3 untouched", get ("n2_on"), 0.0f, 0.0f);

        dragFromTo (sv->testSensNodePos (0), { sv->testXForFreq (4000.0f), sv->testYForSens (-30.0f) });
        check ("sens: drag -> freq 4 kHz", get ("s0_freq"), 4000.0f, 60.0f);
        check ("sens: drag -> offset -30 %", get ("s0_amt"), -30.0f, 1.5f);

        {
            const auto q = sv->testSensNodePos (0);
            MouseWheelDetails w {};
            w.deltaY = 0.25f;
            sv->mouseWheelMove (mk (q, q, 0, false), w);
            settle();
            check ("sens: wheel up -> width 1/1.15", get ("s0_width"), 1.0f / 1.15f, 0.01f);
        }

        // a high shelf: its handle sits where the full offset is reached (freq * 2^(w/2)) and drags from there
        setP ("s1_type", 2.0f);
        setP ("s1_freq", 5000.0f);
        setP ("s1_amt", 30.0f);
        setP ("s1_width", 1.0f);
        setP ("s1_on", 1.0f);
        settle();
        {
            const auto h = sv->testSensNodePos (1);
            check ("sens: high-shelf handle x at 5 kHz * 2^0.5", h.x, sv->testXForFreq (5000.0f * std::sqrt (2.0f)), 1.0f);
            check ("sens: high-shelf handle y at +30 %", h.y, sv->testYForSens (30.0f), 1.0f);
        }
        dragFromTo (sv->testSensNodePos (1), { sv->testXForFreq (8000.0f * std::sqrt (2.0f)), sv->testYForSens (60.0f) });
        check ("sens: high-shelf drag -> freq 8 kHz", get ("s1_freq"), 8000.0f, 120.0f);
        check ("sens: high-shelf drag -> offset +60 %", get ("s1_amt"), 60.0f, 1.5f);

        // while the sensitivity curve is edited the amount nodes are not grabbed
        {
            const auto a = sv->testNodePos (0);
            proc->undoManager.beginNewTransaction();
            sv->mouseDoubleClick (mk (a, a, 2, false));
            settle();
            check ("sens mode: double-click on the amount low-cut keeps it", get ("n0_on"), 1.0f, 0.0f);
            check ("sens mode: ... and adds a sens node there instead", get ("s2_on"), 1.0f, 0.0f);
        }

        {
            const auto q = sv->testSensNodePos (0);
            proc->undoManager.beginNewTransaction();
            sv->mouseDoubleClick (mk (q, q, 2, false));
            settle();
            check ("sens: double-click removes sens node 1", get ("s0_on"), 0.0f, 0.0f);
            proc->undoManager.undo();
            settle();
            check ("sens: undo brings it back", get ("s0_on"), 1.0f, 0.0f);
        }

        runAudio (0, len);
        settle();
        savePng (*ed, File (prefix + "_sens.png"));

        // the curve being edited is remembered when the window is closed and opened again
        ed.reset();
        ed.reset (proc->createEditor());
        ed->setSize (1120, 680);
        settle();
        sv = findView();
        check ("sens: reopened window is still on the Sensitivity tab", ok (sv != nullptr && sv->getCurve() == Curve::Sens), 1.0f, 0.0f);
        if (sv != nullptr)
            sv->testCurveButton (Curve::Amount).triggerClick();
        settle();
        check ("amount tab back", ok (sv != nullptr && sv->getCurve() == Curve::Amount), 1.0f, 0.0f);
        proc->presets.load (0);
        settle();
        check ("preset load resets the sensitivity curve", get ("s0_on") + get ("s1_on") + get ("s2_on") + get ("s3_on"), 0.0f, 0.0f);
    }

    // The editor's timer is ticked by hand where a check depends on it, and the displays run on a test clock that
    // only moves when the test moves it: no check depends on how fast this machine (or a CI runner) is.
    auto* edT = dynamic_cast<TamerAudioProcessorEditor*> (ed.get());
    if (edT == nullptr) { say ("FAIL: editor type"); return 3; }
#ifndef TAMER_OLD_SOURCES
    double fakeNowMs = Time::getMillisecondCounterHiRes();
    auto useTestClock = [&] (bool on)
    {
        if (on)
        {
            fakeNowMs = jmax (fakeNowMs, Time::getMillisecondCounterHiRes());
            tamer::setUiClockForTesting ([&fakeNowMs] { return fakeNowMs; });
        }
        else
        {
            tamer::setUiClockForTesting (nullptr);
        }
    };
    auto tickAfter = [&] (double ms) { fakeNowMs += ms; edT->testTick(); };
#else
    auto useTestClock = [] (bool) {};
    auto tickAfter = [&] (double ms) { MessageManager::getInstance()->runDispatchLoopUntil ((int) ms + 40); };
#endif

    // 13) sidechain: SC switch, Listen only together with SC, status for not connected / silent / active,
    //     presets leave it alone
    {
        using St = SpectrumView::ScStatus;
        auto* scB = findButton ("SC");
        auto* lisB = findButton ("Listen");
        check ("sc: SC and Listen buttons exist", ok (scB != nullptr && lisB != nullptr), 1.0f, 0.0f);
        if (scB != nullptr && lisB != nullptr && sv != nullptr)
        {
            useTestClock (true);
            check ("sc: Listen disabled while SC is off", ok (! lisB->isEnabled()), 1.0f, 0.0f);
            check ("sc: status off", ok (sv->getSidechainStatus() == St::Off), 1.0f, 0.0f);
            scB->triggerClick();
            settle();
            check ("sc: SC button switches the parameter on", get ("sc"), 1.0f, 0.0f);
            tickAfter (20.0);
            check ("sc: Listen enabled with SC on", ok (lisB->isEnabled()), 1.0f, 0.0f);
            runAudio (0, len);   // the plain processor here has its sidechain bus switched off
            tickAfter (20.0);
            check ("sc: status 'not connected' without a sidechain bus", ok (sv->getSidechainStatus() == St::NotConnected), 1.0f, 0.0f);
            savePng (*ed, File (prefix + "_sc_notconnected.png"));
            proc->presets.load (2);
            settle();
            check ("sc: preset load keeps SC on", get ("sc"), 1.0f, 0.0f);
            proc->presets.load (0);
            settle();

            // switch the sidechain bus on (as a DAW does when something is routed to it)
            auto lay = proc->getBusesLayout();
            lay.inputBuses.getReference (1) = AudioChannelSet::stereo();
            check ("sc: stereo sidechain bus accepted", ok (proc->setBusesLayout (lay)), 1.0f, 0.0f);
            proc->prepareToPlay (sr, block);
            AudioBuffer<float> silence (2, len);
            silence.clear();
            auto runWithSc = [&] (const AudioBuffer<float>& scSrc)
            {
                AudioBuffer<float> buf (nCh + 2, block);
                MidiBuffer midi;
                for (int pos = 0; pos < len; pos += block)
                {
                    const int n = jmin (block, len - pos);
                    buf.setSize (nCh + 2, n, false, false, true);
                    for (int c = 0; c < nCh; ++c)
                        buf.copyFrom (c, 0, in, c, pos, n);
                    for (int c = 0; c < 2; ++c)
                        buf.copyFrom (nCh + c, 0, scSrc, jmin (c, scSrc.getNumChannels() - 1), pos, n);
                    proc->processBlock (buf, midi);
                    if ((pos / block) % 4 == 0)
                        MessageManager::getInstance()->runDispatchLoopUntil (1);
                }
                settle();
            };
            runWithSc (silence);
            tickAfter (700.0);   // "no signal" once nothing came for 0.6 s
            check ("sc: status 'no signal' with a silent sidechain", ok (sv->getSidechainStatus() == St::Silent), 1.0f, 0.0f);
            runWithSc (in);
            tickAfter (20.0);
            check ("sc: status 'detecting' with a sidechain signal", ok (sv->getSidechainStatus() == St::Active), 1.0f, 0.0f);
            check ("sc: host feeds 2 sidechain channels", (float) proc->scChannels.load(), 2.0f, 0.0f);
            savePng (*ed, File (prefix + "_sc_active.png"));
            lisB->triggerClick();
            settle();
            runWithSc (in);
            tickAfter (20.0);
            check ("sc: status 'listening'", ok (sv->getSidechainStatus() == St::Listening), 1.0f, 0.0f);
            runWithSc (silence);
            tickAfter (700.0);
            runWithSc (silence);   // (the host goes on playing)
            tickAfter (20.0);
            check ("sc: 'no signal' again 0.6 s after the signal stopped", ok (sv->getSidechainStatus() == St::Silent), 1.0f, 0.0f);
            lisB->triggerClick();
            scB->triggerClick();
            settle();
            check ("sc: SC off again", get ("sc") + get ("sclisten"), 0.0f, 0.0f);
            lay.inputBuses.getReference (1) = AudioChannelSet::disabled();
            proc->setBusesLayout (lay);
            proc->prepareToPlay (sr, block);
            settle();
            useTestClock (false);
        }
    }

    // 15) a DAW that hands over audio in bursts (large buffer, e.g. 4 x 512 samples at once, then ~46 ms of
    //     nothing): a steady tone must give a steady meter and spectrum, not a display that sags between bursts.
    //     Six display ticks per burst, on the test clock.
    {
        edT = dynamic_cast<TamerAudioProcessorEditor*> (ed.get());
        MeterView* mv = nullptr;
        for (auto* c : partsOf (*ed))
            if (auto* m = dynamic_cast<MeterView*> (c))
                mv = m;
        auto* sv2 = findView();
        check ("bursty host: views found", mv != nullptr && sv2 != nullptr ? 1.0f : 0.0f, 1.0f, 0.0f);
        if (mv != nullptr && sv2 != nullptr)
        {
            proc->presets.load (0);
            settle();
            const int n = (int) (sr * 4.0);
            AudioBuffer<float> tone (nCh, n);
            for (int i = 0; i < n; ++i)
                for (int c = 0; c < nCh; ++c)
                    tone.setSample (c, i, 0.25f * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * i / sr));
            std::vector<float> meterSeen, specSeen;
            AudioBuffer<float> buf (nCh, block);
            MidiBuffer midi;
            const double tickMs = 4.0 * block * 1000.0 / sr / 6.0;
            int pos = 0, burst = 0;
            useTestClock (true);
            while (pos + 4 * block <= n)
            {
                for (int b = 0; b < 4; ++b, pos += block)
                {
                    for (int c = 0; c < nCh; ++c)
                        buf.copyFrom (c, 0, tone, c, pos, block);
                    proc->processBlock (buf, midi);
                }
                for (int k = 0; k < 6; ++k)
                {
                    tickAfter (tickMs);
                    if (burst >= 30)
                    {
                        meterSeen.push_back (mv->testLevel (0));
                        specSeen.push_back (sv2->testSpecAt (1000.0f));
                    }
                }
                ++burst;
            }
            useTestClock (false);
            auto range = [] (const std::vector<float>& v) { return *std::max_element (v.begin(), v.end()) - *std::min_element (v.begin(), v.end()); };
            say ("    meter " + String (*std::min_element (meterSeen.begin(), meterSeen.end()), 2) + " .. "
                 + String (*std::max_element (meterSeen.begin(), meterSeen.end()), 2) + " dB, spectrum at 1 kHz "
                 + String (*std::min_element (specSeen.begin(), specSeen.end()), 2) + " .. "
                 + String (*std::max_element (specSeen.begin(), specSeen.end()), 2) + " dB");
            check ("bursty host: IN meter holds still (range dB)", range (meterSeen), 0.0f, 0.2f);
            check ("bursty host: spectrum at the tone holds still (range dB)", range (specSeen), 0.0f, 0.6f);
        }
    }

    // 14) themes (gear menu): Sakura by default, a switch reaches every open Tamer window, the choice is saved
    {
        using tamer::ThemeId;
        auto sameColour = [] (Colour a, Colour b)
        {
            return std::abs ((int) a.getRed() - (int) b.getRed()) <= 1 && std::abs ((int) a.getGreen() - (int) b.getGreen()) <= 1
                && std::abs ((int) a.getBlue() - (int) b.getBlue()) <= 1;
        };
        auto drawnIn = [&] (Component& c, ThemeId id)
        {
            // top bar and the background margin left of the display
            const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
            const auto& p = tamer::paletteFor (id);
            return sameColour (img.getPixelAt (4, 4), p.bar) && sameColour (img.getPixelAt (4, c.getHeight() / 2), p.bg) ? 1.0f : 0.0f;
        };
        auto gearPlacedOk = [] (Component& editor)
        {
            Component* gear = nullptr;
            for (auto* c : partsOf (editor))
                if (dynamic_cast<GearButton*> (c) != nullptr)
                    gear = c;
            if (gear == nullptr || ! gear->isVisible() || gear->getRight() > editor.getWidth() || gear->getBottom() > 40)
                return 0.0f;
            for (auto* c : partsOf (editor))
                if (c != gear && c->isVisible() && c->getBounds().intersects (gear->getBounds()))
                    return 0.0f;
            return 1.0f;
        };
        auto menuText = [] (TamerAudioProcessorEditor& e)
        {
            const auto m = e.createSettingsMenu();
            String s;
            for (PopupMenu::MenuItemIterator it (m); it.next();)
            {
                const auto& item = it.getItem();
                s << (item.isSectionHeader ? "#" : "") << (item.isSeparator ? "-" : item.text) << (item.isTicked ? "*" : "")
                  << (item.isEnabled || item.isSectionHeader || item.isSeparator ? "" : "(disabled)") << "|";
            }
            return s;
        };
        auto check1 = [&] (const String& what, bool ok) { check (what, ok ? 1.0f : 0.0f, 1.0f, 0.0f); };

        // states where a light theme can hide text: a knob value box being typed into, the preset-name dialog
        auto snapshotEditing = [&] (const String& tag)
        {
            Label* valueBox = nullptr;
            for (auto* c : partsOf (*ed))
                if (auto* k = dynamic_cast<Knob*> (c))
                    for (auto* kc : k->getChildren())
                        if (auto* l = dynamic_cast<Label*> (kc); l != nullptr && l->isEditableOnDoubleClick() && valueBox == nullptr)
                            valueBox = l;
            check1 ("theme" + tag + ": knob value box found", valueBox != nullptr);
            if (valueBox == nullptr)
                return;
            valueBox->showEditor();
            settle();
            check1 ("theme" + tag + ": value box opens an editor", valueBox->isBeingEdited());
            if (auto* te = valueBox->getCurrentTextEditor())
                check1 ("theme" + tag + ": box being typed into has a visible edge",
                        ! te->findColour (TextEditor::outlineColourId).isTransparent()
                            && ! te->findColour (TextEditor::focusedOutlineColourId).isTransparent());
            savePng (*ed, File (prefix + tag + "_editing.png"));
            valueBox->hideEditor (true);
            settle();

            for (auto* c : partsOf (*ed))
                if (auto* b = dynamic_cast<TextButton*> (c); b != nullptr && b->getButtonText() == "Save")
                    b->triggerClick();
            settle();
            SaveOverlay* overlay = nullptr;
            for (auto* c : partsOf (*ed))
                if (auto* o = dynamic_cast<SaveOverlay*> (c))
                    overlay = o;
            check1 ("theme" + tag + ": Save opens the preset-name dialog", overlay != nullptr);
            if (overlay == nullptr)
                return;
            savePng (*ed, File (prefix + tag + "_savedialog.png"));
            for (auto* oc : overlay->getChildren())
                if (auto* b = dynamic_cast<TextButton*> (oc); b != nullptr && b->getButtonText() == String::fromUTF8 (u8"취소"))
                    b->triggerClick();
            settle();
            bool closed = true;
            for (auto* c : partsOf (*ed))
                if (dynamic_cast<SaveOverlay*> (c) != nullptr)
                    closed = false;
            check1 ("theme" + tag + ": Cancel closes the dialog", closed);
        };

        ed->setSize (1120, 680);
        settle();
        auto* ted = dynamic_cast<TamerAudioProcessorEditor*> (ed.get());
        check1 ("theme: Sakura when nothing is saved", tamer::currentTheme() == ThemeId::Sakura);
        check1 ("theme: window drawn in Sakura", drawnIn (*ed, ThemeId::Sakura) > 0.5f);
        check1 ("theme: gear button at the top right, overlaps nothing (1120 px)", gearPlacedOk (*ed) > 0.5f);
        say ("    menu: " + menuText (*ted));
        const String versionLine = String::fromUTF8 (u8"#화면 배율 (UI Scale)|75 %|100 %*|125 %|150 %|200 %|") + "-|"
                                   + String (JucePlugin_Name) + " " + JucePlugin_VersionString + "(disabled)|";
        check1 ("theme: menu Theme / Sakura (ticked) / Dark, UI Scale, then the version (cannot be chosen)",
                menuText (*ted) == "#Theme|Sakura*|Dark|" + versionLine);
        {
            const auto m = ted->createSettingsMenu();
            saveImage (renderMenu (m, ed->getLookAndFeel(), 2), File (prefix + "_menu_sakura.png"));
        }
        snapshotEditing ("");

        // a second plug-in instance with its own editor, at the minimum size
        auto proc2 = std::make_unique<TamerAudioProcessor>();
        proc2->setPlayConfigDetails (nCh, nCh, sr, block);
        proc2->prepareToPlay (sr, block);
        std::unique_ptr<AudioProcessorEditor> ed2 (proc2->createEditor());
        ed2->setSize (900, 560);
        settle();
        check1 ("theme: gear button overlaps nothing at the minimum size (900 px)", gearPlacedOk (*ed2) > 0.5f);
        savePng (*ed2, File (prefix + "_min.png"));

        ted->settingsMenuChosen (2);   // "Dark" picked in window 1
        settle();
        check1 ("theme: Dark in window 1", drawnIn (*ed, ThemeId::Dark) > 0.5f);
        check1 ("theme: Dark in window 2 (other instance)", drawnIn (*ed2, ThemeId::Dark) > 0.5f);
        check1 ("theme: choice saved", tamer::ThemeManager::loadSaved() == ThemeId::Dark);
        check1 ("theme: menu ticks Dark", menuText (*ted) == "#Theme|Sakura|Dark*|" + versionLine);
        {
            const auto m = ted->createSettingsMenu();
            saveImage (renderMenu (m, ed->getLookAndFeel(), 1), File (prefix + "_menu_dark.png"));
        }
        savePng (*ed2, File (prefix + "_dark_min.png"));
        ed2.reset();
        proc2.reset();
        snapshotEditing ("_dark");

        // Dark screenshots of the same states as the Sakura ones (the engine starts from nothing, as it did
        // for those: the test tone of the burst test above would otherwise still be in the analysis)
        proc->presets.load (0);
        proc->prepareToPlay (sr, block);
        settle();
        runAudio (0, len);
        settle();
        savePng (*ed, File (prefix + "_dark_default.png"));
        setP ("n2_on", 1.0f);
        setP ("n2_freq", 3500.0f);
        setP ("n2_amt", 170.0f);
        setP ("n2_width", 0.7f);
        setP ("depth", 9.0f);
        setP ("q", 75.0f);
        setP ("thresh", -60.0f);
        runAudio (0, len);
        settle();
        savePng (*ed, File (prefix + "_dark_edited.png"));
        ed->setSize (1500, 860);
        settle();
        savePng (*ed, File (prefix + "_dark_large.png"));
        ed->setSize (1120, 680);
        proc->presets.load (0);
        auto* ag = proc->apvts.getParameter ("autogain");
        ag->setValueNotifyingHost (1.0f);
        settle();
        runAudio (0, len);
        settle();
        savePng (*ed, File (prefix + "_dark_autogain.png"));
        ag->setValueNotifyingHost (0.0f);
        settle();
        for (auto* id : { "delta", "bypass" })
            proc->apvts.getParameter (id)->setValueNotifyingHost (1.0f);
        settle();
        savePng (*ed, File (prefix + "_dark_buttons.png"));
        for (auto* id : { "delta", "bypass" })
            proc->apvts.getParameter (id)->setValueNotifyingHost (0.0f);
        settle();

        // Dark: sensitivity curve being edited + the sidechain warning
        if (auto* v = findView())
        {
            setP ("s0_freq", 3150.0f);
            setP ("s0_amt", 40.0f);
            setP ("s0_on", 1.0f);
            setP ("s1_type", 2.0f);
            setP ("s1_freq", 6000.0f);
            setP ("s1_amt", -25.0f);
            setP ("s1_on", 1.0f);
            v->setCurve (SpectrumView::Curve::Sens);
            proc->apvts.getParameter ("sc")->setValueNotifyingHost (1.0f);
            runAudio (0, len);
            settle();
            savePng (*ed, File (prefix + "_dark_sens_sc.png"));
            v->setCurve (SpectrumView::Curve::Amount);
            proc->apvts.getParameter ("sc")->setValueNotifyingHost (0.0f);
            proc->presets.load (0);
            settle();
        }

        // closing every window and opening a new one restores the saved choice
        const auto settingsFile = tamer::ThemeManager::getSettingsFile();
        auto writeSaved = [&] (const String& name)
        {
            PropertiesFile::Options o;
            o.storageFormat = PropertiesFile::storeAsXML;
            o.millisecondsBeforeSaving = -1;
            PropertiesFile pf (settingsFile, o);
            pf.setValue ("theme", name);
            pf.setValue ("view", "Full");   // (these checks and the ones after them are about the Full view)
            pf.saveIfNeeded();
        };
        auto reopen = [&]
        {
            ed.reset();   // last window closed: the shared theme state is released
            ed.reset (proc->createEditor());
            ed->setSize (1120, 680);
            settle();
        };
        writeSaved ("Sakura");   // as if an earlier session had saved Sakura
        reopen();
        check1 ("theme: reopened window follows the saved choice (Sakura)",
                tamer::currentTheme() == ThemeId::Sakura && drawnIn (*ed, ThemeId::Sakura) > 0.5f);
        writeSaved ("Dark");
        reopen();
        check1 ("theme: reopened window follows the saved choice (Dark)",
                tamer::currentTheme() == ThemeId::Dark && drawnIn (*ed, ThemeId::Dark) > 0.5f);

        // a damaged or unknown setting falls back to the default, Sakura
        settingsFile.replaceWithText ("not a settings file");
        check1 ("theme: damaged settings file -> Sakura", tamer::ThemeManager::loadSaved() == ThemeId::Sakura);
        writeSaved ("Purple");
        check1 ("theme: unknown theme name -> Sakura", tamer::ThemeManager::loadSaved() == ThemeId::Sakura);

        // the theme is a per-computer preference: it is not saved into the plug-in state (projects)
        {
            MemoryBlock mb;
            proc->getStateInformation (mb);
            const std::string bytes (static_cast<const char*> (mb.getData()), mb.getSize());
            check1 ("theme: not stored in the plug-in state",
                    bytes.find ("Sakura") == std::string::npos && bytes.find ("theme") == std::string::npos);
        }

        // back to Sakura through the menu
        if (auto* t = dynamic_cast<TamerAudioProcessorEditor*> (ed.get()))
            t->settingsMenuChosen (1);
        settle();
        check1 ("theme: back to Sakura", drawnIn (*ed, ThemeId::Sakura) > 0.5f);
        check1 ("theme: Sakura saved", tamer::ThemeManager::loadSaved() == ThemeId::Sakura);
    }

    //==========================================================================
    // 1.4.0 regression tests. A check follows its action directly wherever the plug-in has to be right at
    // once (Undo straight after a change, for instance). What the editor's timer shows is checked after one
    // tick of that timer, run by the test itself, so no check waits on the clock.
    {
        auto expect = [&] (const String& what, bool cond) { check (what, cond ? 1.0f : 0.0f, 1.0f, 0.0f); };
        TamerAudioProcessorEditor* ted = nullptr;
#ifndef TAMER_OLD_SOURCES
        auto pumpUntil = [&] (const std::function<bool()>& done)
        {
            if (ted != nullptr)
                ted->testTick();
            return done();
        };
#else
        // (the 1.3.2 editor cannot be ticked from outside: pump messages until its timer has run)
        auto pumpUntil = [] (const std::function<bool()>& done)
        {
            const double end = Time::getMillisecondCounterHiRes() + 5000.0;
            while (! done() && Time::getMillisecondCounterHiRes() < end)
                MessageManager::getInstance()->runDispatchLoopUntil (20);
            return done();
        };
#endif
        auto setN = [] (TamerAudioProcessor& pr, const char* id, float v)
        {
            auto* p = pr.apvts.getParameter (id);
            p->setValueNotifyingHost (p->convertTo0to1 (v));
        };
        auto getN = [] (TamerAudioProcessor& pr, const char* id)
        {
            auto* p = pr.apvts.getParameter (id);
            return p->convertFrom0to1 (p->getValue());
        };
        auto isBad = [] (float s)
        {
            uint32 bits;
            std::memcpy (&bits, &s, sizeof (bits));
            return (bits & 0x7f800000u) == 0x7f800000u;
        };

        ed.reset();
        proc->presets.load (0);
        proc->selectSlot (0);
        proc->undoManager.clearUndoHistory();
        ed.reset (proc->createEditor());
        ed->setSize (1120, 680);
        settle();
        ted = dynamic_cast<TamerAudioProcessorEditor*> (ed.get());
        auto* v = findView();
        auto paintNow = [&] { ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f); };

        auto evOn = [&] (Component* c, Point<float> pos, Point<float> down, int clicks, bool dragged, ModifierKeys mods = {})
        {
            return MouseEvent (src, pos, mods, MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
                               MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX, MouseInputSource::defaultTiltY,
                               c, c, Time::getCurrentTime(), down, Time::getCurrentTime(), clicks, dragged);
        };
        // a drag as JUCE delivers it: the component first, then the editor (which listens to all its children)
        auto userDrag = [&] (Point<float> a, Point<float> b)
        {
            const auto d = evOn (v, a, a, 1, false);
            v->mouseDown (d);
            ted->mouseDown (d);
            for (int s = 1; s <= 8; ++s)
                v->mouseDrag (evOn (v, a + (b - a) * ((float) s / 8.0f), a, 1, true));
            v->mouseUp (evOn (v, b, a, 1, true));
        };
        // smooth: precise deltas (trackpad, Magic Mouse); inertial: momentum after the fingers have left the trackpad
        auto userWheel = [&] (Component* target, Point<float> pos, float deltaX, float deltaY, bool smooth = false,
                              bool inertial = false)
        {
            MouseWheelDetails w {};
            w.deltaX = deltaX;
            w.deltaY = deltaY;
            w.isSmooth = smooth;
            w.isInertial = inertial;
            target->mouseWheelMove (evOn (target, pos, pos, 0, false), w);
        };
        auto clickButton = [&] (const String& text)
        {
            if (auto* b = findButton (text))
            {
                ted->mouseDown (evOn (b, { 4.0f, 4.0f }, { 4.0f, 4.0f }, 1, false));
                if (b->getClickingTogglesState())
                    b->setToggleState (! b->getToggleState(), sendNotificationSync);
                else if (b->onClick != nullptr)
                    b->onClick();
            }
        };
        std::vector<Knob*> knobList;
        auto findKnobs = [&]
        {
            knobList.clear();
            for (auto* c : partsOf (*ed))
                if (auto* k = dynamic_cast<Knob*> (c))
                    knobList.push_back (k);
        };
        findKnobs();
        auto knobSlider = [&] (int index) -> Slider*
        {
            if (index < (int) knobList.size())
                for (auto* kc : knobList[(size_t) index]->getChildren())
                    if (auto* sl = dynamic_cast<Slider*> (kc))
                        return sl;
            return nullptr;
        };
        auto knobBox = [&] (int index) -> Label*
        {
            if (index < (int) knobList.size())
                for (auto* kc : knobList[(size_t) index]->getChildren())
                    if (auto* l = dynamic_cast<Label*> (kc); l != nullptr && l->isEditableOnDoubleClick())
                        return l;
            return nullptr;
        };
        auto reopen = [&]
        {
            ed.reset();
            ed.reset (proc->createEditor());
            ed->setSize (1120, 680);
            settle();
            ted = dynamic_cast<TamerAudioProcessorEditor*> (ed.get());
            v = findView();
            findKnobs();
        };
        const float cx = v->testPlot().getCentreX();

        //----------------------------------------------------------------------
        // Undo right after a change undoes that change (no waiting in between)
        say ("undo:");
        userDrag ({ cx, v->testYForDb (-90.0f) }, { cx, v->testYForDb (-70.0f) });
        check ("undo: threshold dragged to -70 dB", get ("thresh"), -70.0f, 0.6f);
        clickButton ("Undo");
        check ("undo: Undo right after the drag restores -90 dB", get ("thresh"), -90.0f, 0.2f);
        clickButton ("Redo");
        check ("undo: Redo brings -70 dB back", get ("thresh"), -70.0f, 0.6f);
        settle();   // some idle time, then a single click on a switch and Undo straight away
        clickButton ("Delta");
        check ("undo: Delta switched on", get ("delta"), 1.0f, 0.0f);
        clickButton ("Undo");
        check ("undo: Undo right after the click switches Delta off again", get ("delta"), 0.0f, 0.0f);
        check ("undo: ... and leaves the earlier threshold drag alone", get ("thresh"), -70.0f, 0.6f);
        clickButton ("Redo");
        check ("undo: Redo switches Delta on again", get ("delta"), 1.0f, 0.0f);
        clickButton ("Undo");
        settle();
        {
            const auto p0 = v->testNodePos (0);
            userDrag (p0, { v->testXForFreq (2400.0f * std::sqrt (2.0f)), p0.y });
            check ("undo: low cut dragged to 2.4 kHz", get ("n0_freq"), 2400.0f, 40.0f);
            clickButton ("Undo");
            check ("undo: one Undo restores the low cut", get ("n0_freq"), 1200.0f, 1.0f);
            check ("undo: ... and keeps the earlier threshold drag", get ("thresh"), -70.0f, 0.6f);
            clickButton ("Undo");
            check ("undo: second Undo restores the threshold", get ("thresh"), -90.0f, 0.2f);
        }

        // values the host moves (automation) are not undo steps
        {
            settle();
            proc->undoManager.clearUndoHistory();
            auto* d = proc->apvts.getParameter ("depth");
            for (float x : { 0.2f, 0.5f, 0.35f })
                d->setValueNotifyingHost (x);
            MessageManager::getInstance()->runDispatchLoopUntil (700);
            expect ("undo: a value moved by the host is not an undo step", ! proc->undoManager.canUndo());
            proc->presets.load (0);
            settle();
        }

        //----------------------------------------------------------------------
        // the mouse wheel on a node: its own undo step, sideways scroll ignored, small events move little
        say ("wheel:");
        {
            userDrag ({ cx, v->testYForDb (-90.0f) }, { cx, v->testYForDb (-70.0f) });
            settle();
            const float w0 = get ("n0_width");
            userWheel (v, v->testNodePos (0), 0.0f, 0.25f);
            check ("wheel: one notch narrows the node by 1/1.15", get ("n0_width"), w0 / 1.15f, 0.005f);
            userWheel (v, v->testNodePos (0), 0.0f, 0.25f);
            check ("wheel: a second notch narrows it again", get ("n0_width"), w0 / (1.15f * 1.15f), 0.005f);
            settle();
            clickButton ("Undo");
            check ("wheel: Undo restores the width (both notches are one step)", get ("n0_width"), w0, 0.001f);
            check ("wheel: ... and keeps the earlier threshold drag", get ("thresh"), -70.0f, 0.6f);

            userWheel (v, v->testNodePos (0), 0.3f, 0.0f);
            check ("wheel: a sideways scroll leaves the width alone", get ("n0_width"), w0, 0.0001f);
            for (int k = 0; k < 30; ++k)
                userWheel (v, v->testNodePos (0), 0.0f, 0.01f, true);   // a trackpad swipe: many small events
            const float after = get ("n0_width");
            expect ("wheel: 30 small trackpad events move about one notch, not to the limit (" + String (after, 3) + ")",
                    after < w0 / std::pow (1.15f, 0.8f) && after > w0 / std::pow (1.15f, 1.7f));
            for (int k = 0; k < 30; ++k)
                userWheel (v, v->testNodePos (0), 0.0f, 0.05f, true, true);
            check ("wheel: the momentum after a trackpad swipe leaves the width alone", get ("n0_width"), after, 0.0001f);
  #if JUCE_MAC
            // a mouse wheel on macOS comes without precise deltas, in its own small unit: one event is one notch
            userWheel (v, v->testNodePos (0), 0.0f, 10.0f / 256.0f);
            check ("wheel: a macOS mouse-wheel notch narrows by 1/1.15", get ("n0_width"), after / 1.15f, 0.005f);
  #else
            // a Windows touchpad or high-resolution wheel sends parts of a notch (here 10 of its 120 units each)
            for (int k = 0; k < 12; ++k)
                userWheel (v, v->testNodePos (0), 0.0f, 0.5f * 10.0f / 256.0f);
            check ("wheel: twelve twelfths of a notch narrow by 1/1.15", get ("n0_width"), after / 1.15f, 0.005f);
  #endif
            proc->presets.load (0);
            settle();

            userDrag ({ cx, v->testYForDb (-90.0f) }, { cx, v->testYForDb (-70.0f) });
            settle();
            if (auto* depthSlider = knobSlider (0))
            {
                userWheel (depthSlider, { 10.0f, 10.0f }, 0.0f, 0.2f);
                expect ("wheel: the wheel on a knob raises Depth", get ("depth") > 6.0f);
                settle();
                clickButton ("Undo");
                check ("wheel: Undo restores Depth", get ("depth"), 6.0f, 0.001f);
                check ("wheel: ... and keeps the threshold", get ("thresh"), -70.0f, 0.6f);
            }
            else
            {
                expect ("wheel: Depth knob found", false);
            }
            proc->presets.load (0);
            settle();
        }

        //----------------------------------------------------------------------
        // typing into a value box
        say ("value boxes:");
        {
            auto type = [&] (int knob, const String& text)
            {
                if (auto* box = knobBox (knob))
                {
                    box->showEditor();
                    // as the keyboard does it: Return is a key press of the text field, which then posts a message
                    if (auto* te = box->getCurrentTextEditor())
                    {
                        te->setText (text, false);
                        te->keyPressed (KeyPress (KeyPress::returnKey));
                    }
                    MessageManager::getInstance()->runDispatchLoopUntil (20);
                    expect ("value box: Return closes the box (\"" + text + "\")", ! box->isBeingEdited());
                }
            };
            type (5, "");
            check ("value box: an empty Threshold box changes nothing", get ("thresh"), -90.0f, 0.01f);
            type (5, "70");
            check ("value box: Threshold 70 means -70 dB", get ("thresh"), -70.0f, 0.01f);
            type (0, "3,5");
            check ("value box: Depth 3,5 is 3.5 dB", get ("depth"), 3.5f, 0.01f);
            type (4, "abc");
            check ("value box: letters in Release change nothing", get ("release"), 80.0f, 0.01f);
            type (0, String::fromUTF8 (u8"１２"));
            check ("value box: full-width digits are read (Depth 12)", get ("depth"), 12.0f, 0.01f);
            if (auto* box = knobBox (0))
                expect ("value box: the box shows the value afterwards (" + box->getText() + ")", box->getText() == "12.0 dB");
            clickButton ("Undo");
            check ("value box: Undo takes back the last typed value only", get ("depth"), 3.5f, 0.01f);

            // a value that moves while its box is being typed into does not close the box
            if (auto* box = knobBox (0))
            {
                box->showEditor();
                setP ("depth", 7.0f);
                settle();
                expect ("value box: stays open while the value moves", box->isBeingEdited());
                box->hideEditor (true);
            }
            proc->presets.load (0);
            settle();
        }

        //----------------------------------------------------------------------
        // A/B switches the settings, not the monitoring switches, and keeps the undo history
        say ("A/B:");
        {
            proc->selectSlot (0);
            setP ("depth", 6.0f);
            userDrag ({ cx, v->testYForDb (-90.0f) }, { cx, v->testYForDb (-70.0f) });   // something to undo
            settle();
            expect ("A/B: there is something to undo before the switch", proc->undoManager.canUndo());
            proc->selectSlot (1);
            expect ("A/B: the undo history survives the first switch", proc->undoManager.canUndo());
            setP ("depth", 12.0f);
            setP ("bypass", 1.0f);
            setP ("delta", 1.0f);
            setP ("autogain", 1.0f);
            settle();
            proc->selectSlot (0);
            expect ("A/B: the undo history survives switching back", proc->undoManager.canUndo());
            check ("A/B: A has its own depth", get ("depth"), 6.0f, 0.01f);
            check ("A/B: Bypass stays on across the switch", get ("bypass"), 1.0f, 0.0f);
            check ("A/B: Delta stays on across the switch", get ("delta"), 1.0f, 0.0f);
            check ("A/B: Auto Gain stays on across the switch", get ("autogain"), 1.0f, 0.0f);
            setP ("bypass", 0.0f);
            setP ("delta", 0.0f);
            setP ("autogain", 0.0f);
            settle();
            proc->selectSlot (1);
            check ("A/B: B still has depth 12", get ("depth"), 12.0f, 0.01f);
            check ("A/B: Bypass stays off going back", get ("bypass"), 0.0f, 0.0f);
            proc->undoManager.undo();
            check ("A/B: Undo takes the switch back (slot A again)", (float) proc->getActiveSlot(), 0.0f, 0.0f);
            check ("A/B: ... with A's depth", get ("depth"), 6.0f, 0.01f);
            proc->undoManager.redo();
            check ("A/B: Redo goes to B again", get ("depth"), 12.0f, 0.01f);
            proc->selectSlot (0);
            proc->presets.load (0);
            proc->copyActiveToOther();   // both slots back to the defaults
            settle();
        }

        //----------------------------------------------------------------------
        // closing the window in the middle of a drag must not leave a parameter gesture open
        say ("close mid-drag:");
        {
            GestureCounter gc;
            proc->addListener (&gc);
            const auto p0 = v->testNodePos (0);
            v->mouseDown (evOn (v, p0, p0, 1, false));
            v->mouseDrag (evOn (v, p0 + Point<float> (20.0f, 0.0f), p0, 1, true));
            expect ("close mid-drag: the node drag opened gestures", gc.begins > 0 && gc.ends < gc.begins);
            ed.reset();
            check ("close mid-drag: node gestures all ended", (float) gc.ends, (float) gc.begins, 0.0f);

            ed.reset (proc->createEditor());
            ed->setSize (1120, 680);
            v = findView();
            const float cx2 = v->testPlot().getCentreX();
            const Point<float> t0 { cx2, v->testYForDb (get ("thresh")) };
            gc.begins = gc.ends = 0;
            v->mouseDown (evOn (v, t0, t0, 1, false));
            expect ("close mid-drag: the threshold drag opened a gesture", gc.begins == 1);
            ed.reset();
            check ("close mid-drag: threshold gesture ended", (float) gc.ends, (float) gc.begins, 0.0f);

            ed.reset (proc->createEditor());
            ed->setSize (1120, 680);
            findKnobs();
            gc.begins = gc.ends = 0;
            if (auto* sl = knobSlider (0))
            {
                const Point<float> c0 = sl->getLocalBounds().getCentre().toFloat();
                sl->mouseDown (evOn (sl, c0, c0, 1, false));
                sl->mouseDrag (evOn (sl, c0 + Point<float> (0.0f, -12.0f), c0, 1, true));
            }
            expect ("close mid-drag: the knob drag opened a gesture", gc.begins > 0);
            ed.reset();
            check ("close mid-drag: knob gesture ended", (float) gc.ends, (float) gc.begins, 0.0f);

            // switching the curve tab in the middle of a node drag
            ed.reset (proc->createEditor());
            ed->setSize (1120, 680);
            v = findView();
            gc.begins = gc.ends = 0;
            const auto p1 = v->testNodePos (0);
            v->mouseDown (evOn (v, p1, p1, 1, false));
            v->setCurve (SpectrumView::Curve::Sens);
            v->mouseUp (evOn (v, p1, p1, 1, false));
            check ("curve tab switched mid-drag: gestures ended", (float) gc.ends, (float) gc.begins, 0.0f);
            v->setCurve (SpectrumView::Curve::Amount);
            proc->removeListener (&gc);

            proc->presets.load (0);
            reopen();
        }

        //----------------------------------------------------------------------
        // processor.reset() (Audio Unit Reset, VST3 setProcessing (false)) clears the delay lines and the analysis
        say ("reset:");
        {
            setP ("autogain", 1.0f);
            proc->prepareToPlay (sr, block);
            AudioBuffer<float> buf (nCh, block);
            MidiBuffer midi;
            for (int pos = 0; pos + block <= jmin (len, 64 * block); pos += block)
            {
                for (int c = 0; c < nCh; ++c)
                    buf.copyFrom (c, 0, in, c, pos, block);
                proc->processBlock (buf, midi);
            }
            proc->reset();
            float peak = 0.0f;
            for (int k = 0; k < 8; ++k)
            {
                buf.clear();
                proc->processBlock (buf, midi);
                peak = jmax (peak, buf.getMagnitude (0, block));
            }
            check ("reset: silence in gives silence out after reset() (peak)", peak, 0.0f, 0.0f);

            // ... and what follows is what a freshly prepared instance gives
            auto freshOwner = std::make_unique<TamerAudioProcessor>();   auto& fresh = *freshOwner;   // (not on the stack: it is large)
            fresh.setPlayConfigDetails (nCh, nCh, sr, block);
            setN (fresh, "autogain", 1.0f);
            fresh.prepareToPlay (sr, block);
            proc->reset();
            AudioBuffer<float> b2 (nCh, block);
            float worst = 0.0f;
            for (int pos = 0; pos + block <= jmin (len, 40 * block); pos += block)
            {
                for (int c = 0; c < nCh; ++c)
                {
                    buf.copyFrom (c, 0, in, c, pos, block);
                    b2.copyFrom (c, 0, in, c, pos, block);
                }
                proc->processBlock (buf, midi);
                fresh.processBlock (b2, midi);
                for (int c = 0; c < nCh; ++c)
                    for (int i = 0; i < block; ++i)
                        worst = jmax (worst, std::abs (buf.getSample (c, i) - b2.getSample (c, i)));
            }
            check ("reset: the render after reset() equals a fresh instance (max difference)", worst, 0.0f, 0.0f);
            setP ("autogain", 0.0f);
            settle();

            // JUCE's Audio Unit wrapper calls reset() while audio runs, right after the host switched Bypass on
            // through the bypass property (it sets the Bypass parameter first). That has to sound exactly like
            // Bypass switched by its parameter alone: the 20 ms fade, no gap of one latency.
            {
                TamerAudioProcessor a, b;
                for (auto* pr : { &a, &b })
                {
                    pr->setPlayConfigDetails (nCh, nCh, sr, block);
                    setN (*pr, "depth", 9.0f);
                    pr->prepareToPlay (sr, block);
                }
                AudioBuffer<float> ba (nCh, block), bb (nCh, block);
                float diff = 0.0f, loudest = 0.0f;
                const int switchAt = 64;   // 0.74 s into the test signal (44.1 kHz): the latency after it has sound
                for (int k = 0; k < 130; ++k)
                {
                    const int pos = (k * block) % jmax (1, len - block);
                    for (int c = 0; c < nCh; ++c)
                    {
                        ba.copyFrom (c, 0, in, c, pos, block);
                        bb.copyFrom (c, 0, in, c, pos, block);
                    }
                    if (k == switchAt)
                    {
                        a.apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
                        a.reset();
                        b.apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
                    }
                    a.processBlock (ba, midi);
                    b.processBlock (bb, midi);
                    for (int c = 0; c < nCh; ++c)
                        for (int i = 0; i < block; ++i)
                            diff = jmax (diff, std::abs (ba.getSample (c, i) - bb.getSample (c, i)));
                    if (k >= switchAt && k < switchAt + 8)
                        loudest = jmax (loudest, bb.getMagnitude (0, block));
                }
                expect ("reset: there is sound in the latency after the Bypass switch (peak " + String (loudest, 3) + ")",
                        loudest > 0.01f);
                check ("reset: Bypass on + reset() right after (Audio Unit) = Bypass on alone (max difference)", diff, 0.0f, 0.0f);

                // the switch has had its one reset: the next one clears everything again
                a.reset();
                float tail = 0.0f;
                for (int k = 0; k < 8; ++k)
                {
                    ba.clear();
                    a.processBlock (ba, midi);
                    tail = jmax (tail, ba.getMagnitude (0, block));
                }
                check ("reset: with Bypass settled, reset() still clears (peak with silence in)", tail, 0.0f, 0.0f);

                // The same when audio keeps running between the switch and the reset (the parameter's listeners run
                // in between, on the host's thread): by the reset the 20 ms fade is over, and the delayed dry signal
                // Bypass plays must still not be cleared.
                auto bypassThenReset = [&] (const std::function<void (TamerAudioProcessor&, AudioBuffer<float>&)>& switchBlock,
                                            int resetAfter)
                {
                    TamerAudioProcessor x, y;
                    for (auto* pr : { &x, &y })
                    {
                        pr->setPlayConfigDetails (nCh, nCh, sr, block);
                        setN (*pr, "depth", 9.0f);
                        pr->prepareToPlay (sr, block);
                    }
                    float d = 0.0f;
                    for (int k = 0; k < 130; ++k)
                    {
                        const int pos = (k * block) % jmax (1, len - block);
                        for (int c = 0; c < nCh; ++c)
                        {
                            ba.copyFrom (c, 0, in, c, pos, block);
                            bb.copyFrom (c, 0, in, c, pos, block);
                        }
                        if (k == switchAt)
                        {
                            switchBlock (x, ba);   // switches x's Bypass on (and resets) in its own way, processes the block
                            y.processBlock (bb, midi);
                            y.apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
                        }
                        else
                        {
                            if (resetAfter > 0 && k == switchAt + resetAfter)
                                x.reset();
                            x.processBlock (ba, midi);
                            y.processBlock (bb, midi);
                        }
                        for (int c = 0; c < nCh; ++c)
                            for (int i = 0; i < block; ++i)
                                d = jmax (d, std::abs (ba.getSample (c, i) - bb.getSample (c, i)));
                    }
                    return d;
                };
                const int between = (int) std::ceil (0.02 * sr / block) + 1;   // blocks, together longer than the fade
                check ("reset: Bypass on, " + String (between) + " blocks of audio, then reset() = Bypass on alone (max difference)",
                       bypassThenReset ([&] (TamerAudioProcessor& x, AudioBuffer<float>& b)
                                        {
                                            x.processBlock (b, midi);
                                            x.apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
                                        }, between), 0.0f, 0.0f);
#ifndef TAMER_OLD_SOURCES
                // ... and when the block that runs meanwhile has already read Bypass as off: processBlock's steps with the
                // host's switch and reset between reading the parameters and processing
                check ("reset: Bypass on + reset() while a block that read Bypass off runs = Bypass on alone (max difference)",
                       bypassThenReset ([&] (TamerAudioProcessor& x, AudioBuffer<float>& b)
                                        {
                                            x.engine.setParams (x.readParams(), x.isNonRealtime());
                                            x.apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
                                            x.reset();
                                            x.engine.process (b.getArrayOfWritePointers(), nCh, block);
                                        }, 0), 0.0f, 0.0f);

                // a reset long after the switch is not part of it: it clears as always
                {
                    auto xOwner = std::make_unique<TamerAudioProcessor>();   auto& x = *xOwner;   // (not on the stack: it is large)
                    x.setPlayConfigDetails (nCh, nCh, sr, block);
                    setN (x, "depth", 9.0f);
                    x.prepareToPlay (sr, block);
                    for (int k = 0; k < 72; ++k)
                    {
                        if (k == 64)
                            x.apvts.getParameter ("bypass")->setValueNotifyingHost (1.0f);
                        for (int c = 0; c < nCh; ++c)
                            ba.copyFrom (c, 0, in, c, (k * block) % jmax (1, len - block), block);
                        x.processBlock (ba, midi);
                    }
                    Thread::sleep ((int) TamerAudioProcessor::kBypassResetWindowMs + 100);
                    x.reset();
                    float late = 0.0f;
                    for (int k = 0; k < 8; ++k)
                    {
                        ba.clear();
                        x.processBlock (ba, midi);
                        late = jmax (late, ba.getMagnitude (0, block));
                    }
                    check ("reset: Bypass on, reset() a while later still clears (peak with silence in)", late, 0.0f, 0.0f);
                }
#endif
            }
        }

#ifndef TAMER_OLD_SOURCES
        //----------------------------------------------------------------------
        // An offline render with Q moving every block (automation): the render is the same twice, Q follows at most once
        // per latency, the last value is in use one latency after Q stopped, and a replaced kernel set is freed at once
        // (1.4.0 kept each one for a second: hundreds of MB in a fast bounce)
        say ("offline Q automation:");
        {
            TamerAudioProcessor a, b;
            for (auto* pr : { &a, &b })
            {
                pr->setPlayConfigDetails (nCh, nCh, sr, block);
                pr->setNonRealtime (true);
                setN (*pr, "depth", 10.0f);
                pr->prepareToPlay (sr, block);
            }
            const int N = a.engine.getLatencySamples();
            const int blocks = jmax (8, jmin (len, (int) (2.0 * sr)) / block);
            AudioBuffer<float> ba (nCh, block), bb (nCh, block);
            MidiBuffer midi;
            int mostRetired = 0;
            float diff = 0.0f;
            auto run = [&] (int k)
            {
                const int pos = (k * block) % jmax (1, len - block);
                for (int c = 0; c < nCh; ++c)
                {
                    ba.copyFrom (c, 0, in, c, pos, block);
                    bb.copyFrom (c, 0, in, c, pos, block);
                }
                a.processBlock (ba, midi);
                b.processBlock (bb, midi);
                mostRetired = jmax (mostRetired, a.engine.getRetiredKernelSets());
                for (int c = 0; c < nCh; ++c)
                    for (int i = 0; i < block; ++i)
                        diff = jmax (diff, std::abs (ba.getSample (c, i) - bb.getSample (c, i)));
            };
            const double t0 = Time::getMillisecondCounterHiRes();
            for (int k = 0; k < blocks; ++k)
            {
                const float q = 20.0f + 60.0f * (float) k / (float) (blocks - 1);   // a new value every block
                setN (a, "q", q);
                setN (b, "q", q);
                run (k);
            }
            const int builds = a.engine.getKernelBuilds();
            const int most = blocks * block / N + 1;
            say ("    " + String (blocks) + " blocks, " + String (builds) + " kernel sets built, "
                 + String (Time::getMillisecondCounterHiRes() - t0, 0) + " ms for both instances");
            expect ("offline Q: " + String (builds) + " kernel sets built for " + String (blocks) + " blocks of moving Q (at most "
                        + String (most) + ": one per latency)", builds >= 2 && builds <= most);
            check ("offline Q: replaced kernel sets kept (most at once)", (float) mostRetired, 0.0f, 0.0f);
            check ("offline Q: the same render twice (max difference)", diff, 0.0f, 0.0f);
            for (int k = blocks; k <= blocks + N / block; ++k)
                run (k);
            check ("offline Q: one latency after Q stopped, the last value is in use", a.engine.getKernelQ(), getN (a, "q"), 0.0f);
        }

        // In real time the background builder makes the sets. While audio runs, a replaced set is freed once a frame
        // has finished after the swap (keeping each one for a second held some 30 sets while Q automation played).
        say ("real-time Q automation:");
        {
            auto rOwner = std::make_unique<TamerAudioProcessor>();   auto& r = *rOwner;   // (not on the stack: it is large)
            r.setPlayConfigDetails (nCh, nCh, sr, block);
            setN (r, "depth", 10.0f);
            r.prepareToPlay (sr, block);
            AudioBuffer<float> buf (nCh, block);
            MidiBuffer midi;
            int mostRetired = 0;
            for (int k = 0; k < 40; ++k)
            {
                setN (r, "q", 20.0f + 1.5f * (float) k);
                for (int c = 0; c < nCh; ++c)
                    buf.copyFrom (c, 0, in, c, (k * block) % jmax (1, len - block), block);
                r.processBlock (buf, midi);
                Thread::sleep (35);   // about the builder's pace (one set per 30 ms plus the build)
                mostRetired = jmax (mostRetired, r.engine.getRetiredKernelSets());
            }
            const int built = r.engine.getKernelBuilds();
            expect ("real-time Q: the background builder followed Q (" + String (built) + " sets in 40 blocks)", built >= 10);
            expect ("real-time Q: replaced sets waiting to be freed, most at once: " + String (mostRetired) + " (at most 5)",
                    mostRetired <= 5);
        }
#endif

        //----------------------------------------------------------------------
        // a NaN / Inf at the input must not stay in the plug-in
        say ("bad input samples:");
        {
            proc->prepareToPlay (sr, block);
            AudioBuffer<float> buf (nCh, block);
            MidiBuffer midi;
            int bad = 0, badNow = 0;
            float lastPeak = 0.0f;
            for (int k = 0; k < 40; ++k)
            {
                const int pos = (k * block) % jmax (1, len - block);
                for (int c = 0; c < nCh; ++c)
                    buf.copyFrom (c, 0, in, c, pos, block);
                if (k == 2)
                {
                    buf.setSample (0, 10, std::numeric_limits<float>::quiet_NaN());
                    buf.setSample (nCh - 1, 20, std::numeric_limits<float>::infinity());
                    buf.setSample (0, 30, 1.0e25f);
                }
                proc->processBlock (buf, midi);
                for (int c = 0; c < nCh; ++c)
                    for (int i = 0; i < block; ++i)
                        if (isBad (buf.getSample (c, i)))
                            ++(k >= 12 ? bad : badNow);   // k >= 12: well past the window that held the bad samples
                if (k >= 12)
                    lastPeak = buf.getMagnitude (0, block);
            }
            check ("bad samples: none come out while they pass through", (float) badNow, 0.0f, 0.0f);
            check ("bad samples: output is finite afterwards (bad samples)", (float) bad, 0.0f, 0.0f);
            expect ("bad samples: ... and audio still passes", lastPeak > 0.001f && lastPeak < 4.0f);
            proc->prepareToPlay (sr, block);
        }

        // audio arriving before prepareToPlay, and empty blocks
        {
            auto freshOwner = std::make_unique<TamerAudioProcessor>();   auto& fresh = *freshOwner;   // (not on the stack: it is large)
            fresh.setPlayConfigDetails (nCh, nCh, sr, block);
            AudioBuffer<float> buf (nCh, block);
            MidiBuffer midi;
            const int from = (int) jmin<int64> (len - block, (int64) sr);   // somewhere with sound
            for (int c = 0; c < nCh; ++c)
                buf.copyFrom (c, 0, in, c, from, block);
            fresh.processBlock (buf, midi);
            float diff = 0.0f;
            for (int c = 0; c < nCh; ++c)
                for (int i = 0; i < block; ++i)
                    diff = jmax (diff, std::abs (buf.getSample (c, i) - in.getSample (c, from + i)));
            check ("unprepared: processBlock before prepareToPlay passes the audio through (max difference)", diff, 0.0f, 0.0f);
            expect ("unprepared: ... and that audio is not silence", buf.getMagnitude (0, 0, block) > 1.0e-4f);
            fresh.prepareToPlay (sr, block);
            AudioBuffer<float> empty (nCh, 0);
            fresh.processBlock (empty, midi);
            expect ("empty block: a 0-sample block returns", true);
        }

#ifndef TAMER_OLD_SOURCES
        // Sample rates no interface runs at. Below 8 kHz the 4 kHz band of the harmonic guard is above Nyquist: the
        // guard must still read no further than the spectrum (1.4.0 read past it, at 3 kHz the process crashed).
        // A host that prepares with 0 Hz gets 44.1 kHz.
        say ("odd sample rates:");
        {
            for (double rate : { 3000.0, 6000.0, 7999.0, 8000.0, 44100.0, 192000.0 })
            {
                auto prOwner = std::make_unique<TamerAudioProcessor>();   auto& pr = *prOwner;   // (not on the stack: it is large)
                pr.setPlayConfigDetails (1, 1, rate, block);
                pr.prepareToPlay (rate, block);
                const int above = pr.engine.getLatencySamples() / 2, bins = pr.engine.getHarmonicGuardBins();
                expect ("rates: at " + String (rate, 0) + " Hz the harmonic guard reads " + String (bins) + " bins, the spectrum has "
                            + String (above) + " above DC", bins >= 1 && bins <= above);
            }
            auto zOwner = std::make_unique<TamerAudioProcessor>();   auto& z = *zOwner;   // (not on the stack: it is large)
            z.setPlayConfigDetails (nCh, nCh, 0.0, block);
            z.prepareToPlay (0.0, block);
            check ("rates: prepared with 0 Hz, it runs at 44.1 kHz (Hz)", (float) z.engine.getSampleRate(), 44100.0f, 0.0f);
            AudioBuffer<float> buf (nCh, block);
            MidiBuffer midi;
            int bad = 0;
            float peak = 0.0f;
            for (int k = 0; k < 16; ++k)
            {
                for (int c = 0; c < nCh; ++c)
                    buf.copyFrom (c, 0, in, c, ((k + 80) * block) % jmax (1, len - block), block);
                z.processBlock (buf, midi);
                for (int c = 0; c < nCh; ++c)
                    for (int i = 0; i < block; ++i)
                        bad += isBad (buf.getSample (c, i)) ? 1 : 0;
                if (k >= 8)
                    peak = jmax (peak, buf.getMagnitude (0, block));
            }
            expect ("rates: ... and passes sound (peak " + String (peak, 3) + ", " + String (bad) + " bad samples)",
                    bad == 0 && peak > 0.01f);
        }
#endif

        //----------------------------------------------------------------------
        // Link lowered again after a while at 100 %: the per-channel detection does not come back with the
        // reduction it had the last time it ran
        if (nCh == 2)
        {
            say ("link:");
            auto lpOwner = std::make_unique<TamerAudioProcessor>();   auto& lp = *lpOwner;   // (not on the stack: it is large)
            lp.setPlayConfigDetails (2, 2, sr, block);
            setN (lp, "link", 30.0f);
            setN (lp, "depth", 12.0f);
            lp.prepareToPlay (sr, block);
            AudioBuffer<float> buf (2, block);
            MidiBuffer midi;
            tamer::DisplayFrame f;
            auto maxRed = [&]
            {
                while (lp.engine.fetchDisplay (f)) {}
                float m = 0.0f;
                for (int i = 0; i < f.G; ++i)
                    m = jmax (m, f.redDb[i]);
                return m;
            };
            for (int pos = 0; pos + block <= jmin (len, (int) sr); pos += block)
            {
                for (int c = 0; c < 2; ++c)
                    buf.copyFrom (c, 0, in, c, pos, block);
                lp.processBlock (buf, midi);
            }
            const float during = maxRed();
            expect ("link: the test signal is being cut at Link 30 % (" + String (during, 2) + " dB)", during > 0.5f);
            setN (lp, "link", 100.0f);
            for (int k = 0; k < (int) (2.0 * sr / block); ++k)   // two seconds of silence: every cut has released
            {
                buf.clear();
                lp.processBlock (buf, midi);
            }
            check ("link: nothing is cut after two seconds of silence", maxRed(), 0.0f, 0.01f);
            setN (lp, "link", 30.0f);
            for (int k = 0; k < 2; ++k)
            {
                buf.clear();
                lp.processBlock (buf, midi);
            }
            check ("link: back at 30 % on silence, still nothing is cut (max reduction dB)", maxRed(), 0.0f, 0.01f);
        }

        //----------------------------------------------------------------------
        // session state: what is saved comes back, including the curve tab; older states load with defaults
        say ("state:");
        {
            proc->uiCurveMode = 1;
            setP ("depth", 9.5f);
            MemoryBlock mb;
            proc->getStateInformation (mb);
            {
                auto otherOwner = std::make_unique<TamerAudioProcessor>();   auto& other = *otherOwner;   // (not on the stack: it is large)
                other.setStateInformation (mb.getData(), (int) mb.getSize());
                check ("state: depth round trip", getN (other, "depth"), 9.5f, 0.01f);
                check ("state: the curve tab being edited is saved", (float) other.uiCurveMode, 1.0f, 0.0f);
            }
            proc->uiCurveMode = 0;

            // a state from before the sensitivity curve and the sidechain existed (1.0 - 1.2), with its B slot,
            // loaded into an instance that has those switched on
            auto xml = StateAccess::getXmlFromBinary (mb.getData(), (int) mb.getSize());
            expect ("state: readable", xml != nullptr);
            if (xml != nullptr)
            {
                auto* st = xml->getChildByName ("TAMER");
                expect ("state: settings found", st != nullptr);
                if (st != nullptr)
                {
                    for (auto* e = st->getFirstChildElement(); e != nullptr;)
                    {
                        auto* next = e->getNextElement();
                        const auto id = e->getStringAttribute ("id");
                        if (id == "sc" || id == "sclisten" || id == "target" || (id.startsWith ("s") && id.containsChar ('_')))
                            st->removeChildElement (e, true);
                        e = next;
                    }
                    while (auto* existing = xml->getChildByName ("AB1"))
                        xml->removeChildElement (existing, true);
                    auto* holder = xml->createNewChildElement ("AB1");
                    auto* slot = new XmlElement (*st);
                    for (auto* e : slot->getChildIterator())
                        if (e->getStringAttribute ("id") == "depth")
                            e->setAttribute ("value", 4.0);
                    holder->addChildElement (slot);
                    say ("    older state: " + String (st->getNumChildElements()) + " parameters");
                }
                MemoryBlock old;
                StateAccess::copyXmlToBinary (*xml, old);
                auto targetOwner = std::make_unique<TamerAudioProcessor>();   auto& target = *targetOwner;   // (not on the stack: it is large)
                setN (target, "s0_on", 1.0f);
                setN (target, "s0_amt", 80.0f);
                setN (target, "sc", 1.0f);
                target.setStateInformation (old.getData(), (int) old.getSize());
                check ("state: older state leaves no sensitivity node switched on", getN (target, "s0_on"), 0.0f, 0.0f);
                check ("state: ... and its amount back at the default", getN (target, "s0_amt"), 30.0f, 0.01f);
                check ("state: ... and the sidechain off", getN (target, "sc"), 0.0f, 0.0f);
                check ("state: older state still sets what it has", getN (target, "depth"), 9.5f, 0.01f);
                setN (target, "s1_on", 1.0f);
                setN (target, "sc", 1.0f);
                target.selectSlot (1);
                check ("state: the older B slot has its own depth", getN (target, "depth"), 4.0f, 0.01f);
                check ("state: ... and no sensitivity node from slot A", getN (target, "s1_on"), 0.0f, 0.0f);
                check ("state: ... while the sidechain switch stays as it is", getN (target, "sc"), 1.0f, 0.0f);
            }

            // unreadable numbers in a state or a preset file do not become NaN parameters
            {
                auto x2 = StateAccess::getXmlFromBinary (mb.getData(), (int) mb.getSize());
                if (auto* st = x2 != nullptr ? x2->getChildByName ("TAMER") : nullptr)
                    for (auto* e : st->getChildIterator())
                        if (e->getStringAttribute ("id") == "output")
                            e->setAttribute ("value", "nan");
                MemoryBlock nb;
                if (x2 != nullptr)
                    StateAccess::copyXmlToBinary (*x2, nb);
                auto targetOwner = std::make_unique<TamerAudioProcessor>();   auto& target = *targetOwner;   // (not on the stack: it is large)
                target.setStateInformation (nb.getData(), (int) nb.getSize());
                expect ("state: value=\"nan\" does not make Output NaN", ! isBad (getN (target, "output")));

                const auto dir = tamer::PresetManager::getUserDirectory();
                dir.createDirectory();
                dir.getChildFile ("__nan__.xml").replaceWithText ("<TAMER><PARAM id=\"output\" value=\"nan\"/><PARAM id=\"depth\" value=\"8\"/></TAMER>");
                proc->presets.refresh();
                proc->presets.load (proc->presets.getNames().indexOf ("__nan__"));
                expect ("preset: value=\"nan\" does not make Output NaN", ! isBad (get ("output")));
                check ("preset: ... and the rest of that preset is loaded", get ("depth"), 8.0f, 0.01f);
                dir.getChildFile ("__nan__.xml").deleteFile();
                proc->presets.refresh();
            }
            proc->presets.load (0);
            settle();
        }

        //----------------------------------------------------------------------
        // presets: the list keeps pointing at the current preset, a preset can be picked again
        say ("presets:");
        {
            ComboBox* presetBox = nullptr;
            for (auto* c : partsOf (*ed))
                if (auto* cb = dynamic_cast<ComboBox*> (c); cb != nullptr && cb->getNumItems() >= 7)
                    presetBox = cb;
            expect ("preset: preset box found", presetBox != nullptr);

            // a user preset named like a factory preset is still the user preset
            setP ("depth", 13.0f);
            const auto factoryName = proc->presets.getNames()[1];
            expect ("preset: saved under a factory name", proc->presets.saveUser (factoryName));
            expect ("preset: ... is selected as the user preset", proc->presets.getCurrentIndex() >= proc->presets.getNumFactory());
            const int idx = proc->presets.getCurrentIndex();
            {
                // saved with the session and opened again: still the user preset, not the factory one of that name
                MemoryBlock mb;
                proc->getStateInformation (mb);
                auto otherOwner = std::make_unique<TamerAudioProcessor>();   auto& other = *otherOwner;   // (not on the stack: it is large)
                other.setStateInformation (mb.getData(), (int) mb.getSize());
                expect ("preset: ... and still after the session is saved and opened again",
                        other.presets.getCurrentIndex() == idx && other.presets.getCurrentName() == factoryName);
            }
            proc->presets.load (0);
            proc->presets.load (idx);
            check ("preset: ... and loads the user values", get ("depth"), 13.0f, 0.01f);
            tamer::PresetManager::getUserDirectory().getChildFile (factoryName + ".xml").deleteFile();
            proc->presets.refresh();
            proc->presets.load (0);

            // another instance saves a preset that sorts in front of this one's
            {
                auto otherOwner = std::make_unique<TamerAudioProcessor>();   auto& other = *otherOwner;   // (not on the stack: it is large)
                setP ("depth", 7.5f);
                proc->presets.saveUser ("__bbb__");
                other.presets.saveUser ("__aaa__");
                proc->presets.refresh();
                expect ("preset: still on its own preset after another instance saved one",
                        proc->presets.getCurrentIndex() >= 0
                            && proc->presets.getNames()[proc->presets.getCurrentIndex()] == "__bbb__");
                // the file of a preset disappears: picking it leaves everything as it is
                const int bi = proc->presets.getNames().indexOf ("__bbb__");
                tamer::PresetManager::getUserDirectory().getChildFile ("__bbb__.xml").deleteFile();
                proc->presets.load (0);
                proc->presets.load (bi);
                expect ("preset: a preset whose file is gone does not become the current one",
                        proc->presets.getCurrentName() != "__bbb__");
                tamer::PresetManager::getUserDirectory().getChildFile ("__aaa__.xml").deleteFile();
                proc->presets.refresh();
                proc->presets.load (0);
            }

            // saving under a name that exists asks once more before it overwrites
            {
                setP ("depth", 4.5f);
                proc->presets.saveUser ("__dup__");
                setP ("depth", 15.0f);
                clickButton ("Save");
                SaveOverlay* overlay = nullptr;
                for (auto* c : partsOf (*ed))
                    if (auto* o = dynamic_cast<SaveOverlay*> (c))
                        overlay = o;
                expect ("preset: Save opens the name dialog", overlay != nullptr);
                // what the user does in the dialog: type the name, press its Save button
                auto typeAndSave = [] (SaveOverlay& o, const String& name)
                {
                    for (auto* c : o.getChildren())
                        if (auto* te = dynamic_cast<TextEditor*> (c))
                            te->setText (name, false);
                    for (auto* c : o.getChildren())
                        if (auto* b = dynamic_cast<TextButton*> (c); b != nullptr && b->getButtonText() == String::fromUTF8 (u8"저장"))
                            if (b->onClick != nullptr)
                                b->onClick();
                };
                if (overlay != nullptr)
                {
                    typeAndSave (*overlay, "__dup__");
                    proc->presets.load (0);
                    proc->presets.load (proc->presets.getNames().indexOf ("__dup__"));
                    check ("preset: the first Save on an existing name does not overwrite it", get ("depth"), 4.5f, 0.01f);
                    StringArray cramped;
                    findCrampedText (*overlay, ed->getLookAndFeel(), cramped);
                    for (auto& c : cramped)
                        say ("    cramped: " + c);
                    check ("preset: the overwrite question fits its box (cramped texts)", (float) cramped.size(), 0.0f, 0.0f);
                    savePng (*ed, File (prefix + "_overwrite.png"));
                    setP ("depth", 15.0f);
                    typeAndSave (*overlay, "__dup__");
                    settle();
                    proc->presets.load (0);
                    proc->presets.load (proc->presets.getNames().indexOf ("__dup__"));
                    check ("preset: the second Save overwrites it", get ("depth"), 15.0f, 0.01f);
                }
                tamer::PresetManager::getUserDirectory().getChildFile ("__dup__.xml").deleteFile();
                proc->presets.refresh();
                proc->presets.load (0);
            }

            // loading a preset is one undo step; afterwards the box shows that the settings are no longer the preset's
            settle();
            proc->presets.load (2);
            check ("preset: preset 3 sets depth 9", get ("depth"), 9.0f, 0.01f);
            if (presetBox != nullptr)
            {
                expect ("preset: the box shows preset 3", pumpUntil ([&] { return presetBox->getSelectedId() == 3; }));
                proc->undoManager.undo();
                check ("preset: one Undo takes the whole preset back", get ("depth"), 6.0f, 0.01f);
                check ("preset: ... sensitivity too", get ("sens"), 50.0f, 0.01f);
                expect ("preset: ... and its name, the box shows preset 1 again",
                        pumpUntil ([&] { return presetBox->getSelectedId() == 1; }));
                presetBox->setSelectedId (3, sendNotificationSync);
                check ("preset: picking the same preset again loads it", get ("depth"), 9.0f, 0.01f);
                expect ("preset: ... and the mark is gone", pumpUntil ([&] { return ! presetBox->getText().endsWith ("*"); }));
                setP ("depth", 5.0f);
                expect ("preset: a changed knob marks it again", pumpUntil ([&] { return presetBox->getText().endsWith ("*"); }));
                presetBox->setSelectedId (3, sendNotificationSync);
                check ("preset: ... and picking it again restores depth 9", get ("depth"), 9.0f, 0.01f);
            }
            proc->presets.load (0);
            settle();
        }

        //----------------------------------------------------------------------
        // window: nothing squashed or cut at the smallest size, the title is there, tooltips can show,
        // a value box typed into after switching to Dark is readable
        say ("window:");
        {
            auto titleDrawn = [&]
            {
                auto* copy = findButton ("Copy");
                auto* delta = findButton ("Delta");
                if (copy == nullptr || delta == nullptr)
                    return false;
                const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
                const auto want = tamer::pal().title;
                int hits = 0;
                for (int x = copy->getRight() + 4; x < delta->getX() - 4; ++x)
                    for (int y = 6; y < 34; ++y)
                    {
                        const auto c = img.getPixelAt (x, y);
                        if (std::abs ((int) c.getRed() - (int) want.getRed()) < 24 && std::abs ((int) c.getGreen() - (int) want.getGreen()) < 24
                            && std::abs ((int) c.getBlue() - (int) want.getBlue()) < 24)
                            ++hits;
                    }
                return hits > 60;
            };
            auto crampedAt = [&] (int w, int h, const String& tag)
            {
                ed->setSize (w, h);
                settle();
                StringArray cramped;
                tightness.seen.clear();
                findCrampedText (*ed, ed->getLookAndFeel(), cramped);
                for (auto& c : cramped)
                    say ("    cramped: " + c);
                std::sort (tightness.seen.begin(), tightness.seen.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
                String tight;
                for (size_t i = 0; i < jmin ((size_t) 6, tightness.seen.size()); ++i)
                    tight << "  \"" << tightness.seen[i].second << "\" " << tightness.seen[i].first << " %";
                say ("    tightest texts (share of their room):" + tight);
                check ("text: every label, button and box fits at " + String (w) + " x " + String (h) + tag + " (cramped texts)",
                       (float) cramped.size(), 0.0f, 0.0f);
#ifndef TAMER_OLD_SOURCES
                // the GR scale ("-6 / -12 / -18 dB", drawn under the curves) is not covered by a node handle of the
                // default curve, hover ring included (the High Cut handle sits at the right edge on the 100 % line)
                paintNow();
                float closest = 1.0e9f;
                for (int k = 0; k < 3; ++k)
                    for (int i = 0; i < tamer::kNumNodes; ++i)
                        if (get (tamer::pid::node (i, "on")) > 0.5f)
                            closest = jmin (closest, v->testGrScaleArea (k).getConstrainedPoint (v->testNodePos (i)).getDistanceFrom (v->testNodePos (i))
                                                         - (SpectrumView::testNodeRadius() + 3.0f));
                expect ("text: no node handle covers a GR scale label at " + String (w) + " x " + String (h) + tag
                            + " (plot " + String (v->testPlot().getHeight(), 0) + " px high, closest " + String (closest, 1) + " px)",
                        closest > 0.0f);
#endif
            };
            crampedAt (900, 560, "");
            expect ("title: TAMER is drawn at 900 x 560", titleDrawn());
            savePng (*ed, File (prefix + "_min_140.png"));
            crampedAt (1120, 680, "");
            expect ("title: TAMER is drawn at 1120 x 680", titleDrawn());
            String hintText;
            for (auto* c : partsOf (*ed))
                if (auto* l = dynamic_cast<Label*> (c); l != nullptr && l->getText().contains (String::fromUTF8 (u8"대역 듣기")))
                    hintText = l->getText();
#ifndef TAMER_OLD_SOURCES
  #if JUCE_MAC
            const String key = "Option+";   // what the key is called on a Mac keyboard
  #else
            const String key = "Alt+";
  #endif
            expect ("hint: shown at 1120 x 680 and names the key for Band Listen (" + hintText + ")", hintText.contains (key));
#endif
            crampedAt (1500, 860, "");
            ed->setSize (1120, 680);

            bool hasTooltips = false;
            for (auto* c : partsOf (*ed))
                hasTooltips = hasTooltips || dynamic_cast<TooltipWindow*> (c) != nullptr;
            expect ("hints: no tooltip window (the bar at the bottom explains what the mouse is over)", ! hasTooltips);

            ted->settingsMenuChosen (2);   // Dark, in a window that was opened in Sakura
            settle();
            crampedAt (900, 560, " Dark");
            ed->setSize (1120, 680);
            settle();
            if (auto* box = knobBox (0))
            {
                box->showEditor();
                if (auto* te = box->getCurrentTextEditor())
                {
                    const float contrast = std::abs (te->findColour (TextEditor::backgroundColourId).getPerceivedBrightness()
                                                     - te->findColour (TextEditor::textColourId).getPerceivedBrightness());
                    expect ("theme: value box typed into after Sakura -> Dark is readable (contrast " + String (contrast, 2) + ")",
                            contrast > 0.4f);
                }
                savePng (*ed, File (prefix + "_dark_editing_140.png"));
                box->hideEditor (true);
            }
            ted->settingsMenuChosen (1);
            settle();
        }

#ifndef TAMER_OLD_SOURCES
        //======================================================================
        // New in 1.4.0
        //----------------------------------------------------------------------
        // GR peak hold
        say ("GR peak hold:");
        {
            proc->presets.load (0);
            setP ("depth", 9.0f);
            proc->prepareToPlay (sr, block);
            reopen();   // a new window starts with nothing held
            paintNow();
            check ("gr: nothing held before any audio (dB)", v->testGrPeakDb(), 0.0f, 0.0f);
            expect ("gr: ... and no Max label", v->testGrLabelArea().isEmpty());
            runAudio (0, len);
            ted->testTick();   // the display takes the newest frame now (it holds the peaks of all frames since the last look)
            const float pk = v->testGrPeakDb(), pkHz = v->testGrPeakHz();
            say ("    held: " + String (pk, 2) + " dB at " + String (pkHz, 0) + " Hz");
            expect ("gr: a peak is held after the audio, not above Depth", pk > 0.3f && pk <= 9.001f);
            expect ("gr: ... inside the processed range", pkHz > 850.0f && pkHz < 20200.0f);
            check ("gr: the held value at its frequency is the maximum", v->testRedMaxAt (pkHz), pk, 0.0001f);
            bool holdAbove = true;
            for (float hz : { 1500.0f, 3200.0f, 7000.0f, 12000.0f })
                holdAbove = holdAbove && v->testRedMaxAt (hz) >= v->testRedAt (hz) - 0.0001f;
            expect ("gr: the hold line is never below the live curve", holdAbove);
            {
                // the readout at the mouse names the cut at that frequency when there is one right now
                const Point<float> at { v->testXForFreq (pkHz), v->testPlot().getCentreY() + 40.0f };
                v->mouseMove (evOn (v, at, at, 0, false));
                paintNow();
                const bool cutNow = v->testRedAt (pkHz) >= 0.1f;
                expect ("gr: the mouse readout shows the cut at that frequency when there is one (" + v->testReadoutText() + ")",
                        v->testReadoutText().contains ("GR -") == cutNow && v->testReadoutText().contains ("Hz"));
                v->mouseExit (evOn (v, at, at, 0, false));
            }
            savePng (*ed, File (prefix + "_gr.png"));   // paints the label
            expect ("gr: the label reads Max ... dB @ ... (" + v->testGrLabelText() + ")",
                    v->testGrLabelText().startsWith ("Max -") && v->testGrLabelText().contains (" dB @ ") && ! v->testGrLabelArea().isEmpty());
            expect ("gr: the label is in the line above the plot, not over the curves",
                    v->testGrLabelArea().getBottom() <= v->testPlot().getY() && v->getLocalBounds().toFloat().contains (v->testGrLabelArea()));
            {
                // the label explains itself in the hint bar; the empty plot has nothing of its own to say
                const auto c = v->testGrLabelArea().getCentre();
                v->mouseMove (evOn (v, c, c, 0, false));
                expect ("gr: the Max label has a hint (" + v->getHint() + ")", v->getHint().isNotEmpty());
                const Point<float> away { v->testPlot().getCentreX(), v->testPlot().getCentreY() + 60.0f };
                v->mouseMove (evOn (v, away, away, 0, false));
                expect ("gr: ... and that hint is gone elsewhere in the plot", v->getHint().isEmpty());
                v->mouseExit (evOn (v, away, away, 0, false));
            }
            MessageManager::getInstance()->runDispatchLoopUntil (500);   // no audio: the live curve falls, the hold stays
            check ("gr: the hold stays when the audio stops", v->testGrPeakDb(), pk, 0.0f);
            {
                const auto c = v->testGrLabelArea().getCentre();
                const auto d = evOn (v, c, c, 1, false);
                v->mouseDown (d);
                v->mouseUp (d);
                check ("gr: a click on the label resets it", v->testGrPeakDb(), 0.0f, 0.0f);
                check ("gr: ... and the hold line", v->testRedMaxAt (pkHz), 0.0f, 0.0f);
                check ("gr: ... without touching the threshold", get ("thresh"), -90.0f, 0.01f);
            }
            {
                // A double-click on the label only resets it. JUCE delivers one as press, release, press, release and
                // then the double-click; the first press has already cleared the label by then. No node may appear,
                // on either curve tab, also when audio brings the label back between the two presses.
                auto nodesOn = [&]
                {
                    float s = 0.0f;
                    for (int i = 0; i < tamer::kNumNodes; ++i)
                        s += get (tamer::pid::node (i, "on"));
                    for (int i = 0; i < tamer::kNumSensNodes; ++i)
                        s += get (tamer::pid::sensNode (i, "on"));
                    return s;
                };
                const float before = nodesOn();
                for (auto tab : { SpectrumView::Curve::Amount, SpectrumView::Curve::Sens })
                {
                    for (bool playing : { false, true })
                    {
                        const String what = String (tab == SpectrumView::Curve::Amount ? "Amount" : "Sensitivity")
                                            + (playing ? " tab, playing" : " tab, stopped");
                        v->setCurve (tab);
                        runAudio (0, len);
                        ted->testTick();
                        paintNow();
                        const auto c = v->testGrLabelArea().getCentre();
                        expect ("gr: double-click (" + what + "): the label is there", ! v->testGrLabelArea().isEmpty());
                        const auto d1 = evOn (v, c, c, 1, false), d2 = evOn (v, c, c, 2, false);
                        v->mouseDown (d1);
                        v->mouseUp (d1);
                        if (playing)
                        {
                            runAudio (0, len);
                            ted->testTick();
                            paintNow();
                        }
                        v->mouseDown (d2);
                        v->mouseUp (d2);
                        v->mouseDoubleClick (d2);
                        check ("gr: a double-click on the label adds no node (" + what + ")", nodesOn(), before, 0.0f);
                        check ("gr: ... and the hold is reset", v->testGrPeakDb(), 0.0f, 0.0f);
                    }
                }
                v->setCurve (SpectrumView::Curve::Amount);
                proc->presets.load (0);
                setP ("depth", 9.0f);
            }
            setP ("bypass", 1.0f);
            runAudio (0, len);
            ted->testTick();   // the display takes the newest frame now (it holds the peaks of all frames since the last look)
            check ("gr: nothing is held while bypassed", v->testGrPeakDb(), 0.0f, 0.0f);
            setP ("bypass", 0.0f);
            setP ("depth", 0.0f);
            proc->prepareToPlay (sr, block);
            reopen();
            runAudio (0, len);
            ted->testTick();   // the display takes the newest frame now (it holds the peaks of all frames since the last look)
            check ("gr: nothing is held at Depth 0", v->testGrPeakDb(), 0.0f, 0.0f);

            // the peak is collected in the engine, so it does not matter how often the display looks
            {
                TamerAudioProcessor a, b;
                for (auto* pr : { &a, &b })
                {
                    pr->setPlayConfigDetails (nCh, nCh, sr, block);
                    setN (*pr, "depth", 9.0f);
                    pr->prepareToPlay (sr, block);
                }
                AudioBuffer<float> buf (nCh, block);
                MidiBuffer midi;
                tamer::DisplayFrame f;
                std::vector<float> often ((size_t) tamer::kMaxGrid, 0.0f), once ((size_t) tamer::kMaxGrid, 0.0f);
                for (int pos = 0; pos + block <= len; pos += block)
                {
                    for (auto* pr : { &a, &b })
                    {
                        for (int c = 0; c < nCh; ++c)
                            buf.copyFrom (c, 0, in, c, pos, block);
                        pr->processBlock (buf, midi);
                    }
                    if (a.engine.fetchDisplay (f))
                        for (int i = 0; i < f.G; ++i)
                            often[(size_t) i] = jmax (often[(size_t) i], f.redPeakDb[i]);
                }
                if (b.engine.fetchDisplay (f))
                    for (int i = 0; i < f.G; ++i)
                        once[(size_t) i] = f.redPeakDb[i];
                float diff = 0.0f, top = 0.0f;
                for (size_t i = 0; i < often.size(); ++i)
                {
                    diff = jmax (diff, std::abs (often[i] - once[i]));
                    top = jmax (top, once[i]);
                }
                expect ("gr: the engine collected a peak (" + String (top, 2) + " dB)", top > 0.3f);
                check ("gr: looking once at the end sees the same peaks as looking after every block", diff, 0.0f, 0.0f);
            }
            proc->presets.load (0);
            proc->prepareToPlay (sr, block);
            reopen();
        }

        //----------------------------------------------------------------------
        // Band Listen
        say ("Band Listen:");
        {
            const int N = proc->engine.getLatencySamples();
            const int n = (int) sr * 3;
            AudioBuffer<float> tone (nCh, n);
            for (int i = 0; i < n; ++i)
                for (int c = 0; c < nCh; ++c)
                    tone.setSample (c, i, 0.2f * (float) std::sin (2.0 * MathConstants<double>::pi * 1000.0 * i / sr)
                                              + 0.2f * (float) std::sin (2.0 * MathConstants<double>::pi * 5000.0 * i / sr));
            // amplitude of one sine in a stretch of signal
            auto ampAt = [&] (const AudioBuffer<float>& b, int from, int count, double hz)
            {
                double re = 0.0, im = 0.0;
                for (int i = 0; i < count; ++i)
                {
                    const double ph = 2.0 * MathConstants<double>::pi * hz * (from + i) / sr;
                    re += b.getSample (0, from + i) * std::cos (ph);
                    im += b.getSample (0, from + i) * std::sin (ph);
                }
                return 2.0 * std::sqrt (re * re + im * im) / count;
            };
            auto render = [&] (TamerAudioProcessor& pr, const AudioBuffer<float>& srcBuf, AudioBuffer<float>& dst,
                               int from, int to, const std::function<void (int)>& beforeBlock)
            {
                AudioBuffer<float> buf (nCh, block);
                MidiBuffer midi;
                for (int pos = from; pos + block <= to; pos += block)
                {
                    if (beforeBlock != nullptr)
                        beforeBlock (pos);
                    for (int c = 0; c < nCh; ++c)
                        buf.copyFrom (c, 0, srcBuf, c, pos, block);
                    pr.processBlock (buf, midi);
                    for (int c = 0; c < nCh; ++c)
                        dst.copyFrom (c, pos, buf, c, 0, block);
                }
            };
            const int count = (int) sr / 2;                       // 0.5 s = whole cycles of both sines
            const int measureFrom = (n / block - 1) * block - count;

            // the band is heard, the rest is not
            {
                auto prOwner = std::make_unique<TamerAudioProcessor>();   auto& pr = *prOwner;   // (not on the stack: it is large)
                pr.setPlayConfigDetails (nCh, nCh, sr, block);
                setN (pr, "depth", 0.0f);
                pr.prepareToPlay (sr, block);
                AudioBuffer<float> out (nCh, n);
                out.clear();
                render (pr, tone, out, 0, n, [&] (int) { pr.engine.setAudition (5000.0f, 1.0f); });
                const double a5 = ampAt (out, measureFrom, count, 5000.0), a1 = ampAt (out, measureFrom, count, 1000.0);
                check ("listen: the 5 kHz tone inside the band comes through (dB)", (float) Decibels::gainToDecibels (a5 / 0.2), 0.0f, 0.5f);
                expect ("listen: the 1 kHz tone outside is at least 40 dB down (" + String (Decibels::gainToDecibels (a1 / 0.2), 1) + " dB)",
                        Decibels::gainToDecibels (a1 / 0.2) < -40.0);

                // Bypass still wins
                setN (pr, "bypass", 1.0f);
                AudioBuffer<float> byp (nCh, n);
                byp.clear();
                render (pr, tone, byp, 0, n, [&] (int) { pr.engine.setAudition (5000.0f, 1.0f); });
                float worst = 0.0f;
                for (int i = measureFrom; i < measureFrom + count; ++i)
                    worst = jmax (worst, std::abs (byp.getSample (0, i) - tone.getSample (0, i - N)));
                check ("listen: bypassed, the output is the delayed input (max difference)", worst, 0.0f, 1.0e-6f);
            }

            // letting go leaves nothing behind: afterwards the output is sample for sample that of an instance
            // that never listened (Auto Gain on, so its estimate would show any difference)
            {
                TamerAudioProcessor a, b;
                for (auto* pr : { &a, &b })
                {
                    pr->setPlayConfigDetails (nCh, nCh, sr, block);
                    setN (*pr, "depth", 12.0f);
                    setN (*pr, "autogain", 1.0f);
                    pr->prepareToPlay (sr, block);
                }
                const int total = jmin (len, (int) sr * 3) / block * block;
                AudioBuffer<float> oa (nCh, total), ob (nCh, total);
                oa.clear();
                ob.clear();
                const int listenFrom = total / 4, listenTo = total / 2;
                render (a, in, oa, 0, total, [&] (int pos)
                {
                    if (pos >= listenFrom && pos < listenTo) a.engine.setAudition (3200.0f, 0.5f);
                    else                                     a.engine.clearAudition();
                });
                render (b, in, ob, 0, total, nullptr);
                float during = 0.0f, after = 0.0f;
                const int clean = listenTo + N + (int) (0.05 * sr) + 2 * block;   // latency + the 20 ms fade + margin
                for (int c = 0; c < nCh; ++c)
                    for (int i = 0; i < total; ++i)
                    {
                        const float d = std::abs (oa.getSample (c, i) - ob.getSample (c, i));
                        if (i >= listenFrom + N && i < listenTo) during = jmax (during, d);
                        if (i >= clean)                          after = jmax (after, d);
                    }
                expect ("listen: while listening the output is something else (" + String (during, 4) + ")", during > 0.01f);
                check ("listen: after letting go the output equals a never-listened render (max difference)", after, 0.0f, 0.0f);
                check ("listen: ... and so does the Auto Gain estimate (dB)", a.engine.getAutoGainDb(), b.engine.getAutoGainDb(), 0.0f);
            }

            // Delta on: the band of what Delta plays (the removed part; at Mix 50 % half of it, as Delta itself)
            {
                TamerAudioProcessor a, b;
                for (auto* pr : { &a, &b })
                {
                    pr->setPlayConfigDetails (nCh, nCh, sr, block);
                    setN (*pr, "depth", 12.0f);
                    setN (*pr, "delta", 1.0f);
                    setN (*pr, "mix", 50.0f);
                    pr->prepareToPlay (sr, block);
                }
                const int total = jmin (len, (int) sr * 3) / block * block;
                AudioBuffer<float> oa (nCh, total), ob (nCh, total);
                oa.clear();
                ob.clear();
                render (a, in, oa, 0, total, [&] (int) { a.engine.setAudition (3200.0f, 2.0f); });
                render (b, in, ob, 0, total, nullptr);
                // power in a band, by FFT (Hann, 8192 points, summed over the stretch)
                auto bandPower = [&] (const AudioBuffer<float>& x, double lo, double hi)
                {
                    dsp::FFT fft (13);
                    const int M = 8192;
                    std::vector<float> w ((size_t) (2 * M));
                    double p = 0.0;
                    for (int from = N + M; from + M <= total; from += M / 2)
                    {
                        for (int i = 0; i < M; ++i)
                            w[(size_t) i] = x.getSample (0, from + i) * (0.5f - 0.5f * (float) std::cos (2.0 * MathConstants<double>::pi * i / M));
                        std::fill (w.begin() + M, w.end(), 0.0f);
                        fft.performRealOnlyForwardTransform (w.data(), true);
                        for (int k = (int) (lo * M / sr); k <= (int) (hi * M / sr); ++k)
                            p += (double) w[(size_t) (2 * k)] * w[(size_t) (2 * k)] + (double) w[(size_t) (2 * k + 1)] * w[(size_t) (2 * k + 1)];
                    }
                    return p;
                };
                const double inBandA = bandPower (oa, 3200.0 / 1.3, 3200.0 * 1.3), inBandB = bandPower (ob, 3200.0 / 1.3, 3200.0 * 1.3);
                const double outA = bandPower (oa, 12000.0, 16000.0), outB = bandPower (ob, 12000.0, 16000.0);
                expect ("listen + Delta: something is being removed in the band", inBandB > 1.0e-6);
                check ("listen + Delta: inside the band it is the Delta signal (dB difference)",
                       (float) (10.0 * std::log10 ((inBandA + 1.0e-20) / (inBandB + 1.0e-20))), 0.0f, 0.5f);
                expect ("listen + Delta: far outside the band it is at least 40 dB below the Delta signal ("
                            + String (10.0 * std::log10 ((outA + 1.0e-20) / (outB + 1.0e-20)), 1) + " dB)",
                        outA < outB * 1.0e-4);
            }

            // the engine lets go by itself when nobody keeps asking (editor gone, mouse-up lost)
            {
                auto prOwner = std::make_unique<TamerAudioProcessor>();   auto& pr = *prOwner;   // (not on the stack: it is large)
                pr.setPlayConfigDetails (nCh, nCh, sr, block);
                setN (pr, "depth", 0.0f);
                pr.prepareToPlay (sr, block);
                AudioBuffer<float> out (nCh, n);
                out.clear();
                pr.engine.setAudition (5000.0f, 1.0f);   // asked once, never again
                Thread::sleep (450);
                render (pr, tone, out, 0, n, nullptr);
                const double a1 = ampAt (out, measureFrom, count, 1000.0);
                check ("listen: 0.45 s without a keep-alive and the full signal is back (1 kHz, dB)",
                       (float) Decibels::gainToDecibels (a1 / 0.2), 0.0f, 0.1f);
            }

            // the mouse: Alt + press listens, dragging moves the band, the wheel sets its width, release stops
            {
                const ModifierKeys alt (ModifierKeys::altModifier | ModifierKeys::leftButtonModifier);
                const Point<float> p0 { v->testXForFreq (3200.0f), v->testPlot().getCentreY() };
                const float nodesBefore = get ("n2_on") + get ("n3_on") + get ("n4_on") + get ("n5_on");
                proc->undoManager.clearUndoHistory();
                const auto d = evOn (v, p0, p0, 1, false, alt);
                v->mouseDown (d);
                ted->mouseDown (d);
                expect ("listen: Alt + press starts listening", v->testAuditioning() && proc->engine.isAuditioning());
                check ("listen: ... at the frequency under the mouse", v->testAuditionHz(), 3200.0f, 40.0f);
                check ("listen: ... half an octave wide", v->testAuditionWidth(), 0.5f, 0.0001f);
                const Point<float> p1 { v->testXForFreq (6000.0f), p0.y };
                v->mouseDrag (evOn (v, p1, p0, 1, true, alt));
                check ("listen: dragging moves the band", v->testAuditionHz(), 6000.0f, 80.0f);
                userWheel (v, p1, 0.0f, -0.25f);
                check ("listen: wheel down widens the band", v->testAuditionWidth(), 0.5f * 1.15f, 0.001f);
                runAudio (0, len);
                settle();
                savePng (*ed, File (prefix + "_listen.png"));
                expect ("listen: the readout names the band (" + v->testReadoutText() + ")",
                        v->testReadoutText().startsWith ("Listen 6") && v->testReadoutText().contains ("oct"));
                expect ("listen: still listening after audio and timer ticks", proc->engine.isAuditioning());
                {
                    // Held still, nothing but the editor's timer keeps Band Listen going (the engine lets go 300 ms after
                    // the last request). After 0.45 s of timer ticks alone, the tone outside the band is still gone.
                    const double until = Time::getMillisecondCounterHiRes() + 450.0;
                    while (Time::getMillisecondCounterHiRes() < until)
                    {
                        Thread::sleep (15);
                        ted->testTick();
                    }
                    AudioBuffer<float> held (nCh, n);
                    held.clear();
                    render (*proc, tone, held, 0, n, [&] (int pos) { if ((pos / block) % 8 == 0) ted->testTick(); });
                    const double a1 = ampAt (held, measureFrom, count, 1000.0);
                    expect ("listen: held still for 0.45 s, the 1 kHz tone outside the band is still gone ("
                                + String (Decibels::gainToDecibels (a1 / 0.2), 1) + " dB)",
                            Decibels::gainToDecibels (a1 / 0.2) < -40.0);
                }
                v->mouseUp (evOn (v, p1, p0, 1, true, alt));
                expect ("listen: release stops listening", ! v->testAuditioning() && ! proc->engine.isAuditioning());
                check ("listen: no node was added, moved or removed", get ("n2_on") + get ("n3_on") + get ("n4_on") + get ("n5_on"),
                       nodesBefore, 0.0f);
                check ("listen: ... and the threshold is where it was", get ("thresh"), -90.0f, 0.01f);
                expect ("listen: listening left nothing to undo", ! proc->undoManager.canUndo());

                // Alt + press on a node listens too (the node is not dragged)
                const auto np = v->testNodePos (0);
                const float f0 = get ("n0_freq");
                v->mouseDown (evOn (v, np, np, 1, false, alt));
                v->mouseDrag (evOn (v, np + Point<float> (40.0f, 0.0f), np, 1, true, alt));
                expect ("listen: Alt + press on a node listens", v->testAuditioning());
                check ("listen: ... and leaves the node where it is", get ("n0_freq"), f0, 0.001f);

                // the window closes while the button is still down
                ed.reset();
                expect ("listen: closing the window stops listening", ! proc->engine.isAuditioning());
                ed.reset (proc->createEditor());
                ed->setSize (1120, 680);
                settle();
                ted = dynamic_cast<TamerAudioProcessorEditor*> (ed.get());
                v = findView();
                findKnobs();

                // without Alt a double-click on an empty spot still adds a node
                const Point<float> q { v->testXForFreq (2000.0f), v->testYForW (1.5f) };
                v->mouseDoubleClick (evOn (v, q, q, 2, false));
                check ("listen: without Alt, double-click still adds a node", get ("n2_on"), 1.0f, 0.0f);

                // two quick Alt-presses on a node are two listens, not a double-click that removes the node
                {
                    const auto np2 = v->testNodePos (0);
                    const auto d1 = evOn (v, np2, np2, 1, false, alt);
                    v->mouseDown (d1);
                    v->mouseUp (d1);
                    const auto d2 = evOn (v, np2, np2, 2, false, alt);
                    v->mouseDown (d2);
                    v->mouseDoubleClick (d2);
                    v->mouseUp (d2);
                    check ("listen: Alt + double-click on a node leaves the node on", get ("n0_on"), 1.0f, 0.0f);
                    expect ("listen: ... and listening stops on release", ! proc->engine.isAuditioning());
                }
                proc->presets.load (0);
                settle();
            }

            // every node in use: a double-click says so
            {
                for (int i = 2; i < 6; ++i)
                    setP ("n" + String (i) + "_on", 1.0f);
                settle();
                const Point<float> q { v->testXForFreq (300.0f), v->testYForW (1.5f) };
                v->mouseMove (evOn (v, q, q, 0, false));
                v->mouseDoubleClick (evOn (v, q, q, 2, false));
                paintNow();
                expect ("nodes: a double-click with all six in use says so (" + v->testReadoutText() + ")",
                        v->testReadoutText().contains ("6"));
                v->mouseExit (evOn (v, q, q, 0, false));
                paintNow();
                expect ("nodes: the note goes away when the mouse leaves", v->testReadoutText().isEmpty());
                proc->presets.load (0);
                settle();
            }
        }

        //----------------------------------------------------------------------
        // Process: which channel is cut
        say ("Process:");
        {
            ComboBox* targetBox = nullptr;
            ComboBox* stereoBox = nullptr;
            for (auto* c : partsOf (*ed))
                if (auto* cb = dynamic_cast<ComboBox*> (c))
                {
                    if (cb->getNumItems() == 3) targetBox = cb;
                    if (cb->getNumItems() == 2) stereoBox = cb;
                }
            expect ("process: Process and Stereo boxes found", targetBox != nullptr && stereoBox != nullptr);
            if (targetBox != nullptr && stereoBox != nullptr)
            {
                expect ("process: Both by default", targetBox->getSelectedId() == 1 && targetBox->getText() == "Both");
                expect ("process: enabled on a stereo track only", targetBox->isEnabled() == (nCh == 2));
                expect ("process: L/R names (" + targetBox->getItemText (1) + " / " + targetBox->getItemText (2) + ")",
                        targetBox->getItemText (1) == "Left" && targetBox->getItemText (2) == "Right");
                ted->mouseDown (evOn (targetBox, { 4.0f, 4.0f }, { 4.0f, 4.0f }, 1, false));
                targetBox->setSelectedId (3, sendNotificationSync);
                check ("process: the box sets the parameter", get ("target"), 2.0f, 0.0f);
                stereoBox->setSelectedId (2, sendNotificationSync);
                expect ("process: Mid/Side names after the stereo mode changed",
                        pumpUntil ([&] { return targetBox->getItemText (1) == "Mid" && targetBox->getItemText (2) == "Side"; }));
                expect ("process: the box shows Side (" + targetBox->getText() + ")", pumpUntil ([&] { return targetBox->getText() == "Side"; }));
                runAudio (0, len);
                settle();
                savePng (*ed, File (prefix + "_process.png"));
                proc->undoManager.undo();
                check ("process: Undo takes the stereo mode back", get ("stmode"), 0.0f, 0.0f);
                proc->undoManager.undo();
                check ("process: Undo takes Process back to Both", get ("target"), 0.0f, 0.0f);
                setP ("target", 1.0f);
                proc->presets.load (2);
                check ("process: loading a preset sets Both", get ("target"), 0.0f, 0.0f);

                // session round trip, and A/B slots keep their own
                setP ("target", 2.0f);
                MemoryBlock mb;
                proc->getStateInformation (mb);
                auto otherOwner = std::make_unique<TamerAudioProcessor>();   auto& other = *otherOwner;   // (not on the stack: it is large)
                other.setStateInformation (mb.getData(), (int) mb.getSize());
                check ("process: saved with the session", getN (other, "target"), 2.0f, 0.0f);
                proc->selectSlot (1);
                setP ("target", 1.0f);
                proc->selectSlot (0);
                check ("process: slot A keeps its own", get ("target"), 2.0f, 0.0f);
                proc->selectSlot (1);
                check ("process: slot B keeps its own", get ("target"), 1.0f, 0.0f);
                proc->selectSlot (0);
                proc->presets.load (0);
                proc->copyActiveToOther();
                settle();
            }

            // a mono track: nothing to choose
            {
                auto monoOwner = std::make_unique<TamerAudioProcessor>();   auto& mono = *monoOwner;   // (not on the stack: it is large)
                mono.setPlayConfigDetails (1, 1, sr, block);
                mono.prepareToPlay (sr, block);
                std::unique_ptr<AudioProcessorEditor> me (mono.createEditor());
                me->setSize (1120, 680);
                settle();
                bool found = false, enabled = true;
                for (auto* c : partsOf (*me))
                    if (auto* cb = dynamic_cast<ComboBox*> (c); cb != nullptr && cb->getNumItems() == 3)
                    {
                        found = true;
                        enabled = cb->isEnabled();
                    }
                expect ("process: disabled on a mono track", found && ! enabled);
            }
        }
        //======================================================================
        // New in 1.4.1
        // counts what a host is told: gestures, changes per parameter, and "something else that is saved has changed"
        struct HostSide : AudioProcessorListener
        {
            int begins = 0, ends = 0, stateChanged = 0;
            std::map<int, int> changes;
            void clear() { begins = ends = stateChanged = 0; changes.clear(); }
            void audioProcessorParameterChanged (AudioProcessor*, int i, float) override { ++changes[i]; }
            void audioProcessorChanged (AudioProcessor*, const ChangeDetails& d) override { stateChanged += d.nonParameterStateChanged ? 1 : 0; }
            void audioProcessorParameterChangeGestureBegin (AudioProcessor*, int) override { ++begins; }
            void audioProcessorParameterChangeGestureEnd (AudioProcessor*, int) override { ++ends; }
        } host;

        say ("kernel builder:");
        {
            const auto grid = tamer::makeGrid (44100.0);
            int asked = 0;
            const auto stopped = tamer::makeKernels (grid, 100.0f, [&asked] { return ++asked == 3; });
            expect ("builder: a build that is told to stop returns nothing, at the bank it was told at", stopped == nullptr && asked == 3);
            asked = 0;
            const auto whole = tamer::makeKernels (grid, 100.0f, [&asked] { ++asked; return false; });
            expect ("builder: ... and one that is not gives the whole set (" + String (asked) + " banks)",
                    whole != nullptr && asked == 15 && whole->Kn.size() == 15 && whole->Kw.size() == 15);

            // preparing again (a host does it at every start) while the builder is at work on a new Q
            auto rOwner = std::make_unique<TamerAudioProcessor>();   auto& r = *rOwner;   // (not on the stack: it is large)
            r.setPlayConfigDetails (nCh, nCh, sr, block);
            r.prepareToPlay (sr, block);
            AudioBuffer<float> buf (nCh, block);
            MidiBuffer midi;
            double longest = 0.0;
            for (int k = 0; k < 20; ++k)
            {
                for (int b = 0; b < 3; ++b)
                {
                    setN (r, "q", (float) ((k * 37 + b * 11) % 100));
                    buf.clear();
                    r.processBlock (buf, midi);
                    Thread::sleep (12);
                }
                const double t0 = Time::getMillisecondCounterHiRes();
                r.prepareToPlay (sr, block);
                longest = jmax (longest, Time::getMillisecondCounterHiRes() - t0);
            }
            expect ("builder: 20 times prepared again while it builds, the longest took " + String (longest, 1) + " ms (under 1 s)", longest < 1000.0);
        }

        say ("GR display with Link below 100 %:");
        if (nCh == 2)
        {
            // the left channel has the sound, the right one is silent: with Link 0 only the left one is cut
            auto displayed = [&] (float target)
            {
                auto rOwner = std::make_unique<TamerAudioProcessor>();   auto& r = *rOwner;   // (not on the stack: it is large)
                r.setPlayConfigDetails (2, 2, sr, block);
                setN (r, "depth", 12.0f);
                setN (r, "link", 0.0f);
                setN (r, "target", target);
                r.prepareToPlay (sr, block);
                AudioBuffer<float> buf (2, block);
                MidiBuffer midi;
                for (int pos = 0; pos + block <= jmin (len, 80 * block); pos += block)
                {
                    buf.clear();
                    buf.copyFrom (0, 0, in, 0, pos, block);
                    r.processBlock (buf, midi);
                }
                auto f = std::make_unique<tamer::DisplayFrame>();
                r.engine.fetchDisplay (*f);
                return f;
            };
            const auto both = displayed (0.0f), left = displayed (1.0f);
            float largest = 0.0f, worst = 0.0f;
            for (int i = 0; i < both->G; ++i)
            {
                largest = jmax (largest, left->redPeakDb[i]);
                worst = jmax (worst, std::abs (both->redPeakDb[i] - left->redPeakDb[i]), std::abs (both->redDb[i] - left->redDb[i]));
            }
            expect ("gr/link: the left channel is cut (" + String (largest, 2) + " dB)", largest > 1.0f);
            check ("gr/link: with a silent right channel the display shows the whole cut, not half of it (largest difference, dB)", worst, 0.0f, 0.01f);
        }

        say ("text typed into a host's own field:");
        {
            auto textValue = [&] (const char* id, const String& t)
            {
                auto* p = proc->apvts.getParameter (id);
                return p->convertFrom0to1 (p->getValueForText (t));
            };
            const std::pair<const char*, float> odd[] = { { "depth", 11.0f }, { "mix", 40.0f }, { "n0_freq", 3000.0f }, { "s0_amt", -20.0f }, { "stmode", 1.0f }, { "target", 2.0f } };
            for (auto& o : odd)
            {
                setP (o.first, o.second);
                const float now = get (o.first);
                for (const char* t : { "abc", "", "-" })
                    check ("host text: \"" + String (t) + "\" leaves " + o.first + " where it is", textValue (o.first, t), now, 0.001f);
            }
            check ("host text: Threshold \"30\" is -30 dB", textValue ("thresh", "30"), -30.0f, 0.01f);
            check ("host text: Threshold \"-45,5\" is -45.5 dB", textValue ("thresh", "-45,5"), -45.5f, 0.01f);
            check ("host text: Stereo Mode \" mid/side \" is Mid/Side", textValue ("stmode", " mid/side "), 1.0f, 0.0f);
            check ("host text: Stereo Mode \"Stereo\" is Stereo", textValue ("stmode", "Stereo"), 0.0f, 0.0f);
            check ("host text: Node Type \"high cut\" is High Cut", textValue ("n0_type", "high cut"), 2.0f, 0.0f);
            check ("host text: Freq \"2,5k\" is 2.5 kHz", textValue ("n0_freq", "2,5k"), 2500.0f, 1.0f);
            auto* out = proc->apvts.getParameter ("output");
            setP ("output", -0.04f);
            expect ("value text: Output -0.04 dB reads 0.0 dB (" + out->getCurrentValueAsText() + ")", out->getCurrentValueAsText() == "0.0 dB");
            setP ("output", -0.06f);
            expect ("value text: Output -0.06 dB reads -0.1 dB (" + out->getCurrentValueAsText() + ")", out->getCurrentValueAsText() == "-0.1 dB");
            expect ("value text: 0 below zero has no minus sign", tamer::fixedText (-1.9e-15f, 1) == "0.0" && tamer::fixedText (-0.04f, 1) == "0.0"
                                                                      && tamer::fixedText (-0.06f, 1) == "-0.1" && tamer::fixedText (-10.0f, 0) == "-10");
            int labels = 0, named = 0;
            for (auto* p : proc->getParameters())
            {
                labels += p->getLabel().isNotEmpty() ? 1 : 0;
                for (int i = 0; i <= 10; ++i)
                {
                    const auto t = p->getText ((float) i / 10.0f, 100);
                    named += t.startsWith ("-0 ") || t.startsWith ("-0.0 ") || t.startsWith ("-0.00 ") ? 1 : 0;
                }
            }
            check ("units: no parameter gives its unit a second time (labels)", (float) labels, 0.0f, 0.0f);
            check ("value text: no parameter reads -0 anywhere", (float) named, 0.0f, 0.0f);
            for (auto* p : proc->getParameters())
                p->setValueNotifyingHost (p->getDefaultValue());
            proc->presets.load (0);
        }

        say ("presets, what the host is told:");
        {
            proc->presets.load (0);
            proc->undoManager.clearUndoHistory();
            proc->addListener (&host);
            host.clear();
            proc->presets.load (1);   // Depth and Sensitivity differ from the defaults, nothing else
            check ("preset: a load sends the parameters that change and no others", (float) host.changes.size(), 2.0f, 0.0f);
            expect ("preset: ... each once, in one gesture of its own", host.begins == 2 && host.ends == 2
                        && std::all_of (host.changes.begin(), host.changes.end(), [] (auto& c) { return c.second == 1; }));
            expect ("preset: ... and the change of the preset's name is told too", host.stateChanged >= 1);
            check ("preset: ... Depth", get ("depth"), 3.5f, 0.001f);
            check ("preset: ... Sensitivity", get ("sens"), 45.0f, 0.001f);
            expect ("preset: ... not marked as changed", ! proc->presets.isModified());
            host.clear();
            proc->presets.load (1);
            expect ("preset: loading it again sends no parameter", host.changes.empty() && host.begins == 0);
            proc->undoManager.undo();
            check ("preset: Undo takes the whole load back", get ("depth"), 6.0f, 0.001f);
            check ("preset: ... in one step", get ("sens"), 50.0f, 0.001f);

            // the list: < and > pass over files that are gone or are no presets
            proc->presets.load (0);
            setP ("depth", 1.0f); proc->presets.saveUser ("__p1__");
            setP ("depth", 2.0f); proc->presets.saveUser ("__p2__");
            setP ("depth", 3.0f); proc->presets.saveUser ("__p3__");
            setP ("depth", 4.0f); proc->presets.saveUser ("__p4__");
            const auto dir = tamer::PresetManager::getUserDirectory();
            auto name = [&] { return proc->presets.getCurrentName(); };
            proc->presets.load (proc->presets.getNames().indexOf ("__p1__"));
            dir.getChildFile ("__p2__.xml").replaceWithText ("this is no preset");
            proc->presets.step (1);
            expect ("preset: > passes over a file that is no preset (" + name() + ")", name() == "__p3__");
            proc->presets.step (-1);
            expect ("preset: < too (" + name() + ")", name() == "__p1__");
            proc->presets.step (1);
            dir.getChildFile ("__p4__.xml").deleteFile();
            dir.getChildFile ("__p5__.xml").deleteFile();
            {
                auto otherOwner = std::make_unique<TamerAudioProcessor>();   auto& other = *otherOwner;   // (not on the stack: it is large)
                setN (other, "depth", 5.0f);
                other.presets.saveUser ("__p5__");
            }
            proc->presets.step (1);
            expect ("preset: > passes over one that is gone and finds one saved elsewhere (" + name() + ")", name() == "__p5__");
            check ("preset: ... with its settings", get ("depth"), 5.0f, 0.001f);
            proc->presets.step (1);
            check ("preset: > after the last one goes to the first", (float) proc->presets.getCurrentIndex(), 0.0f, 0.0f);
            {
                ComboBox* box = nullptr;
                for (auto* c : partsOf (*ed))
                    if (auto* cb = dynamic_cast<ComboBox*> (c); cb != nullptr && cb->getNumItems() >= 7)
                        box = cb;
                auto otherOwner = std::make_unique<TamerAudioProcessor>();   auto& other = *otherOwner;   // (not on the stack: it is large)
                other.presets.saveUser ("__p6__");
                auto listed = [&] (const String& n)
                {
                    for (int i = 0; box != nullptr && i < box->getNumItems(); ++i)
                        if (box->getItemText (i) == n)
                            return true;
                    return false;
                };
                ted->testTick();
                expect ("preset: (a preset saved in another window is not in the list yet)", ! listed ("__p6__"));
                if (box != nullptr)
                    ted->mouseDown (evOn (box, { 4.0f, 4.0f }, { 4.0f, 4.0f }, 1, false));
                expect ("preset: ... a click on the list brings it in", listed ("__p6__"));
            }
            // the current preset's own file goes: < and > go on from its place in the list
            for (const int delta : { 1, -1 })
            {
                setP ("depth", 4.0f); proc->presets.saveUser ("__p4__");
                dir.getChildFile ("__p4__.xml").deleteFile();
                proc->presets.step (delta);
                expect (String ("preset: ") + (delta > 0 ? ">" : "<") + " from one whose own file is gone (" + name() + ")",
                        name() == (delta > 0 ? "__p5__" : "__p3__"));
            }
            for (const char* n : { "__p1__", "__p2__", "__p3__", "__p5__", "__p6__" })
                dir.getChildFile (String (n) + ".xml").deleteFile();
            proc->presets.refresh();
            proc->presets.load (0);
        }

        say ("changes that are no parameter:");
        {
            proc->selectSlot (0);
            proc->presets.load (0);
            proc->copyActiveToOther();
            setP ("depth", 7.0f);
            host.clear();
            proc->copyActiveToOther();
            check ("host: Copy is told to the host", (float) host.stateChanged, 1.0f, 0.0f);
            proc->undoManager.undo();
            check ("host: ... and its Undo", (float) host.stateChanged, 2.0f, 0.0f);
            setP ("depth", 6.0f);
            host.clear();
            proc->selectSlot (1);
            check ("host: a switch to B with the same settings is told to the host", (float) host.stateChanged, 1.0f, 0.0f);
            expect ("host: ... and sends no parameter", host.changes.empty());
            proc->undoManager.undo();
            check ("host: ... and its Undo", (float) host.stateChanged, 2.0f, 0.0f);
            host.clear();
            proc->presets.saveUser ("__host__");
            check ("host: saving a preset is told to the host", (float) host.stateChanged, 1.0f, 0.0f);
            tamer::PresetManager::getUserDirectory().getChildFile ("__host__.xml").deleteFile();
            proc->presets.refresh();
            proc->presets.load (0);
            host.clear();
            userDrag ({ cx, v->testYForDb (-90.0f) }, { cx, v->testYForDb (-70.0f) });
            expect ("host: a drag is told by its parameter alone", host.stateChanged == 0 && ! host.changes.empty());
            expect ("host: no gesture is left open", host.begins == host.ends);
            proc->removeListener (&host);
            proc->presets.load (0);
        }

        say ("wheel with the pointer at rest:");
        {
            // The handle of a cut or shelf slides away from under the pointer as its width changes. After every wheel event
            // JUCE sends a mouse move at the same place.
            const float notch = 0.5f * 120.0f / 256.0f;
            auto turn = [&] (Point<float> p, int notches)
            {
                for (int k = 0; k < std::abs (notches); ++k)
                {
                    userWheel (v, p, 0.0f, notches > 0 ? notch : -notch);
                    v->mouseMove (evOn (v, p, p, 0, false));
                }
            };
            proc->presets.load (0);
            proc->undoManager.clearUndoHistory();
            const auto p = v->testNodePos (0);
            v->mouseMove (evOn (v, p, p, 0, false));
            const float w0 = get ("n0_width");
            turn (p, 6);
            check ("wheel: six notches on the Low Cut at one place all act", get ("n0_width"), w0 / std::pow (1.15f, 6.0f), 0.005f);
            expect ("wheel: ... although its handle has moved away (" + String (v->testNodePos (0).getDistanceFrom (p), 1) + " px)",
                    v->testNodePos (0).getDistanceFrom (p) > SpectrumView::testNodeRadius() + 5.0f);
            clickButton ("Undo");
            check ("wheel: ... and are one step for Undo", get ("n0_width"), w0, 0.001f);
            {
                // the pointer goes after the handle in the middle of the turn: the wheel goes on from there
                turn (p, 2);
                const auto q = v->testNodePos (0);
                v->mouseMove (evOn (v, q, q, 0, false));
                turn (q, 5);
                check ("wheel: two notches, the pointer follows the handle, five more: all act", get ("n0_width"), w0 / std::pow (1.15f, 7.0f), 0.005f);
                clickButton ("Undo");
                check ("wheel: ... and Undo takes them back", get ("n0_width"), w0, 0.001f);
            }
            v->mouseMove (evOn (v, p, p, 0, false));
            turn (p, -8);
            check ("wheel: eight notches the other way too", get ("n0_width"), jmin (4.0f, w0 * std::pow (1.15f, 8.0f)), 0.01f);
            const float w1 = get ("n0_width");
            const Point<float> away { p.x + 30.0f, p.y + 40.0f };
            v->mouseMove (evOn (v, away, away, 0, false));
            userWheel (v, away, 0.0f, notch);
            check ("wheel: with the pointer moved away the node is let go", get ("n0_width"), w1, 0.0001f);
            v->mouseMove (evOn (v, p, p, 0, false));
            userWheel (v, p, 0.0f, notch);
            check ("wheel: ... and is not picked up again where its handle no longer is", get ("n0_width"), w1, 0.0001f);
            clickButton ("Undo");

            // the neighbour under the pointer does not take the wheel over in the middle of a turn
            proc->presets.load (0);
            {
                const auto q = v->testNodePos (0);
                setP ("n2_on", 1.0f);
                setP ("n2_type", 0.0f);
                setP ("n2_amt", 100.0f);
                v->mouseMove (evOn (v, q, q, 0, false));
                userWheel (v, q, 0.0f, notch);
                v->mouseMove (evOn (v, q, q, 0, false));
                setP ("n2_freq", get ("n0_freq") * std::sqrt (2.0f));   // a bell right where the pointer rests
                const float bell = get ("n2_width"), cut = get ("n0_width");
                turn (q, 3);
                check ("wheel: a node that lies under the resting pointer does not take over", get ("n2_width"), bell, 0.0001f);
                check ("wheel: ... the one being turned keeps turning", get ("n0_width"), cut / std::pow (1.15f, 3.0f), 0.005f);
            }

            proc->presets.load (0);
            v->setCurve (SpectrumView::Curve::Sens);
            setP ("s0_on", 1.0f);
            setP ("s0_type", 2.0f);
            setP ("s0_freq", 3000.0f);
            const auto s = v->testSensNodePos (0);
            const float sw = get ("s0_width");
            v->mouseMove (evOn (v, s, s, 0, false));
            turn (s, 6);
            check ("wheel: six notches on a Sensitivity High Shelf all act", get ("s0_width"), sw / std::pow (1.15f, 6.0f), 0.005f);
            v->mouseExit (evOn (v, s, s, 0, false));
            v->setCurve (SpectrumView::Curve::Amount);
            setP ("s0_on", 0.0f);
            proc->presets.load (0);
            settle();
        }

        fails += presetAndTextChecks();

        say ("menus:");
        for (int theme = 1; theme <= 2; ++theme)
        {
            ted->settingsMenuChosen (theme);
            settle();
            const String in_ = theme == 1 ? " (Sakura)" : " (Dark)";
            // Opened inside a component that is on no screen and has JUCE's default look: nothing appears on the desktop of
            // whoever runs this, and only the menu's own look can give it the theme's colours there.
            for (int which = 0; which < 2; ++which)
            {
                Component stage;
                stage.setSize (ed->getWidth(), ed->getHeight());
                const int before = Desktop::getInstance().getNumComponents();
                if (which == 0)
                    ted->showSettingsMenu (&stage);
                else
                    v->testShowNodeMenu (0, &stage);
                int menus = 0, themed = 0;
                for (auto* c : stage.getChildren())
                    if (c->getName() == "menu")
                    {
                        ++menus;
                        themed += &c->getLookAndFeel() == &ed->getLookAndFeel() ? 1 : 0;
                    }
                expect (String (which == 0 ? "menu: the gear menu" : "menu: a node's menu") + " comes up in the theme's look" + in_, menus == 1 && themed == 1);
                check ("menu: ... with no window on the desktop", (float) (Desktop::getInstance().getNumComponents() - before), 0.0f, 0.0f);
                PopupMenu::dismissAllActiveMenus();
                settle();
            }
        }
        ted->settingsMenuChosen (1);
        settle();

        say ("keyboard:");
        {
            std::function<int (Component&)> keepers = [&keepers] (Component& c)
            {
                int n = (dynamic_cast<Button*> (&c) != nullptr || dynamic_cast<ComboBox*> (&c) != nullptr) && c.getWantsKeyboardFocus() ? 1 : 0;
                for (auto* child : c.getChildren())
                    n += keepers (*child);
                return n;
            };
            check ("keyboard: buttons and lists that keep it after a click", (float) keepers (*ed), 0.0f, 0.0f);
            ted->settingsMenuChosen (2);
            settle();
            check ("keyboard: ... after a change of theme", (float) keepers (*ed), 0.0f, 0.0f);
            ted->settingsMenuChosen (1);
            settle();
            KeyboardFocusTraverser focus;
            auto* first = focus.getDefaultComponent (ed.get());
            expect ("keyboard: a click on the background gives it to no button and no list",
                    dynamic_cast<Button*> (first) == nullptr && dynamic_cast<ComboBox*> (first) == nullptr);
            expect ("keyboard: a click in the display gives it to nothing in there", focus.getDefaultComponent (v) == nullptr);

            // the other two ways out of a value box
            if (auto* box = knobBox (0))
            {
                box->showEditor();
                if (auto* te = box->getCurrentTextEditor())
                {
                    te->setText ("8.5", false);
                    te->focusLost (Component::focusChangedByMouseClick);
                }
                MessageManager::getInstance()->runDispatchLoopUntil (20);
                check ("keyboard: a typed value is taken when the box loses the keyboard", get ("depth"), 8.5f, 0.001f);
                expect ("keyboard: ... and shown (" + box->getText() + ")", box->getText() == "8.5 dB");
                box->showEditor();
                if (auto* te = box->getCurrentTextEditor())
                {
                    te->setText ("2", false);
                    te->keyPressed (KeyPress (KeyPress::escapeKey));
                }
                MessageManager::getInstance()->runDispatchLoopUntil (20);
                check ("keyboard: Escape leaves the value", get ("depth"), 8.5f, 0.001f);
            }
            proc->presets.load (0);
        }

        say ("a newly opened window:");
        {
            ed.reset();
            auto rOwner = std::make_unique<TamerAudioProcessor>();   auto& r = *rOwner;   // (not on the stack: it is large)
            auto layout = r.getBusesLayout();
            const bool withSc = layout.inputBuses.size() > 1;
            if (withSc)
            {
                layout.inputBuses.getReference (0) = layout.outputBuses.getReference (0) = AudioChannelSet::stereo();
                layout.inputBuses.getReference (1) = AudioChannelSet::stereo();
                expect ("window: (stereo with a sidechain)", r.setBusesLayout (layout));
            }
            r.setRateAndBufferSizeDetails (sr, block);
            setN (r, "sc", 1.0f);
            r.prepareToPlay (sr, block);
            AudioBuffer<float> buf (r.getTotalNumInputChannels(), block);
            MidiBuffer midi;
            auto feed = [&] (int blocks, float level, float scLevel)
            {
                for (int b = 0; b < blocks; ++b)
                {
                    for (int c = 0; c < buf.getNumChannels(); ++c)
                        for (int i = 0; i < block; ++i)
                            buf.setSample (c, i, (c < 2 ? level : scLevel) * (float) std::sin (0.1 * (b * block + i)));
                    r.processBlock (buf, midi);
                }
            };
            feed (40, 0.9f, 0.9f);      // loud while no window is open, then quiet
            feed (12, 0.01f, 0.0f);
            std::unique_ptr<AudioProcessorEditor> we (r.createEditor());
            we->setSize (1120, 680);
            auto* wt = dynamic_cast<TamerAudioProcessorEditor*> (we.get());
            MeterView* mv = nullptr;
            SpectrumView* wv = nullptr;
            for (auto* c : partsOf (*we))
            {
                if (auto* m = dynamic_cast<MeterView*> (c))      mv = m;
                if (auto* s = dynamic_cast<SpectrumView*> (c))   wv = s;
            }
            expect ("window: meters and display found", mv != nullptr && wv != nullptr && wt != nullptr);
            if (mv != nullptr && wv != nullptr && wt != nullptr)
            {
                wt->testTick();
                expect ("window: the meters do not start with a peak from before it was open (" + String (mv->testLevel (0), 1) + " / "
                            + String (mv->testHold (0), 1) + " dB)", mv->testLevel (0) < -30.0f && mv->testHold (0) < -30.0f
                                                                         && mv->testLevel (2) < -30.0f && mv->testHold (2) < -30.0f);
                expect ("window: ... and the sidechain line does not say it detects", ! withSc || wv->getSidechainStatus() == SpectrumView::ScStatus::Silent);
                feed (4, 0.01f, 0.01f);
                wt->testTick();
                check ("window: what plays now is shown (dB)", mv->testLevel (0), -40.0f, 0.5f);
                expect ("window: ... and a sidechain signal", ! withSc || wv->getSidechainStatus() == SpectrumView::ScStatus::Active);
            }
        }
#endif
    }

    // the two views: checks of their own, and pictures
    ed.reset();
    fails += viewtests::run (*proc, in, block);
#ifndef TAMER_OLD_WINDOW
    fails += viewtests::runUse (*proc, in, block);
#endif
    takePictures (*proc, in, prefix);

    fails += picturesNotWritten;
    say (fails == 0 ? "INTERACTION TESTS: ALL PASS" : "INTERACTION TESTS: " + String (fails) + " FAILED");

    ed.reset();
    proc.reset();
    testRoot.deleteRecursively();
    say ("test data folder removed: " + String (testRoot.exists() ? "NO" : "yes"));
    return fails == 0 ? 0 : 4;
}

//==============================================================================
// The preset's name (one for each A/B slot, part of Undo), numbers typed as text, why a preset was not saved, the name of
// the one program. None of it needs a window. Returns the number of failed checks.
static int presetAndTextChecks()
{
    int fails = 0;
    auto expect = [&fails] (const String& what, bool ok)
    {
        fails += ok ? 0 : 1;
        say (String (ok ? "  PASS " : "  FAIL ") + what);
    };
    auto shown = [] (TamerAudioProcessor& p) { return p.presets.getCurrentName() + (p.presets.isModified() ? " *" : ""); };
    auto shows = [&] (const String& what, TamerAudioProcessor& p, const String& want)
    {
        expect (what + ": the box reads \"" + shown (p) + "\", want \"" + want + "\"", shown (p) == want);
    };
    // as the user does it: in a gesture, which is one step for Undo
    auto turn = [] (TamerAudioProcessor& p, const char* id, float v)
    {
        auto* q = p.apvts.getParameter (id);
        p.beginUndoStep();
        q->beginChangeGesture();
        q->setValueNotifyingHost (q->convertTo0to1 (v));
        q->endChangeGesture();
    };
    auto value = [] (TamerAudioProcessor& p, const char* id)
    {
        auto* q = p.apvts.getParameter (id);
        return q->convertFrom0to1 (q->getValue());
    };
    auto make = [] { return std::make_unique<TamerAudioProcessor>(); };   // (not on the stack: it is large)

    const auto names = make()->presets.getNames();
    const auto none = names[0], soft = names[1], hard = names[2];

    say ("preset names, one for each A/B slot:");
    {
        auto owner = make();
        auto& p = *owner;
        p.presets.load (1);
        p.selectSlot (1);
        shows ("slot: B, never used before, starts as a copy of A, name included", p, soft);
        p.presets.load (2);
        p.selectSlot (0);
        shows ("slot: back on A", p, soft);
        expect ("slot: ... and it is the one chosen in the list", p.presets.getCurrentIndex() == 1);
        p.selectSlot (1);
        shows ("slot: on B again", p, hard);
        turn (p, "depth", 10.0f);
        p.selectSlot (0);
        shows ("slot: a knob turned on B marks nothing on A", p, soft);
        p.selectSlot (1);
        shows ("slot: ... it does on B", p, hard + " *");

        const String back[] = { soft, hard + " *", hard, soft, hard, soft, soft, none };
        for (auto& want : back)
        {
            p.undoManager.undo();
            shows ("slot: Undo", p, want);
        }
        expect ("slot: ... that was all of it", ! p.undoManager.canUndo() && p.getActiveSlot() == 0);
        while (p.undoManager.canRedo())
            p.undoManager.redo();
        shows ("slot: Redo to the end", p, hard + " *");

        p.presets.load (2);
        p.copyActiveToOther();
        p.selectSlot (0);
        shows ("copy: A has the name of B", p, hard);
        p.undoManager.undo();
        p.undoManager.undo();
        p.selectSlot (0);
        shows ("copy: its Undo brings the name of A back", p, soft);
        p.undoManager.undo();
        p.undoManager.redo();
        shows ("copy: (A again)", p, soft);
    }
    {
        // Copy when both slots are the same already is no step for Undo
        auto owner = make();
        auto& p = *owner;
        turn (p, "depth", 9.0f);
        p.copyActiveToOther();
        p.copyActiveToOther();
        p.undoManager.undo();
        p.undoManager.undo();
        expect ("copy: a second Copy with nothing changed is no step of its own (Depth " + String (value (p, "depth"), 1) + ", want 6.0)",
                std::abs (value (p, "depth") - 6.0f) < 0.01f);
    }

    say ("preset names in a session:");
    {
        auto owner = make();
        auto& p = *owner;
        turn (p, "depth", 4.0f);
        p.presets.saveUser ("__slot__");
        const int own = p.presets.getNames().indexOf ("__slot__");
        p.selectSlot (1);
        p.presets.load (2);
        turn (p, "sens", 20.0f);
        MemoryBlock mb;
        p.getStateInformation (mb);

        auto opened = make();
        opened->setStateInformation (mb.getData(), (int) mb.getSize());
        shows ("session: B as it was", *opened, hard + " *");
        opened->selectSlot (0);
        shows ("session: A as it was", *opened, "__slot__");
        expect ("session: ... it is the user's preset in the list", opened->presets.getCurrentIndex() == own && opened->presets.isCurrentUser());
        opened->selectSlot (1);
        shows ("session: B after a look at A", *opened, hard + " *");

        // saved again without a look at the other slot: nothing is lost
        auto second = make(), third = make();
        MemoryBlock mb2;
        second->setStateInformation (mb.getData(), (int) mb.getSize());
        second->getStateInformation (mb2);
        third->setStateInformation (mb2.getData(), (int) mb2.getSize());
        third->selectSlot (0);
        shows ("session: A after saving twice", *third, "__slot__");

        // a session from before the slots had names of their own: it opens as it always did, the one name stays on both
        auto xml = StateAccess::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        for (const char* tag : { "AB0", "AB1" })
            if (auto* e = xml != nullptr ? xml->getChildByName (tag) : nullptr)
                e->removeAllAttributes();
        MemoryBlock older;
        if (xml != nullptr)
            StateAccess::copyXmlToBinary (*xml, older);
        auto old = make();
        old->setStateInformation (older.getData(), (int) older.getSize());
        shows ("session: an older one, B", *old, hard + " *");
        old->selectSlot (0);
        shows ("session: an older one, A", *old, hard + " *");
        expect ("session: ... with the settings of A", std::abs (value (*old, "depth") - 4.0f) < 0.01f);

        tamer::PresetManager::getUserDirectory().getChildFile ("__slot__.xml").deleteFile();
    }

    say ("preset names and Undo:");
    {
        auto owner = make();
        auto& p = *owner;
        p.presets.load (2);
        p.undoManager.undo();
        shows ("undo: a preset load", p, none);
        expect ("undo: ... and it is the one chosen in the list", p.presets.getCurrentIndex() == 0);
        p.undoManager.redo();
        shows ("undo: Redo", p, hard);
        turn (p, "depth", 5.0f);
        p.presets.load (1);
        p.undoManager.undo();
        shows ("undo: a load over changed settings", p, hard + " *");
        p.undoManager.undo();
        shows ("undo: ... and the change", p, hard);

        // the same settings under another name: the name alone is the step
        p.presets.saveUser ("__same__");
        p.presets.load (2);
        p.undoManager.undo();
        shows ("undo: a load that changes the name only", p, "__same__");
        tamer::PresetManager::getUserDirectory().getChildFile ("__same__.xml").deleteFile();
    }
    {
        // a value comes back from Undo and from the other slot with another last bit: that is no change
        int afterUndo = 0, afterSlots = 0;
        for (int preset = 0; preset < 7; ++preset)
        {
            auto owner = make();
            auto& p = *owner;
            p.presets.load (preset);
            turn (p, "n2_freq", 2500.0f);
            p.undoManager.undo();
            afterUndo += p.presets.isModified() ? 1 : 0;
            p.selectSlot (1);
            turn (p, "n2_freq", 2500.0f);
            p.selectSlot (0);
            afterSlots += p.presets.isModified() ? 1 : 0;
        }
        expect ("star: gone after a node was moved and Undo (still there on " + String (afterUndo) + " of 7 presets)", afterUndo == 0);
        expect ("star: none after A/B there and back (there on " + String (afterSlots) + " of 7)", afterSlots == 0);
        auto owner = make();
        turn (*owner, "n2_freq", value (*owner, "n2_freq") * 1.001f);
        expect ("star: there after a change of a thousandth of a frequency", owner->presets.isModified());
    }

    say ("typed numbers:");
    {
        auto owner = make();
        auto& p = *owner;
        struct Typed { const char* id; const char* text; float want; };
        const Typed typed[] = {
            // a decimal comma, also with three digits after it
            { "n0_width", u8"0,125", 0.125f }, { "n0_width", u8",5", 0.5f }, { "n0_width", u8"1,250 oct", 1.25f }, { "depth", u8"3,5", 3.5f },
            { "depth", u8"3,500", 3.5f }, { "n0_freq", u8"0,850k", 850.0f }, { "n0_freq", u8"1200,5", 1200.5f }, { "release", u8"120,500", 120.5f },
            // thousands, where the control reaches 1000
            { "n0_freq", u8"1,200", 1200.0f }, { "n0_freq", u8"12,500 Hz", 12500.0f }, { "n0_freq", u8"1 200", 1200.0f },
            { "n0_freq", u8"1,200.5", 1200.5f }, { "s0_freq", u8"1 200,5 Hz", 1200.5f }, { "n0_freq", u8"1,200k", 1200.0f },
            { "n0_freq", u8"1\u00a0200", 1200.0f }, { "n0_freq", u8"1\u2009200", 1200.0f }, { "n0_freq", u8"1'200", 1200.0f }, { "n0_freq", u8"12\u2019500", 12500.0f },
            // the first number only: digits are not joined over what stands between them
            { "n0_width", u8"1/3", 1.0f }, { "depth", u8"4:1", 4.0f }, { "depth", u8"5-6", 5.0f }, { "n0_freq", u8"12k5", 12000.0f },
            { "s0_freq", u8"2k - 4k", 2000.0f }, { "mix", u8"50 60", 50.0f }, { "q", u8"1.5.2", 1.5f },
            // signs, and what a Korean keyboard types in full width
            { "output", u8"- 3", -3.0f }, { "output", u8"+3", 3.0f }, { "output", u8"\u22123,5", -3.5f }, { "output", u8"\u20133.5", -3.5f },
            { "output", u8"\u20143.5", -3.5f }, { "output", u8"\uff0d\uff13\uff0e\uff15", -3.5f }, { "output", u8"\uff0b\uff13\uff0c\uff15", 3.5f },
            { "depth", u8"\uff14\uff1a\uff11", 4.0f }, { "s0_amt", u8"\uff0d\uff13\uff10\uff05", -30.0f }, { "n0_freq", u8"\uff11\uff0c\uff12\uff10\uff10", 1200.0f },
            { "n0_freq", u8"\uff12\uff4b", 2000.0f }, { "thresh", u8"\u201445", -45.0f }, { "thresh", u8"45", -45.0f },
            // as it always was
            { "n0_freq", u8"1.2 kHz", 1200.0f }, { "n0_freq", u8"2,5k", 2500.0f }, { "n0_freq", u8"850", 850.0f }, { "n0_width", u8".5", 0.5f },
        };
        for (auto& t : typed)
        {
            auto* q = p.apvts.getParameter (t.id);
            q->setValueNotifyingHost (q->getDefaultValue());
            const float got = q->convertFrom0to1 (q->getValueForText (String::fromUTF8 (t.text)));
            expect (String (t.id) + " \"" + String::fromUTF8 (t.text) + "\": got " + String (got, 3) + ", want " + String (t.want, 3),
                    std::abs (got - t.want) <= 0.001f + 1.0e-4f * std::abs (t.want));
        }
        // what a parameter shows is read back as what it shows (10 kHz reads "10.00 kHz" when it is a last bit below that)
        int other = 0;
        for (auto* q : p.getParameters())
            for (int i = 0; i <= 100; ++i)
            {
                q->setValueNotifyingHost ((float) i / 100.0f);
                const auto text = q->getCurrentValueAsText();
                q->setValueNotifyingHost (q->getValueForText (text));
                other += q->getCurrentValueAsText().replace ("10.00 kHz", "10.0 kHz") == text ? 0 : 1;
            }
        expect ("every value text is read back as the same text (" + String (other) + " are not)", other == 0);
    }

    say ("a preset that is not saved:");
    {
        using SaveError = tamer::PresetManager::SaveError;
        auto owner = make();
        auto& presets = owner->presets;
        const auto folder = tamer::PresetManager::getUserDirectory();
        auto why = SaveError::None;
        expect ("save: an empty name is refused", ! presets.saveUser ("  ", &why) && why == SaveError::NoName);
        why = SaveError::None;
        expect ("save: ... and one of characters a file name cannot have", ! presets.saveUser ("???", &why) && why == SaveError::NoName);
        const auto file = folder.getSiblingFile ("no folder");
        file.replaceWithText ("x");
        tamer::PresetManager::setUserDirectoryForTesting (file.getChildFile ("Presets"));
        expect ("save: a folder that cannot be written is another reason", ! presets.saveUser ("__why__", &why) && why == SaveError::CannotWrite);
        expect ("save: ... the name shown stays", presets.getCurrentName() == none);
        tamer::PresetManager::setUserDirectoryForTesting (folder);
        file.deleteFile();
        expect ("save: no reason after a success", presets.saveUser ("__why__", &why) && why == SaveError::None);
        folder.getChildFile ("__why__.xml").deleteFile();
    }

    say ("the program a host lists:");
    {
        auto owner = make();
        expect ("program: it has a name (\"" + owner->getProgramName (0) + "\")", owner->getNumPrograms() == 1 && owner->getProgramName (0) == "Default");
    }
    return fails;
}
