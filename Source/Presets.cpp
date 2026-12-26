#include "Presets.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "Params.h"

namespace tamer
{

namespace
{
    struct FactoryPreset
    {
        const char* name;   // UTF-8
        std::vector<std::pair<const char*, float>> values;
    };

    const std::vector<FactoryPreset>& factory()
    {
        static const std::vector<FactoryPreset> presets = {
            { u8"None", {} },
            { u8"약하게", { { "depth", 3.5f }, { "sens", 45.0f } } },
            { u8"강하게", { { "depth", 9.0f }, { "sens", 60.0f } } },
            { u8"치찰음 집중 (5~10k)", { { "depth", 7.0f }, { "q", 55.0f }, { "n0_freq", 4200.0f } } },
            { u8"쏘는 고역 (2~5k)", { { "depth", 6.0f }, { "sens", 55.0f }, { "n0_freq", 1600.0f },
                                      { "n1_freq", 6500.0f }, { "n1_width", 0.6f } } },
            { u8"넓게 (부드러운 톤 정리)", { { "depth", 4.0f }, { "sens", 40.0f }, { "q", 25.0f } } },
            { u8"좁게 (링·울림 제거)", { { "depth", 8.0f }, { "sens", 55.0f }, { "q", 80.0f } } },
        };
        return presets;
    }
}

PresetManager::PresetManager (juce::AudioProcessorValueTreeState& s) : state (s)
{
    currentName = juce::String::fromUTF8 (factory()[0].name);
    refresh();
    takeSnapshot();
}

static juce::File& userDirectoryOverride()
{
    static juce::File dir;
    return dir;
}

juce::File PresetManager::getUserDirectory()
{
    if (userDirectoryOverride() != juce::File())
        return userDirectoryOverride();
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("Tamer").getChildFile ("Presets");
}

void PresetManager::setUserDirectoryForTesting (const juce::File& dir)
{
    userDirectoryOverride() = dir;
}

void PresetManager::refresh()
{
    userFiles.clear();
    auto dir = getUserDirectory();
    if (dir.isDirectory())
    {
        for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.xml"))
            userFiles.add (f);
        struct ByName
        {
            static int compareElements (const juce::File& a, const juce::File& b)
            {
                return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension());
            }
        } cmp;
        userFiles.sort (cmp);
    }

    // the list may have changed under the current preset (saved from another instance, files added or
    // removed in the folder): find it again by name
    if (currentIsUser)
    {
        const int u = indexOfUser (currentName);
        currentIndex = u >= 0 ? getNumFactory() + u : -1;
    }
}

int PresetManager::indexOfUser (const juce::String& name) const
{
    for (int i = 0; i < userFiles.size(); ++i)
        if (userFiles.getReference (i).getFileNameWithoutExtension() == name)
            return i;
    return -1;
}

bool PresetManager::userPresetExists (const juce::String& rawName) const
{
    const auto name = juce::File::createLegalFileName (rawName.trim());
    return name.isNotEmpty() && getUserDirectory().getChildFile (name + ".xml").existsAsFile();
}

