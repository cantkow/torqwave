// Coverage-guided ASan/UBSan mutating fuzz driver compatible with libFuzzer CLI flags.
// Uses Clang SanitizerCoverage (-fsanitize-coverage=trace-pc-guard) natively on Apple Clang
// so every newly discovered basic-block edge grows and persists the live corpus.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#if ! defined(_WIN32)
  #include <unistd.h>
#endif

extern "C" int LLVMFuzzerTestOneInput (const uint8_t* data, size_t size);

namespace
{
    std::atomic<uint32_t> gTotalGuards { 0 };
    std::atomic<uint32_t> gCoveredEdges { 0 };
    std::atomic<uint32_t> gRunNewEdges { 0 };
    std::atomic<bool>     gTrackCov { false };
}

extern "C" void __sanitizer_cov_trace_pc_guard_init (uint32_t* start, uint32_t* stop)
{
    if (start == stop || *start != 0)
        return;
    uint32_t n = gTotalGuards.load (std::memory_order_relaxed);
    for (uint32_t* x = start; x < stop; ++x)
        *x = ++n;
    gTotalGuards.store (n, std::memory_order_relaxed);
}

extern "C" void __sanitizer_cov_trace_pc_guard (uint32_t* guard)
{
    if (! *guard)
        return;
    if (! gTrackCov.load (std::memory_order_relaxed))
        return;
    *guard = 0;
    gRunNewEdges.fetch_add (1, std::memory_order_relaxed);
    gCoveredEdges.fetch_add (1, std::memory_order_relaxed);
}

namespace
{
    namespace fs = std::filesystem;

    // Static crash-context buffer so signal handlers can dump the exact failing input.
    const uint8_t* gCurrentData = nullptr;
    size_t gCurrentSize = 0;
    std::string gArtifactPrefix = "./";

    void saveCrashAndExit (int sig)
    {
        if (gCurrentData != nullptr)
        {
            const std::string tag = (sig == 14) ? "timeout-sig14.bin" : ("crash-sig" + std::to_string (sig) + ".bin");
            const std::string outPath = gArtifactPrefix + tag;
            if (FILE* f = std::fopen (outPath.c_str(), "wb"))
            {
                if (gCurrentSize > 0)
                    std::fwrite (gCurrentData, 1, gCurrentSize, f);
                std::fclose (f);
                std::fprintf (stderr, "\n[cov-fuzz] Saved failing input (%zu bytes) -> %s\n",
                              gCurrentSize, outPath.c_str());
            }
        }
        std::signal (sig, SIG_DFL);
        std::raise (sig);
    }

    uint64_t fnv1a64 (const uint8_t* d, size_t n) noexcept
    {
        uint64_t h = 14695981039346656037ULL;
        for (size_t i = 0; i < n; ++i)
        {
            h ^= d[i];
            h *= 1099511628211ULL;
        }
        return h;
    }

    struct Rng
    {
        uint64_t s[4] {};

        explicit Rng (uint64_t seed)
        {
            uint64_t x = seed ? seed : 0x9e3779b97f4a7c15ULL;
            for (int i = 0; i < 4; ++i)
            {
                x += 0x9e3779b97f4a7c15ULL;
                uint64_t z = x;
                z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
                z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
                s[i] = z ^ (z >> 31);
            }
        }

        static uint64_t rotl (uint64_t x, int k) noexcept { return (x << k) | (x >> (64 - k)); }

        uint64_t next() noexcept
        {
            const uint64_t result = rotl (s[1] * 5u, 7) * 9u;
            const uint64_t t = s[1] << 17;
            s[2] ^= s[0];
            s[3] ^= s[1];
            s[1] ^= s[2];
            s[0] ^= s[3];
            s[2] ^= t;
            s[3] = rotl (s[3], 45);
            return result;
        }

        size_t range (size_t n) noexcept { return n > 0 ? static_cast<size_t> (next() % n) : 0; }
    };

    std::vector<uint8_t> readFileBytes (const fs::path& p)
    {
        std::ifstream f (p, std::ios::binary);
        if (! f)
            return {};
        f.seekg (0, std::ios::end);
        const auto len = f.tellg();
        if (len <= 0 || len > (16 << 20))
            return {};
        std::vector<uint8_t> buf (static_cast<size_t> (len));
        f.seekg (0, std::ios::beg);
        f.read (reinterpret_cast<char*> (buf.data()), len);
        return buf;
    }

