#include "PedalLink.h"
#include "PlectrifyEngine.h"

namespace plectrify
{

namespace
{
    constexpr int tickHz = 20;
    constexpr juce::uint32 goneAfterMs = 16000, greetEveryMs = 2000, quietAfterMs = 7000,
                           reopenEveryMs = 3000, refreshEveryMs = 10000;
    constexpr size_t packetBytes = 1200;          // under one Ethernet frame
    constexpr int packetsPerTick = 4;             // the pedal is a small computer
    constexpr int maxParams = 400, maxChangesPerTick = 40;
    constexpr int maxPresets = 1000, presetsPerMessage = 20;
    // The OUT slider's own range (GainMeter.svelte).
    constexpr float minVolumeDb = -24.0f, maxVolumeDb = 24.0f;

    juce::String shorten (const juce::String& text) { return text.trim().substring (0, 40); }

    juce::String valueText (juce::AudioProcessorParameter& p)
    {
        return p.getCurrentValueAsText().trim().substring (0, 24);
    }

    bool isSwitch (const juce::AudioProcessorParameter& p)
    {
        return p.isBoolean() || (p.isDiscrete() && p.getNumSteps() == 2);
    }

    /** What the pedal can usefully list: settable, and not the placeholder
        parameters some plugins expose by the thousand for MIDI. */
    bool worthListing (juce::AudioPluginInstance& plugin, juce::AudioProcessorParameter& p)
    {
        if (! p.isAutomatable() || &p == plugin.getBypassParameter())
            return false;
        const auto name = p.getName (64);
        return name.trim().isNotEmpty() && ! name.startsWithIgnoreCase ("MIDI CC");
    }
}

PedalLink::Settings PedalLink::Settings::fromVar (const juce::var& v)
{
    Settings s;
    if (v.hasProperty ("enabled"))
        s.enabled = (bool) v["enabled"];
    if (const auto port = (int) v["port"]; port > 0 && port < 65536)
        s.port = port;
    if (const auto port = (int) v["pedalPort"]; port > 0 && port < 65536)
        s.pedalPort = port;
    if (const auto address = v["pedalAddress"].toString().trim(); address.isNotEmpty())
        s.pedalAddress = address;
    return s;
}

PedalLink::PedalLink (PlectrifyEngine& e, Settings s)
    : juce::Thread ("Pedal link"), engine (e), settings (std::move (s))
{
    if (! settings.enabled)
        return;
    openSocket();
    startTimerHz (tickHz);
}

PedalLink::~PedalLink()
{
    stopTimer();
    signalThreadShouldExit();
    if (socket != nullptr)
        socket->shutdown();
    stopThread (2000);
    cancelPendingUpdate();
}

bool PedalLink::isLocalAddress (const juce::String& address)
{
    const auto parts = juce::StringArray::fromTokens (address, ".", {});
    if (parts.size() != 4)
        return false;
    const int a = parts[0].getIntValue(), b = parts[1].getIntValue();
    return a == 127 || a == 10 || (a == 192 && b == 168) || (a == 172 && b >= 16 && b < 32)
        || (a == 169 && b == 254);
}

bool PedalLink::connected() const
{
    return heardFromPeer && juce::Time::getMillisecondCounter() - lastHeardMs < goneAfterMs;
}

void PedalLink::openSocket()
{
    lastOpenMs = juce::Time::getMillisecondCounter();
    auto candidate = std::make_unique<juce::DatagramSocket> (false);
    if (! candidate->bindToPort (settings.port))
        return;   // held by another program (Gig Performer, say): tried again later
    socket = std::move (candidate);
    juce::Logger::writeToLog ("Pedal link: listening on UDP " + juce::String (settings.port));
    startThread();
}

void PedalLink::run()
{
    std::vector<char> buffer (65536);
    while (! threadShouldExit())
    {
        const auto ready = socket->waitUntilReady (true, 250);
        if (threadShouldExit())
            return;
        if (ready == 0)
            continue;

        juce::String address;
        int port = 0;
        const auto size = ready < 0 ? -1
                                    : socket->read (buffer.data(), (int) buffer.size(), false, address, port);
        if (size <= 0)
        {
            // Windows reports the pedal's own port being closed (it is
            // restarting) as an error on our next read. Not ours to give up on.
            wait (20);
            continue;
        }
        if (! isLocalAddress (address))
            continue;

        {
            const juce::ScopedLock lock (incomingLock);
            if (incoming.size() < 256)
                incoming.push_back ({ juce::MemoryBlock (buffer.data(), (size_t) size), address, port });
        }
        // At once rather than on the tick: a footswitch has to feel immediate.
        triggerAsyncUpdate();
    }
}

void PedalLink::handleAsyncUpdate()
{
    std::vector<Incoming> packets;
    {
        const juce::ScopedLock lock (incomingLock);
        packets.swap (incoming);
    }

    for (const auto& packet : packets)
    {
        std::vector<pedalosc::Message> messages;
        pedalosc::decode (packet.data.getData(), packet.data.getSize(), messages);
        for (const auto& message : messages)
        {
            if (! message.address.startsWith ("/pistomp/gp/"))
                continue;

            const bool isNew = ! connected() || peerAddress != packet.address || peerPort != packet.port;
            lastHeardMs = juce::Time::getMillisecondCounter();
            heardFromPeer = true;
            if (isNew)
            {
                peerAddress = packet.address;
                peerPort = packet.port;
                needsSendAll = true;
                juce::Logger::writeToLog ("Pedal link: connected to " + peerAddress);
            }
            handle (message);
        }
    }
    flush (packetsPerTick);
}

void PedalLink::handle (const pedalosc::Message& message)
{
    const auto what = message.address.fromLastOccurrenceOf ("/", false, false);

    const auto moduleAt = [this, &message] () -> const Module*
    {
        const auto id = message.intArg (0, -1);
        return juce::isPositiveAndBelow (id, (int) modules.size()) ? &modules[(size_t) id] : nullptr;
    };
    const auto tellPage = [this, &message] (const char* kind)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("kind", kind);
        o->setProperty ("index", message.intArg (0, -1));
        engine.noteStandbyActivity();
        engine.emit ("pedalCommand", juce::var (o));
    };

