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

static void savePng (Component& c, const File& f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    f.deleteFile();
    FileOutputStream os (f);
    PNGImageFormat png;
    png.writeImageToStream (img, os);
    say ("wrote " + f.getFullPathName() + " (" + String (img.getWidth()) + "x" + String (img.getHeight()) + ")");
}

int main (int argc, char* argv[])
{
    ScopedJuceInitialiser_GUI init;
    if (argc < 3) { say ("usage: TamerUiShot in.wav out_prefix [seconds]"); return 1; }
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

    say (fails == 0 ? "INTERACTION TESTS: ALL PASS" : "INTERACTION TESTS: " + String (fails) + " FAILED");

    ed.reset();
    proc.reset();
    return fails == 0 ? 0 : 4;
}
