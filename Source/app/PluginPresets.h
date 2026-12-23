#pragma once

#include <JuceHeader.h>

#include <map>
#include <optional>
#include <vector>

namespace plectrify::presets
{

/** One sound a plugin offers: a program from the list it publishes to hosts,
    or a .vstpreset file made for it. */
struct Preset
{
    juce::String name, group;
    int program = -1;      ///< its place in the plugin's own list, or -1 for a file
    juce::File file;
};

using Files = std::map<int, std::vector<Preset>>;   ///< by PluginDescription::uniqueId

/** Where VST3 presets live on this system. */
juce::Array<juce::File> folders();

/** The plugin a .vstpreset belongs to, as the hash JUCE puts in
    PluginDescription::uniqueId; nothing when the header is not one. Needs only
    the first 48 bytes. */
std::optional<int> ownerOf (const void* header, size_t size);

/** Every preset file under `roots`, sorted by folder then name. Reads each
    file's header, so not for the message thread. */
Files findFiles (const juce::Array<juce::File>& roots);

/** A preset file's contents as the state JUCE's VST3 host restores, so that
    loading one takes the same path as loading a rig. JUCE's own setPreset
    leaves every parameter's cached value at the old sound. Empty when the file
    is damaged or holds no component state. */
juce::MemoryBlock stateFrom (const juce::MemoryBlock& file);

/** The list the plugin publishes. Empty for the many that report a single
    unnamed program because the format makes them report something. */
std::vector<Preset> programsOf (juce::AudioProcessor&);

} // namespace plectrify::presets