    if (what == "sync" || what == "dump")
        needsSendAll = true;
    else if (what == "ping")
        queue ("pong");
    else if (what == "rackspace")
        tellPage ("rig");
    else if (what == "variation")
        tellPage ("scene");
    else if (what == "fullscreen")
    {
        if (onToggleFullscreen != nullptr)
            onToggleFullscreen();
    }
    else if (what == "volume" && ! message.args.empty())
    {
        const auto level = juce::jlimit (0.0f, 1.0f, message.floatArg (0));
        engine.setOutputGainFromPedal (juce::jmap (level, minVolumeDb, maxVolumeDb));
        sendVolume (false);
    }
    else if (what == "bypass" && message.args.size() >= 2)
    {
        // Refused while the rig is parked or loading: say what is true, so the
        // light the pedal switched optimistically goes back.
        if (const auto* m = moduleAt())
            if (! engine.setBypassFromPedal (m->clientId, message.intArg (1) == 0))
                queue ("bypassed", { message.intArg (0), m->bypassed ? 1 : 0 });
    }
    else if ((what == "preset" || what == "presetstep") && message.args.size() >= 2)
    {
        if (const auto* m = moduleAt())
        {
            auto index = message.intArg (1);
            if (what == "presetstep")
            {
                const auto count = (int) engine.presetsOf (m->clientId).size();
                if (count == 0)
                    return;
                const auto from = presetOf (*m);
                const auto delta = index < 0 ? -1 : 1;
                index = from < 0 ? (delta > 0 ? 0 : count - 1) : (from + delta + count) % count;
            }
            // Refused (parked, or a file that will not read): restate the truth.
            if (! engine.loadPreset (m->clientId, index))
                sendPreset (message.intArg (0), modules[(size_t) message.intArg (0)], false);
        }
    }
    else if (what == "param" && message.args.size() >= 3)
    {
        if (const auto* m = moduleAt())
            engine.setParamFromPedal (m->clientId, message.intArg (1), message.floatArg (2));
    }
}

