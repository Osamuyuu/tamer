// Checks of the two views (Simple | Full): that both can be read, that the switch changes nothing but the view, and that
// Simple does not keep quiet about what only Full shows. Included by TamerUiShot.cpp.
//
// TAMER_OLD_WINDOW: compile it against the sources of 1.4.1 or older, to see that the checks fail for that window.
#pragma once

#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <vector>

#include "../Source/Params.h"
#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"
#include "TextAudit.h"

namespace viewtests
{
using namespace juce;

inline String utf8 (const char* s) { return String::fromUTF8 (s); }

struct Report
{
    int fails = 0;
    void line (const String& s) const { std::cout << s.toStdString() << std::endl; }
    void expect (const String& what, bool ok)
    {
        fails += ok ? 0 : 1;
        line ((ok ? "  PASS " : "  FAIL ") + what);
    }
};

//======================================================================================================================
// finding things in the window

template <typename T>
void collect (Component& c, std::vector<T*>& out)
{
    for (auto* child : c.getChildren())
    {
        if (auto* t = dynamic_cast<T*> (child))
            out.push_back (t);
        collect (*child, out);
    }
}

template <typename T>
std::vector<T*> all (Component& c)
{
    std::vector<T*> found;
    collect (c, found);
    return found;
}

inline bool isShown (const Component& c, const Component& window)
{
    for (auto* x = &c; x != nullptr && x != &window; x = x->getParentComponent())
        if (! x->isVisible())
            return false;
    return true;
}

/** The button one sees whose text begins like this. */
inline TextButton* buttonNamed (Component& window, const String& start)
{
    for (auto* b : all<TextButton> (window))
        if (isShown (*b, window) && b->getButtonText().startsWith (start))
            return b;
    return nullptr;
}

inline int lettersIn (const String& s) { return s.removeCharacters (" \n\r\t").length(); }

//======================================================================================================================
// 1. Reading: sizes, contrast, nothing over, under or outside of something

enum class Kind { Name, Value, Caption, Hint, Other };

/** Sizes in px (em) at 100 %. */
struct Marks { float name, value, caption, hint, other; bool bold; };
inline Marks marksFor (bool simple) { return simple ? Marks { 18, 20, 15, 15, 14, true } : Marks { 14, 14, 15, 15, 13, false }; }

/** The worst that was found, for the log. */
struct Lowest
{
    float px = 1000.0f, contrast = 1000.0f, contrastOff = 1000.0f;
    String pxText, contrastText, offText;
    std::map<Kind, float> kinds;
    int looks = 0, texts = 0;
};

inline Kind kindOf (const DrawnText& t, const WindowLook& look)
{
    if (auto* l = dynamic_cast<Label*> (t.where))
    {
        if (auto* knob = dynamic_cast<Knob*> (l->getParentComponent()))
        {
            int i = 0;
            for (auto* c : knob->getChildren())
                if (dynamic_cast<Label*> (c) != nullptr)
                {
                    if (c == l)
                        return i == 0 ? Kind::Value : i == 1 ? Kind::Name : Kind::Caption;
                    ++i;
                }
        }
        if (l->getText().containsChar ('\n'))
            return Kind::Caption;   // Auto Gain's
        if (l->getText().endsWith (" dB"))
            return Kind::Value;     // Auto Gain's
        if (t.ink.getX() < 24.0f * look.scale && t.ink.getY() > (float) look.behind.getHeight() - 32.0f * look.scale)
            return Kind::Hint;
    }
    if (auto* b = dynamic_cast<TextButton*> (t.where); b != nullptr && b->getButtonText() == "Auto Gain")
        return Kind::Name;
    return Kind::Other;
}

/** Texts that are painted, not shown by a label or button: nothing may be missing at their end. */
inline bool isWhole (const String& t)
{
    if (t.containsChar ('?'))
        return true;   // a glyph that could not be read back
    static const StringArray known { "0", "20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k", "-20", "-40", "-60", "-80", "-100", "-120",
                                     "200 %", "100 %", "0 %", "+100", "-100", "GR", "IN", "OUT", "-inf", "TAMER", utf8 (u8"깎는 양"), utf8 (u8"지금 최대"),
                                     utf8 (u8"지금은 깎는 소리 없음"), utf8 (u8"Bypass 켜짐 — 원음이 그대로 나갑니다"),
                                     utf8 (u8"사이드체인 신호로 감지 중"), utf8 (u8"사이드체인 감지 중"), utf8 (u8"사이드체인 입력 듣는 중 (Listen)"),
                                     utf8 (u8"사이드체인 듣는 중"), utf8 (u8"사이드체인 입력이 연결되지 않음 (DAW에서 사이드체인 연결)"),
                                     utf8 (u8"사이드체인 입력이 연결되지 않음"), utf8 (u8"사이드체인 연결 안 됨"),
                                     utf8 (u8"사이드체인 신호 없음 (연결 안 됨 또는 무음)"), utf8 (u8"사이드체인 신호 없음") };
    if (known.contains (t) || t.matchesWildcard ("Max -*.? dB @ *Hz", false) || t.matchesWildcard ("Threshold -*.? dB", false)
        || t.matchesWildcard (utf8 (u8"· *Hz"), false) || t.matchesWildcard ("-* dB", false) || t.matchesWildcard ("*oct", false)
        || t.matchesWildcard ("*Hz   -*.? dB*", false))
        return true;
    return t.containsOnly ("+-0123456789.") && t.fromLastOccurrenceOf (".", false, false).length() == 1;   // a meter's number
}

/** Everything about this look at the window that does not meet the marks. */
inline StringArray shortcomings (Component& window, const WindowLook& look, bool simple, Lowest& lowest, bool withColours = true)
{
    const auto marks = marksFor (simple);
    StringArray bad;
    std::map<Component*, int> lettersOn;
    ++lowest.looks;
    for (auto& t : look.texts)
    {
        ++lowest.texts;
        lettersOn[t.where] += t.letters;
        const auto quoted = "\"" + t.text + "\"";
        const auto kind = kindOf (t, look);
        const float need = kind == Kind::Name ? marks.name : kind == Kind::Value ? marks.value : kind == Kind::Caption ? marks.caption
                         : kind == Kind::Hint ? marks.hint : marks.other;
        if (t.px < lowest.px)
        {
            lowest.px = t.px;
            lowest.pxText = quoted;
        }
        auto& smallest = lowest.kinds.try_emplace (kind, 1000.0f).first->second;
        smallest = jmin (smallest, t.px);
        if (t.px < need - 0.05f)
            bad.add (quoted + " has " + String (t.px, 1) + " px, needs " + String (need, 0));
        if (marks.bold && (kind == Kind::Name || kind == Kind::Value) && ! t.bold)
            bad.add (quoted + " is not bold");
        if (t.squeezed)
            bad.add (quoted + " is squeezed");
        if (t.cut || ! look.behind.getBounds().toFloat().contains (t.ink))
            bad.add (quoted + " is cut off at an edge");
        if (t.text.contains (utf8 (u8"…")) || t.text.endsWith ("..."))
            bad.add (quoted + " is shortened");
        if (dynamic_cast<Label*> (t.where) == nullptr && dynamic_cast<Button*> (t.where) == nullptr && ! isWhole (t.text))
            bad.add (quoted + " is not a whole text");

        if (withColours)
        {
            bool off = false;
            for (auto* c = t.where; c != nullptr; c = c->getParentComponent())
                off = off || ! c->isEnabled();
            auto& low = off ? lowest.contrastOff : lowest.contrast;
            if (t.contrast < low)
            {
                low = t.contrast;
                (off ? lowest.offText : lowest.contrastText) = quoted;
            }
            if (t.contrast < (off ? 3.0f : 4.5f))
                bad.add (quoted + " has a contrast of " + String (t.contrast, 2) + (off ? " (switched off)" : ""));
        }
    }

    for (size_t a = 0; a < look.texts.size(); ++a)
        for (size_t b = a + 1; b < look.texts.size(); ++b)
        {
            const auto both = look.texts[a].ink.getIntersection (look.texts[b].ink);
            if (both.getWidth() > 0.5f && both.getHeight() > 0.5f)
                bad.add ("\"" + look.texts[a].text + "\" and \"" + look.texts[b].text + "\" are drawn over each other");
        }

    for (auto* l : all<Label> (window))
        if (isShown (*l, window) && ! l->isBeingEdited() && lettersIn (l->getText()) != lettersOn[l])
            bad.add ("label \"" + l->getText() + "\": " + String (lettersOn[l]) + " of its letters are drawn");
    for (auto* b : all<TextButton> (window))
        if (isShown (*b, window) && lettersIn (b->getButtonText()) != lettersOn[b])
            bad.add ("button \"" + b->getButtonText() + "\": " + String (lettersOn[b]) + " of its letters are drawn");

    for (auto* view : all<SpectrumView> (window))
        if (auto* editor = dynamic_cast<AudioProcessorEditor*> (&window))
            if (auto* proc = dynamic_cast<TamerAudioProcessor*> (editor->getAudioProcessor()))
                for (int i = 0; i < tamer::kNumNodes; ++i)
                    if (proc->apvts.getRawParameterValue (tamer::pid::node (i, "on"))->load() > 0.5f)
                    {
                        const auto centre = window.getLocalPoint (view, view->testNodePos (i));
                        for (auto& t : look.texts)
                            if (t.ink.getConstrainedPoint (centre).getDistanceFrom (centre) < 8.0f * look.scale)
                                bad.add ("\"" + t.text + "\" lies under node " + String (i + 1));
                    }
    bad.removeDuplicates (false);
    return bad;
}

struct Rig
{
    TamerAudioProcessor& proc;
    const AudioBuffer<float>& audio;
    int block;
    int position = 0;

