#include "Params.h"

#include <cmath>
#include <memory>

namespace tamer
{

const NodeDefault kNodeDefaults[kNumNodes] = {
    { true,  NodeLowCut,  1200.0f,                 100.0f, 1.0f },
    { true,  NodeHighCut, 17959.393022786f,        100.0f, 1.0f / 3.0f },   // 16 kHz * 2^(1/6)
    { false, NodeBell,    500.0f,                  100.0f, 1.0f },
    { false, NodeBell,    2000.0f,                 100.0f, 1.0f },
    { false, NodeBell,    5000.0f,                 100.0f, 1.0f },
    { false, NodeBell,    10000.0f,                100.0f, 1.0f },
};

const NodeDefault kSensNodeDefaults[kNumSensNodes] = {
    { false, SensBell, 1000.0f,  30.0f, 1.0f },
    { false, SensBell, 2500.0f,  30.0f, 1.0f },
    { false, SensBell, 5000.0f,  30.0f, 1.0f },
    { false, SensBell, 10000.0f, 30.0f, 1.0f },
};

namespace
{
    // Full-width characters (an East Asian keyboard in full-width mode), other minus signs, spaces and apostrophes as the
    // plain ones.
    juce::String plainCharacters (const juce::String& text)
    {
        juce::String out;
        for (auto t = text.getCharPointer(); ! t.isEmpty(); ++t)
        {
            juce::juce_wchar c = *t;
            if (c >= 0xff01 && c <= 0xff5e)
                c = (juce::juce_wchar) (c - 0xfee0);
            else if (c == 0x2212 || c == 0x2013 || c == 0x2014)
                c = '-';
            else if (c == 0x3000 || c == 0x00a0 || c == 0x202f || (c >= 0x2000 && c <= 0x200a))
                c = ' ';
            else if (c == 0x2019)
                c = '\'';
            out += c;
        }
        return out;
    }

    struct TypedNumber
    {
        float value = 0.0f;
        bool kilo = false;   // a k follows it ("1.2 kHz")
    };

    // The first number of the text, by itself: "1/3" is 1, "12k5" is 12 k. Digits are never joined over what stands between
    // them, except thousands: a comma, space or apostrophe in front of exactly three digits, not after a mere 0, where the
    // control reaches 1000 ("1,200") or a decimal point follows ("1,200.5"). Any other comma is a decimal one ("0,125").
    TypedNumber readNumber (const juce::String& text, bool reaches1000)
    {
        auto digitsAt = [] (juce::String::CharPointerType q)
        {
            int n = 0;
            while (q[n] >= '0' && q[n] <= '9')
                ++n;
            return n;
        };

        const auto plain = plainCharacters (text);
        auto p = plain.getCharPointer();
        juce::juce_wchar before = 0;      // what stands in front of the number: its sign?
        for (; ! p.isEmpty() && digitsAt (p) == 0 && ! ((*p == '.' || *p == ',') && digitsAt (p + 1) > 0); ++p)
            if (! p.isWhitespace())
                before = *p;

        juce::String number;
        juce::juce_wchar separator = 0;   // of the thousands
        for (bool point = false; ! p.isEmpty(); ++p)
        {
            const auto c = *p;
            if (c >= '0' && c <= '9')
            {
                number += c;
            }
            else if ((c == ',' || c == ' ' || c == '\'') && ! point && digitsAt (p + 1) == 3
                     && number.containsAnyOf ("123456789") && (separator == 0 ? number.length() <= 3 : separator == c)
                     && (reaches1000 || (p[4] == '.' && digitsAt (p + 5) > 0)))
            {
                separator = c;
            }
            else if ((c == '.' || (c == ',' && separator != ',')) && ! point)
            {
                number += '.';
                point = true;
            }
            else
            {
                break;
            }
        }

        const auto next = *p.findEndOfWhitespace();
        const float v = number.getFloatValue();
        return { before == '-' ? -v : v, next == 'k' || next == 'K' };
    }