    void mutate (std::vector<uint8_t>& buf,
                 const std::vector<std::vector<uint8_t>>& corpus,
                 Rng& rng,
                 size_t maxLen)
    {
        static constexpr int8_t  kInt8[]  = { -128, -1, 0, 1, 16, 32, 64, 100, 127 };
        static constexpr int16_t kInt16[] = { -32768, -129, -1, 0, 1, 128, 255, 256, 512, 1024, 4096, 32767 };
        static constexpr int32_t kInt32[] = { -2147483648, -100663046, -32769, -1, 0, 1, 32768, 65535, 65536, 100663045, 2147483647 };

        const int steps = 1 + static_cast<int> (rng.range (8));
        for (int step = 0; step < steps; ++step)
        {
            if (buf.empty())
            {
                const size_t n = 1 + rng.range (32);
                buf.resize (n);
                for (auto& b : buf) b = static_cast<uint8_t> (rng.next());
                continue;
            }

            switch (rng.range (11))
            {
                case 0: // Flip single bit
                {
                    const size_t idx = rng.range (buf.size());
                    buf[idx] ^= static_cast<uint8_t> (1u << rng.range (8));
                    break;
                }
                case 1: // Replace random byte
                {
                    buf[rng.range (buf.size())] = static_cast<uint8_t> (rng.next());
                    break;
                }
                case 2: // Arithmetic +/- small delta
                {
                    const size_t idx = rng.range (buf.size());
                    const int delta = static_cast<int> (rng.range (35)) - 17;
                    buf[idx] = static_cast<uint8_t> (static_cast<int> (buf[idx]) + delta);
                    break;
                }
                case 3: // Interesting 8-bit value
                {
                    buf[rng.range (buf.size())] = static_cast<uint8_t> (kInt8[rng.range (std::size (kInt8))]);
                    break;
                }
                case 4: // Interesting 16-bit value (LE or BE)
                {
                    if (buf.size() >= 2)
                    {
                        const size_t idx = rng.range (buf.size() - 1);
                        uint16_t v = static_cast<uint16_t> (kInt16[rng.range (std::size (kInt16))]);
                        if (rng.next() & 1u) v = static_cast<uint16_t> ((v >> 8) | (v << 8));
                        std::memcpy (buf.data() + idx, &v, 2);
                    }
                    break;
                }
                case 5: // Interesting 32-bit value (LE or BE)
                {
                    if (buf.size() >= 4)
                    {
                        const size_t idx = rng.range (buf.size() - 3);
                        uint32_t v = static_cast<uint32_t> (kInt32[rng.range (std::size (kInt32))]);
                        if (rng.next() & 1u)
                            v = ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u) | ((v >> 24) & 0xffu);
                        std::memcpy (buf.data() + idx, &v, 4);
                    }
                    break;
                }
                case 6: // Erase slice
                {
                    if (buf.size() > 2)
                    {
                        const size_t start = rng.range (buf.size());
                        const size_t maxDel = std::min<size_t> (buf.size() - start, 64);
                        const size_t len = 1 + rng.range (maxDel);
                        buf.erase (buf.begin() + static_cast<ptrdiff_t> (start),
                                   buf.begin() + static_cast<ptrdiff_t> (start + len));
                    }
                    break;
                }
                case 7: // Insert random bytes
                {
                    if (buf.size() < maxLen)
                    {
                        const size_t pos = rng.range (buf.size() + 1);
                        const size_t len = 1 + rng.range (std::min<size_t> (32, maxLen - buf.size()));
                        std::vector<uint8_t> ins (len);
                        const uint8_t fill = static_cast<uint8_t> (rng.next());
                        const bool repeat = (rng.next() & 1u) != 0;
                        for (auto& b : ins) b = repeat ? fill : static_cast<uint8_t> (rng.next());
                        buf.insert (buf.begin() + static_cast<ptrdiff_t> (pos), ins.begin(), ins.end());
                    }
                    break;
                }
                case 8: // Duplicate internal chunk
                {
                    if (buf.size() >= 4 && buf.size() < maxLen)
                    {
                        const size_t src = rng.range (buf.size());
                        const size_t len = 1 + rng.range (std::min<size_t> ({ buf.size() - src, 64u, maxLen - buf.size() }));
                        const size_t dst = rng.range (buf.size() + 1);
                        std::vector<uint8_t> chunk (buf.begin() + static_cast<ptrdiff_t> (src),
                                                    buf.begin() + static_cast<ptrdiff_t> (src + len));
                        buf.insert (buf.begin() + static_cast<ptrdiff_t> (dst), chunk.begin(), chunk.end());
                    }
                    break;
                }
                case 9: // Overwrite chunk from another spot in buffer
                {
                    if (buf.size() >= 4)
                    {
                        const size_t src = rng.range (buf.size());
                        const size_t dst = rng.range (buf.size());
                        const size_t len = 1 + rng.range (std::min<size_t> ({ buf.size() - src, buf.size() - dst, 32u }));
                        std::memmove (buf.data() + dst, buf.data() + src, len);
                    }
                    break;
                }
                default: // Cross-over splice with another corpus item
                {
                    if (corpus.size() > 1)
                    {
                        const auto& other = corpus[rng.range (corpus.size())];
                        if (! other.empty())
                        {
                            const size_t splitA = rng.range (buf.size() + 1);
                            const size_t splitB = rng.range (other.size());
                            const size_t take = std::min<size_t> (other.size() - splitB,
                                                                  maxLen > splitA ? (maxLen - splitA) : 0);
                            buf.resize (splitA);
                            buf.insert (buf.end(),
                                        other.begin() + static_cast<ptrdiff_t> (splitB),
                                        other.begin() + static_cast<ptrdiff_t> (splitB + take));
                        }
                    }
                    break;
                }
            }
        }
    }
}