    void set (const String& id, float v) const
    {
        auto* p = proc.apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (v));
    }
    float get (const String& id) const { return proc.apvts.getRawParameterValue (id)->load(); }
    void toDefault (const String& id) const { auto* p = proc.apvts.getParameter (id); p->setValueNotifyingHost (p->getDefaultValue()); }

    /** Some audio through the plug-in, from where it was left; nothing on the message thread happens meanwhile. */
    void play (double seconds)
    {
        AudioBuffer<float> buf (audio.getNumChannels(), block);
        MidiBuffer midi;
        for (int left = roundToInt (seconds * proc.getSampleRate()); left > 0; left -= block)
        {
            if (position + block > audio.getNumSamples())
                position = 0;
            for (int c = 0; c < buf.getNumChannels(); ++c)
                buf.copyFrom (c, 0, audio, c, position, block);
            position += block;
            proc.processBlock (buf, midi);
        }
    }
};

inline void setWindowSize (Component& window, float scale, int w, int h) { window.setSize (roundToInt ((float) w * scale), roundToInt ((float) h * scale)); }

inline void pump (int ms) { MessageManager::getInstance()->runDispatchLoopUntil (ms); }

inline String describe (const Lowest& l)
{
    String s;
    s << "smallest text " << String (l.px, 1) << " px " << l.pxText << ", lowest contrast " << String (l.contrast, 2) << " " << l.contrastText;
    if (l.contrastOff < 1000.0f)
        s << ", switched off " << String (l.contrastOff, 2) << " " << l.offText;
    const std::pair<Kind, const char*> names[] = { { Kind::Name, "names" }, { Kind::Value, "values" }, { Kind::Caption, "captions" }, { Kind::Hint, "hint bar" }, { Kind::Other, "the rest" } };
    s << "; from";
    for (auto& [kind, name] : names)
        if (const auto it = l.kinds.find (kind); it != l.kinds.end())
            s << " " << name << " " << String (it->second, 1);
    return s + " px (" + String (l.texts) + " texts in " + String (l.looks) + " pictures)";
}

inline void listUpTo (Report& r, const StringArray& bad, int most)
{
    for (int i = 0; i < jmin (most, bad.size()); ++i)
        r.line ("       " + bad[i]);
    if (bad.size() > most)
        r.line ("       ... and " + String (bad.size() - most) + " more");
}

/** Curves, handles, arcs and bars against what is beside them, at 200 %. */
inline void shapes (Report& r, Rig& rig, Component& window, const WindowLook& look, const String& tag, bool simple)
{
    const auto& p = tamer::pal();
    const float s = look.scale;
    auto median = [] (std::vector<float> v) { std::sort (v.begin(), v.end()); return v.empty() ? 0.0f : v[v.size() / 2]; };
    auto views = all<SpectrumView> (window);
    auto meters = all<MeterView> (window);
    if (views.empty() || meters.empty())
        return r.expect (tag + ": graph and meters found", false);
    auto& view = *views.front();
    const auto plot = view.testPlot();
    auto at = [&] (const Component& c, Point<float> local) { return window.getLocalPoint (&c, local); };

    struct Line { const char* name; Colour colour; float y; };
    std::vector<Line> lines { { "Amount curve", p.curve, view.testYForW (1.0f) },
                              { "threshold line", p.thresh, view.testYForDb (rig.get (tamer::pid::thresh)) },
                              { "curve of the cut", p.reduction, plot.getY() + plot.getHeight() * 0.1f } };
    for (auto& l : lines)
    {
        std::vector<float> thick, contrast;
        for (int k = 0; k < 41; ++k)
        {
            const float f = l.colour == p.curve ? 2600.0f * std::pow (12000.0f / 2600.0f, (float) k / 40.0f) : 25.0f * std::pow (600.0f, (float) k / 40.0f);
            const auto c = at (view, { view.testXForFreq (f), l.y });
            const float reach = (l.colour == p.reduction ? plot.getHeight() * 0.09f : 5.0f) * s;
            const auto found = lineAt (look, l.colour, roundToInt (c.x), roundToInt (c.y - reach), roundToInt (c.y + reach));
            thick.push_back (found.thickness);
            contrast.push_back (found.contrast);
        }
        const float t = median (thick), c = median (contrast);
        r.expect (tag + ": " + l.name + " " + String (t, 1) + " px thick (2), contrast " + String (c, 2) + " (3)", t > 1.75f && c >= 3.0f);
    }

    auto pixel = [&] (Point<float> q) { return look.behind.getPixelAt (roundToInt (q.x), roundToInt (q.y)); };
    {
        float worst = 1000.0f;
        for (int i = 0; i < tamer::kNumNodes; ++i)
            if (rig.get (tamer::pid::node (i, "on")) > 0.5f)
            {
                const auto c = at (view, view.testNodePos (i));
                std::vector<float> around;
                for (int k = 0; k < 16; ++k)
                    around.push_back (contrastOf (pixel (c), pixel (c.getPointOnCircumference (13.0f * s, MathConstants<float>::twoPi * ((float) k + 0.5f) / 16.0f))));
                worst = jmin (worst, median (around));
            }
        r.expect (tag + ": nodes, lowest contrast " + String (worst, 2) + " (3)", worst >= 3.0f && worst < 1000.0f);
    }
    {
        // the bars: their lower end against the empty part above them, in the column of the first bar
        auto& m = *meters.front();
        const auto bottom = at (m, { 8.0f, (float) m.getHeight() - 30.0f });
        const auto top = at (m, { 8.0f, plot.getY() + (float) view.getY() - (float) m.getY() + 4.0f });
        const float c = contrastOf (pixel (bottom), pixel (top));
        r.expect (tag + ": meter bar against its well " + String (c, 2) + " (3)", c >= 3.0f);
    }
    {
        // Sensitivity at 50 %: pointer straight up; its arc is full on the left side and empty on the right
        auto knobs = all<Knob> (window);
        auto* slider = knobs.size() > 1 ? all<Slider> (*knobs[1]).front() : nullptr;
        if (slider == nullptr)
            return r.expect (tag + ": Sensitivity knob found", false);
        const auto mid = slider->getLocalBounds().toFloat().getCentre();
        const float radius = (float) jmin (slider->getWidth(), slider->getHeight()) * 0.5f;
        auto nearest = [&] (Colour wanted, Point<float> dir)   // the pixel most like this colour on the way out
        {
            Colour best;
            int d = 10000;
            for (float q = 0.2f * radius; q <= radius + 1.0f; q += 0.5f)
            {
                const auto px = pixel (at (*slider, mid + dir * q));
                const int e = std::abs (px.getRed() - wanted.getRed()) + std::abs (px.getGreen() - wanted.getGreen()) + std::abs (px.getBlue() - wanted.getBlue());
                if (e < d)
                {
                    d = e;
                    best = px;
                }
            }
            return best;
        };
        const auto outside = pixel (at (*slider, mid + Point<float> (-1.0f, 0.0f) * (radius + 4.0f)));
        const auto arc = nearest (p.accent, { -1.0f, 0.0f });
        const auto track = nearest (p.knobTrack, { 1.0f, 0.0f });
        const auto pointer = nearest (p.knobPointer, { 0.0f, -1.0f });
        const auto face = pixel (at (*slider, mid + Point<float> (0.35f, -0.35f) * radius));
        r.expect (tag + ": knob arc against the window " + String (contrastOf (arc, outside), 2) + " and the empty part " + String (contrastOf (arc, track), 2)
                      + ", pointer against the knob " + String (contrastOf (pointer, face), 2) + " (3)",
                  contrastOf (arc, outside) >= 3.0f && contrastOf (arc, track) >= 3.0f && contrastOf (pointer, face) >= 3.0f);
    }
    ignoreUnused (simple);
}

