#pragma once

#include <JuceHeader.h>

#include <vector>

/**
    Just enough OSC (Open Sound Control 1.0) for the pi-Stomp link: messages
    with int, float and string arguments, and flat bundles of them. Written out
    here rather than pulling in juce_osc, whose encoder and parser are not
    usable apart from its own socket classes.

    Header-only and free of any app state, so it is tested on its own
    (Tests/app/PedalOscTests.cpp).
*/
namespace plectrify::pedalosc
{

struct Message
{
    juce::String address;
    std::vector<juce::var> args;

    int intArg (size_t i, int fallback = 0) const
    {
        return i < args.size() && ! args[i].isString() ? (int) args[i] : fallback;
    }
    float floatArg (size_t i, float fallback = 0.0f) const
    {
        return i < args.size() && ! args[i].isString() ? (float) (double) args[i] : fallback;
    }
};

inline void writePadded (juce::MemoryOutputStream& out, const juce::String& text)
{
    const auto length = text.getNumBytesAsUTF8();
    out.write (text.toRawUTF8(), length);
    // At least one terminator, then up to the next multiple of four.
    out.writeRepeatedByte (0, 4 - length % 4);
}

/** int and bool become 'i', double 'f', everything else 's'. */
inline juce::MemoryBlock encode (const Message& message)
{
    juce::MemoryOutputStream out;
    writePadded (out, message.address);

    juce::String tags (",");
    for (const auto& arg : message.args)
        tags << (arg.isInt() || arg.isInt64() || arg.isBool() ? "i" : arg.isDouble() ? "f" : "s");
    writePadded (out, tags);

    for (const auto& arg : message.args)
    {
        if (arg.isInt() || arg.isInt64() || arg.isBool())
            out.writeIntBigEndian ((int) arg);
        else if (arg.isDouble())
            out.writeFloatBigEndian ((float) (double) arg);
        else
            writePadded (out, arg.toString());
    }
    return out.getMemoryBlock();
}

/** Wraps already-encoded messages in one immediate bundle. */
inline juce::MemoryBlock bundle (const std::vector<juce::MemoryBlock>& messages)
{
    juce::MemoryOutputStream out;
    writePadded (out, "#bundle");
    out.writeInt64BigEndian (1);
    for (const auto& m : messages)
    {
        out.writeIntBigEndian ((int) m.getSize());
        out.write (m.getData(), m.getSize());
    }
    return out.getMemoryBlock();
}

/** Appends every message in the packet to `result`. Anything malformed ends
    the parse with what was read so far: this is input from a network. */
inline void decode (const void* data, size_t size, std::vector<Message>& result, int depth = 0)
{
    const auto* bytes = static_cast<const char*> (data);
    size_t pos = 0;

    const auto readString = [&] (juce::String& text) -> bool
    {
        auto end = pos;
        while (end < size && bytes[end] != 0)
            ++end;
        if (end >= size)
            return false;
        text = juce::String::fromUTF8 (bytes + pos, (int) (end - pos));
        pos = end + (4 - (end % 4));
        return pos <= size;
    };

    if (size >= 16 && std::memcmp (bytes, "#bundle", 8) == 0)
    {
        if (depth > 3)
            return;
        pos = 16;
        while (pos + 4 <= size)
        {
            const auto length = (size_t) juce::ByteOrder::bigEndianInt (bytes + pos);
            pos += 4;
            if (length == 0 || length > size - pos)
                return;
            decode (bytes + pos, length, result, depth + 1);
            pos += length;
        }
        return;
    }

    Message message;
    juce::String tags;
    if (! readString (message.address) || ! message.address.startsWithChar ('/'))
        return;
    if (pos < size && ! readString (tags))
        return;

    for (int i = 1; i < tags.length(); ++i)
    {
        const auto tag = tags[i];
        if (tag == 'i' || tag == 'f')
        {
            if (pos + 4 > size)
                return;
            const auto raw = juce::ByteOrder::bigEndianInt (bytes + pos);
            pos += 4;
            if (tag == 'i')
                message.args.emplace_back ((int) raw);
            else
            {
                float value;
                std::memcpy (&value, &raw, sizeof (value));
                // A NaN would travel straight into a plugin parameter.
                message.args.emplace_back ((double) (std::isfinite (value) ? value : 0.0f));
            }
        }
        else if (tag == 's')
        {
            juce::String text;
            if (! readString (text))
                return;
            message.args.emplace_back (text);
        }
        else
            return;
    }
    result.push_back (std::move (message));
}

} // namespace plectrify::pedalosc
