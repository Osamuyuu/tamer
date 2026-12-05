#include "Presets.h"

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

bool PresetManager::isModified() const
{
    return modifiedOnLoad || currentValues() != snapshot;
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

void PresetManager::setCurrentFromState (const juce::String& name, bool modified, int savedAsUser)
{
    currentName = name;
    // A user preset may have the name of a factory preset: the session says which of the two it was.
    // Sessions from before 1.4.0 do not: then the factory one is meant, unless only a user preset has the name.
    int f = -1;
    for (int i = 0; i < getNumFactory(); ++i)
        if (juce::String::fromUTF8 (factory()[(size_t) i].name) == name)
            f = i;
    const int u = indexOfUser (name);
    currentIsUser = savedAsUser == 1 || (f < 0 && u >= 0);
    if (currentIsUser)
        currentIndex = u >= 0 ? getNumFactory() + u : -1;   // its file is not on this computer: not in the list
    else
        currentIndex = f;
    takeSnapshot();
    modifiedOnLoad = modified;
}

void PresetManager::setPlain (const juce::String& id, float value)
{
    if (! std::isfinite (value))   // a damaged or hand-edited file: keep the default
        return;
    if (auto* p = state.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
}

void PresetManager::resetToDefaults()
{
    for (auto* p : state.processor.getParameters())
    {
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            if (pid::isGlobal (rp->getParameterID()))
                continue;
            rp->beginChangeGesture();
            rp->setValueNotifyingHost (rp->getDefaultValue());
            rp->endChangeGesture();
        }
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
    resetToDefaults();
    if (index < nF)
    {
        for (auto& kv : factory()[(size_t) index].values)
            setPlain (kv.first, kv.second);
    }
    else
    {
        for (int i = 0; i < tree.getNumChildren(); ++i)
        {
            auto child = tree.getChild (i);
            const auto id = child.getProperty ("id").toString();
            if (id.isNotEmpty() && child.hasProperty ("value") && ! pid::isGlobal (id))
                setPlain (id, (float) child.getProperty ("value"));
        }
    }
    if (onEndLoad != nullptr)
        onEndLoad();

    currentIndex = index;
    currentIsUser = index >= nF;
    currentName = getNames()[index];
    takeSnapshot();
    return true;
}

void PresetManager::step (int delta)
{
    const int n = getNumFactory() + userFiles.size();
    if (n == 0)
        return;
    load (((currentIndex < 0 ? 0 : currentIndex) + delta + n) % n);
}

bool PresetManager::saveUser (const juce::String& rawName)
{
    const auto name = juce::File::createLegalFileName (rawName.trim());
    if (name.isEmpty())
        return false;

    auto dir = getUserDirectory();
    if (! dir.createDirectory())
        return false;

    auto xml = state.copyState().createXml();
    if (xml == nullptr)
        return false;

    const auto file = dir.getChildFile (name + ".xml");
    if (! xml->writeTo (file))
        return false;

    currentName = name;
    currentIsUser = true;
    refresh();   // finds the saved file by name among the user presets (also when a factory preset has that name)
    takeSnapshot();
    return true;
}

} // namespace tamer