//======================================================================================================================
#ifndef TAMER_OLD_WINDOW

using tamer::ThemeId;
using tamer::ThemeManager;
using tamer::ViewId;

/** What a host is told about the plug-in. */
struct HostSide : AudioProcessorListener
{
    int begins = 0, ends = 0, changes = 0, stateChanged = 0;
    void audioProcessorParameterChanged (AudioProcessor*, int, float) override { ++changes; }
    void audioProcessorChanged (AudioProcessor*, const ChangeDetails& d) override { stateChanged += d.nonParameterStateChanged ? 1 : 0; }
    void audioProcessorParameterChangeGestureBegin (AudioProcessor*, int) override { ++begins; }
    void audioProcessorParameterChangeGestureEnd (AudioProcessor*, int) override { ++ends; }
};

struct Window
{
    explicit Window (TamerAudioProcessor& p, int w = 1120, int h = 680) : editor (p.createEditor())
    {
        tamed = dynamic_cast<TamerAudioProcessorEditor*> (editor.get());
        editor->setVisible (true);   // (only the flag: it is on no desktop)
        editor->setSize (w, h);
        spectrum = all<SpectrumView> (*editor).front();
        knobs = all<Knob> (*editor);
        for (auto* b : all<TextButton> (*editor))
        {
            if (b->getButtonText() == "Simple")            simple = b;
            if (b->getButtonText().startsWith ("Full"))    full = b;
        }
    }

    std::unique_ptr<AudioProcessorEditor> editor;
    TamerAudioProcessorEditor* tamed = nullptr;
    SpectrumView* spectrum = nullptr;
    std::vector<Knob*> knobs;
    TextButton* simple = nullptr;
    TextButton* full = nullptr;

    Slider& slider (int i) const { return *all<Slider> (*knobs[(size_t) i]).front(); }
    Label& box (int i) const { return *all<Label> (*knobs[(size_t) i]).front(); }
    void tick() const { tamed->testTick(); }
    String hintOver (Component* c) const
    {
        tamed->testHintFor (c);
        tick();
        const auto text = hintLabel().getText();
        tamed->testHintFor (nullptr);
        return text;
    }
    Label& hintLabel() const   // the widest label in the last row
    {
        Label* found = nullptr;
        for (auto* l : all<Label> (*editor))
            if (l->getParentComponent() == &tamed->getContent() && l->getBottom() > tamed->getContent().getHeight() - 4 && l->getX() < 24)
                found = l;
        jassert (found != nullptr);
        return *found;
    }
};

/** Each event has a time of its own: two notches of a wheel with the same time are one. */
inline Time nextTime()
{
    static int64 n = 0;
    return Time::getCurrentTime() + RelativeTime::milliseconds (++n);
}

inline MouseEvent mouseAt (Component& c, Point<float> pos, Point<float> down, int clicks = 1, bool dragged = false, ModifierKeys mods = {})
{
    const auto now = nextTime();
    return { Desktop::getInstance().getMainMouseSource(), pos, mods, MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
             MouseInputSource::defaultRotation, MouseInputSource::defaultTiltX, MouseInputSource::defaultTiltY, &c, &c, now, down, now, clicks, dragged };
}

inline void click (Button& b)
{
    b.triggerClick();
    pump (20);
}

inline void typeInto (Label& box, const String& text, bool withReturn)
{
    box.showEditor();
    if (auto* te = box.getCurrentTextEditor())
    {
        te->setText (text, false);
        if (withReturn)
            te->keyPressed (KeyPress (KeyPress::returnKey));
    }
    pump (20);
}

//----------------------------------------------------------------------------------------------------------------------
/** The measuring itself: a small window full of faults, every one of which has to be found. */
inline void theMeasuring (Report& r)
{
    r.line ("the measuring:");
    struct Faulty : Component
    {
        Faulty()
        {
            setLookAndFeel (&look);
            narrow.setText ("Sensitivity", dontSendNotification);
            narrow.setFont (tamer::pxFont (16.0f));
            narrow.setBounds (10, 200, 40, 24);
            addAndMakeVisible (narrow);
            setSize (400, 240);
            setVisible (true);
        }
        ~Faulty() override { setLookAndFeel (nullptr); }
        void paint (Graphics& g) override
        {
            g.fillAll (Colours::white);
            auto text = [&g] (const String& t, float px, int x, int y, Colour c = Colours::black, float narrower = 1.0f)
            {
                g.setFont (tamer::pxFont (px).withHorizontalScale (narrower));
                g.setColour (c);
                g.drawText (t, x, y, 300, 30, Justification::topLeft, false);
            };
            text ("small", 10.0f, 10, 10);
            text ("pale", 16.0f, 10, 40, Colour (0xff959595));       // 2.97 : 1 on white
            text ("half", 16.0f, 10, 70, Colours::black.withAlpha (0.5f));   // the same as 7f7f7f: 4.0 : 1
            text ("below", 16.0f, 10, 100);
            text ("above", 16.0f, 20, 104);
            text ("squeezed", 16.0f, 200, 10, Colours::black, 0.8f);
            text ("over the edge", 16.0f, 340, 40);
            g.setColour (Colour (0xff202020));
            g.fillRect (200.0f, 150.0f, 150.0f, 2.0f);
            g.fillRect (200, 60, 100, 30);
            text ("on black", 16.0f, 204, 64);
        }
        tamer::TamerLookAndFeel look;
        Label narrow;
    } faulty;

    for (const float scale : { 1.0f, 2.0f })
    {
        struct Outer : Component {} window;
        window.setVisible (true);
        window.addAndMakeVisible (faulty);
        faulty.setTransform (AffineTransform::scale (scale));
        window.setSize (roundToInt (400.0f * scale), roundToInt (240.0f * scale));
        const auto look = lookAt (window, scale);
        Lowest lowest;
        const auto bad = shortcomings (window, look, false, lowest).joinIntoString ("\n") + "\n";
        auto of = [&] (const String& text) { for (auto& t : look.texts) if (t.text == text) return t; return DrawnText(); };
        const String at = " at " + String (roundToInt (100.0f * scale)) + " %";
        r.expect ("measuring: size of the letters (" + String (of ("small").px, 2) + " px, 10 is right)" + at, std::abs (of ("small").px - 10.0f) < 0.05f && bad.contains ("\"small\" has 10.0 px, needs 13"));
        r.expect ("measuring: contrast (" + String (of ("pale").contrast, 2) + ", 2.97 is right; half transparent " + String (of ("half").contrast, 2) + ", 4.0 is right; "
                      + String (of ("on black").contrast, 2) + " on nearly black)" + at,
                  std::abs (of ("pale").contrast - 2.97f) < 0.05f && std::abs (of ("half").contrast - 4.0f) < 0.1f && of ("on black").contrast < 1.5f);
        r.expect ("measuring: two texts over each other are found" + at, bad.contains ("\"below\" and \"above\" are drawn over each other"));
        r.expect ("measuring: a squeezed text is found" + at, bad.contains ("\"squeezed\" is squeezed"));
        r.expect ("measuring: a text over the edge is found" + at, bad.contains (" is cut off at an edge"));
        r.expect ("measuring: a label that is too narrow is found" + at, bad.contains ("label \"Sensitivity\": "));
        r.expect ("measuring: nothing else is complained about (" + String (StringArray::fromLines (bad.trim()).size()) + " faults)" + at,
                  ! bad.contains ("\"squeezed\" and") && ! bad.contains ("\"pale\" and"));
        const auto l = lineAt (look, Colour (0xff202020), roundToInt (270.0f * scale), roundToInt (145.0f * scale), roundToInt (158.0f * scale));
        r.expect ("measuring: a line of 2 px (" + String (l.thickness, 2) + " px, contrast " + String (l.contrast, 1) + ", 16.3 is right)" + at,
                  std::abs (l.thickness - 2.0f) < 0.1f && std::abs (l.contrast - 16.3f) < 0.3f);
        window.removeChildComponent (&faulty);
    }
}