void PedalLink::queue (const juce::String& what, std::vector<juce::var> args)
{
    outgoing.push_back (pedalosc::encode ({ "/pistomp/gp/" + what, std::move (args) }));
}

void PedalLink::flush (int maxPackets)
{
    if (socket == nullptr || peerPort == 0)
    {
        outgoing.clear();
        return;
    }
    for (int sent = 0; sent < maxPackets && ! outgoing.empty(); ++sent)
    {
        std::vector<juce::MemoryBlock> batch;
        size_t bytes = 16;
        while (! outgoing.empty()
               && (batch.empty() || bytes + 4 + outgoing.front().getSize() <= packetBytes))
        {
            bytes += 4 + outgoing.front().getSize();
            batch.push_back (std::move (outgoing.front()));
            outgoing.pop_front();
        }
        const auto packet = pedalosc::bundle (batch);
        socket->write (peerAddress, peerPort, packet.getData(), (int) packet.getSize());
    }
}

void PedalLink::setPageState (const juce::var& state)
{
    page = state;
    // Names and card layouts are part of the signature, so a rename or a newly
    // mapped knob is noticed by the next tick like any other change.
}

juce::String PedalLink::titleOf (const juce::String& clientId, const juce::String& fallback) const
{
    if (auto* list = page["modules"].getArray())
        for (const auto& m : *list)
            if (m["id"].toString() == clientId && m["title"].toString().trim().isNotEmpty())
                return shorten (m["title"].toString());
    return shorten (fallback);
}

juce::String PedalLink::signature() const
{
    juce::String s;
    for (const auto& slot : engine.getRack().getSlots())
        if (! slot.missing)
            s << slot.clientId << '|' << titleOf (slot.clientId, slot.name) << '\n';
    return s + juce::JSON::toString (page["modules"], true);
}

juce::String PedalLink::rigName() const
{
    const auto* names = page["rigs"].getArray();
    const int index = page.hasProperty ("rig") ? (int) page["rig"] : -1;
    const auto name = names != nullptr && juce::isPositiveAndBelow (index, names->size())
                          ? shorten ((*names)[index].toString()) : juce::String();
    return name.isEmpty() ? juce::String ("Unsaved rig") : name;
}

void PedalLink::sendState()
{
    const auto names = [this] (const char* key)
    {
        std::vector<juce::var> list;
        if (auto* a = page[key].getArray())
            for (const auto& name : *a)
                if (list.size() < 60)
                    list.emplace_back (shorten (name.toString()));
        return list;
    };
    const auto rigs = names ("rigs"), scenes = names ("scenes");
    const int rig   = page.hasProperty ("rig")   ? (int) page["rig"]   : -1;
    const int scene = page.hasProperty ("scene") ? (int) page["scene"] : -1;
    const auto nameAt = [] (const std::vector<juce::var>& list, int i) -> juce::var
    {
        return juce::isPositiveAndBelow (i, (int) list.size()) ? list[(size_t) i] : juce::var (juce::String());
    };

    sentRigName = rigName();
    queue ("state", { sentRigName, nameAt (scenes, scene), rig, scene });
    queue ("rackspaces", rigs);
    queue ("variations", scenes);
}

void PedalLink::sendVolume (bool force)
{
    const auto db = engine.getRack().getOutputGainDb();
    const auto level = juce::jlimit (0.0f, 1.0f, juce::jmap (db, minVolumeDb, maxVolumeDb, 0.0f, 1.0f));
    if (! force && std::abs (level - sentVolume) < 0.0005f)
        return;
    sentVolume = level;
    queue ("volume", { (double) level, (db > 0.05f ? "+" : "") + juce::String (db, 1) + " dB" });
}

