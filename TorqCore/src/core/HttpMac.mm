#include "tq/Http.h"

#import <Foundation/Foundation.h>

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>

namespace tq
{
struct TorqHttpState
{
    HttpStream::Request req;
    std::mutex mu;
    std::condition_variable cv;
    std::deque<uint8_t> queue;
    int statusCode = 0;
    bool headersReady = false;
    bool finished = false;
    bool failed = false;
    std::atomic<bool> cancelled { false };

    NSURLSession* session = nil;
    NSURLSessionDataTask* task = nil;
    id delegate = nil;
};

struct HttpStream::Impl : TorqHttpState {};
}

@interface TorqHttpDelegate : NSObject <NSURLSessionDataDelegate>
{
@public
    tq::TorqHttpState* impl;
}
@end

@implementation TorqHttpDelegate

- (void) URLSession: (NSURLSession*) session
           dataTask: (NSURLSessionDataTask*) dataTask
 didReceiveResponse: (NSURLResponse*) response
  completionHandler: (void (^) (NSURLSessionResponseDisposition)) completionHandler
{
    (void) session;
    (void) dataTask;
    if (impl != nullptr)
    {
        std::lock_guard<std::mutex> lock (impl->mu);
        if ([response isKindOfClass: [NSHTTPURLResponse class]])
            impl->statusCode = static_cast<int> ([(NSHTTPURLResponse*) response statusCode]);
        impl->headersReady = true;
        impl->cv.notify_all();
    }
    completionHandler (NSURLSessionResponseAllow);
}

- (void) URLSession: (NSURLSession*) session
           dataTask: (NSURLSessionDataTask*) dataTask
     didReceiveData: (NSData*) data
{
    (void) session;
    (void) dataTask;
    if (impl != nullptr && data.length > 0)
    {
        const auto* bytes = static_cast<const uint8_t*> (data.bytes);
        std::lock_guard<std::mutex> lock (impl->mu);
        impl->queue.insert (impl->queue.end(), bytes, bytes + data.length);
        impl->cv.notify_all();
    }
}

- (void) URLSession: (NSURLSession*) session
               task: (NSURLSessionTask*) task
didCompleteWithError: (NSError*) error
{
    (void) session;
    (void) task;
    if (impl != nullptr)
    {
        std::lock_guard<std::mutex> lock (impl->mu);
        if (error != nil)
            impl->failed = true;
        impl->headersReady = true;
        impl->finished = true;
        impl->cv.notify_all();
    }
}

@end

