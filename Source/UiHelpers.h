#pragma once

#include <algorithm>
#include <cmath>
#include <deque>
#include <utility>

#include <juce_gui_basics/juce_gui_basics.h>

namespace tamer
{

//======================================================================================================================
// the mouse

/** Shift, Ctrl or Cmd held: knobs, the Link slider, the threshold line and nodes move a tenth as far as the mouse. */
inline bool isFine (const juce::ModifierKeys& m) noexcept { return m.isShiftDown() || m.isCtrlDown() || m.isCommandDown(); }
constexpr float kFineFactor = 0.1f;

/** The right or the middle button is held. (Ask this, not isPopupMenu(): on a Mac that is true for Ctrl + left too.) */
inline bool isOtherButton (const juce::ModifierKeys& m) noexcept { return m.isRightButtonDown() || m.isMiddleButtonDown(); }

/** A button that only the left mouse button presses. */
template <typename Base>
class LeftClick : public Base
{
public:
    template <typename... Args>
    explicit LeftClick (Args&&... args) : Base (std::forward<Args> (args)...) {}

    void mouseDown (const juce::MouseEvent& e) override { pressed = ! isOtherButton (e.mods); if (pressed) Base::mouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override { if (pressed) Base::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override   { if (pressed) Base::mouseUp (e); pressed = false; }

private:
    bool pressed = false;
};

using PushButton = LeftClick<juce::TextButton>;

/** A Mac turns the wheel sideways while Shift is held; up is up all the same. */
inline float wheelDelta (const juce::ModifierKeys& m, const juce::MouseWheelDetails& w) noexcept
{
    return w.deltaY == 0.0f && m.isShiftDown() ? w.deltaX : w.deltaY;
}

/** How many notches of a mouse wheel an event is worth; up is positive. delta: the event's deltaY, or what stands for it.
     - Windows: 120 units per notch (JUCE deltaY 0.234); high-resolution wheels and touchpads send parts of that and move
       in proportion.
     - macOS: events without precise deltas (a mouse wheel) come in another unit (JUCE scales them by 10 / 256), so each of
       them is one notch; precise deltas (trackpad, Magic Mouse: isSmooth, many small events per swipe) move in proportion.
     - The momentum that continues after the fingers have left a trackpad (isInertial) does nothing. */
inline float wheelNotches (const juce::MouseWheelDetails& w, float delta) noexcept
{
    if (delta == 0.0f || w.isInertial)
        return 0.0f;
    constexpr float notch = 0.5f * 120.0f / 256.0f;
   #if JUCE_MAC
    const float n = w.isSmooth ? delta / notch : (delta > 0.0f ? 1.0f : -1.0f);
   #else
    const float n = delta / notch;
   #endif
    return n * (w.isReversed ? -1.0f : 1.0f);
}

/** Windows sometimes delivers a notch twice, with the same time: the second one is none (juce::Slider has it so, too). */
class NotchTwice
{
public:
    bool operator() (const juce::MouseEvent& e, float notches)
    {
        const bool twice = e.eventTime == last && std::abs (notches) >= 1.0f;
        last = e.eventTime;
        return twice;
    }

private:
    juce::Time last;
};

/** A wheel that has rested this long has ended its turn: what it does next is a new step for Undo. */
constexpr double kWheelPauseMs = 700.0;

//======================================================================================================================
// what the displays go by

/** The largest value of the last so many ms, and what belongs to it. */
class RecentPeak
{
public:
    struct Entry { double ms; float value, extra; };

    explicit RecentPeak (double ms) : length (ms) {}

    void add (double ms, float value, float extra = 0.0f)
    {
        forget (ms);
        while (! seen.empty() && seen.back().value <= value)
            seen.pop_back();
        seen.push_back ({ ms, value, extra });
    }

    /** nullptr: there was none in that time. */
    const Entry* get (double ms)
    {
        forget (ms);
        return seen.empty() ? nullptr : &seen.front();
    }

private:
    void forget (double ms)
    {
        if (! seen.empty() && ms < seen.back().ms)
            seen.clear();   // (another clock)
        while (! seen.empty() && ms - seen.front().ms > length)
            seen.pop_front();
    }

    double length;
    std::deque<Entry> seen;   // from old to new, each one smaller than the one before
};

/** How long a peak is told. */
constexpr double kPeakMs = 1500.0;

/** Hosts hand audio over in bursts: several blocks at once, then nothing for as long as they last (a large buffer, a DAW
    that works ahead). Until the next burst is due, what is shown holds still; when it does not come (transport stopped)
    everything falls as usual. */
class Bursts
{
public:
    /** Call it on every tick. True: in between two bursts, leave everything as it is. */
    bool between (double ms, bool fresh)
    {
        if (fresh)
        {
            if (last > 0.0 && ms - last < kStopped)
                gaps.add (ms, (float) (ms - last));
            last = ms;
            return false;
        }
        // a quarter of a second, or half as long again as the longest gap of the last seconds
        const auto* longest = gaps.get (ms);
        return ms - last < (longest != nullptr ? std::max (250.0, 1.5 * (double) longest->value) : 250.0);
    }

private:
    static constexpr double kStopped = 1400.0;   // a longer gap is a transport that was stopped
    RecentPeak gaps { 6000.0 };
    double last = 0.0;
};

} // namespace tamer
