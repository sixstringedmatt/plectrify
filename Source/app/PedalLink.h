#pragma once

#include <JuceHeader.h>
#include "PedalOsc.h"

#include <deque>
#include <functional>
#include <memory>
#include <vector>

class PlectrifyEngine;

namespace plectrify
{

/**
    Two-way link to a pi-Stomp pedal running "PC mode", over UDP on the network
    cable between them. Standalone only.

    The pedal shows what the rack holds — plugin names, on/off, every setting
    with the plugin's own value text, the rig and scene names, the output level
    — and its footswitches, encoders and menus act on it. It speaks the
    protocol PC mode already used with Gig Performer (/pistomp/gp/…), so a
    pedal set to that link works here unchanged; the extras (volume, order,
    fullscreen, the switch flag on pinfo) are ignored by one that predates them.

    Plectrify -> pedal
      state s rig s scene i rigIndex i sceneIndex
      rackspaces s…     rig names          variations s…     scene names
      clear i count
      plugin i id s name i bypassed i paramCount
      order i id i…     the settings on the module's card, in card order
      pinfo i id i idx s name f value s text i isSwitch
      pval i id i idx f value s text
      bypassed i id i bypassed
      volume f 0..1 s text
      presets i id i count i current s name     (no list: count 0)
      presetnames i id i start s…
      done, pong
    pedal -> Plectrify
      sync, dump, ping, rackspace i, variation i, param i id i idx f value,
      bypass i id i on, volume f, fullscreen, preset i id i index,
      presetstep i id i delta

    Until the pedal has been heard from, a harmless greeting goes to its usual
    address every couple of seconds. Windows Firewall lets the answers to
    outgoing UDP back in, so this is also what makes the link work with no
    firewall rule. Only private and loopback addresses are listened to.

    Everything but the socket read runs on the message thread. The rack is
    never cached beyond clientIds and last-sent values: instances are looked up
    again on every pass, so a plugin removed between passes is simply gone.
*/
class PedalLink : private juce::Thread,
                  private juce::AsyncUpdater,
                  private juce::Timer
{
public:
    struct Settings
    {
        bool enabled = true;
        int port = 54344;                          ///< listened on here
        juce::String pedalAddress { "192.168.50.2" };
        int pedalPort = 9000;                      ///< the pedal's listen_port

        /** pedal.json in the data root; a missing file or key is its default. */
        static Settings fromVar (const juce::var&);
    };

    PedalLink (PlectrifyEngine&, Settings);
    ~PedalLink() override;

    /** The page's half of the picture: rig and scene names, and what each
        module's card is called and shows. See EngineBridge.sendPedalState. */
    void setPageState (const juce::var&);

    /** The pedal asked to enter or leave fullscreen. */
    std::function<void()> onToggleFullscreen;

    static bool isLocalAddress (const juce::String& address);

private:
    struct Param { int index = 0; float sent = 0.0f; };
    struct Module
    {
        juce::String clientId, name;
        bool bypassed = false;
        std::vector<Param> params;
        size_t next = 0;       // where the value scan resumes
        int presetCount = 0, preset = -1;
    };
    struct Incoming { juce::MemoryBlock data; juce::String address; int port = 0; };

    void run() override;                 // socket reads
    void handleAsyncUpdate() override;   // packets, on the message thread
    void timerCallback() override;       // greeting, changes, pacing

    void openSocket();
    void handle (const pedalosc::Message&);
    void queue (const juce::String& what, std::vector<juce::var> args = {});
    void flush (int maxPackets);
    void sendAll();
    void sendState();
    void sendChanges();
    void sendVolume (bool force);
    void sendPreset (int id, Module&, bool withNames);
    int presetOf (const Module&) const;
    juce::String signature() const;
    juce::String rigName() const;
    juce::String titleOf (const juce::String& clientId, const juce::String& fallback) const;
    bool connected() const;

    PlectrifyEngine& engine;
    const Settings settings;

    std::unique_ptr<juce::DatagramSocket> socket;
    juce::CriticalSection incomingLock;
    std::vector<Incoming> incoming;

    juce::String peerAddress;
    int peerPort = 0;
    juce::uint32 lastHeardMs = 0, lastGreetingMs = 0, lastOpenMs = 0, lastRefreshMs = 0;
    bool heardFromPeer = false;

    juce::var page;
    std::vector<Module> modules;
    juce::String sentSignature, seenSignature, sentState, sentRigName;
    int stableTicks = 0;
    bool needsSendAll = false;
    float sentVolume = -1.0f;
    std::deque<juce::MemoryBlock> outgoing;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PedalLink)
};

} // namespace plectrify