namespace tq
{
HttpStream::HttpStream (Request request)
    : impl (std::make_unique<Impl>())
{
    impl->req = std::move (request);
}

HttpStream::~HttpStream()
{
    cancel();
    @autoreleasepool
    {
        if (impl->session != nil)
        {
            [impl->session invalidateAndCancel];
            impl->session = nil;
        }
        impl->task = nil;
        if (impl->delegate != nil)
        {
            ((TorqHttpDelegate*) impl->delegate)->impl = nullptr;
            impl->delegate = nil;
        }
    }
}

bool HttpStream::connect()
{
    if (impl->cancelled.load())
        return false;

    @autoreleasepool
    {
        NSString* urlStr = [NSString stringWithUTF8String: impl->req.url.c_str()];
        NSURL* url = urlStr ? [NSURL URLWithString: urlStr] : nil;
        if (url == nil)
            return false;

        NSMutableURLRequest* nsReq = [NSMutableURLRequest requestWithURL: url];
        nsReq.HTTPMethod = [NSString stringWithUTF8String: impl->req.method.c_str()];
        nsReq.timeoutInterval = static_cast<NSTimeInterval> (impl->req.timeoutMs) / 1000.0;

        for (const auto& [k, v] : impl->req.headers)
        {
            NSString* nk = [NSString stringWithUTF8String: k.c_str()];
            NSString* nv = [NSString stringWithUTF8String: v.c_str()];
            if (nk && nv)
                [nsReq setValue: nv forHTTPHeaderField: nk];
        }

        if (! impl->req.body.empty())
            nsReq.HTTPBody = [NSData dataWithBytes: impl->req.body.data() length: impl->req.body.size()];

        NSURLSessionConfiguration* cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest  = static_cast<NSTimeInterval> (impl->req.timeoutMs) / 1000.0;
        cfg.timeoutIntervalForResource = 3600.0;
        cfg.URLCache = nil;
        cfg.HTTPCookieStorage = nil;

        TorqHttpDelegate* del = [[TorqHttpDelegate alloc] init];
        del->impl = impl.get();
        impl->delegate = del;

        NSOperationQueue* q = [[NSOperationQueue alloc] init];
        q.maxConcurrentOperationCount = 1;

        impl->session = [NSURLSession sessionWithConfiguration: cfg delegate: del delegateQueue: q];
        impl->task = [impl->session dataTaskWithRequest: nsReq];
        [impl->task resume];
    }

    std::unique_lock<std::mutex> lock (impl->mu);
    impl->cv.wait (lock, [this] {
        return impl->headersReady || impl->finished || impl->cancelled.load();
    });

    if (impl->cancelled.load())
        return false;

    return impl->statusCode > 0 && ! (impl->failed && impl->statusCode == 0);
}

int HttpStream::getStatusCode() const noexcept
{
    std::lock_guard<std::mutex> lock (impl->mu);
    return impl->statusCode;
}

int HttpStream::read (void* dest, size_t maxBytes)
{
    if (maxBytes == 0 || dest == nullptr)
        return 0;

    std::unique_lock<std::mutex> lock (impl->mu);
    impl->cv.wait (lock, [this] {
        return ! impl->queue.empty() || impl->finished || impl->cancelled.load();
    });

    if (impl->cancelled.load())
    {
        eof = true;
        return 0;
    }

    if (impl->queue.empty())
    {
        eof = true;
        return 0;
    }

    const size_t n = std::min (maxBytes, impl->queue.size());
    auto* out = static_cast<uint8_t*> (dest);
    for (size_t i = 0; i < n; ++i)
    {
        out[i] = impl->queue.front();
        impl->queue.pop_front();
    }
    return static_cast<int> (n);
}

std::string HttpStream::readNextLine()
{
    while (true)
    {
        const size_t nl = lineBuffer.find ('\n');
        if (nl != std::string::npos)
        {
            std::string line = lineBuffer.substr (0, nl);
            lineBuffer.erase (0, nl + 1);
            if (! line.empty() && line.back() == '\r')
                line.pop_back();
            return line;
        }

        char chunk[4096];
        const int got = read (chunk, sizeof (chunk));
        if (got <= 0)
        {
            std::string rem = std::move (lineBuffer);
            lineBuffer.clear();
            if (! rem.empty() && rem.back() == '\r')
                rem.pop_back();
            return rem;
        }
        lineBuffer.append (chunk, static_cast<size_t> (got));
    }
}

std::string HttpStream::readEntireStreamAsString()
{
    std::string out = std::move (lineBuffer);
    lineBuffer.clear();
    char chunk[8192];
    while (true)
    {
        const int got = read (chunk, sizeof (chunk));
        if (got <= 0)
            break;
        out.append (chunk, static_cast<size_t> (got));
    }
    return out;
}

bool HttpStream::isExhausted() const noexcept
{
    if (! lineBuffer.empty())
        return false;
    if (eof || impl->cancelled.load())
        return true;
    std::lock_guard<std::mutex> lock (impl->mu);
    return impl->finished && impl->queue.empty();
}

void HttpStream::cancel() noexcept
{
    impl->cancelled.store (true);
    @autoreleasepool
    {
        if (impl->task != nil)
            [impl->task cancel];
    }
    std::lock_guard<std::mutex> lock (impl->mu);
    impl->finished = true;
    impl->cv.notify_all();
}

bool HttpStream::isCancelled() const noexcept
{
    return impl->cancelled.load();
}
}