std::vector<float> PresetManager::currentValues() const
{
    std::vector<float> v;
    for (auto* p : state.processor.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (! pid::isGlobal (rp->getParameterID()))
                v.push_back (rp->getValue());
    return v;
}

void PresetManager::takeSnapshot()
{
    snapshot = currentValues();
    modifiedOnLoad = false;
}

// (a value does not come back from Undo or from an A/B slot to the last bit)
bool PresetManager::sameValues (const std::vector<float>& a, const std::vector<float>& b)
{
    return std::equal (a.begin(), a.end(), b.begin(), b.end(), [] (float x, float y) { return std::abs (x - y) < 1.0e-6f; });
}

bool PresetManager::isModified() const
{
    return modifiedOnLoad || ! sameValues (currentValues(), snapshot);
}

bool PresetManager::isModified (const Current& c, const std::vector<float>& values)
{
    return c.modifiedOnLoad || ! sameValues (values, c.snapshot);
}

bool PresetManager::Current::operator== (const Current& other) const
{
    return name == other.name && isUser == other.isUser && modifiedOnLoad == other.modifiedOnLoad
        && sameValues (snapshot, other.snapshot);
}

int PresetManager::getNumFactory() const { return (int) factory().size(); }

juce::StringArray PresetManager::getNames() const
{
    juce::StringArray names;
    for (auto& p : factory())
        names.add (juce::String::fromUTF8 (p.name));
    for (auto& f : userFiles)
        names.add (f.getFileNameWithoutExtension());
    return names;
}

juce::String PresetManager::getCurrentName() const { return currentName; }

int PresetManager::indexOfFactory (const juce::String& name) const
{
    for (int i = 0; i < getNumFactory(); ++i)
        if (juce::String::fromUTF8 (factory()[(size_t) i].name) == name)
            return i;
    return -1;
}

PresetManager::Current PresetManager::getCurrent() const
{
    return { currentName, currentIsUser, snapshot, modifiedOnLoad };
}

void PresetManager::setCurrent (const Current& c)
{
    currentName = c.name;
    currentIsUser = c.isUser;
    snapshot = c.snapshot;
    modifiedOnLoad = c.modifiedOnLoad;
    const int u = indexOfUser (currentName);
    if (currentIsUser)
        currentIndex = u >= 0 ? getNumFactory() + u : -1;   // its file is not on this computer: not in the list
    else
        currentIndex = indexOfFactory (currentName);
}

PresetManager::Current PresetManager::fromState (const juce::String& name, bool modified, int savedAsUser, std::vector<float> values) const
{
    // A user preset may have the name of a factory preset: the session says which of the two it was.
    // Sessions from before 1.4.0 do not: then the factory one is meant, unless only a user preset has the name.
    const bool isUser = savedAsUser == 1 || (indexOfFactory (name) < 0 && indexOfUser (name) >= 0);
    return { name, isUser, std::move (values), modified };
}

// Sets every parameter a preset governs once, straight to the preset's value or else to its default, and leaves alone
// what is there already: a parameter that does not change sends the host nothing, and none runs through the defaults on
// the way to the preset's values.
void PresetManager::apply (const std::map<juce::String, float>& plainValues)
{
    for (auto* p : state.processor.getParameters())
    {
        auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (rp == nullptr || pid::isGlobal (rp->getParameterID()))
            continue;
        const auto given = plainValues.find (rp->getParameterID());
        const bool usable = given != plainValues.end() && std::isfinite (given->second);   // (a damaged file: the default)
        const float target = usable ? rp->convertTo0to1 (given->second) : rp->getDefaultValue();
        if (std::abs (rp->getValue() - target) < 1.0e-6f)      // (a value does not come back from the parameter to the last bit)
            continue;
        rp->beginChangeGesture();
        rp->setValueNotifyingHost (target);
        rp->endChangeGesture();
    }
}

bool PresetManager::load (int index)
{
    const int nF = getNumFactory();
    if (index < 0 || index >= nF + userFiles.size())
        return false;

    juce::ValueTree tree;
    if (index >= nF)
    {
        if (auto xml = juce::XmlDocument::parse (userFiles[index - nF]))
            tree = juce::ValueTree::fromXml (*xml);
        if (! tree.hasType (state.state.getType()))
            return false;   // file gone or not a preset: the settings and the current preset stay
    }

    if (onBeginLoad != nullptr)
        onBeginLoad();
    std::map<juce::String, float> values;
    if (index < nF)
    {
        for (auto& kv : factory()[(size_t) index].values)
            values[kv.first] = kv.second;
    }
    else
    {
        for (int i = 0; i < tree.getNumChildren(); ++i)
        {
            auto child = tree.getChild (i);
            const auto id = child.getProperty ("id").toString();
            if (id.isNotEmpty() && child.hasProperty ("value"))
                values[id] = (float) child.getProperty ("value");
        }
    }
    apply (values);
    currentIndex = index;
    currentIsUser = index >= nF;
    currentName = getNames()[index];
    takeSnapshot();
    if (onEndLoad != nullptr)
        onEndLoad();
    if (onCurrentChanged != nullptr)
        onCurrentChanged();
    return true;
}

void PresetManager::step (int delta)
{
    refresh();      // files may have come or gone since the list was read
    const int n = getNumFactory() + userFiles.size();
    int index = juce::jmax (0, currentIndex);
    if (currentIndex < 0 && currentIsUser)
    {
        // the current preset's own file is gone: on from where its name would be in the list
        int before = 0;
        while (before < userFiles.size()
               && userFiles.getReference (before).getFileNameWithoutExtension().compareNatural (currentName) < 0)
            ++before;
        index = getNumFactory() + before - (delta > 0 ? 1 : 0);
    }
    for (int tries = 0; tries < n; ++tries)
    {
        index = (index + delta + n) % n;
        if (load (index))
            return;                  // else a file that is no preset: on to the next one
    }
}

bool PresetManager::saveUser (const juce::String& rawName, SaveError* why)
{
    SaveError ignored;
    auto& error = why != nullptr ? *why : ignored;

    error = SaveError::NoName;
    const auto name = juce::File::createLegalFileName (rawName.trim());
    if (name.isEmpty())
        return false;

    error = SaveError::CannotWrite;
    auto dir = getUserDirectory();
    if (! dir.createDirectory())
        return false;

    auto xml = state.copyState().createXml();
    if (xml == nullptr)
        return false;

    const auto file = dir.getChildFile (name + ".xml");
    if (! xml->writeTo (file))
        return false;

    error = SaveError::None;
    currentName = name;
    currentIsUser = true;
    refresh();   // finds the saved file by name among the user presets (also when a factory preset has that name)
    takeSnapshot();
    if (onCurrentChanged != nullptr)
        onCurrentChanged();
    return true;
}

} // namespace tamer
