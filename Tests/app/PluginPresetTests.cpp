#include <JuceHeader.h>
#include "PluginPresets.h"

#include <iostream>

namespace
{
int failures = 0;
void check (bool ok, const char* what)
{
    if (! ok)
    {
        ++failures;
        std::cerr << "FAILED: " << what << "\n";
    }
}

const juce::String classId ("ABCDEF019182FAEB547474745472633200000000");

juce::MemoryBlock makePreset (const juce::String& component, const juce::String& controller)
{
    juce::MemoryOutputStream out;
    out.write ("VST3", 4);
    out.writeInt (1);
    out.write (classId.toRawUTF8(), 32);
    const auto listAt = 48 + (int) component.length() + (int) controller.length();
    out.writeInt64 (listAt);
    out.write (component.toRawUTF8(), (size_t) component.length());
    out.write (controller.toRawUTF8(), (size_t) controller.length());
    out.write ("List", 4);
    out.writeInt (2);
    out.write ("Comp", 4);
    out.writeInt64 (48);
    out.writeInt64 (component.length());
    out.write ("Cont", 4);
    out.writeInt64 (48 + component.length());
    out.writeInt64 (controller.length());
    return out.getMemoryBlock();
}

struct Programs : juce::AudioProcessor
{
    juce::StringArray names;
    const juce::String getName() const override { return "P"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return names.size(); }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int i) override { return names[i]; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
};
}

int main()
{
    using namespace plectrify::presets;
    const auto good = makePreset ("component", "controller");

    juce::uint32 hash = 0;
    for (const auto word : { 0xABCDEF01u, 0x9182FAEBu, 0x54747474u, 0x54726332u })
        hash = hash * 31 + word;
    check (ownerOf (good.getData(), good.getSize()) == (int) hash, "owner is JUCE's hash of the class id");
    check (! ownerOf (good.getData(), 47), "a short header has no owner");
    check (! ownerOf ("RIFFxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", 48), "nor does another format");

    const auto state = stateFrom (good);
    const auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    check (xml != nullptr && xml->hasTagName ("VST3PluginState"), "state is what JUCE's host restores");
    if (xml != nullptr)
    {
        juce::MemoryBlock chunk;
        chunk.fromBase64Encoding (xml->getChildElementAllSubText ("IComponent", {}));
        check (chunk.toString() == "component", "component chunk survives");
        chunk.fromBase64Encoding (xml->getChildElementAllSubText ("IEditController", {}));
        check (chunk.toString() == "controller", "controller chunk survives");
    }

    // Every truncation, and every byte of the table set to its worst.
    for (size_t size = 0; size < good.getSize(); ++size)
        check (stateFrom (juce::MemoryBlock (good.getData(), size)).isEmpty(), "a cut-short file is refused");
    for (size_t at = 40; at < good.getSize(); ++at)
        for (const auto value : { 0x00, 0x7f, 0xff })
        {
            auto bad = good;
            bad[at] = (char) value;
            stateFrom (bad);   // must not read outside the block
        }

    const auto root = juce::File::createTempFile ("presets");
    const auto folder = root.getChildFile ("Company/Plugin/Big Rooms");
    folder.createDirectory();
    folder.getChildFile ("Hall 10.vstpreset").replaceWithData (good.getData(), good.getSize());
    folder.getChildFile ("Hall 2.vstpreset").replaceWithData (good.getData(), good.getSize());
    folder.getChildFile ("junk.vstpreset").replaceWithText ("junk");
    root.getChildFile ("Company/Plugin/Init.vstpreset").replaceWithData (good.getData(), good.getSize());
    const auto found = findFiles ({ root, root.getChildFile ("missing") });
    check (found.size() == 1 && found.count ((int) hash) == 1, "files are filed under their plugin");
    if (found.count ((int) hash) == 1)
    {
        const auto& list = found.at ((int) hash);
        check (list.size() == 3 && list[0].name == "Init" && list[0].group.isEmpty()
                   && list[1].name == "Hall 2" && list[2].name == "Hall 10" && list[2].group == "Big Rooms",
               "sorted by folder, then name as a person would");
    }
    root.deleteRecursively();

    Programs p;
    p.names = { "Default" };
    check (programsOf (p).empty(), "a single program is not a list");
    p.names = { "Default", "Default", "Default" };
    check (programsOf (p).empty(), "nor are copies of one");
    p.names = { "Clean", "", "Lead" };
    check (programsOf (p).size() == 3 && programsOf (p)[1].name == "Preset 2", "an unnamed one gets a number");

    if (failures == 0)
        std::cout << "All plugin preset tests passed\n";
    return failures == 0 ? 0 : 1;
}
