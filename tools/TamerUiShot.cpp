// Renders the real editor (same sources as the plug-in) to PNG after feeding audio,
// so the GUI can be checked without a DAW.
// usage: TamerUiShot in.wav out_prefix [seconds]
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <iostream>

#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"

using namespace juce;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

static void saveImage (const Image& img, const File& f)
{
    f.deleteFile();
    FileOutputStream os (f);
    PNGImageFormat png;
    png.writeImageToStream (img, os);
    say ("wrote " + f.getFullPathName() + " (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")");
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

int main (int argc, char* argv[])
{
    ScopedJuceInitialiser_GUI init;
    if (argc < 3) { say ("usage: TamerUiShot in.wav out_prefix [seconds]"); return 1; }

    // Everything the test saves (user preset, theme choice) goes to a temp folder, never to the user's real files.
    say ("real theme settings file (not touched): " + tamer::ThemeManager::getSettingsFile().getFullPathName());
    const File testRoot = File::getSpecialLocation (File::tempDirectory)
                              .getChildFile ("TamerUiShot_" + String::toHexString (Random::getSystemRandom().nextInt64()));
    tamer::PresetManager::setUserDirectoryForTesting (testRoot.getChildFile ("Presets"));
    tamer::ThemeManager::setSettingsFileForTesting (testRoot.getChildFile ("Tamer.settings"));
    say ("test data folder: " + testRoot.getFullPathName());
    const File inFile { String (argv[1]) };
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

    std::unique_ptr<AudioProcessorEditor> ed (proc->createEditor());
    ed->setSize (1120, 680);

    auto runAudio = [&] (int from, int to)
    {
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
    for (auto* c : ed->getChildren())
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
        w.deltaY = 0.1f;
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
        for (auto* c : ed->getChildren())
            if (auto* s = dynamic_cast<SpectrumView*> (c))
                return s;
        return nullptr;
    };
    auto findButton = [&] (const String& text) -> TextButton*
    {
        for (auto* c : ed->getChildren())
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
            w.deltaY = 0.1f;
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

    // 13) sidechain: SC switch, Listen only together with SC, status for not connected / silent / active,
    //     presets leave it alone
    {
        using St = SpectrumView::ScStatus;
        auto* scB = findButton ("SC");
        auto* lisB = findButton ("Listen");
        check ("sc: SC and Listen buttons exist", ok (scB != nullptr && lisB != nullptr), 1.0f, 0.0f);
        if (scB != nullptr && lisB != nullptr && sv != nullptr)
        {
            check ("sc: Listen disabled while SC is off", ok (! lisB->isEnabled()), 1.0f, 0.0f);
            check ("sc: status off", ok (sv->getSidechainStatus() == St::Off), 1.0f, 0.0f);
            scB->triggerClick();
            settle();
            check ("sc: SC button switches the parameter on", get ("sc"), 1.0f, 0.0f);
            check ("sc: Listen enabled with SC on", ok (lisB->isEnabled()), 1.0f, 0.0f);
            runAudio (0, len);   // the plain processor here has its sidechain bus switched off
            settle();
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
            check ("sc: status 'no signal' with a silent sidechain", ok (sv->getSidechainStatus() == St::Silent), 1.0f, 0.0f);
            runWithSc (in);
            check ("sc: status 'detecting' with a sidechain signal", ok (sv->getSidechainStatus() == St::Active), 1.0f, 0.0f);
            check ("sc: host feeds 2 sidechain channels", (float) proc->scChannels.load(), 2.0f, 0.0f);
            savePng (*ed, File (prefix + "_sc_active.png"));
            lisB->triggerClick();
            settle();
            runWithSc (in);
            check ("sc: status 'listening'", ok (sv->getSidechainStatus() == St::Listening), 1.0f, 0.0f);
            lisB->triggerClick();
            scB->triggerClick();
            settle();
            check ("sc: SC off again", get ("sc") + get ("sclisten"), 0.0f, 0.0f);
            lay.inputBuses.getReference (1) = AudioChannelSet::disabled();
            proc->setBusesLayout (lay);
            proc->prepareToPlay (sr, block);
            settle();
        }
    }

    // 15) a DAW that hands over audio in bursts (large buffer, e.g. 4 x 512 samples at once, then ~46 ms of
    //     nothing): a steady tone must give a steady meter and spectrum, not a display that sags between bursts
    {
        MeterView* mv = nullptr;
        for (auto* c : ed->getChildren())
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
            const int burstMs = (int) (4.0 * block * 1000.0 / sr);
            int pos = 0, burst = 0;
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
                    MessageManager::getInstance()->runDispatchLoopUntil (burstMs / 6);
                    if (burst >= 30)
                    {
                        meterSeen.push_back (mv->testLevel (0));
                        specSeen.push_back (sv2->testSpecAt (1000.0f));
                    }
                }
                ++burst;
            }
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
            for (auto* c : editor.getChildren())
                if (dynamic_cast<GearButton*> (c) != nullptr)
                    gear = c;
            if (gear == nullptr || ! gear->isVisible() || gear->getRight() > editor.getWidth() || gear->getBottom() > 40)
                return 0.0f;
            for (auto* c : editor.getChildren())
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
                s << (item.isSectionHeader ? "#" : "") << item.text << (item.isTicked ? "*" : "") << "|";
            }
            return s;
        };
        auto check1 = [&] (const String& what, bool ok) { check (what, ok ? 1.0f : 0.0f, 1.0f, 0.0f); };

        // states where a light theme can hide text: a knob value box being typed into, the preset-name dialog
        auto snapshotEditing = [&] (const String& tag)
        {
            Label* valueBox = nullptr;
            for (auto* c : ed->getChildren())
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

            for (auto* c : ed->getChildren())
                if (auto* b = dynamic_cast<TextButton*> (c); b != nullptr && b->getButtonText() == "Save")
                    b->triggerClick();
            settle();
            SaveOverlay* overlay = nullptr;
            for (auto* c : ed->getChildren())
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
            for (auto* c : ed->getChildren())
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
        check1 ("theme: menu Theme / Sakura (ticked) / Dark", menuText (*ted) == "#Theme|Sakura*|Dark|");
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
        check1 ("theme: menu ticks Dark", menuText (*ted) == "#Theme|Sakura|Dark*|");
        {
            const auto m = ted->createSettingsMenu();
            saveImage (renderMenu (m, ed->getLookAndFeel(), 1), File (prefix + "_menu_dark.png"));
        }
        savePng (*ed2, File (prefix + "_dark_min.png"));
        ed2.reset();
        proc2.reset();
        snapshotEditing ("_dark");

        // Dark screenshots of the same states as the Sakura ones
        proc->presets.load (0);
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

    say (fails == 0 ? "INTERACTION TESTS: ALL PASS" : "INTERACTION TESTS: " + String (fails) + " FAILED");

    ed.reset();
    proc.reset();
    testRoot.deleteRecursively();
    say ("test data folder removed: " + String (testRoot.exists() ? "NO" : "yes"));
    return fails == 0 ? 0 : 4;
}