    // No frequency here reaches 1000 kHz, so that "1,200k" is 1.2 kHz. A sign means nothing.
    float parseHz (const juce::String& text)
    {
        const auto hz = readNumber (text, true);
        if (! hz.kilo)
            return std::abs (hz.value);
        const auto khz = readNumber (text, false);
        return std::abs (khz.kilo ? khz.value : hz.value) * 1000.0f;
    }
}

bool hasNumber (const juce::String& text)
{
    return plainCharacters (text).containsAnyOf ("0123456789");
}

float parseNumber (const juce::String& text)
{
    return readNumber (text, false).value;
}

juce::String fixedText (float v, int decimals)
{
    const juce::String s (v, decimals);
    return s.startsWithChar ('-') && ! s.containsAnyOf ("123456789") ? s.substring (1) : s;
}

juce::String formatHz (float hz)
{
    if (hz >= 10000.0f) return juce::String (hz / 1000.0f, 1) + " kHz";
    if (hz >= 1000.0f)  return juce::String (hz / 1000.0f, 2) + " kHz";
    return juce::String (juce::roundToInt (hz)) + " Hz";
}

namespace
{
    using Range = juce::NormalisableRange<float>;
    using FloatAttr = juce::AudioParameterFloatAttributes;

    Range logRange (float lo, float hi)
    {
        return Range (lo, hi,
                      [] (float s, float e, float n) { return s * std::pow (e / s, n); },
                      [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); },
                      [] (float s, float e, float v) { return juce::jlimit (s, e, v); });
    }

    Range skewed (float lo, float hi, float centre, float step = 0.0f)
    {
        Range r (lo, hi, step);
        r.setSkewForCentre (centre);
        return r;
    }

    // The value texts end in their unit. The parameters get no unit label besides: a host that prints the text and the
    // label (VST3: the units field) would show the unit twice. (JUCE's Audio Unit wrapper never reads the label.)
    FloatAttr fmt (juce::String unit, int decimals)
    {
        return FloatAttr()
            .withStringFromValueFunction ([unit, decimals] (float v, int) { return fixedText (v, decimals) + " " + unit; })
            .withValueFromStringFunction ([] (const juce::String& s) { return parseNumber (s); });
    }

