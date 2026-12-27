#include "OtoHub.h"

#if JUCE_MAC || JUCE_IOS
 #include <sys/socket.h>
#endif

namespace
{
    /* Pages allowed to talk to the plug-in. Anything else is refused, and even these need the pairing code.
       "null" is what a page opened from a file on disk sends; the code is what protects that case. */
    const char* allowedOrigins[] = { "https://lonegem.github.io", "http://localhost", "http://127.0.0.1", "null" };

    bool originAllowed (const juce::String& origin)
    {
        if (origin.isEmpty()) return true;   // not a browser page (curl, tests): the pairing code still applies
        for (auto* o : allowedOrigins)
            if (origin == o || (juce::String (o).startsWith ("http://") && origin.startsWith (juce::String (o) + ":")))
                return true;
        return false;
    }

    juce::String corsFor (const juce::String& origin)
    {
        return (origin.isNotEmpty() ? "Access-Control-Allow-Origin: " + origin + "\r\nVary: Origin\r\n" : juce::String())
             + "Access-Control-Allow-Methods: GET, OPTIONS\r\n"
               "Access-Control-Allow-Headers: *\r\n"
               "Access-Control-Allow-Private-Network: true\r\n";
    }

    juce::String header (const juce::String& req, const juce::String& name)
    {
        for (auto& line : juce::StringArray::fromLines (req))
            if (line.startsWithIgnoreCase (name + ":"))
                return line.fromFirstOccurrenceOf (":", false, false).trim();
        return {};
    }

    juce::StringPairArray queryOf (const juce::String& firstLine)
    {
        juce::StringPairArray kv;
        const auto target = firstLine.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
        for (auto& part : juce::StringArray::fromTokens (target.fromFirstOccurrenceOf ("?", false, false), "&", ""))
        {
            const auto k = juce::URL::removeEscapeChars (part.upToFirstOccurrenceOf ("=", false, false));
            if (k.isNotEmpty()) kv.set (k, juce::URL::removeEscapeChars (part.fromFirstOccurrenceOf ("=", false, false)));
        }
        return kv;
    }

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
        const auto origin = header (req, "Origin");

        const auto reply = [&s] (const char* status, const juce::String& cors, const juce::String& body = {})
        {
            writeAll (*s, juce::String ("HTTP/1.1 ") + status + "\r\n" + cors
                              + "Content-Type: text/plain; charset=utf-8\r\nContent-Length: " + juce::String ((int) body.getNumBytesAsUTF8())
                              + "\r\nConnection: close\r\n\r\n" + body);
        };

        /* 1. DNS rebinding guard: only requests addressed to this computer by its loopback name */
        const auto host = header (req, "Host").upToFirstOccurrenceOf (":", false, false);
        if (host != "127.0.0.1" && host != "localhost") { reply ("403 Forbidden", {}, "bad host\n"); return; }

        /* 2. only the Oto-map page may ask (other web sites are refused before anything else happens) */
        if (! originAllowed (origin)) { reply ("403 Forbidden", {}, "origin not allowed\n"); return; }
        /* a browser request with no Origin is an <img>/<script>/link load from some page: refuse it outright,
           so other web sites cannot even use up the wrong-code attempts and lock the real page out */
        if (origin.isEmpty() && header (req, "Sec-Fetch-Mode").isNotEmpty()) { reply ("403 Forbidden", {}, "origin required\n"); return; }
        const auto cors = corsFor (origin);

        if (firstLine.startsWith ("OPTIONS")) { reply ("204 No Content", cors); return; }

        const bool isSet = firstLine.startsWith ("GET /set?"), isStream = firstLine.startsWith ("GET /stream"), isPing = firstLine.startsWith ("GET /ping");
        if (! (isSet || isStream || isPing))
        {
            reply ("200 OK", cors, "Oto-map Send is running. Open the Oto-map page, press the plug-in button and enter the code shown in the plug-in.\n");
            return;
        }

        /* 3. pairing code shown in the plug-in window; repeated wrong codes lock the door for a while */
        auto kv = queryOf (firstLine);
        if (hub.isLockedOut()) { reply ("429 Too Many Requests", cors, "locked\n"); return; }
        if (! hub.checkCode (kv["key"])) { reply ("403 Forbidden", cors, "wrong code\n"); return; }

        if (isPing) { reply ("204 No Content", cors); return; }

        if (isSet)
        {
            /* GET /set?key=<code>&id=<id>&pan=<-1..1>&gain=<dB> */
            const auto id = kv["id"];
            bool ok = id.isNotEmpty();
            for (auto& k : kv.getAllKeys())
                if (k == "pan" || k == "gain")
                    ok = hub.applyRemote (id, k, kv[k].getFloatValue()) && ok;
            reply (ok ? "204 No Content" : "404 Not Found", cors);
            return;
        }

        if (writeAll (*s, juce::String ("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\nConnection: keep-alive\r\n")
                              + cors + "\r\n: oto-map send\n\n"))
            hub.acceptClient (std::move (s));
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
static juce::File codeFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Oto-map Send").getChildFile ("pairing-code.txt");
}

static juce::String makeCode()
{
    /* 8 characters from an alphabet without look-alikes (no 0/O, 1/I/L): about 40 bits */
    const char* abc = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";
    juce::Random r (juce::Time::getHighResolutionTicks() ^ (juce::int64) juce::Random::getSystemRandom().nextInt64());
    juce::String c;
    for (int i = 0; i < 8; ++i) c << juce::String::charToString ((juce::juce_wchar) abc[r.nextInt ((int) std::strlen (abc))]);
    return c;
}

juce::String OtoHub::getPairingCode() const { const juce::ScopedLock sl (codeLock); return pairingCode; }

void OtoHub::newPairingCode()
{
    const auto c = makeCode();
    { const juce::ScopedLock sl (codeLock); pairingCode = c; }
    codeFile().getParentDirectory().createDirectory();
    codeFile().replaceWithText (c);
    const juce::ScopedLock sl (clientLock);   // pages paired with the old code are disconnected
    clients.clear();
    numClients = 0;
}

bool OtoHub::checkCode (const juce::String& given)
{
    const auto code = getPairingCode();
    const auto g = given.trim().toUpperCase().removeCharacters ("- ");
    bool same = g.length() == code.length();
    for (int i = 0; i < code.length(); ++i) same = (i < g.length() && g[i] == code[i]) && same;   // no early exit
    const juce::ScopedLock sl (codeLock);
    if (same) { failures = 0; return true; }
    if (++failures >= 5) { lockUntil = juce::Time::getMillisecondCounter() + (juce::uint32) juce::jmin (300000, 10000 << juce::jmin (5, failures - 5)); }
    return false;
}

bool OtoHub::isLockedOut() const
{
    const juce::ScopedLock sl (codeLock);
    return lockUntil != 0 && juce::Time::getMillisecondCounter() < lockUntil;
}

OtoHub::OtoHub()
{
    const auto saved = codeFile().loadFileAsString().trim();
    if (saved.length() == 8) pairingCode = saved;
    else newPairingCode();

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
            << ",\"ctl\":" << s->controlsJson()
            << "," << s->analyseToJson() << "}";
    }
    out << "]}";
    return out;
}

bool OtoHub::applyRemote (const juce::String& sourceId, const juce::String& key, float value)
{
    const juce::ScopedLock sl (sourceLock);
    for (auto* s : sources)
        if (s->getSourceId() == sourceId) { s->remoteSet (key, value); return true; }
    return false;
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
