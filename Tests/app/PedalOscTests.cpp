#include <JuceHeader.h>
#include "PedalOsc.h"

#include <cstdio>

using namespace plectrify::pedalosc;

static int failures = 0;
static void expect (bool ok, const char* what)
{
    if (! ok) { ++failures; std::printf ("FAILED: %s\n", what); }
}

int main()
{
    const Message m { "/pistomp/gp/pinfo", {} };
    const auto packet = encode ({ m.address, { 2, 7, juce::String::fromUTF8 ("Tr\xc3\xa9molo"), 0.25, juce::String(), 1 } });
    expect (packet.getSize() % 4 == 0, "a packet is a multiple of four bytes");

    std::vector<Message> out;
    decode (packet.getData(), packet.getSize(), out);
    expect (out.size() == 1 && out[0].address == m.address && out[0].args.size() == 6, "one message comes back whole");
    if (out.size() == 1 && out[0].args.size() == 6)
    {
        expect (out[0].intArg (0) == 2 && out[0].intArg (1) == 7 && out[0].intArg (5) == 1, "ints survive");
        expect (out[0].args[2].toString() == juce::String::fromUTF8 ("Tr\xc3\xa9molo"), "text survives, accents too");
        expect (std::abs (out[0].floatArg (3) - 0.25f) < 1.0e-6f, "floats survive");
        expect (out[0].args[4].toString().isEmpty(), "an empty string is kept");
    }

    // Every string length, so each padding case is met.
    for (int n = 0; n < 9; ++n)
    {
        out.clear();
        const auto p = encode ({ "/a", { juce::String::repeatedString ("x", n), 5 } });
        decode (p.getData(), p.getSize(), out);
        expect (out.size() == 1 && out[0].args.size() == 2 && out[0].intArg (1) == 5, "padding");
    }

    out.clear();
    const auto both = bundle ({ encode ({ "/one", { 1 } }), encode ({ "/two", { 0.5 } }) });
    decode (both.getData(), both.getSize(), out);
    expect (out.size() == 2 && out[1].address == "/two", "a bundle is its messages in order");

    // Cut short anywhere, and scribbled on: never a crash, never a read past the end.
    for (size_t n = 0; n <= both.getSize(); ++n)
    {
        juce::MemoryBlock part (both.getData(), n);
        out.clear();
        decode (part.getData(), part.getSize(), out);
    }
    juce::Random random (42);
    for (int i = 0; i < 20000; ++i)
    {
        juce::MemoryBlock bad (both);
        for (int k = 0; k < 6; ++k)
            bad[(int) random.nextInt ((int) bad.getSize())] = (char) random.nextInt (256);
        out.clear();
        decode (bad.getData(), bad.getSize(), out);
    }

    std::printf (failures == 0 ? "Pedal OSC tests passed\n" : "%d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