//----------------------------------------------------------------------------------------------------------------------
inline void theSwitch (Report& r, Rig& rig)
{
    r.line ("the switch Simple | Full:");
    const auto file = ThemeManager::getSettingsFile();
    file.deleteFile();
    r.expect ("switch: nothing saved = Simple", ThemeManager::loadSavedView() == ViewId::Simple);
    {
        Window w (rig.proc);
        r.expect ("switch: the first window opens in Simple", w.tamed->getView() == ViewId::Simple);
        r.expect ("switch: two buttons in the header, Simple is lit",
                  w.simple != nullptr && w.full != nullptr && w.simple->getToggleState() && ! w.full->getToggleState());
        if (w.simple == nullptr || w.full == nullptr)
            return;
        r.expect ("switch: opening a window saves nothing", ! file.existsAsFile());

        const auto placeOfSimple = w.simple->getBounds(), placeOfFull = w.full->getBounds();
        const auto size = w.editor->getBounds();
        MemoryBlock before, after;
        rig.set (tamer::pid::depth, 7.0f);
        rig.proc.undoManager.beginNewTransaction();
        rig.proc.getStateInformation (before);
        const auto undoText = rig.proc.undoManager.getUndoDescriptions().size();
        HostSide host;
        rig.proc.addListener (&host);
        click (*w.full);
        w.tick();
        r.expect ("switch: a click on Full shows Full, Full is lit", w.tamed->getView() == ViewId::Full && w.full->getToggleState() && ! w.simple->getToggleState());
        r.expect ("switch: same place in both views", w.simple->getBounds() == placeOfSimple && w.full->getBounds() == placeOfFull);
        r.expect ("switch: Full is saved", ThemeManager::loadSavedView() == ViewId::Full);
        click (*w.simple);
        w.tick();
        r.expect ("switch: ... and back to Simple", w.tamed->getView() == ViewId::Simple && ThemeManager::loadSavedView() == ViewId::Simple);
        rig.proc.getStateInformation (after);
        rig.proc.removeListener (&host);
        r.expect ("switch: the host is told nothing (" + String (host.changes) + " changes, " + String (host.begins + host.ends) + " gestures, "
                      + String (host.stateChanged) + " times \"session changed\")", host.changes + host.begins + host.ends + host.stateChanged == 0);
        r.expect ("switch: what a session saves stays the same", before == after);
        r.expect ("switch: no undo step", rig.proc.undoManager.getUndoDescriptions().size() == undoText);
        r.expect ("switch: the window keeps its size", w.editor->getBounds() == size);
        rig.proc.presets.load (0);

        // the graph shows the Amount curve in Simple; what Full edits stays as it was
        click (*w.full);
        w.spectrum->testCurveButton (SpectrumView::Curve::Sens).triggerClick();
        pump (20);
        click (*w.simple);
        r.expect ("switch: Simple shows the Amount curve", w.spectrum->getCurve() == SpectrumView::Curve::Amount);
        r.expect ("switch: ... and Full's Sensitivity tab stays saved", rig.proc.uiCurveMode == 1);
        click (*w.full);
        r.expect ("switch: ... and is back in Full", w.spectrum->getCurve() == SpectrumView::Curve::Sens);
        w.spectrum->testCurveButton (SpectrumView::Curve::Amount).triggerClick();
        pump (20);
    }
    {
        Window w (rig.proc);
        r.expect ("switch: a window opened later is in the view that was left (Full)", w.tamed->getView() == ViewId::Full);
        auto other = std::make_unique<TamerAudioProcessor>();
        other->setPlayConfigDetails (2, 2, rig.proc.getSampleRate(), rig.block);
        other->prepareToPlay (rig.proc.getSampleRate(), rig.block);
        Window second (*other);
        click (*second.simple);
        r.expect ("switch: the window of another instance follows at once", w.tamed->getView() == ViewId::Simple && second.tamed->getView() == ViewId::Simple);
        click (*w.full);
        r.expect ("switch: ... in both directions", w.tamed->getView() == ViewId::Full && second.tamed->getView() == ViewId::Full);
    }
    {
        SharedResourcePointer<ThemeManager> look;
        look->setTheme (ThemeId::Dark);
        look->setScale (1.25f);
        look->setView (ViewId::Simple);
        look->setView (ViewId::Full);
        r.expect ("switch: theme and scale stay saved beside it", ThemeManager::loadSaved() == ThemeId::Dark && std::abs (ThemeManager::loadSavedScale() - 1.25f) < 0.001f);
        look->setScale (1.0f);
        look->setTheme (ThemeId::Sakura);
        r.expect ("switch: ... and the view beside them", ThemeManager::loadSavedView() == ViewId::Full);

        file.setReadOnly (true);
        {
            Window w (rig.proc);
            click (*w.simple);
            r.expect ("switch: works with a settings file that cannot be written", w.tamed->getView() == ViewId::Simple);
        }
        file.setReadOnly (false);
        look->setView (ViewId::Full);
    }
    file.replaceWithText ("not a settings file");
    r.expect ("switch: damaged settings file = Simple", ThemeManager::loadSavedView() == ViewId::Simple);
    {
        Window w (rig.proc);
        r.expect ("switch: ... a window opened now has the view shown last", w.tamed->getView() == ViewId::Full);
        click (*w.simple);
        r.expect ("switch: ... and the next choice is saved", ThemeManager::loadSavedView() == ViewId::Simple && file.loadFileAsString().contains ("\"Simple\""));
        click (*w.full);
    }
    file.replaceWithText (file.loadFileAsString().replace ("\"Full\"", "\"Medium\""));
    r.expect ("switch: a view this version does not know = Simple", ThemeManager::loadSavedView() == ViewId::Simple);
    file.deleteFile();
}

