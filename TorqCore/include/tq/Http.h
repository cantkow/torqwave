#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tq
{
    /** Clean-room, zero-telemetry OS-native HTTP/HTTPS streaming client.
        - macOS:   NSURLSession (system framework)
        - Windows: WinHTTP (system DLL)
        - Linux:   Lazy dlopen(libcurl.so.4) on first request only
        Never makes background requests; strictly user-initiated and cancellable. */
    class HttpStream
    {
    public:
        struct Request
        {
            std::string url;
            std::string method = "GET";
            std::vector<std::pair<std::string, std::string>> headers;
            std::string body;
            int timeoutMs = 30000;
        };

        explicit HttpStream (Request request);
        ~HttpStream();

        HttpStream (const HttpStream&) = delete;
        HttpStream& operator= (const HttpStream&) = delete;

        /** Opens connection and waits for response headers / status code. Returns false on transport failure or cancel. */
        bool connect();

        /** HTTP status code (0 if not connected or transport error). */
        [[nodiscard]] int getStatusCode() const noexcept;

        /** Reads up to maxBytes of response body. Returns 0 on EOF or cancellation, < 0 on error. */
        int read (void* dest, size_t maxBytes);

        /** Reads until '\n' (strips trailing '\r' and '\n'). Returns empty string at EOF. */
        std::string readNextLine();

        /** Reads remaining response body into a UTF-8 string. */
        std::string readEntireStreamAsString();

        [[nodiscard]] bool isExhausted() const noexcept;

        /** Thread-safe cancellation; unblocks connect() or read() immediately. */
        void cancel() noexcept;
        [[nodiscard]] bool isCancelled() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
        std::string lineBuffer;
        bool eof = false;
    };
}
