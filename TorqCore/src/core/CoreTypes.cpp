#include "tq/CoreTypes.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

#if defined(__APPLE__)
 #include <TargetConditionals.h>
 #include <dlfcn.h>
 #include <execinfo.h>
 #include <mach-o/dyld.h>
 #include <pthread.h>
 #include <sys/stat.h>
#elif defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#else
 #include <dlfcn.h>
 #include <execinfo.h>
 #include <pthread.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace tq
{
//==============================================================================
namespace Str
{
std::string toLower (std::string_view s)
{
    std::string out (s);
    for (char& c : out) c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
    return out;
}

std::string toUpper (std::string_view s)
{
    std::string out (s);
    for (char& c : out) c = static_cast<char> (std::toupper (static_cast<unsigned char> (c)));
    return out;
}

std::string trim (std::string_view s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace (static_cast<unsigned char> (s[a]))) ++a;
    while (b > a && std::isspace (static_cast<unsigned char> (s[b - 1]))) --b;
    return std::string (s.substr (a, b - a));
}

bool equalsIgnoreCase (std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower (static_cast<unsigned char> (a[i])) != std::tolower (static_cast<unsigned char> (b[i])))
            return false;
    return true;
}

bool startsWith (std::string_view s, std::string_view prefix) noexcept
{
    return s.size() >= prefix.size() && s.substr (0, prefix.size()) == prefix;
}

bool endsWith (std::string_view s, std::string_view suffix) noexcept
{
    return s.size() >= suffix.size() && s.substr (s.size() - suffix.size()) == suffix;
}

bool endsWithIgnoreCase (std::string_view s, std::string_view suffix) noexcept
{
    return s.size() >= suffix.size() && equalsIgnoreCase (s.substr (s.size() - suffix.size()), suffix);
}

bool containsIgnoreCase (std::string_view haystack, std::string_view needle) noexcept
{
    if (needle.empty()) return true;
    if (needle.size() > haystack.size()) return false;
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i)
        if (equalsIgnoreCase (haystack.substr (i, needle.size()), needle))
            return true;
    return false;
}

std::string replaceAll (std::string_view s, std::string_view from, std::string_view to)
{
    if (from.empty()) return std::string (s);
    std::string out;
    size_t pos = 0;
    while (pos < s.size())
    {
        const size_t found = s.find (from, pos);
        if (found == std::string_view::npos)
        {
            out.append (s.substr (pos));
            break;
        }
        out.append (s.substr (pos, found - pos));
        out.append (to);
        pos = found + from.size();
    }
    return out;
}

std::vector<std::string> split (std::string_view s, char delimiter, bool keepEmpty)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size())
    {
        const size_t next = s.find (delimiter, start);
        const size_t end = (next == std::string_view::npos) ? s.size() : next;
        if (keepEmpty || end > start)
            out.emplace_back (s.substr (start, end - start));
        if (next == std::string_view::npos) break;
        start = next + 1;
    }
    return out;
}

std::vector<std::string> splitLines (std::string_view s)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size())
    {
        size_t j = i;
        while (j < s.size() && s[j] != '\n' && s[j] != '\r') ++j;
        out.emplace_back (s.substr (i, j - i));
        if (j < s.size() && s[j] == '\r') ++j;
        if (j < s.size() && s[j] == '\n') ++j;
        i = j;
    }
    return out;
}

std::string join (const std::vector<std::string>& parts, std::string_view sep)
{
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0) out.append (sep);
        out.append (parts[i]);
    }
    return out;
}

int64_t toInt64 (std::string_view s, int64_t fallback) noexcept
{
    const std::string t = trim (s);
    if (t.empty()) return fallback;
    char* end = nullptr;
    const long long v = std::strtoll (t.c_str(), &end, 10);
    return (end != t.c_str()) ? static_cast<int64_t> (v) : fallback;
}

double toDouble (std::string_view s, double fallback) noexcept
{
    const std::string t = trim (s);
    if (t.empty()) return fallback;
    char* end = nullptr;
    const double v = std::strtod (t.c_str(), &end);
    return (end != t.c_str()) ? v : fallback;
}
}

//==============================================================================
Time Time::getCurrentTime() noexcept
{
    return Time (currentTimeMillis());
}

int64_t Time::currentTimeMillis() noexcept
{
    return std::chrono::duration_cast<std::chrono::milliseconds> (
        std::chrono::system_clock::now().time_since_epoch()).count();
}