//----------------------------------------------------------------------------------------------------------------------
inline void theScale (Report& r, Rig& rig)
{
    r.line ("UI scale:");
    const auto file = ThemeManager::getSettingsFile();
    file.deleteFile();
    rig.proc.uiWidth = 1120;
    rig.proc.uiHeight = 680;
    auto size = [] (Component& c) { return String (c.getWidth()) + " x " + String (c.getHeight()); };
    MemoryBlock before, after;
    {
        Window w (rig.proc);
        r.expect ("scale: nothing saved = 100 % (" + size (*w.editor) + ")", size (*w.editor) == "1120 x 680" && std::abs (ThemeManager::loadSavedScale() - 1.0f) < 0.001f);
        rig.proc.getStateInformation (before);
        HostSide host;
        rig.proc.addListener (&host);
        w.tamed->settingsMenuChosen (13);
        r.expect ("scale: 150 % from the menu (" + size (*w.editor) + "), saved", size (*w.editor) == "1680 x 1020" && std::abs (ThemeManager::loadSavedScale() - 1.5f) < 0.001f);
        rig.proc.getStateInformation (after);
        rig.proc.removeListener (&host);
        r.expect ("scale: a session keeps the size at 100 %, the host is told nothing",
                  rig.proc.uiWidth == 1120 && rig.proc.uiHeight == 680 && before == after && host.changes + host.begins + host.stateChanged == 0);

        auto other = std::make_unique<TamerAudioProcessor>();
        other->setPlayConfigDetails (2, 2, rig.proc.getSampleRate(), rig.block);
        other->prepareToPlay (rig.proc.getSampleRate(), rig.block);
        std::unique_ptr<AudioProcessorEditor> second (other->createEditor());
        r.expect ("scale: another window opens with it (" + size (*second) + ")", size (*second) == "1680 x 1020");
        w.tamed->settingsMenuChosen (14);
        r.expect ("scale: ... and follows at once (" + size (*second) + ")", size (*second) == "2240 x 1360" && size (*w.editor) == "2240 x 1360");
        r.expect ("scale: the smallest window grows with it", w.editor->getConstrainer()->getMinimumWidth() == 1800 && w.editor->getConstrainer()->getMinimumHeight() == 1120);

        // the mouse finds what one sees
        int missed = 0;
        for (auto* c : all<Component> (*w.editor))
            if ((dynamic_cast<Slider*> (c) != nullptr || dynamic_cast<Button*> (c) != nullptr) && isShown (*c, *w.editor)
                && w.editor->getComponentAt (w.editor->getLocalPoint (c, c->getLocalBounds().getCentre())) != c)
                ++missed;
        const auto node = w.spectrum->testNodePos (0);
        const auto there = w.editor->getLocalPoint (w.spectrum, node);
        r.expect ("scale: at 200 % every button and knob is where it is drawn, the graph too", missed == 0
                      && w.editor->getComponentAt (there) == w.spectrum && w.spectrum->getLocalPoint (w.editor.get(), there).getDistanceFrom (node) < 0.01f);

        // pulled at its corner at 150 %, then back to 100 %
        w.tamed->settingsMenuChosen (13);
        w.editor->setSize (1500, 900);
        r.expect ("scale: a size pulled at 150 % is kept as 1000 x 600", rig.proc.uiWidth == 1000 && rig.proc.uiHeight == 600);
        for (int i = 0; i < 40; ++i)
            w.tamed->settingsMenuChosen (10 + (i * 3) % 5);
        w.tamed->settingsMenuChosen (11);
        r.expect ("scale: ... and is that after 40 changes (" + size (*w.editor) + ")", size (*w.editor) == "1000 x 600" && rig.proc.uiWidth == 1000 && rig.proc.uiHeight == 600);
        w.tamed->settingsMenuChosen (12);
    }
    {
        Window w (rig.proc, 1250, 750);
        w.editor.reset (rig.proc.createEditor());
        r.expect ("scale: a window opened later has it (" + size (*w.editor) + ")", size (*w.editor) == "1250 x 750");
    }
    auto saved = file.loadFileAsString();
    for (auto* junk : { "3.7", "-1", "abc", "", "nan", "1e9" })
    {
        file.replaceWithText (saved.replace ("\"1.25\"", "\"" + String (junk) + "\""));
        r.expect ("scale: \"" + String (junk) + "\" in the settings file = 100 %", file.loadFileAsString().contains ("\"" + String (junk) + "\"")
                                                                                       && std::abs (ThemeManager::loadSavedScale() - 1.0f) < 0.001f);
    }
    file.deleteFile();
    rig.proc.uiWidth = 1120;
    rig.proc.uiHeight = 680;
}

