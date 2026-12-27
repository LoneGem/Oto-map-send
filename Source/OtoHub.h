#pragma once
#include <juce_core/juce_core.h>
#include <memory>
#include <vector>

/*  One hub per host process, shared by every Oto-map Send instance
    (juce::SharedResourcePointer creates it with the first instance and
    deletes it with the last). It serves the analysis of all instances to the
    Oto-map web page as Server-Sent Events on http://127.0.0.1:47310/stream.
    Only numbers leave the plugin, never audio, and only to this computer.  */
class OtoHub
{
public:
    static constexpr int port = 47310;
    static constexpr int framesPerSecond = 20;

    struct Source
    {
        virtual ~Source() = default;
        virtual juce::String getSourceId() const = 0;
        virtual juce::String getDisplayName() const = 0;
        virtual juce::String getGroupId() const = 0;
        virtual juce::String analyseToJson() = 0;   // called on the hub thread
        virtual juce::String controlsJson() { return "{}"; }                 // current control values, e.g. {"pan":0.2}
        virtual void remoteSet (const juce::String& /*key*/, float /*v*/) {}   // from the page; hub thread
    };

    OtoHub();
    ~OtoHub();

    void add (Source* s);
    void remove (Source* s);

    bool isServing() const noexcept     { return serving.load(); }

    /* pairing: the page must send this code; it is kept on disk so a page stays paired across sessions */
    juce::String getPairingCode() const;
    void newPairingCode();
    bool checkCode (const juce::String& given);
    bool isLockedOut() const;
    int  getNumClients() const noexcept { return numClients.load(); }

    /* builds one frame of JSON for all sources (public for tests) */
    juce::String buildFrame();

    /* applies a control change from the page to the source with this id; false if unknown */
    bool applyRemote (const juce::String& sourceId, const juce::String& key, float value);

private:
    class ServerThread;
    class BroadcastThread;

    void acceptClient (std::unique_ptr<juce::StreamingSocket> s);
    void broadcast (const juce::String& frame);

    juce::CriticalSection sourceLock, clientLock, codeLock;
    juce::String pairingCode;
    int failures = 0;
    juce::uint32 lockUntil = 0;
    juce::Array<Source*> sources;
    std::vector<std::unique_ptr<juce::StreamingSocket>> clients;
    std::atomic<bool> serving { false };
    std::atomic<int> numClients { 0 };

    std::unique_ptr<ServerThread> server;
    std::unique_ptr<BroadcastThread> broadcaster;

    JUCE_DECLARE_NON_COPYABLE (OtoHub)
};
