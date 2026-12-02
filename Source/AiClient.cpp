#include "AiClient.h"

namespace Ai
{
namespace
{
    constexpr const char* enabledKey = "aiEnabled";
    constexpr const char* serverUrlKey = "aiServerUrl";
    constexpr const char* modelKey = "aiModel";
    constexpr const char* endpointsKey = "aiEndpoints";
    constexpr const char* currentKey = "aiEndpoint";
    constexpr const char* hearClipsKey = "aiHearClips";

    torq::var parse (const torq::String& json)
    {
        torq::var v;
        return torq::JSON::parse (json, v).wasOk() ? v : torq::var();
    }
}

//==============================================================================
torq::String Settings::baseUrl() const
{
    auto url = serverUrl.trim();

    while (url.endsWithChar ('/'))
        url = url.dropLastCharacters (1);

    if (url.isEmpty())
        return {};

    if (! url.containsIgnoreCase ("://"))
        url = "http://" + url;

    // "http://host:port" alone: the API's usual place.
    if (! url.fromFirstOccurrenceOf ("://", false, false).containsChar ('/'))
        url << "/v1";

    return url;
}

std::vector<Endpoint> Settings::listed() const
{
    auto list = endpoints;

    if (list.empty() && (serverUrl.isNotEmpty() || model.isNotEmpty()))
        list.push_back ({ "Server 1", {}, {} });

    if (torq::isPositiveAndBelow (current, (int) list.size()))
    {
        list[(size_t) current].serverUrl = serverUrl;
        list[(size_t) current].model = model;
    }

    return list;
}

void Settings::choose (int index)
{
    endpoints = listed();

    if (! torq::isPositiveAndBelow (index, (int) endpoints.size()))
        return;

    current = index;
    serverUrl = endpoints[(size_t) index].serverUrl;
    model = endpoints[(size_t) index].model;
}

void Settings::addEndpoint (const torq::String& name, const torq::String& url)
{
    endpoints = listed();
    auto n = (int) endpoints.size() + 1;
    auto taken = [this] (const torq::String& x) { return std::any_of (endpoints.begin(), endpoints.end(), [&] (auto& e) { return e.name == x; }); };

    while (name.isEmpty() && taken ("Server " + torq::String (n)))
        ++n;

    endpoints.push_back ({ name.isNotEmpty() ? name : "Server " + torq::String (n), url, {} });
    current = -1;   // the one in use was written back above: nothing more to keep from the fields
    choose ((int) endpoints.size() - 1);
}

void Settings::removeEndpoint (int index)
{
    endpoints = listed();

    if (! torq::isPositiveAndBelow (index, (int) endpoints.size()))
        return;

    endpoints.erase (endpoints.begin() + index);

    if (endpoints.empty())
    {
        current = 0;
        serverUrl = model = {};
        return;
    }

    // The one in use stays in use; if it went, the one after it (or the last) takes its place.
    const auto next = index < current ? current - 1 : torq::jmin (current, (int) endpoints.size() - 1);
    current = -1;
    choose (next);
}

Settings Settings::load (const torq::PropertySet& p)
{
    Settings s;
    s.enabled = p.getBoolValue (enabledKey, false);
    s.serverUrl = p.getValue (serverUrlKey);
    s.model = p.getValue (modelKey);

    if (const auto list = torq::JSON::parse (p.getValue (endpointsKey)); list.isArray())
        for (auto& e : *list.getArray())
            s.endpoints.push_back ({ e["name"].toString(), e["url"].toString(), e["model"].toString() });

    s.current = torq::jlimit (0, torq::jmax (0, (int) s.endpoints.size() - 1), p.getIntValue (currentKey, 0));
    s.hearClips = p.getBoolValue (hearClipsKey, false);

    // Saved before the list: that server is the list. Otherwise the one in use is the list's.
    if (s.endpoints.empty())
        s.endpoints = s.listed();
    else
        s.choose (s.current);

    return s;
}

void Settings::save (torq::PropertySet& p) const
{
    p.setValue (enabledKey, enabled);
    p.setValue (serverUrlKey, serverUrl);
    p.setValue (modelKey, model);

    torq::Array<torq::var> list;

    for (auto& e : listed())
    {
        auto* o = new torq::DynamicObject();
        o->setProperty ("name", e.name);
        o->setProperty ("url", e.serverUrl);
        o->setProperty ("model", e.model);
        list.add (torq::var (o));
    }

    p.setValue (endpointsKey, torq::JSON::toString (torq::var (list), true));
    p.setValue (currentKey, current);
    p.setValue (hearClipsKey, hearClips);
}

//==============================================================================
Client::Client (Settings s, torq::String k) : settings (std::move (s)), key (std::move (k)) {}

void Client::cancel()
{
    cancelled = true;
    const torq::ScopedLock sl (lock);

    if (current != nullptr)
        current->cancel();
}

std::unique_ptr<tq::HttpStream> Client::open (const torq::String& path, const torq::String* postJson, torq::String& error, int& status)
{
    tq::HttpStream::Request req;
    req.url = (settings.baseUrl() + path).toStdString();
    req.method = postJson != nullptr ? "POST" : "GET";
    req.timeoutMs = timeoutMs;
    req.headers.emplace_back ("Accept", "application/json, text/event-stream");

    if (postJson != nullptr)
    {
        req.headers.emplace_back ("Content-Type", "application/json");
        req.body = postJson->toStdString();
    }

    if (key.isNotEmpty())
        req.headers.emplace_back ("Authorization", "Bearer " + key.toStdString());

    auto stream = std::make_unique<tq::HttpStream> (std::move (req));

    {
        const torq::ScopedLock sl (lock);

        if (cancelled)
        {
            error = "Cancelled.";
            return nullptr;
        }

        current = stream.get();
    }

    const auto connected = stream->connect();
    status = stream->getStatusCode();

    if (cancelled)
    {
        error = "Cancelled.";
    }
    else if (! connected || status == 0)
    {
        error = "Couldn't reach " + settings.baseUrl() + ".";
    }
    else if (status >= 400)
    {
        error = errorFrom (torq::String::fromUTF8 (stream->readEntireStreamAsString().c_str()), status);
    }

    if (error.isNotEmpty())
    {
        const torq::ScopedLock sl (lock);
        current = nullptr;
        return nullptr;
    }

    return stream;
}

torq::String Client::errorFrom (const torq::String& body, int status)
{
    const auto v = parse (body);
    auto message = v["error"]["message"].toString();

    if (message.isEmpty())
        message = v["error"].isString() ? v["error"].toString() : v["detail"].toString();

    if (message.isEmpty())
        message = body.trim().substring (0, 300);

    return "The server answered " + torq::String (status) + (message.isNotEmpty() ? ": " + message : torq::String ("."));
}

torq::StringArray Client::listModels (torq::String& error)
{
    cancelled = false;
    int status = 0;
    auto stream = open ("/models", nullptr, error, status);

    if (stream == nullptr)
        return {};

    const auto body = torq::String::fromUTF8 (stream->readEntireStreamAsString().c_str());

    {
        const torq::ScopedLock sl (lock);
        current = nullptr;
    }

    torq::StringArray names;
    const auto answer = parse (body);

    if (auto* list = answer["data"].getArray())
        for (auto& m : *list)
            if (const auto id = m["id"].toString(); id.isNotEmpty())
                names.addIfNotAlreadyThere (id);

    if (names.isEmpty())
        error = "The server listed no models.";

    names.sortNatural();
    return names;
}

int Client::contextWindowFrom (const torq::String& modelsBody, const torq::String& model)
{
    const auto answer = parse (modelsBody);

    if (auto* list = answer["data"].getArray())
        for (auto& m : *list)
            if (m["id"].toString() == model)
            {
                for (auto* field : { "context_length", "max_context_length", "max_model_len", "context_window", "n_ctx" })
                    if (const auto n = (int) m[field]; n > 0)
                        return n;

                return torq::jmax (0, (int) m["meta"]["n_ctx_train"]);
            }

    return 0;
}

int Client::contextWindow()
{
    static torq::CriticalSection knownLock;
    static std::map<torq::String, int> known;   // by server and model
    const auto name = settings.baseUrl() + " " + settings.model;

    {
        const torq::ScopedLock sl (knownLock);

        if (const auto found = known.find (name); found != known.end())
            return found->second;
    }

    cancelled = false;
    torq::String error;
    int status = 0;
    auto stream = open ("/models", nullptr, error, status);

    if (stream == nullptr)
        return 0;   // not kept: asked again next time

    const auto window = contextWindowFrom (torq::String::fromUTF8 (stream->readEntireStreamAsString().c_str()), settings.model);

    {
        const torq::ScopedLock sl (lock);
        current = nullptr;
    }

    const torq::ScopedLock sl (knownLock);
    known[name] = window;
    return window;
}

Reply Client::readAnswer (torq::InputStream& in, const std::function<void (const torq::String&, bool)>& onText,
                                  const std::function<bool()>& isCancelled)
{
    Reply r;

    // The server's count of the request and the answer, where it sends one (with a streamed answer,
    // in a last event with no choices).
    const auto takeUsage = [&r] (const torq::var& from)
    {
        if (const auto& usage = from["usage"]; usage.isObject())
        {
            if (usage.hasProperty ("prompt_tokens"))
                r.promptTokens = (int) usage["prompt_tokens"];

            if (usage.hasProperty ("completion_tokens"))
                r.completionTokens = (int) usage["completion_tokens"];
        }
    };

    std::map<int, ToolCall> calls;   // by the index the stream gives each

    const auto take = [&] (const torq::var& choice, bool whole)
    {
        const auto& part = whole ? choice["message"] : choice["delta"];

        for (auto* field : { "reasoning_content", "reasoning" })
            if (const auto text = part[field].toString(); text.isNotEmpty())
            {
                r.reasoning << text;

                if (onText != nullptr)
                    onText (text, true);

                break;
            }

        if (const auto text = part["content"].toString(); text.isNotEmpty())
        {
            r.content << text;

            if (onText != nullptr)
                onText (text, false);
        }

        if (auto* list = part["tool_calls"].getArray())
            for (int i = 0; i < list->size(); ++i)
            {
                const auto& c = list->getReference (i);
                const auto index = whole || ! c.hasProperty ("index") ? i : (int) c["index"];
                auto& call = calls[index];

                if (const auto id = c["id"].toString(); id.isNotEmpty())
                    call.id = id;

                const auto& f = c["function"];

                if (const auto name = f["name"].toString(); name.isNotEmpty())
                    call.name = whole ? name : call.name + name;

                const auto& args = f["arguments"];
                call.arguments << (args.isString() ? args.toString() : torq::JSON::toString (args, true));
            }

        if (const auto reason = choice["finish_reason"].toString(); reason.isNotEmpty())
            r.finishReason = reason;
    };

    torq::String unstreamed;

    while (! in.isExhausted())
    {
        if (isCancelled != nullptr && isCancelled())
        {
            r.error = "Cancelled.";
            return r;
        }

        const auto line = in.readNextLine().trimEnd();

        if (line.isEmpty() || line.startsWithChar (':'))
            continue;

        if (! line.startsWith ("data:"))
        {
            // Not a stream: the server sent the whole answer as one body.
            unstreamed << line << "\n" << in.readEntireStreamAsString();
            break;
        }

        const auto data = line.substring (5).trim();

        if (data == "[DONE]")
            break;

        const auto event = parse (data);

        if (event.hasProperty ("error"))
        {
            r.error = errorFrom (data, 200);
            return r;
        }

        takeUsage (event);

        if (auto* choices = event["choices"].getArray(); choices != nullptr && ! choices->isEmpty())
            take (choices->getReference (0), false);
    }

    if (unstreamed.isNotEmpty())
    {
        const auto whole = parse (unstreamed);
        takeUsage (whole);

        if (whole.hasProperty ("error"))
            r.error = errorFrom (unstreamed, 200);
        else if (auto* choices = whole["choices"].getArray(); choices != nullptr && ! choices->isEmpty())
            take (choices->getReference (0), true);
        else
            r.error = "The server's answer wasn't a chat completion.";
    }

    for (auto& [index, call] : calls)
    {
        if (call.id.isEmpty())
            call.id = "call_" + torq::String (index);

        r.toolCalls.push_back (call);
    }

    if (r.error.isEmpty() && r.content.isEmpty() && r.toolCalls.empty())
        r.error = r.finishReason == "length" ? "The model ran out of room before it answered."
                                             : "The server's answer was empty.";

    return r;
}

Reply Client::chat (const torq::var& messages, const torq::var& tools,
                            const std::function<void (const torq::String&, bool)>& onText)
{
    cancelled = false;

    const auto bodyOf = [&] (bool askForUsage)
    {
        auto request = std::make_unique<torq::DynamicObject>();
        request->setProperty ("model", settings.model);
        request->setProperty ("messages", messages);
        request->setProperty ("stream", true);

        // Asks for the token counts with the streamed answer.
        if (askForUsage)
        {
            auto options = std::make_unique<torq::DynamicObject>();
            options->setProperty ("include_usage", true);
            request->setProperty ("stream_options", torq::var (options.release()));
        }

        if (tools.isArray() && tools.size() > 0)
            request->setProperty ("tools", tools);

        for (auto& extra : requestExtras)
            request->setProperty (extra.name, extra.value);

        return torq::JSON::toString (torq::var (request.release()), true);
    };

    Reply r;

    // A server that refuses the request for counts by name (a 400 or 422 that names the field) is asked again without it.
    for (const auto askForUsage : { true, false })
    {
        const auto body = bodyOf (askForUsage);
        r = {};
        auto stream = open ("/chat/completions", &body, r.error, r.status);

        if (stream != nullptr)
        {
            struct HttpInputAdapter final : public torq::InputStream
            {
                explicit HttpInputAdapter (tq::HttpStream& s) : http (s) {}
                torq::int64 getTotalLength() override      { return -1; }
                bool isExhausted() override                { return http.isExhausted(); }
                int read (void* dst, int maxBytes) override
                {
                    if (maxBytes <= 0) return 0;
                    const int n = http.read (dst, static_cast<size_t> (maxBytes));
                    if (n > 0) pos += n;
                    return n > 0 ? n : 0;
                }
                torq::int64 getPosition() override         { return pos; }
                bool setPosition (torq::int64) override    { return false; }

                tq::HttpStream& http;
                torq::int64 pos = 0;
            };

            HttpInputAdapter adapter (*stream);
            const auto status = r.status;
            r = readAnswer (adapter, onText, [this] { return cancelled.load(); });
            r.status = status;
        }

        r.requestChars = body.length();

        {
            const torq::ScopedLock sl (lock);
            current = nullptr;
        }

        const auto refusedByName = (r.status == 400 || r.status == 422) && (r.error.contains ("stream_options") || r.error.contains ("include_usage"));

        if (stream != nullptr || cancelled || ! refusedByName)
            break;
    }

    if (cancelled)
        r.error = "Cancelled.";

    return r;
}

//==============================================================================
std::vector<LocalServerCandidate> detectLocalServers (
    const std::function<bool()>& cancelled,
    int connectTimeoutMs,
    const std::vector<std::pair<torq::String, torq::String>>& candidates)
{
    static const std::vector<std::pair<torq::String, torq::String>> defaultCandidates {
        { "Ollama",    "http://localhost:11434/v1" },
        { "LM Studio", "http://localhost:1234/v1" },
        { "llama.cpp", "http://localhost:8080/v1" }
    };

    const auto& targets = candidates.empty() ? defaultCandidates : candidates;
    const int timeout = torq::jlimit (100, 30000, connectTimeoutMs);
    std::vector<LocalServerCandidate> found;

    for (const auto& [name, rawUrl] : targets)
    {
        if (cancelled != nullptr && cancelled())
            break;

        auto baseUrl = rawUrl.trim();
        while (baseUrl.endsWithChar ('/'))
            baseUrl = baseUrl.dropLastCharacters (1);

        if (baseUrl.isEmpty())
            continue;

        if (! baseUrl.containsIgnoreCase ("://"))
            baseUrl = "http://" + baseUrl;

        tq::HttpStream::Request req;
        req.url = (baseUrl + "/models").toStdString();
        req.method = "GET";
        req.timeoutMs = timeout;
        req.headers.emplace_back ("Accept", "application/json");

        tq::HttpStream stream (std::move (req));
        const bool connected = stream.connect();

        if (cancelled != nullptr && cancelled())
            break;

        const int status = stream.getStatusCode();
        if (! connected || status < 200 || status >= 300)
            continue;

        const auto body = torq::String::fromUTF8 (stream.readEntireStreamAsString().c_str());
        if (cancelled != nullptr && cancelled())
            break;

        const auto answer = parse (body);
        if (! answer.isObject())
            continue;

        const auto* dataList = answer["data"].getArray();
        const auto* modelsList = dataList == nullptr ? answer["models"].getArray() : nullptr;

        if (dataList == nullptr && modelsList == nullptr)
            continue;

        LocalServerCandidate candidate;
        candidate.name = name;
        candidate.url = baseUrl;

        if (dataList != nullptr)
        {
            for (const auto& m : *dataList)
                if (const auto id = m["id"].toString().trim(); id.isNotEmpty())
                    candidate.models.addIfNotAlreadyThere (id);
        }
        else if (modelsList != nullptr)
        {
            for (const auto& m : *modelsList)
            {
                auto id = m["id"].toString().trim();
                if (id.isEmpty())
                    id = m["name"].toString().trim();
                if (id.isNotEmpty())
                    candidate.models.addIfNotAlreadyThere (id);
            }
        }

        candidate.models.sortNatural();
        found.push_back (std::move (candidate));
    }

    return found;
}
}