//----------------------------------------------------------------------------------------------------------------------
inline void switchingInTheMiddle (Report& r, Rig& rig)
{
    r.line ("switching in the middle of something:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Simple);
    HostSide host;
    rig.proc.addListener (&host);
    {
        Window w (rig.proc);
        typeInto (w.box (0), "9", false);
        r.expect ("middle: a number is being typed", w.box (0).isBeingEdited());
        look->setView (ViewId::Full);
        r.expect ("middle: Full shows at once, the box is closed, what was typed counts (Depth " + String (rig.get ("depth"), 1) + ")",
                  w.tamed->getView() == ViewId::Full && ! w.box (0).isBeingEdited() && std::abs (rig.get ("depth") - 9.0f) < 0.01f);
        typeInto (w.box (3), "2", false);
        look->setView (ViewId::Simple);
        r.expect ("middle: ... also in a box that Simple does not show (Attack " + String (rig.get ("attack"), 1) + ")",
                  ! w.box (3).isBeingEdited() && std::abs (rig.get ("attack") - 2.0f) < 0.01f);
        rig.proc.presets.load (0);

        // a knob is being dragged while another window switches
        auto& depth = w.slider (0);
        const auto from = depth.getLocalBounds().getCentre().toFloat();
        host.begins = host.ends = 0;
        depth.mouseDown (mouseAt (depth, from, from));
        depth.mouseDrag (mouseAt (depth, from.translated (0.0f, -20.0f), from, 1, true));
        const float half = rig.get ("depth");
        look->setView (ViewId::Full);
        w.tick();
        r.expect ("middle: a knob in the hand keeps its view", w.tamed->getView() == ViewId::Simple && half > 6.0f);
        depth.mouseDrag (mouseAt (depth, from.translated (0.0f, -40.0f), from, 1, true));
        r.expect ("middle: ... and goes on turning (Depth " + String (half, 1) + " -> " + String (rig.get ("depth"), 1) + ")", rig.get ("depth") > half);
        depth.mouseUp (mouseAt (depth, from.translated (0.0f, -40.0f), from, 1, true));
        w.tick();
        r.expect ("middle: ... until it is let go", w.tamed->getView() == ViewId::Full);
        r.expect ("middle: its gesture is complete", host.begins == 1 && host.ends == 1);
        rig.proc.presets.load (0);

        // the same with a node of the graph
        const auto node = w.spectrum->testNodePos (0);
        w.spectrum->mouseDown (mouseAt (*w.spectrum, node, node));
        w.spectrum->mouseDrag (mouseAt (*w.spectrum, node.translated (30.0f, 0.0f), node, 1, true));
        look->setView (ViewId::Simple);
        w.tick();
        r.expect ("middle: a node in the hand keeps the view too", w.tamed->getView() == ViewId::Full);
        w.spectrum->mouseUp (mouseAt (*w.spectrum, node.translated (30.0f, 0.0f), node, 1, true));
        w.tick();
        r.expect ("middle: ... until it is let go", w.tamed->getView() == ViewId::Simple && rig.proc.getNumOpenGestures() == 0);
        rig.proc.presets.load (0);

        // the settings menu is open
        Component desk;   // stands in for the desktop: nothing opens there
        desk.setSize (1200, 900);
        w.tamed->showSettingsMenu (&desk);
        pump (30);
        const bool open = desk.getNumChildComponents() > 0;
        look->setView (ViewId::Full);
        look->setView (ViewId::Simple);
        pump (30);
        r.expect ("middle: switching while the settings menu is open", open && w.tamed->getView() == ViewId::Simple);
        PopupMenu::dismissAllActiveMenus();
        pump (30);

        for (int i = 0; i < 25; ++i)
        {
            look->setView (i % 2 == 0 ? ViewId::Full : ViewId::Simple);
            if (i % 3 == 0)
                w.tick();
        }
        r.expect ("middle: 25 times quickly to and fro", w.tamed->getView() == ViewId::Full && w.full->getToggleState());
    }
    {
        auto w = std::make_unique<Window> (rig.proc);
        look->setView (ViewId::Simple);
        w.reset();
        r.expect ("middle: window closed right after switching", rig.proc.getNumOpenGestures() == 0);
        w = std::make_unique<Window> (rig.proc);
        auto& mix = w->slider (7);
        const auto from = mix.getLocalBounds().getCentre().toFloat();
        mix.mouseDown (mouseAt (mix, from, from));
        mix.mouseDrag (mouseAt (mix, from.translated (0.0f, 30.0f), from, 1, true));
        look->setView (ViewId::Full);
        w.reset();
        r.expect ("middle: window closed while a switch waits for a drag: no gesture stays open", rig.proc.getNumOpenGestures() == 0);
        w = std::make_unique<Window> (rig.proc);
        r.expect ("middle: ... and the next window has the view", w->tamed->getView() == ViewId::Full);
    }
    rig.proc.removeListener (&host);
    rig.proc.presets.load (0);
    look->setView (ViewId::Simple);
}

//----------------------------------------------------------------------------------------------------------------------
inline void controlsOfSimple (Report& r, Rig& rig)
{
    r.line ("the controls of Simple:");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Simple);
    Window w (rig.proc);
    auto& window = *w.editor;
    auto num = [&] (const String& id) { return String (rig.get (id), 1); };

    StringArray shownKnobs, shownButtons;
    for (auto* k : w.knobs)
        if (isShown (*k, window))
            shownKnobs.add (all<Label> (*k)[1]->getText());
    for (auto* b : all<TextButton> (window))
        if (isShown (*b, window))
            shownButtons.add (b->getButtonText());
    shownButtons.sort (false);
    r.expect ("simple: knobs " + shownKnobs.joinIntoString (", "), shownKnobs.joinIntoString (",") == "Depth,Sensitivity,Mix,Output");
    r.expect ("simple: buttons " + shownButtons.joinIntoString (" "), shownButtons.joinIntoString (",") == "<,>,Auto Gain,Bypass,Delta,Full,Redo,Simple,Undo");

    const struct { int knob; const char* id; const char* typed; float value; } controls[] = {
        { 0, "depth", "8.5", 8.5f }, { 1, "sens", "62", 62.0f }, { 7, "mix", "40", 40.0f }, { 8, "output", "-3", -3.0f } };
    for (auto& c : controls)
    {
        const String id (c.id);
        auto* p = rig.proc.apvts.getParameter (id);
        const float def = p->convertFrom0to1 (p->getDefaultValue());
        auto& s = w.slider (c.knob);
        const auto from = s.getLocalBounds().getCentre().toFloat();
        rig.toDefault (id);
        s.mouseDown (mouseAt (s, from, from));
        s.mouseDrag (mouseAt (s, from.translated (0.0f, 40.0f), from, 1, true));
        s.mouseUp (mouseAt (s, from.translated (0.0f, 40.0f), from, 1, true));
        const float dragged = rig.get (id);
        MouseWheelDetails wheel {};
        wheel.deltaY = 0.25f;
        s.mouseWheelMove (mouseAt (s, from, from, 0), wheel);
        const float wheeled = rig.get (id);
        s.mouseDoubleClick (mouseAt (s, from, from, 2));
        const float back = rig.get (id);
        typeInto (w.box (c.knob), c.typed, true);
        const float typed = rig.get (id);
        r.expect ("simple: " + id + " by drag (" + String (dragged, 1) + "), wheel (" + String (wheeled, 1) + "), double-click (" + String (back, 1) + "), typing ("
                      + String (typed, 1) + ")", dragged < def && wheeled > dragged && std::abs (back - def) < 0.001f && std::abs (typed - c.value) < 0.01f);
        rig.set (id, def + 0.3f * (dragged - def));   // as host automation does it
        r.expect ("simple: ... and follows automation (" + w.box (c.knob).getText() + ")",
                  w.box (c.knob).getText() == p->getCurrentValueAsText() && std::abs ((float) s.getValue() - rig.get (id)) < 0.01f);
        rig.toDefault (id);
    }

    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        look->setView (view);
        auto& box = w.box (0);
        auto letters = [&]
        {
            Rectangle<float> area;
            for (auto& t : lookAt (window, 1.0f).texts)
                if (t.where == &box || box.isParentOf (t.where))
                    area = area.isEmpty() ? t.ink : area.getUnion (t.ink);
            return area;
        };
        const auto before = letters();
        box.showEditor();
        const auto typing = letters();
        box.hideEditor (true);
        const auto moved = typing.getCentre() - before.getCentre();
        r.expect (String (view == ViewId::Simple ? "simple" : "full") + ": a number being typed stands where it stood (moved by " + String (moved.x, 1) + ", " + String (moved.y, 1) + " px)",
                  ! before.isEmpty() && std::abs (moved.x) <= 1.0f && std::abs (moved.y) <= 1.0f && std::abs (typing.getWidth() - before.getWidth()) < 1.0f);
    }
    look->setView (ViewId::Simple);

    for (auto [text, id] : { std::pair<const char*, const char*> { "Auto Gain", "autogain" }, { "Delta", "delta" }, { "Bypass", "bypass" } })
    {
        auto* b = buttonNamed (window, text);
        if (b == nullptr)
        {
            r.expect ("simple: button " + String (text), false);
            continue;
        }
        click (*b);
        const bool on = rig.get (id) > 0.5f && b->getToggleState();
        click (*b);
        const bool off = rig.get (id) < 0.5f && ! b->getToggleState();
        rig.set (id, 1.0f);
        const bool follows = b->getToggleState();
        rig.set (id, 0.0f);
        r.expect ("simple: " + String (text) + " on, off, follows automation", on && off && follows && ! b->getToggleState());
    }

    // presets, Undo, Redo
    click (*buttonNamed (window, ">"));
    w.tick();
    r.expect ("simple: > loads the next preset (" + rig.proc.presets.getCurrentName() + ")", rig.proc.presets.getCurrentIndex() == 1);
    click (*buttonNamed (window, "<"));
    r.expect ("simple: < goes back", rig.proc.presets.getCurrentIndex() == 0);
    rig.proc.undoManager.beginNewTransaction();
    typeInto (w.box (0), "11", true);
    w.tick();
    click (*buttonNamed (window, "Undo"));
    const auto undone = num ("depth");
    w.tick();
    click (*buttonNamed (window, "Redo"));
    r.expect ("simple: Undo (Depth " + undone + ") and Redo (" + num ("depth") + ")", undone == "6.0" && num ("depth") == "11.0");
    rig.proc.presets.load (0);
    w.tick();

    // the graph
    auto& g = *w.spectrum;
    const auto node = g.testNodePos (0);
    const auto to = Point<float> (g.testXForFreq (2400.0f * std::sqrt (2.0f)), node.y);
    g.mouseDown (mouseAt (g, node, node));
    g.mouseDrag (mouseAt (g, to, node, 1, true));
    g.mouseUp (mouseAt (g, to, node, 1, true));
    r.expect ("simple: a node is dragged (" + String (rig.get ("n0_freq"), 0) + " Hz)", std::abs (rig.get ("n0_freq") - 2400.0f) < 40.0f);
    const Point<float> free (g.testXForFreq (4000.0f), g.testYForW (1.5f));
    g.mouseDoubleClick (mouseAt (g, free, free, 2));
    const bool added = rig.get ("n2_on") > 0.5f && std::abs (rig.get ("n2_freq") - 4000.0f) < 60.0f;
    MouseWheelDetails notch {};
    notch.deltaY = 0.25f;
    const float width = rig.get ("n2_width");
    g.mouseWheelMove (mouseAt (g, g.testNodePos (2), free, 0), notch);
    const bool narrower = rig.get ("n2_width") < width;
    g.mouseDoubleClick (mouseAt (g, g.testNodePos (2), free, 2));
    r.expect ("simple: a double-click adds a node, the wheel narrows it, a double-click removes it", added && narrower && rig.get ("n2_on") < 0.5f);
    rig.proc.presets.load (0);
    w.tick();

    // the threshold line: there when it is in use, and only then
    r.expect ("simple: no threshold line at the default", ! g.testThresholdShown());
    const Point<float> onLine (g.testPlot().getCentreX(), g.testYForDb (-90.0f));
    g.mouseDown (mouseAt (g, onLine, onLine));
    g.mouseDrag (mouseAt (g, onLine.translated (0.0f, -60.0f), onLine, 1, true));
    g.mouseUp (mouseAt (g, onLine.translated (0.0f, -60.0f), onLine, 1, true));
    r.expect ("simple: ... and nothing to grab where it would be (" + num ("thresh") + " dB)", std::abs (rig.get ("thresh") + 90.0f) < 0.01f);
    rig.set ("thresh", -60.0f);
    r.expect ("simple: Threshold changed: its line is there", g.testThresholdShown());
    const Point<float> line (g.testPlot().getX() + 40.0f, g.testYForDb (-60.0f));
    g.mouseDown (mouseAt (g, line, line));
    g.mouseDrag (mouseAt (g, { line.x, g.testYForDb (-70.0f) }, line, 1, true));
    g.mouseUp (mouseAt (g, { line.x, g.testYForDb (-70.0f) }, line, 1, true));
    r.expect ("simple: ... and can be dragged (" + num ("thresh") + " dB)", std::abs (rig.get ("thresh") + 70.0f) < 0.6f);
    rig.proc.presets.load (0);
    rig.set ("slope", 3.0f);
    r.expect ("simple: ... also with only Slope changed", g.testThresholdShown());
    rig.proc.presets.load (0);
}