double Time::getMillisecondCounterHiRes() noexcept
{
    static const auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
}

uint32_t Time::getMillisecondCounter() noexcept
{
    return static_cast<uint32_t> (getMillisecondCounterHiRes());
}

std::string Time::toISO8601 (bool includeDividerChars) const
{
    const std::time_t secs = static_cast<std::time_t> (msSinceEpoch / 1000);
    std::tm tmBuf {};
   #if defined(_WIN32)
    gmtime_s (&tmBuf, &secs);
   #else
    gmtime_r (&secs, &tmBuf);
   #endif
    std::ostringstream os;
    if (includeDividerChars)
        os << std::put_time (&tmBuf, "%Y-%m-%dT%H:%M:%SZ");
    else
        os << std::put_time (&tmBuf, "%Y%m%dT%H%M%SZ");
    return os.str();
}

//==============================================================================
std::string File::getFullPathName() const            { auto p = path; return p.make_preferred().string(); }
std::string File::getFileName() const                { return path.filename().string(); }
std::string File::getFileNameWithoutExtension() const { return path.stem().string(); }
std::string File::getFileExtension() const           { return path.extension().string(); }

bool File::hasFileExtension (std::string_view semicolonSeparatedExts) const
{
    std::string actual = Str::toLower (getFileExtension());
    if (! actual.empty() && actual[0] == '.') actual.erase (actual.begin());
    if (actual.empty()) return false;
    for (auto ext : Str::split (semicolonSeparatedExts, ';'))
    {
        ext = Str::toLower (Str::trim (ext));
        if (! ext.empty() && ext[0] == '.') ext.erase (ext.begin());
        if (ext == actual) return true;
    }
    return false;
}

bool File::exists() const noexcept
{
    std::error_code ec;
    return ! path.empty() && std::filesystem::exists (path, ec);
}

bool File::existsAsFile() const noexcept
{
    std::error_code ec;
    return ! path.empty() && std::filesystem::is_regular_file (path, ec);
}

bool File::isDirectory() const noexcept
{
    std::error_code ec;
    return ! path.empty() && std::filesystem::is_directory (path, ec);
}

int64_t File::getSize() const noexcept
{
    std::error_code ec;
    const auto sz = std::filesystem::file_size (path, ec);
    return ec ? 0 : static_cast<int64_t> (sz);
}

Time File::getLastModificationTime() const noexcept
{
    if (path.empty()) return Time (0);
   #if defined(__APPLE__)
    struct stat st {};
    if (::stat (path.c_str(), &st) != 0) return Time (0);
    return Time (static_cast<int64_t> (st.st_mtimespec.tv_sec) * 1000LL
                 + static_cast<int64_t> (st.st_mtimespec.tv_nsec) / 1000000LL);
   #elif defined(_WIN32)
    WIN32_FILE_ATTRIBUTE_DATA data {};
    if (! GetFileAttributesExW (path.c_str(), GetFileExInfoStandard, &data)) return Time (0);
    const uint64_t ticks = (static_cast<uint64_t> (data.ftLastWriteTime.dwHighDateTime) << 32)
                         | static_cast<uint64_t> (data.ftLastWriteTime.dwLowDateTime);
    const int64_t ms = static_cast<int64_t> (ticks / 10000ULL) - 11644473600000LL;
    return Time (ms);
   #else
    struct stat st {};
    if (::stat (path.c_str(), &st) != 0) return Time (0);
    return Time (static_cast<int64_t> (st.st_mtim.tv_sec) * 1000LL
                 + static_cast<int64_t> (st.st_mtim.tv_nsec) / 1000000LL);
   #endif
}

File File::getParentDirectory() const { return File (path.parent_path()); }
File File::getChildFile (std::string_view rel) const
{
    if (rel.empty()) return *this;
    auto combined = (path / std::filesystem::path (std::string (rel))).lexically_normal();
    auto s = combined.string();
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\'))
        s.pop_back();
    return File (std::filesystem::path (std::move (s)));
}

File File::withFileExtension (std::string_view newExt) const
{
    auto p = path;
    p.replace_extension (std::filesystem::path (std::string (newExt)));
    return File (std::move (p));
}

bool File::createDirectory() const noexcept
{
    std::error_code ec;
    if (isDirectory()) return true;
    return std::filesystem::create_directories (path, ec);
}