int PedalLink::presetOf (const Module& m) const
{
    juce::String name, group;
    if (auto* list = page["presets"].getArray())
        for (const auto& p : *list)
            if (p["id"].toString() == m.clientId)
            {
                name = p["name"].toString();
                group = p["group"].toString();
            }
    return engine.presetIndex (m.clientId, name, group);
}

void PedalLink::sendPreset (int id, Module& m, bool withNames)
{
    const auto& list = engine.presetsOf (m.clientId);
    m.presetCount = (int) list.size();
    m.preset = presetOf (m);
    queue ("presets", { id, juce::jmin (maxPresets, m.presetCount), m.preset,
                        m.preset >= 0 ? shorten (list[(size_t) m.preset].name) : juce::String() });
    if (! withNames)
        return;
    for (int start = 0; start < juce::jmin (maxPresets, m.presetCount); start += presetsPerMessage)
    {
        std::vector<juce::var> names { id, start };
        for (int i = start; i < juce::jmin (maxPresets, m.presetCount, start + presetsPerMessage); ++i)
            names.emplace_back (shorten (list[(size_t) i].name));
        queue ("presetnames", std::move (names));
    }
}

void PedalLink::sendAll()
{
    needsSendAll = false;
    outgoing.clear();
    modules.clear();
    sentSignature = seenSignature = signature();
    sentState = juce::JSON::toString (page, true);
    lastRefreshMs = juce::Time::getMillisecondCounter();

    sendState();
    sendVolume (true);

    auto& rack = engine.getRack();
    for (const auto& slot : rack.getSlots())
        if (! slot.missing && rack.getPluginInstance (slot.nodeID) != nullptr)
        {
            Module m;
            m.clientId = slot.clientId;
            m.name = titleOf (slot.clientId, slot.name);
            m.bypassed = slot.bypassed;
            modules.push_back (std::move (m));
        }

    queue ("clear", { (int) modules.size() });

    // Every name first, then the settings: the pedal can draw the chain and
    // light its switches before the long lists have arrived.
    std::vector<std::vector<int>> cards (modules.size());
    std::vector<std::map<int, juce::String>> labels (modules.size());
    for (size_t id = 0; id < modules.size(); ++id)
    {
        queue ("plugin", { (int) id, modules[id].name, modules[id].bypassed ? 1 : 0, 0 });
        if (auto* list = page["modules"].getArray())
            for (const auto& m : *list)
                if (m["id"].toString() == modules[id].clientId)
                    if (auto* knobs = m["knobs"].getArray())
                        for (const auto& knob : *knobs)
                        {
                            const auto index = (int) knob["index"];
                            cards[id].push_back (index);
                            labels[id][index] = shorten (knob["label"].toString());
                        }
    }

    for (size_t id = 0; id < modules.size(); ++id)
    {
        auto& m = modules[id];
        if (! cards[id].empty())
        {
            std::vector<juce::var> order { (int) id };
            for (const auto index : cards[id])
                if (order.size() < 60)
                    order.emplace_back (index);
            queue ("order", std::move (order));
        }

        juce::AudioPluginInstance* plugin = nullptr;
        for (const auto& slot : rack.getSlots())
            if (slot.clientId == m.clientId)
                plugin = rack.getPluginInstance (slot.nodeID);
        if (plugin == nullptr)
            continue;

        const auto& params = plugin->getParameters();
        const auto add = [&] (int index)
        {
            auto* p = params[index];
            const auto value = p->getValue();
            m.params.push_back ({ index, value });
            const auto label = labels[id].find (index);
            queue ("pinfo", { (int) id, index,
                              label != labels[id].end() && label->second.isNotEmpty()
                                  ? label->second : shorten (p->getName (40)),
                              (double) value, valueText (*p), isSwitch (*p) ? 1 : 0 });
        };
        // The card's own first, so the limit can never cost one of those.
        for (const auto index : cards[id])
            if (juce::isPositiveAndBelow (index, params.size())
                && std::none_of (m.params.begin(), m.params.end(), [index] (const Param& p) { return p.index == index; }))
                add (index);
        for (int index = 0; index < params.size() && (int) m.params.size() < maxParams; ++index)
            if (worthListing (*plugin, *params[index]) && labels[id].count (index) == 0)
                add (index);
    }
    for (size_t id = 0; id < modules.size(); ++id)
        sendPreset ((int) id, modules[id], true);
    queue ("done");
}