//----------------------------------------------------------------------------------------------------------------------
inline void nothingHidden (Report& r, Rig& rig)
{
    r.line ("Full (n): what Simple does not show");
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Simple);
    Window w (rig.proc, 900, 560);
    const bool stereo = rig.proc.getTotalNumOutputChannels() > 1;
    auto told = [&] { w.tick(); return w.full->getButtonText(); };
    r.expect ("hidden: nothing at the defaults (" + told() + ")", told() == "Full" && w.tamed->hiddenSettings().isEmpty());

    struct One { std::vector<std::pair<String, float>> set; String text; bool onStereo; };
    const std::vector<One> ones {
        { { { "q", 60.0f } }, "Q 60.0 %", false },
        { { { "attack", 1.0f } }, "Attack 1.0 ms", false },
        { { { "release", 120.0f } }, "Release 120 ms", false },
        { { { "thresh", -60.0f } }, "Threshold -60.0 dB", false },
        { { { "slope", 3.0f } }, "Slope 3.0 dB/oct", false },
        { { { "s0_on", 1.0f }, { "s0_amt", 40.0f } }, utf8 (u8"Sensitivity 곡선 (노드 1개)"), false },
        { { { "stmode", 1.0f } }, "Stereo Mid/Side", true },
        { { { "target", 1.0f } }, "Process Left", true },
        { { { "link", 50.0f } }, "Link 50 %", true },
        { { { "sc", 1.0f } }, utf8 (u8"SC 켜짐"), false },
    };
    auto reset = [&] { for (auto& o : ones) for (auto& [id, v] : o.set) rig.toDefault (id); };
    int counted = 0;
    for (auto& o : ones)
    {
        if (o.onStereo && ! stereo)
            continue;
        ++counted;
        for (auto& [id, v] : o.set)
            rig.set (id, v);
        const auto button = told();
        const auto list = w.tamed->hiddenSettings();
        const auto hint = w.hintOver (w.full);
        r.expect ("hidden: " + list.joinIntoString (", ") + " -> " + button + ", hint: " + hint,
                  button == "Full (1)" && list.size() == 1 && list[0] == o.text && hint == utf8 (u8"Full에서 바꾼 설정 1개: ") + o.text);
        reset();
        r.expect ("hidden: ... and gone at the default", told() == "Full" && w.hintOver (w.full).startsWith (utf8 (u8"Full — ")));
    }

    for (auto& o : ones)
        for (auto& [id, v] : o.set)
            rig.set (id, v);
    rig.set ("sclisten", 1.0f);
    ++counted;
    r.expect ("hidden: all of them and Listen: " + told(), told() == "Full (" + String (counted) + ")");
    const auto hint = w.hintOver (w.full);
    r.expect ("hidden: the hint is short enough for the smallest window: " + hint,
              hint.startsWith (utf8 (u8"Full에서 바꾼 설정 ")) && hint.contains (utf8 (u8" 외 "))
                  && tamer::textWidth (w.hintLabel().getFont(), hint) <= w.hintLabel().getWidth());
    w.editor->setSize (2000, 700);
    r.expect ("hidden: ... and names them all where there is room", ! w.hintOver (w.full).contains (utf8 (u8" 외 ")));
    w.editor->setSize (900, 560);
    look->setView (ViewId::Full);
    r.expect ("hidden: in Full itself the button is just Full", told() == "Full");
    look->setView (ViewId::Simple);
    reset();
    rig.toDefault ("sclisten");

    for (auto [id, v] : { std::pair<const char*, float> { "depth", 9.0f }, { "sens", 70.0f }, { "mix", 50.0f }, { "output", 2.0f }, { "autogain", 1.0f },
                          { "delta", 1.0f }, { "bypass", 1.0f }, { "n0_freq", 3000.0f } })
        rig.set (id, v);
    r.expect ("hidden: what Simple shows is not counted (" + told() + ")", told() == "Full");
    for (auto* id : { "depth", "sens", "mix", "output", "autogain", "delta", "bypass", "n0_freq" })
        rig.toDefault (id);
    rig.set ("thresh", -89.98f);
    r.expect ("hidden: a value that reads like the default is not counted (" + told() + ")", told() == "Full");
    rig.toDefault ("thresh");
    rig.set ("sclisten", 1.0f);
    rig.set ("s0_on", 1.0f);
    rig.set ("s0_amt", 0.0f);
    r.expect ("hidden: nor what does nothing now: Listen without SC, a node at 0 % (" + told() + ")", told() == "Full");
    for (auto* id : { "sclisten", "s0_on", "s0_amt" })
        rig.toDefault (id);
    {
        auto mono = std::make_unique<TamerAudioProcessor>();
        mono->setPlayConfigDetails (1, 1, rig.proc.getSampleRate(), rig.block);
        mono->prepareToPlay (rig.proc.getSampleRate(), rig.block);
        Rig m { *mono, rig.audio, rig.block };
        for (auto [id, v] : { std::pair<const char*, float> { "stmode", 1.0f }, { "target", 1.0f }, { "link", 50.0f } })
            m.set (id, v);
        Window mw (*mono);
        mw.tick();
        r.expect ("hidden: nor channel settings on a mono track (" + mw.full->getButtonText() + ")", mw.full->getButtonText() == "Full");
    }

    // what one hears is something else than the result
    auto mark = [&] { w.tick(); return buttonNamed (*w.editor, "LISTEN"); };
    r.expect ("listen: no mark while nothing is listened to", mark() == nullptr);
    rig.set ("delta", 1.0f);
    r.expect ("listen: Delta on: " + (mark() != nullptr ? mark()->getButtonText() : String ("no mark")), mark() != nullptr && mark()->getButtonText().startsWith ("LISTEN: DELTA"));
    rig.set ("bypass", 1.0f);
    r.expect ("listen: not with Bypass, which goes before it", mark() == nullptr);
    rig.toDefault ("bypass");
    HostSide host;
    rig.proc.addListener (&host);
    if (auto* m = mark())
        click (*m);
    r.expect ("listen: a click on the mark ends it, as one complete change for the host",
              rig.get ("delta") < 0.5f && mark() == nullptr && host.begins == 1 && host.ends == 1);
    rig.proc.removeListener (&host);
    rig.set ("sc", 1.0f);
    rig.set ("sclisten", 1.0f);
    rig.set ("delta", 1.0f);
    r.expect ("listen: SC Listen goes before Delta", mark() != nullptr && mark()->getButtonText().contains (utf8 (u8"사이드체인")));
    if (auto* m = mark())
        click (*m);
    r.expect ("listen: ... and is ended first", rig.get ("sclisten") < 0.5f && rig.get ("delta") > 0.5f && mark() != nullptr);
    look->setView (ViewId::Full);
    r.expect ("listen: no mark in Full, where the buttons are", mark() == nullptr);
    look->setView (ViewId::Simple);
    for (auto* id : { "sc", "sclisten", "delta" })
        rig.toDefault (id);
}

//----------------------------------------------------------------------------------------------------------------------
/** Notes what asks to be drawn again. */
struct Redrawn : CachedComponentImage
{
    explicit Redrawn (RectangleList<int>& l, int& n) : areas (l), times (n) {}
    void paint (Graphics&) override {}
    bool invalidateAll() override { ++times; areas.add (Rectangle<int> (-1, -1, 100000, 100000)); return false; }
    bool invalidate (const Rectangle<int>& a) override { ++times; areas.add (a); return false; }
    void releaseResources() override {}
    RectangleList<int>& areas;
    int& times;
};

inline void displays (Report& r, Rig& rig)
{
    r.line ("largest cut of the moment, and what is drawn again:");
    double now = Time::getMillisecondCounterHiRes();
    tamer::setUiClockForTesting ([&now] { return now; });
    SharedResourcePointer<ThemeManager> look;
    look->setView (ViewId::Simple);
    {
        Window w (rig.proc);
        auto& g = *w.spectrum;
        auto text = [&] { w.editor->createComponentSnapshot (w.editor->getLocalBounds()); return g.testNowText(); };
        auto tick = [&] (double ms) { now += ms; w.tick(); };
        g.testResetGrPeak();
        for (int i = 0; i < 40; ++i)
        {
            rig.play (0.05);
            tick (50.0);
        }
        const float most = g.testNowDb();
        const auto shown = text();
        r.expect ("now: " + shown, most > 0.5f && most <= g.testGrPeakDb() + 0.001f
                                       && shown.startsWith (utf8 (u8"지금 최대 -") + String (most, 1) + " dB") && shown.endsWith ("Hz"));
        tick (300.0);
        r.expect ("now: still there 0.3 s after the last sound", std::abs (g.testNowDb() - most) < 0.001f || g.testNowDb() > 0.1f);
        for (int i = 0; i < 30; ++i)
            tick (50.0);
        r.expect ("now: gone 1.8 s after it: " + text(), text() == utf8 (u8"지금은 깎는 소리 없음"));
        rig.set ("bypass", 1.0f);
        rig.play (0.3);
        tick (50.0);
        r.expect ("now: with Bypass: " + text(), text().startsWith (utf8 (u8"Bypass 켜짐")));
        rig.toDefault ("bypass");

        for (const auto view : { ViewId::Simple, ViewId::Full })
        {
            look->setView (view);
            for (int i = 0; i < 400; ++i)
                tick (50.0);   // everything has come to rest
            RectangleList<int> areas;
            int times = 0;
            w.editor->setCachedComponentImage (new Redrawn (areas, times));   // (asks for everything once)
            areas.clear();
            times = 0;
            for (int i = 0; i < 60; ++i)
                tick (16.7);
            w.editor->setCachedComponentImage (nullptr);
            auto rest = areas;
            for (auto* c : std::initializer_list<Component*> { w.spectrum, all<MeterView> (*w.editor).front() })
                rest.subtract (w.editor->getLocalArea (c, c->getLocalBounds()));
            r.expect (String (view == ViewId::Simple ? "Simple" : "Full") + " at rest: only graph and meters are drawn again, as before ("
                          + String (times) + " requests in 60 ticks)", rest.isEmpty() && times <= 120);
        }
    }
    tamer::setUiClockForTesting (nullptr);
    look->setView (ViewId::Simple);
}