int main (int argc, char** argv)
{
    int64_t maxTotalTimeSec = 0;
    int64_t maxRuns = -1;
    uint64_t seed = static_cast<uint64_t> (
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    size_t maxLen = 65536;
    unsigned int timeoutSec = 5;
    std::vector<fs::path> inputs;
    fs::path corpusSaveDir;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg.rfind ("-max_total_time=", 0) == 0)
            maxTotalTimeSec = std::stoll (arg.substr (16));
        else if (arg.rfind ("-runs=", 0) == 0)
            maxRuns = std::stoll (arg.substr (6));
        else if (arg.rfind ("-seed=", 0) == 0)
            seed = std::stoull (arg.substr (6));
        else if (arg.rfind ("-max_len=", 0) == 0)
            maxLen = static_cast<size_t> (std::stoull (arg.substr (9)));
        else if (arg.rfind ("-timeout=", 0) == 0)
            timeoutSec = static_cast<unsigned int> (std::stoul (arg.substr (9)));
        else if (arg.rfind ("-artifact_prefix=", 0) == 0)
            gArtifactPrefix = arg.substr (17);
        else if (! arg.empty() && arg[0] != '-')
            inputs.emplace_back (arg);
    }

    std::signal (SIGSEGV, saveCrashAndExit);
    std::signal (SIGABRT, saveCrashAndExit);
    std::signal (SIGBUS,  saveCrashAndExit);
    std::signal (SIGFPE,  saveCrashAndExit);
   #if ! defined(_WIN32)
    std::signal (SIGALRM, saveCrashAndExit);
   #endif

    auto runOne = [timeoutSec] (const uint8_t* d, size_t n) -> uint32_t
    {
        gCurrentData = d;
        gCurrentSize = n;
        gRunNewEdges.store (0, std::memory_order_relaxed);
        gTrackCov.store (true, std::memory_order_relaxed);
       #if ! defined(_WIN32)
        if (timeoutSec > 0)
            alarm (timeoutSec);
       #endif
        LLVMFuzzerTestOneInput (d, n);
       #if ! defined(_WIN32)
        if (timeoutSec > 0)
            alarm (0);
       #endif
        gTrackCov.store (false, std::memory_order_relaxed);
        return gRunNewEdges.load (std::memory_order_relaxed);
    };

    // Load seed corpus or individual repro files.
    std::vector<std::vector<uint8_t>> corpus;
    bool explicitFilesOnly = ! inputs.empty();
    for (const auto& p : inputs)
    {
        if (fs::is_directory (p))
        {
            explicitFilesOnly = false;
            if (corpusSaveDir.empty())
                corpusSaveDir = p;
            for (const auto& entry : fs::directory_iterator (p))
            {
                if (entry.is_regular_file())
                {
                    auto b = readFileBytes (entry.path());
                    if (! b.empty()) corpus.push_back (std::move (b));
                }
            }
        }
        else if (fs::is_regular_file (p))
        {
            auto b = readFileBytes (p);
            std::cout << "[cov-fuzz] Replaying " << p.string() << " (" << b.size() << " bytes)\n";
            runOne (b.data(), b.size());
            if (! b.empty()) corpus.push_back (std::move (b));
        }
    }

    if (explicitFilesOnly && maxTotalTimeSec == 0 && maxRuns < 0)
    {
        std::cout << "[cov-fuzz] Replay finished cleanly (cov=" << gCoveredEdges.load()
                  << "/" << gTotalGuards.load() << " edges).\n";
        return 0;
    }

    // Seed initial coverage from all existing corpus items.
    for (const auto& item : corpus)
        (void) runOne (item.data(), item.size());

    if (corpus.empty())
        corpus.push_back ({ 0, 0, 0, 0 });

    if (maxTotalTimeSec == 0 && maxRuns < 0)
        maxTotalTimeSec = 10;

    Rng rng (seed);
    const auto t0 = std::chrono::steady_clock::now();
    auto lastLog = t0;
    int64_t execs = 0;
    constexpr size_t kMaxCorpusItems = 4096;
    std::vector<uint8_t> work;

    std::cout << "[cov-fuzz] Start: seeds=" << corpus.size()
              << " cov=" << gCoveredEdges.load() << "/" << gTotalGuards.load()
              << " seed=" << seed << std::endl;

    while (true)
    {
        if (maxRuns >= 0 && execs >= maxRuns)
            break;
        if ((execs & 255) == 0)
        {
            const auto now = std::chrono::steady_clock::now();
            if (maxTotalTimeSec > 0)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::seconds> (now - t0).count();
                if (elapsed >= maxTotalTimeSec)
                    break;
            }
            if (std::chrono::duration_cast<std::chrono::seconds> (now - lastLog).count() >= 60)
            {
                const double secs = std::max (0.001, std::chrono::duration<double> (now - t0).count());
                std::cout << "[cov-fuzz] t=" << static_cast<int64_t> (secs) << "s"
                          << " execs=" << execs
                          << " (" << static_cast<int64_t> (execs / secs) << "/s)"
                          << " cov=" << gCoveredEdges.load() << "/" << gTotalGuards.load()
                          << " corpus=" << corpus.size() << std::endl;
                lastLog = now;
            }
        }

        // Bias slightly toward newer coverage-discovering inputs (last 25% of corpus).
        size_t idx = rng.range (corpus.size());
        if (corpus.size() > 8 && (rng.next() & 3u) == 0)
            idx = corpus.size() - 1 - rng.range (std::max<size_t> (1, corpus.size() / 4));

        work = corpus[idx];
        mutate (work, corpus, rng, maxLen);

        const uint32_t gained = runOne (work.data(), work.size());
        ++execs;

        if (gained > 0 && corpus.size() < kMaxCorpusItems && ! work.empty())
        {
            corpus.push_back (work);
            if (! corpusSaveDir.empty())
            {
                std::ostringstream oss;
                oss << "cov-" << std::hex << std::setw (16) << std::setfill ('0')
                    << fnv1a64 (work.data(), work.size()) << ".bin";
                const fs::path outPath = corpusSaveDir / oss.str();
                if (! fs::exists (outPath))
                {
                    std::ofstream f (outPath, std::ios::binary);
                    f.write (reinterpret_cast<const char*> (work.data()), static_cast<std::streamsize> (work.size()));
                }
            }
        }
    }

    const double secs = std::max (0.001, std::chrono::duration<double> (
        std::chrono::steady_clock::now() - t0).count());
    std::cout << "[cov-fuzz] Done: " << execs << " execs in "
              << secs << "s (" << static_cast<int64_t> (execs / secs)
              << " exec/s, cov=" << gCoveredEdges.load() << "/" << gTotalGuards.load()
              << ", corpus=" << corpus.size() << ", seed=" << seed << ")" << std::endl;
    return 0;
}