    // version hint: 1 = parameters of Tamer 1.0-1.2, 2 = added in 1.3, 3 = added in 1.4
    // (keeps the Audio Unit parameter order)
    void addFloat (juce::AudioProcessorValueTreeState::ParameterLayout& l, const juce::String& id,
                   const juce::String& name, Range range, float def, FloatAttr attr, int version = 1)
    {
        // Text without a number (typed into a host's own field; the plug-in's value boxes check it themselves) leaves the
        // value where it is. The function is made before its parameter, so it reaches it through a holder that is filled
        // in once the parameter exists.
        auto self = std::make_shared<juce::AudioParameterFloat*> (nullptr);
        const auto parse = attr.getValueFromStringFunction();
        attr = attr.withValueFromStringFunction ([self, parse, def] (const juce::String& t)
        {
            if (hasNumber (t))
                return parse (t);
            return *self != nullptr ? (*self)->get() : def;
        });
        auto p = std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, version }, name, range, def, attr);
        *self = p.get();
        l.add (std::move (p));
    }

    // the same for a list: one of its names, upper or lower case; anything else leaves it where it is
    void addChoice (juce::AudioProcessorValueTreeState::ParameterLayout& l, const juce::String& id, const juce::String& name,
                    const juce::StringArray& names, int def, int version = 1)
    {
        auto self = std::make_shared<juce::AudioParameterChoice*> (nullptr);
        auto attr = juce::AudioParameterChoiceAttributes().withValueFromStringFunction ([self, names, def] (const juce::String& t)
        {
            const int i = names.indexOf (t.trim(), true);
            return i >= 0 ? i : *self != nullptr ? (*self)->getIndex() : def;
        });
        auto p = std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, version }, name, names, def, attr);
        *self = p.get();
        l.add (std::move (p));
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;

    addFloat (l, pid::depth,   "Depth",       Range (0.0f, 20.0f, 0.01f),          6.0f,   fmt ("dB", 1));
    addFloat (l, pid::sens,    "Sensitivity", Range (0.0f, 100.0f, 0.1f),          50.0f,  fmt ("%", 1));
    addFloat (l, pid::q,       "Q",           Range (0.0f, 100.0f, 0.1f),          50.0f,  fmt ("%", 1));
    addFloat (l, pid::attack,  "Attack",      skewed (0.5f, 50.0f, 5.0f, 0.01f),   5.0f,   fmt ("ms", 1));
    addFloat (l, pid::release, "Release",     skewed (10.0f, 500.0f, 80.0f, 0.1f), 80.0f,  fmt ("ms", 0));
    addFloat (l, pid::thresh,  "Threshold",   Range (kThreshMin, kThreshMax, 0.1f), -90.0f,
              fmt ("dB", 1).withValueFromStringFunction ([] (const juce::String& t) { return -std::abs (parseNumber (t)); }));   // never above 0
    addFloat (l, pid::slope,   "Slope",       Range (0.0f, 12.0f, 0.01f),          0.0f,   fmt ("dB/oct", 1));
    addFloat (l, pid::mix,     "Mix",         Range (0.0f, 100.0f, 0.1f),          100.0f, fmt ("%", 1));
    addFloat (l, pid::output,  "Output",      Range (-12.0f, 12.0f, 0.01f),        0.0f,   fmt ("dB", 1));
    addFloat (l, pid::link,    "Link",        Range (0.0f, 100.0f, 0.1f),          100.0f, fmt ("%", 0));

    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::delta, 1 }, "Delta", false));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::bypass, 1 }, "Bypass", false));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::autogain, 1 }, "Auto Gain", false));
    addChoice (l, pid::stmode, "Stereo Mode", { "Stereo", "Mid/Side" }, 0);

    for (int i = 0; i < kNumNodes; ++i)
    {
        const auto& d = kNodeDefaults[i];
        const juce::String n = "Node " + juce::String (i + 1) + " ";

        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::node (i, "on"), 1 }, n + "On", d.on));
        addChoice (l, pid::node (i, "type"), n + "Type", { "Bell", "Low Cut", "High Cut" }, d.type);
        addFloat (l, pid::node (i, "freq"), n + "Freq", logRange (kFreqMin, kFreqMax), d.freq,
                  FloatAttr().withStringFromValueFunction ([] (float v, int) { return formatHz (v); })
                             .withValueFromStringFunction ([] (const juce::String& s) { return parseHz (s); }));
        addFloat (l, pid::node (i, "amt"), n + "Amount", Range (0.0f, 200.0f, 0.1f), d.amt, fmt ("%", 0));
        addFloat (l, pid::node (i, "width"), n + "Width", skewed (kWidthMin, kWidthMax, 1.0f), d.width,
                  fmt ("oct", 2));
    }

    // added in 1.3.0 (appended, so the earlier parameters keep their order)
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::sidechain, 2 }, "Sidechain", false));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::sclisten, 2 }, "SC Listen", false));

    for (int i = 0; i < kNumSensNodes; ++i)
    {
        const auto& d = kSensNodeDefaults[i];
        const juce::String n = "Sens Node " + juce::String (i + 1) + " ";

        l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid::sensNode (i, "on"), 2 }, n + "On", d.on));
        addChoice (l, pid::sensNode (i, "type"), n + "Type", { "Bell", "Low Shelf", "High Shelf" }, d.type, 2);
        addFloat (l, pid::sensNode (i, "freq"), n + "Freq", logRange (kFreqMin, kFreqMax), d.freq,
                  FloatAttr().withStringFromValueFunction ([] (float v, int) { return formatHz (v); })
                             .withValueFromStringFunction ([] (const juce::String& s) { return parseHz (s); }), 2);
        addFloat (l, pid::sensNode (i, "amt"), n + "Amount", Range (kSensOffsetMin, kSensOffsetMax, 0.1f), d.amt,
                  FloatAttr().withStringFromValueFunction ([] (float v, int)
                             {
                                 const int r = juce::roundToInt (v);
                                 return (r > 0 ? "+" : "") + juce::String (r) + " %";
                             })
                             .withValueFromStringFunction ([] (const juce::String& s) { return parseNumber (s); }), 2);
        addFloat (l, pid::sensNode (i, "width"), n + "Width", skewed (kWidthMin, kWidthMax, 1.0f), d.width,
                  fmt ("oct", 2), 2);
    }

    // added in 1.4.0 (appended): which channel of a stereo track is processed
    addChoice (l, pid::target, "Process", { "Both", "Ch 1 (L/Mid)", "Ch 2 (R/Side)" }, 0, 3);
    return l;
}

} // namespace tamer