//----------------------------------------------------------------------------------------------------------------------
/** Every hint fits into the bar of the smallest window. */
inline void hintsFit (Report& r, Rig& rig)
{
    SharedResourcePointer<ThemeManager> look;
    for (const auto view : { ViewId::Simple, ViewId::Full })
        for (const auto theme : { ThemeId::Sakura, ThemeId::Dark })
        {
            look->setView (view);
            look->setTheme (theme);
            Window w (rig.proc, 900, 560);
            auto& label = w.hintLabel();
            const auto font = label.getFont();
            StringArray bad;
            int n = 0, longest = 0;
            auto tryText = [&] (const String& t)
            {
                ++n;
                const int width = tamer::textWidth (font, t);
                longest = jmax (longest, width);
                if (t.isEmpty() || width > label.getWidth())
                    bad.add (t);
            };
            for (auto* c : all<Component> (*w.editor))
                if (isShown (*c, *w.editor))
                    tryText (w.hintOver (c));
            auto& g = *w.spectrum;
            const auto plot = g.testPlot();
            for (auto p : { plot.getCentre(), g.testNodePos (0), g.testNodePos (1), Point<float> (plot.getCentreX(), g.testYForDb (-90.0f)),
                            Point<float> (plot.getX() + 30.0f, 20.0f), g.testGrLabelArea().getCentre() })
            {
                g.mouseMove (mouseAt (g, p, p, 0));
                tryText (w.hintOver (&g));
            }
            r.expect (String (view == ViewId::Simple ? "Simple" : "Full") + (theme == ThemeId::Dark ? ", Dark" : ", Sakura") + ": all " + String (n)
                          + " hints fit at 900 px (longest " + String (longest) + " of " + String (label.getWidth()) + " px)", bad.isEmpty());
            listUpTo (r, bad, 5);
        }
    look->setTheme (ThemeId::Sakura);
}

inline void reading (Report& r, Rig& rig)
{
    r.line ("reading (sizes in px of the letters at 100 %, contrast against what is behind them in the picture):");
    SharedResourcePointer<ThemeManager> look;
    for (const auto theme : { ThemeId::Sakura, ThemeId::Dark })
        for (const auto view : { ViewId::Simple, ViewId::Full })
        {
            look->setTheme (theme);
            look->setView (view);
            const bool simple = view == ViewId::Simple;
            const String tag = String (simple ? "Simple" : "Full") + (theme == ThemeId::Dark ? ", Dark" : ", Sakura");
            Lowest lowest;
            StringArray bad;
            auto inspect = [&] (Window& w)
            {
                w.tick();
                bad.addArray (shortcomings (*w.editor, lookAt (*w.editor, 1.0f), simple, lowest));
            };
            for (auto size : { Point<int> (1120, 680), Point<int> (900, 560) })
            {
                Window w (rig.proc, size.x, size.y);
                for (int i = 0; i < 3; ++i)
                {
                    rig.play (0.6);
                    inspect (w);
                }
                // everything that puts more text into the window
                for (auto [id, v] : { std::pair<const char*, float> { "sc", 1.0f }, { "delta", 1.0f }, { "autogain", 1.0f }, { "slope", 3.0f }, { "output", 24.0f } })
                    rig.set (id, v);
                rig.play (0.3);
                inspect (w);
                rig.set ("sclisten", 1.0f);
                inspect (w);
                rig.set ("bypass", 1.0f);
                inspect (w);
                for (auto* id : { "sc", "sclisten", "delta", "autogain", "slope", "output", "bypass" })
                    rig.toDefault (id);
                if (! simple)
                {
                    w.spectrum->setCurve (SpectrumView::Curve::Sens);
                    for (auto [id, v] : { std::pair<const char*, float> { "s0_on", 1.0f }, { "s0_amt", 60.0f }, { "s0_freq", 5000.0f } })
                        rig.set (id, v);
                    inspect (w);
                    w.spectrum->setCurve (SpectrumView::Curve::Amount);
                    for (auto* id : { "s0_on", "s0_amt", "s0_freq" })
                        rig.toDefault (id);
                }
            }
            bad.removeDuplicates (false);
            r.expect (tag + ": " + describe (lowest), bad.isEmpty());
            listUpTo (r, bad, 12);

            look->setScale (2.0f);
            {
                rig.set ("thresh", -80.0f);
                Window w (rig.proc, 2240, 1360);
                for (int i = 0; i < 8; ++i)
                {
                    rig.play (0.1);
                    w.tick();
                }
                shapes (r, rig, *w.editor, lookAt (*w.editor, 2.0f), tag, simple);
                rig.toDefault ("thresh");
            }
            look->setScale (1.0f);
        }
    look->setTheme (ThemeId::Sakura);

    // sizes of window and scale: nothing cut off, squeezed or drawn over something else
    for (const auto view : { ViewId::Simple, ViewId::Full })
    {
        look->setView (view);
        const bool simple = view == ViewId::Simple;
        for (const float scale : { 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            look->setScale (scale);
            Lowest lowest;
            StringArray bad;
            Window w (rig.proc);
            for (auto size : { Point<int> (900, 560), Point<int> (1000, 640), Point<int> (1120, 680), Point<int> (1700, 1000), Point<int> (2400, 1500), Point<int> (900, 1500), Point<int> (2400, 560) })
            {
                setWindowSize (*w.editor, scale, size.x, size.y);
                for (auto* id : { "sc", "delta", "autogain", "thresh" })
                    rig.toDefault (id);
                rig.play (0.2);
                w.tick();
                auto with = [&] (const String& what)
                {
                    for (auto& s : shortcomings (*w.editor, lookAt (*w.editor, scale), simple, lowest, false))
                        bad.add (String (size.x) + " x " + String (size.y) + what + ": " + s);
                };
                with ("");
                for (auto [id, v] : { std::pair<const char*, float> { "sc", 1.0f }, { "delta", 1.0f }, { "autogain", 1.0f }, { "thresh", -40.0f } })
                    rig.set (id, v);
                w.tick();
                with (" with SC and Delta");
            }
            for (auto* id : { "sc", "delta", "autogain", "thresh" })
                rig.toDefault (id);
            r.expect (String (simple ? "Simple" : "Full") + " at " + String (roundToInt (100.0f * scale)) + " %, seven window sizes from 900 x 560 to 2400 x 1500: no text cut off, squeezed, "
                          "over another or under a node (" + String (lowest.texts) + " texts)", bad.isEmpty());
            listUpTo (r, bad, 12);
        }
    }
    look->setScale (1.0f);
    look->setView (ViewId::Simple);
}

/** Call it with no window open. Returns how many checks failed. */
inline int run (TamerAudioProcessor& proc, const AudioBuffer<float>& audio, int block)
{
    Report r;
    Rig rig { proc, audio, block };
    proc.presets.load (0);
    pump (20);
    theMeasuring (r);
    theSwitch (r, rig);
    theScale (r, rig);
    switchingInTheMiddle (r, rig);
    controlsOfSimple (r, rig);
    nothingHidden (r, rig);
    displays (r, rig);
    hintsFit (r, rig);
    reading (r, rig);
    return r.fails;
}

#endif
} // namespace viewtests