void PedalLink::sendChanges()
{
    auto& rack = engine.getRack();
    int budget = maxChangesPerTick;
    for (size_t id = 0; id < modules.size(); ++id)
    {
        auto& m = modules[id];
        for (const auto& slot : rack.getSlots())
        {
            if (slot.clientId != m.clientId)
                continue;
            if (slot.bypassed != m.bypassed)
            {
                m.bypassed = slot.bypassed;
                queue ("bypassed", { (int) id, m.bypassed ? 1 : 0 });
            }

            // The files are found a moment after launch, or were just added.
            if ((int) engine.presetsOf (m.clientId).size() != m.presetCount)
                sendPreset ((int) id, m, true);
            else if (m.presetCount > 0 && presetOf (m) != m.preset)
                sendPreset ((int) id, m, false);

            auto* plugin = rack.getPluginInstance (slot.nodeID);
            if (plugin == nullptr || m.params.empty())
                break;
            const auto& params = plugin->getParameters();
            // Resumes where the last pass stopped, so a plugin with busy
            // readouts cannot keep the settings after them from being sent.
            for (size_t n = 0; n < m.params.size() && budget > 0; ++n)
            {
                auto& known = m.params[m.next];
                m.next = (m.next + 1) % m.params.size();
                if (! juce::isPositiveAndBelow (known.index, params.size()))
                    continue;
                auto* p = params[known.index];
                const auto value = p->getValue();
                if (std::abs (value - known.sent) < 0.0005f)
                    continue;
                known.sent = value;
                --budget;
                queue ("pval", { (int) id, known.index, (double) value, valueText (*p) });
            }
            break;
        }
    }
    sendVolume (false);
}

void PedalLink::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    if (socket == nullptr)
    {
        if (now - lastOpenMs > reopenEveryMs)
            openSocket();
        return;
    }

    if ((! heardFromPeer || now - lastHeardMs > quietAfterMs) && now - lastGreetingMs > greetEveryMs)
    {
        lastGreetingMs = now;
        // Not a /pistomp/gp/ message: the pedal must not take it for an answer
        // and stop asking for the list.
        const auto greeting = pedalosc::encode ({ "/pistomp/hi", {} });
        socket->write (settings.pedalAddress, settings.pedalPort, greeting.getData(), (int) greeting.getSize());
    }

    if (! connected())
        return;

    // Mid-load and in deep standby the rack is empty or half built. The pedal
    // keeps what it has until there is a whole one to describe.
    if (engine.rackIsUnsettled())
    {
        stableTicks = 0;
        flush (packetsPerTick);
        return;
    }

    const auto current = signature();
    if (current != seenSignature)
    {
        seenSignature = current;
        stableTicks = 0;
    }
    else
        ++stableTicks;

    if (needsSendAll || (current != sentSignature && stableTicks >= 2))
        sendAll();
    else if (current == sentSignature)
    {
        if (const auto state = juce::JSON::toString (page, true); state != sentState)
        {
            sentState = state;
            // A new rig name makes the pedal drop its plugin list, so the list
            // has to follow it. A scene is the same list with other values,
            // which go out as changes.
            if (rigName() != sentRigName)
                sendAll();
            else
                sendState();
        }
        sendChanges();

        // UDP promises nothing; the few facts that would be confusing to have
        // wrong on stage are restated now and then.
        if (now - lastRefreshMs > refreshEveryMs)
        {
            lastRefreshMs = now;
            for (size_t id = 0; id < modules.size(); ++id)
                queue ("bypassed", { (int) id, modules[id].bypassed ? 1 : 0 });
            sendVolume (true);
        }
    }
    flush (packetsPerTick);
}

} // namespace plectrify
