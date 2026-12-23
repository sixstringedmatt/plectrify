#include "PluginPresets.h"

namespace plectrify::presets
{

namespace
{
    constexpr size_t headerBytes = 48;            // "VST3", version, class id, list offset
    constexpr size_t classIdAt = 8, listOffsetAt = 40;
    constexpr juce::int64 largestFile = 64 * 1024 * 1024;
    constexpr int mostFiles = 20000, mostPrograms = 2000;

    bool hasTag (const char* data, const char* tag) { return std::memcmp (data, tag, 4) == 0; }
}

juce::Array<juce::File> folders()
{
    using F = juce::File;
   #if JUCE_WINDOWS
    return { F::getSpecialLocation (F::userDocumentsDirectory).getChildFile ("VST3 Presets"),
             F::getSpecialLocation (F::userApplicationDataDirectory).getChildFile ("VST3 Presets"),
             F::getSpecialLocation (F::commonApplicationDataDirectory).getChildFile ("VST3 Presets") };
   #elif JUCE_MAC
    return { F ("~/Library/Audio/Presets"), F ("/Library/Audio/Presets") };
   #else
    return { F ("~/.vst3/presets"), F ("/usr/share/vst3/presets"), F ("/usr/local/share/vst3/presets") };
   #endif
}

std::optional<int> ownerOf (const void* header, size_t size)
{
    const auto* data = static_cast<const char*> (header);
    if (data == nullptr || size < headerBytes || ! hasTag (data, "VST3"))
        return {};

    // The class id is written as 32 hex digits; JUCE hashes it as four words.
    const juce::String id (juce::CharPointer_ASCII (data + classIdAt), 32);
    if (id.length() != 32 || ! id.containsOnly ("0123456789abcdefABCDEF"))
        return {};
    juce::uint32 hash = 0;
    for (int word = 0; word < 4; ++word)
        hash = hash * 31 + (juce::uint32) id.substring (word * 8, word * 8 + 8).getHexValue32();
    return (int) hash;
}

Files findFiles (const juce::Array<juce::File>& roots)
{
    Files found;
    int seen = 0;
    for (const auto& root : roots)
    {
        if (! root.isDirectory())
            continue;
        for (const auto& entry : juce::RangedDirectoryIterator (root, true, "*.vstpreset", juce::File::findFiles))
        {
            if (++seen > mostFiles)
                break;
            const auto file = entry.getFile();
            char header[headerBytes] = {};
            juce::FileInputStream in (file);
            if (in.failedToOpen() || in.read (header, (int) headerBytes) != (int) headerBytes)
                continue;
            if (const auto owner = ownerOf (header, headerBytes))
            {
                // <root>/<company>/<plugin>/<any folders>/<name>.vstpreset
                auto parts = juce::StringArray::fromTokens (
                    file.getParentDirectory().getRelativePathFrom (root).replaceCharacter ('\\', '/'), "/", {});
                parts.removeRange (0, 2);
                Preset preset;
                preset.name = file.getFileNameWithoutExtension();
                preset.group = parts.joinIntoString (" / ");
                preset.file = file;
                found[*owner].push_back (std::move (preset));
            }
        }
    }
    for (auto& [owner, list] : found)
        std::stable_sort (list.begin(), list.end(), [] (const Preset& a, const Preset& b)
        {
            const auto byGroup = a.group.compareNatural (b.group);
            return byGroup != 0 ? byGroup < 0 : a.name.compareNatural (b.name) < 0;
        });
    return found;
}

juce::MemoryBlock stateFrom (const juce::MemoryBlock& file)
{
    const auto size = (juce::int64) file.getSize();
    const auto* data = static_cast<const char*> (file.getData());
    if (size > largestFile || ! ownerOf (data, file.getSize()))
        return {};

    const auto listAt = (juce::int64) juce::ByteOrder::littleEndianInt64 (data + listOffsetAt);
    if (listAt < (juce::int64) headerBytes || listAt > size - 8 || ! hasTag (data + listAt, "List"))
        return {};
    const auto count = (int) juce::ByteOrder::littleEndianInt (data + listAt + 4);

    juce::XmlElement state ("VST3PluginState");
    bool hasComponent = false;
    for (int i = 0; i < juce::jlimit (0, 128, count); ++i)
    {
        const auto at = listAt + 8 + (juce::int64) i * 20;
        if (at > size - 20)
            return {};
        const auto offset = (juce::int64) juce::ByteOrder::littleEndianInt64 (data + at + 4);
        const auto length = (juce::int64) juce::ByteOrder::littleEndianInt64 (data + at + 12);
        if (offset < 0 || length < 0 || length > size || offset > size - length)
            return {};

        const bool component = hasTag (data + at, "Comp");
        if (! component && ! hasTag (data + at, "Cont"))
            continue;
        hasComponent = hasComponent || component;
        const juce::MemoryBlock chunk (data + offset, (size_t) length);
        state.createNewChildElement (component ? "IComponent" : "IEditController")
            ->addTextElement (chunk.toBase64Encoding());
    }

    juce::MemoryBlock result;
    if (hasComponent)
        juce::AudioProcessor::copyXmlToBinary (state, result);
    return result;
}

std::vector<Preset> programsOf (juce::AudioProcessor& plugin)
{
    const auto count = juce::jmin (mostPrograms, plugin.getNumPrograms());
    if (count < 2)
        return {};

    std::vector<Preset> list;
    juce::StringArray different;
    for (int i = 0; i < count; ++i)
    {
        Preset preset;
        preset.name = plugin.getProgramName (i).trim();
        preset.program = i;
        if (preset.name.isNotEmpty())
            different.addIfNotAlreadyThere (preset.name);
        else
            preset.name = "Preset " + juce::String (i + 1);
        list.push_back (std::move (preset));
    }
    // Sixteen copies of "Default" is a plugin filling in a form.
    return different.size() > 1 ? list : std::vector<Preset>();
}

} // namespace plectrify::presets
