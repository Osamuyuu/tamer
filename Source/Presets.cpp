#include "Presets.h"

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

void PresetManager::setCurrentFromState (const juce::String& name)
{
    currentName = name;
    currentIndex = getNames().indexOf (name);
}

void PresetManager::setPlain (const juce::String& id, float value)
{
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

void PresetManager::load (int index)
{
    const int nF = getNumFactory();
    if (index < 0 || index >= nF + userFiles.size())
        return;

    if (index < nF)
    {
        resetToDefaults();
        for (auto& kv : factory()[(size_t) index].values)
            setPlain (kv.first, kv.second);
    }
    else
    {
        const auto file = userFiles[index - nF];
        if (auto xml = juce::XmlDocument::parse (file))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            if (tree.hasType (state.state.getType()))
            {
                resetToDefaults();
                for (int i = 0; i < tree.getNumChildren(); ++i)
                {
                    auto child = tree.getChild (i);
                    const auto id = child.getProperty ("id").toString();
                    if (id.isNotEmpty() && child.hasProperty ("value") && ! pid::isGlobal (id))
                        setPlain (id, (float) child.getProperty ("value"));
                }
            }
        }
    }
    currentIndex = index;
    currentName = getNames()[index];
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

    refresh();
    currentName = name;
    currentIndex = getNames().indexOf (name);
    return true;
}

} // namespace tamer