bool File::deleteFile() const noexcept
{
    std::error_code ec;
    return std::filesystem::remove (path, ec);
}

bool File::deleteRecursively() const noexcept
{
    std::error_code ec;
    return std::filesystem::remove_all (path, ec) > 0 || ! exists();
}

bool File::moveFileTo (const File& target) const noexcept
{
    std::error_code ec;
    std::filesystem::rename (path, target.path, ec);
    if (! ec) return true;
    std::filesystem::copy_file (path, target.path, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return false;
    std::filesystem::remove (path, ec);
    return true;
}

bool File::copyFileTo (const File& target) const noexcept
{
    std::error_code ec;
    return std::filesystem::copy_file (path, target.path, std::filesystem::copy_options::overwrite_existing, ec);
}

std::string File::loadFileAsString() const
{
    std::ifstream in (path, std::ios::binary);
    if (! in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::vector<uint8_t> File::loadFileAsBytes() const
{
    std::ifstream in (path, std::ios::binary | std::ios::ate);
    if (! in) return {};
    const auto sz = in.tellg();
    if (sz <= 0) return {};
    std::vector<uint8_t> out (static_cast<size_t> (sz));
    in.seekg (0, std::ios::beg);
    if (! in.read (reinterpret_cast<char*> (out.data()), static_cast<std::streamsize> (out.size())))
        return {};
    return out;
}

bool File::replaceWithText (std::string_view text) const
{
    return replaceWithData (text.data(), text.size());
}

bool File::replaceWithData (const void* data, size_t size) const
{
    if (path.has_parent_path())
    {
        std::error_code ec;
        std::filesystem::create_directories (path.parent_path(), ec);
    }
    std::ofstream out (path, std::ios::binary | std::ios::trunc);
    if (! out) return false;
    if (size > 0 && data)
        out.write (static_cast<const char*> (data), static_cast<std::streamsize> (size));
    out.flush();
    return static_cast<bool> (out);
}

std::vector<File> File::findChildFiles (bool files, bool dirs, bool recursive) const
{
    std::vector<File> out;
    std::error_code ec;
    if (! isDirectory()) return out;
    auto push = [&] (const std::filesystem::directory_entry& e) {
        std::error_code entryEc;
        if ((files && e.is_regular_file (entryEc) && ! entryEc)
            || (dirs && e.is_directory (entryEc) && ! entryEc))
            out.emplace_back (e.path());
    };
    if (recursive)
    {
        std::filesystem::recursive_directory_iterator it (path, std::filesystem::directory_options::skip_permission_denied, ec);
        std::filesystem::recursive_directory_iterator end;
        for (; ! ec && it != end; it.increment (ec))
            push (*it);
    }
    else
    {
        std::filesystem::directory_iterator it (path, std::filesystem::directory_options::skip_permission_denied, ec);
        std::filesystem::directory_iterator end;
        for (; ! ec && it != end; it.increment (ec))
            push (*it);
    }
    return out;
}

File File::getSpecialTempDirectory()
{
    std::error_code ec;
    return File (std::filesystem::temp_directory_path (ec));
}

File File::getUserHomeDirectory()
{
   #if defined(_WIN32)
    if (const char* p = std::getenv ("USERPROFILE")) return File (p);
   #else
    if (const char* p = std::getenv ("HOME")) return File (p);
   #endif
    return getSpecialTempDirectory();
}

File File::getUserApplicationDataDirectory()
{
   #if defined(__APPLE__)
    return getUserHomeDirectory().getChildFile ("Library/Application Support");
   #elif defined(_WIN32)
    if (const char* p = std::getenv ("APPDATA")) return File (p);
    return getUserHomeDirectory();
   #else
    if (const char* p = std::getenv ("XDG_CONFIG_HOME")) return File (p);
    return getUserHomeDirectory().getChildFile (".config");
   #endif
}

File File::getCurrentExecutableFile()
{
   #if defined(__APPLE__)
    uint32_t sz = 0;
    _NSGetExecutablePath (nullptr, &sz);
    std::string buf (sz, '\0');
    if (_NSGetExecutablePath (buf.data(), &sz) == 0)
        return File (std::filesystem::path (buf.c_str()));
   #elif defined(_WIN32)
    char buf[MAX_PATH] {};
    if (GetModuleFileNameA (nullptr, buf, MAX_PATH) > 0)
        return File (std::filesystem::path (buf));
   #else
    char buf[4096] {};
    const ssize_t n = readlink ("/proc/self/exe", buf, sizeof (buf) - 1);
    if (n > 0) return File (std::filesystem::path (std::string (buf, static_cast<size_t> (n))));
   #endif
    return {};
}

//==============================================================================
namespace
{
    std::atomic<uint64_t> gTempSeq { 0 };

    std::string makeUniqueTempName (std::string_view suffix)
    {
        const uint64_t id = ++gTempSeq;
        const uint64_t t  = static_cast<uint64_t> (Time::currentTimeMillis());
        return "torq_tmp_" + std::to_string (t) + "_" + std::to_string (id) + std::string (suffix);
    }
}

TemporaryFile::TemporaryFile (std::string_view suffix)
    : tempFile (File::getSpecialTempDirectory().getChildFile (makeUniqueTempName (suffix))) {}

TemporaryFile::TemporaryFile (const File& target, std::string_view suffix)
    : targetFile (target),
      tempFile (target.getParentDirectory().getChildFile ("." + target.getFileName() + "." + makeUniqueTempName (suffix))) {}

TemporaryFile::~TemporaryFile()
{
    if (! moved && tempFile.exists())
        tempFile.deleteRecursively();
}

bool TemporaryFile::overwriteTargetFileWithTemporary()
{
    if (targetFile.getFullPathName().empty() || ! tempFile.exists())
        return false;
    if (tempFile.moveFileTo (targetFile))
    {
        moved = true;
        return true;
    }
    return false;
}

//==============================================================================
Thread::Thread (std::string threadName) : name (std::move (threadName)) {}

namespace
{
    thread_local Thread* currentTqThread = nullptr;
}

Thread* Thread::getCurrentThread() noexcept
{
    return currentTqThread;
}

Thread::~Thread()
{
    stopThread (4000);
}

void Thread::startThread (int priority)
{
    if (running.load (std::memory_order_acquire))
        return;
    if (worker.joinable())
        worker.join();
    shouldExit.store (false, std::memory_order_release);
    running.store (true, std::memory_order_release);
    worker = std::thread ([this, priority] {
        currentTqThread = this;
       #if defined(__APPLE__)
        pthread_setname_np (name.substr (0, 63).c_str());
        if (priority >= 4)
            pthread_set_qos_class_self_np (QOS_CLASS_USER_INTERACTIVE, 0);
        else if (priority == 3)
            pthread_set_qos_class_self_np (QOS_CLASS_USER_INITIATED, 0);
        else if (priority == 1)
            pthread_set_qos_class_self_np (QOS_CLASS_UTILITY, 0);
        else if (priority <= 0)
            pthread_set_qos_class_self_np (QOS_CLASS_BACKGROUND, 0);
       #elif defined(_WIN32)
        if (priority >= 4)
            SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        else if (priority == 3)
            SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        else if (priority == 1)
            SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        else if (priority <= 0)
            SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_LOWEST);
       #elif defined(__linux__)
        pthread_setname_np (pthread_self(), name.substr (0, 15).c_str());
        (void) priority;
       #endif
        run();
        currentTqThread = nullptr;
        running.store (false, std::memory_order_release);
    });
}

bool Thread::stopThread (int timeOutMilliseconds)
{
    signalThreadShouldExit();
    if (! worker.joinable())
        return true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds (max (1, timeOutMilliseconds));
    while (running.load (std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for (std::chrono::milliseconds (1));
    if (worker.joinable())
        worker.join();
    return ! running.load (std::memory_order_acquire);
}

void Thread::sleep (int milliseconds)
{
    if (milliseconds > 0)
        std::this_thread::sleep_for (std::chrono::milliseconds (milliseconds));
}

void Thread::yield() { std::this_thread::yield(); }

//==============================================================================
PropertiesFile::PropertiesFile (File storageFile) : file (std::move (storageFile))
{
    load();
}

PropertiesFile::~PropertiesFile()
{
    saveIfNeeded();
}

void PropertiesFile::load()
{
    if (! file.existsAsFile()) return;
    const std::string xmlStr = file.loadFileAsString();
    if (auto doc = XmlElement::parse (xmlStr))
    {
        std::lock_guard<std::mutex> lk (mu);
        for (const auto& child : doc->getChildren())
        {
            if (child && child->getTagName() == "VALUE")
                values[child->getStringAttribute ("name")] = child->getStringAttribute ("val");
        }
    }
}

void PropertiesFile::setValue (const std::string& key, const std::string& val)
{
    std::lock_guard<std::mutex> lk (mu);
    if (auto it = values.find (key); it != values.end() && it->second == val) return;
    values[key] = val;
    dirty = true;
}

void PropertiesFile::setValue (const std::string& key, int val)    { setValue (key, std::to_string (val)); }
void PropertiesFile::setValue (const std::string& key, double val) { setValue (key, std::to_string (val)); }
void PropertiesFile::setValue (const std::string& key, bool val)   { setValue (key, val ? std::string ("1") : std::string ("0")); }

void PropertiesFile::removeValue (const std::string& key)
{
    std::lock_guard<std::mutex> lk (mu);
    if (values.erase (key) > 0) dirty = true;
}

std::string PropertiesFile::getValue (const std::string& key, std::string_view def) const
{
    std::lock_guard<std::mutex> lk (mu);
    if (auto it = values.find (key); it != values.end()) return it->second;
    return std::string (def);
}

int PropertiesFile::getIntValue (const std::string& key, int def) const
{
    return static_cast<int> (Str::toInt64 (getValue (key, std::to_string (def)), def));
}

double PropertiesFile::getDoubleValue (const std::string& key, double def) const
{
    return Str::toDouble (getValue (key, std::to_string (def)), def);
}

bool PropertiesFile::getBoolValue (const std::string& key, bool def) const
{
    const std::string v = Str::toLower (Str::trim (getValue (key, def ? "1" : "0")));
    return v == "1" || v == "true" || v == "yes";
}

bool PropertiesFile::containsKey (const std::string& key) const
{
    std::lock_guard<std::mutex> lk (mu);
    return values.count (key) > 0;
}

bool PropertiesFile::saveIfNeeded()
{
    {
        std::lock_guard<std::mutex> lk (mu);
        if (! dirty) return true;
    }
    return save();
}

bool PropertiesFile::save()
{
    XmlElement root ("PROPERTIES");
    {
        std::lock_guard<std::mutex> lk (mu);
        for (const auto& [k, v] : values)
        {
            auto* child = root.createChild ("VALUE");
            child->setAttribute ("name", k);
            child->setAttribute ("val", v);
        }
        dirty = false;
    }
    TemporaryFile tmp (file);
    if (! tmp.getFile().replaceWithText (root.toString()))
        return false;
    return tmp.overwriteTargetFileWithTemporary();
}

//==============================================================================
bool DynamicLibrary::open (const std::string& path)
{
    close();
   #if defined(_WIN32)
    handle = static_cast<void*> (LoadLibraryA (path.c_str()));
   #else
    handle = dlopen (path.c_str(), RTLD_LOCAL | RTLD_NOW);
   #endif
    return handle != nullptr;
}

void DynamicLibrary::close()
{
    if (! handle) return;
   #if defined(_WIN32)
    FreeLibrary (static_cast<HMODULE> (handle));
   #else
    dlclose (handle);
   #endif
    handle = nullptr;
}

void* DynamicLibrary::getFunction (const std::string& symbolName) const
{
    if (! handle) return nullptr;
   #if defined(_WIN32)
    return reinterpret_cast<void*> (GetProcAddress (static_cast<HMODULE> (handle), symbolName.c_str()));
   #else
    return dlsym (handle, symbolName.c_str());
   #endif
}

//==============================================================================
namespace SystemStats
{
int getNumCpus() noexcept
{
    return max (1, static_cast<int> (std::thread::hardware_concurrency()));
}

std::string getOperatingSystemName()
{
   #if defined(__APPLE__) && TARGET_OS_IPHONE
    return "iPadOS";
   #elif defined(__APPLE__)
    return "macOS";
   #elif defined(_WIN32)
    return "Windows";
   #else
    return "Linux";
   #endif
}

std::string getStackBacktrace()
{
   #if !defined(_WIN32)
    void* frames[64] {};
    const int n = backtrace (frames, 64);
    char** syms = backtrace_symbols (frames, n);
    std::string out;
    if (syms)
    {
        for (int i = 0; i < n; ++i)
        {
            out += syms[i];
            out += '\n';
        }
        std::free (syms);
    }
    return out;
   #else
    return {};
   #endif
}
}
}
