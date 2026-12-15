#include "OtoHub.h"

#if JUCE_MAC || JUCE_IOS
 #include <sys/socket.h>
#endif

namespace
{
    const char* corsHeaders =
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, OPTIONS\r\n"
        "Access-Control-Allow-Headers: *\r\n"
        "Access-Control-Allow-Private-Network: true\r\n";

    bool writeAll (juce::StreamingSocket& s, const juce::String& text)
    {
        const auto utf8 = text.toRawUTF8();
        const int total = (int) std::strlen (utf8);
        int done = 0;
        while (done < total)
        {
            const int r = s.write (utf8 + done, total - done);
            if (r <= 0) return false;
            done += r;
        }
        return true;
    }

    void noSigPipe (juce::StreamingSocket& s)
    {
       #if JUCE_MAC || JUCE_IOS
        int one = 1;   // a browser closing its tab must never take the DAW down with SIGPIPE
        setsockopt (s.getRawSocketHandle(), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
       #else
        juce::ignoreUnused (s);
       #endif
    }
}

//==============================================================================
class OtoHub::ServerThread : public juce::Thread
{
public:
    explicit ServerThread (OtoHub& h) : juce::Thread ("Oto-map Send server"), hub (h) {}

    void stop()
    {
        signalThreadShouldExit();
        listener.close();            // unblocks waitForNextConnection
        stopThread (3000);
    }

    void run() override
    {
        while (! threadShouldExit())
        {
            if (! listener.isConnected() && ! listener.createListener (OtoHub::port, "127.0.0.1"))
            {
                hub.serving = false;  // port busy (e.g. another DAW already serves): try again later
                wait (2000);
                continue;
            }
            hub.serving = true;

            std::unique_ptr<juce::StreamingSocket> s (listener.waitForNextConnection());
            if (s == nullptr) { if (! threadShouldExit()) wait (200); continue; }
            noSigPipe (*s);
            handle (std::move (s));
        }
        hub.serving = false;
    }

private:
    void handle (std::unique_ptr<juce::StreamingSocket> s)
    {
        if (s->waitUntilReady (true, 1500) != 1) return;
        char buf[4096] = {};
        const int n = s->read (buf, (int) sizeof (buf) - 1, false);
        if (n <= 0) return;
        const juce::String req (juce::CharPointer_UTF8 (buf), (size_t) n);
        const auto firstLine = req.upToFirstOccurrenceOf ("\r\n", false, false);

        if (firstLine.startsWith ("OPTIONS"))
        {
            writeAll (*s, juce::String ("HTTP/1.1 204 No Content\r\n") + corsHeaders + "Content-Length: 0\r\nConnection: close\r\n\r\n");
            return;
        }
        if (firstLine.startsWith ("GET /stream"))
        {
            if (writeAll (*s, juce::String ("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\nConnection: keep-alive\r\n")
                                  + corsHeaders + "\r\n: oto-map send\n\n"))
                hub.acceptClient (std::move (s));
            return;
        }
        const juce::String body = "Oto-map Send is running. Open the Oto-map page and press the plugin button.\n";
        writeAll (*s, juce::String ("HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n") + corsHeaders
                          + "Content-Length: " + juce::String ((int) body.getNumBytesAsUTF8()) + "\r\nConnection: close\r\n\r\n" + body);
    }

    OtoHub& hub;
    juce::StreamingSocket listener;
};

//==============================================================================
class OtoHub::BroadcastThread : public juce::Thread
{
public:
    explicit BroadcastThread (OtoHub& h) : juce::Thread ("Oto-map Send analysis"), hub (h) {}

    void run() override
    {
        const int periodMs = 1000 / OtoHub::framesPerSecond;
        while (! threadShouldExit())
        {
            const auto t0 = juce::Time::getMillisecondCounter();
            if (hub.getNumClients() > 0)
                hub.broadcast ("data: " + hub.buildFrame() + "\n\n");
            const int spent = (int) (juce::Time::getMillisecondCounter() - t0);
            wait (juce::jmax (5, periodMs - spent));
        }
    }

private:
    OtoHub& hub;
};

//==============================================================================
OtoHub::OtoHub()
{
    server = std::make_unique<ServerThread> (*this);
    broadcaster = std::make_unique<BroadcastThread> (*this);
    server->startThread();
    broadcaster->startThread();
}

OtoHub::~OtoHub()
{
    broadcaster->stopThread (3000);
    server->stop();
    const juce::ScopedLock sl (clientLock);
    clients.clear();
}

void OtoHub::add (Source* s)
{
    const juce::ScopedLock sl (sourceLock);
    sources.addIfNotAlreadyThere (s);
}

void OtoHub::remove (Source* s)
{
    const juce::ScopedLock sl (sourceLock);   // waits for a frame in progress, so s is never used after this returns
    sources.removeFirstMatchingValue (s);
}

juce::String OtoHub::buildFrame()
{
    juce::String out;
    out.preallocateBytes (16384);
    out << "{\"v\":1,\"tracks\":[";
    const juce::ScopedLock sl (sourceLock);
    for (int i = 0; i < sources.size(); ++i)
    {
        auto* s = sources.getUnchecked (i);
        if (i) out << ",";
        out << "{\"id\":" << juce::JSON::toString (s->getSourceId())
            << ",\"name\":" << juce::JSON::toString (s->getDisplayName())
            << ",\"group\":" << juce::JSON::toString (s->getGroupId())
            << "," << s->analyseToJson() << "}";
    }
    out << "]}";
    return out;
}

void OtoHub::acceptClient (std::unique_ptr<juce::StreamingSocket> s)
{
    const juce::ScopedLock sl (clientLock);
    if (clients.size() >= 8) clients.erase (clients.begin());   // keep it bounded
    clients.push_back (std::move (s));
    numClients = (int) clients.size();
}

void OtoHub::broadcast (const juce::String& frame)
{
    const juce::ScopedLock sl (clientLock);
    for (auto it = clients.begin(); it != clients.end();)
    {
        auto& c = **it;
        const bool ok = c.isConnected() && c.waitUntilReady (false, 50) == 1 && writeAll (c, frame);
        it = ok ? std::next (it) : clients.erase (it);
    }
    numClients = (int) clients.size();
}
