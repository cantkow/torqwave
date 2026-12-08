#pragma once

#include "torq/TorqCore.h"
#include "torq/TorqThreads.h"
#include "tq/CoreTypes.h"
#include "tq/Deflate.h"
#include "tq/Http.h"
#include "tq/Socket.h"
#include "tq/Xml.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#if ! TORQ_WINDOWS
 #include <fcntl.h>
 #include <sys/stat.h>
#endif

namespace torq
{
    //==========================================================================
    // Time & RelativeTime
    class RelativeTime
    {
    public:
        explicit constexpr RelativeTime (double secs = 0.0) noexcept : secVal (secs) {}
        static constexpr RelativeTime milliseconds (int64 ms) noexcept { return RelativeTime (static_cast<double> (ms) * 0.001); }
        static constexpr RelativeTime seconds (double s) noexcept      { return RelativeTime (s); }
        static constexpr RelativeTime secondsValue (double s) noexcept { return RelativeTime (s); }
        static constexpr RelativeTime minutes (double m) noexcept { return RelativeTime (m * 60.0); }
        static constexpr RelativeTime hours (double h) noexcept   { return RelativeTime (h * 3600.0); }
        static constexpr RelativeTime days (double d) noexcept    { return RelativeTime (d * 86400.0); }
        [[nodiscard]] constexpr double inSeconds() const noexcept      { return secVal; }
        [[nodiscard]] constexpr double inMilliseconds() const noexcept { return secVal * 1000.0; }
        [[nodiscard]] constexpr double inMinutes() const noexcept      { return secVal / 60.0; }
        [[nodiscard]] constexpr double inHours() const noexcept        { return secVal / 3600.0; }
        [[nodiscard]] constexpr double inDays() const noexcept         { return secVal / 86400.0; }
    private:
        double secVal = 0.0;
    };

    class Time
    {
    public:
        Time() noexcept = default;
        explicit Time (int64 epochMs) noexcept : inner (epochMs) {}
        Time (const tq::Time& t) noexcept : inner (t) {}
        Time (int year, int month, int day, int hours, int minutes, int secs = 0, int ms = 0, bool useLocalTime = true) noexcept
        {
            std::tm tm {};
            tm.tm_year = year - 1900;
            tm.tm_mon  = month;
            tm.tm_mday = day;
            tm.tm_hour = hours;
            tm.tm_min  = minutes;
            tm.tm_sec  = secs;
            tm.tm_isdst = -1;
            const std::time_t tt = useLocalTime ? std::mktime (&tm)
                                               #if TORQ_WINDOWS
                                                : _mkgmtime (&tm);
                                               #else
                                                : timegm (&tm);
                                               #endif
            inner = tq::Time (static_cast<int64> (tt) * 1000 + ms);
        }

        [[nodiscard]] static Time getCurrentTime() noexcept             { return Time (tq::Time::getCurrentTime()); }
        [[nodiscard]] static int64 currentTimeMillis() noexcept         { return tq::Time::currentTimeMillis(); }
        [[nodiscard]] static double getMillisecondCounterHiRes() noexcept { return tq::Time::getMillisecondCounterHiRes(); }
        [[nodiscard]] static uint32 getMillisecondCounter() noexcept    { return tq::Time::getMillisecondCounter(); }

        [[nodiscard]] int64 toMilliseconds() const noexcept { return inner.toMilliseconds(); }
        [[nodiscard]] String toISO8601 (bool includeDividerChars = true) const { return String (inner.toISO8601 (includeDividerChars)); }
        [[nodiscard]] static Time fromISO8601 (const String& iso) noexcept
        {
            const auto& s = iso.toStdString();
            if (s.size() < 8) return Time (0);
            int y = 0, mo = 1, d = 1, h = 0, mi = 0, sec = 0;
            if (std::sscanf (s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) < 3)
                if (std::sscanf (s.c_str(), "%d-%d-%d", &y, &mo, &d) < 3)
                    if (std::sscanf (s.c_str(), "%4d%2d%2dT%2d%2d%2d", &y, &mo, &d, &h, &mi, &sec) < 3)
                        return Time (0);
            std::tm tm {};
            tm.tm_year = y - 1900;
            tm.tm_mon  = mo - 1;
            tm.tm_mday = d;
            tm.tm_hour = h;
            tm.tm_min  = mi;
            tm.tm_sec  = sec;
           #if TORQ_WINDOWS
            const std::time_t tt = _mkgmtime (&tm);
           #else
            const std::time_t tt = timegm (&tm);
           #endif
            return Time (static_cast<int64> (tt) * 1000);
        }
        [[nodiscard]] String formatted (const String& format) const
        {
            const std::time_t tt = static_cast<std::time_t> (toMilliseconds() / 1000);
            std::tm tm {};
           #if TORQ_WINDOWS
            localtime_s (&tm, &tt);
           #else
            localtime_r (&tt, &tm);
           #endif
            char buf[256] {};
            std::strftime (buf, sizeof (buf), format.toRawUTF8(), &tm);
            return String (buf);
        }
        [[nodiscard]] String toString (bool includeDate, bool includeTime, bool includeSeconds = true, bool use24HourClock = false) const
        {
            String fmt;
            if (includeDate) fmt += "%d %b %Y";
            if (includeDate && includeTime) fmt += " ";
            if (includeTime) fmt += use24HourClock ? (includeSeconds ? "%H:%M:%S" : "%H:%M") : (includeSeconds ? "%I:%M:%S %p" : "%I:%M %p");
            return formatted (fmt);
        }

        Time operator+ (RelativeTime d) const noexcept { return Time (toMilliseconds() + static_cast<int64> (d.inMilliseconds())); }
        Time operator- (RelativeTime d) const noexcept { return Time (toMilliseconds() - static_cast<int64> (d.inMilliseconds())); }
        RelativeTime operator- (Time o) const noexcept { return RelativeTime (static_cast<double> (toMilliseconds() - o.toMilliseconds()) * 0.001); }
        bool operator== (const Time& o) const noexcept { return toMilliseconds() == o.toMilliseconds(); }
        bool operator!= (const Time& o) const noexcept { return toMilliseconds() != o.toMilliseconds(); }
        bool operator<  (const Time& o) const noexcept { return toMilliseconds() < o.toMilliseconds(); }
        bool operator<= (const Time& o) const noexcept { return toMilliseconds() <= o.toMilliseconds(); }
        bool operator>  (const Time& o) const noexcept { return toMilliseconds() > o.toMilliseconds(); }
        bool operator>= (const Time& o) const noexcept { return toMilliseconds() >= o.toMilliseconds(); }

    private:
        tq::Time inner;
    };

    //==========================================================================
    // Streams: InputStream, OutputStream, FileInputStream, FileOutputStream, MemoryInputStream,
    //          MemoryOutputStream, BufferedInputStream, GZIPDecompressorInputStream
    class InputStream
    {
    public:
        virtual ~InputStream() = default;
        virtual int64 getTotalLength() = 0;
        virtual bool isExhausted() = 0;
        virtual int read (void* destBuffer, int maxBytesToRead) = 0;
        virtual int64 getPosition() = 0;
        virtual bool setPosition (int64 newPosition) = 0;

        [[nodiscard]] int64 getNumBytesRemaining() { const auto t = getTotalLength(); return t >= 0 ? jmax (int64 (0), t - getPosition()) : -1; }
        bool skipNextBytes (int64 n) { return setPosition (getPosition() + n); }

        uint8 readByte()  { uint8 b = 0; read (&b, 1); return b; }
        int16 readShort() { uint8 b[2] {}; read (b, 2); return static_cast<int16> (static_cast<uint16> (b[0]) | (static_cast<uint16> (b[1]) << 8)); }
        int16 readShortBigEndian() { uint8 b[2] {}; read (b, 2); return static_cast<int16> ((static_cast<uint16> (b[0]) << 8) | static_cast<uint16> (b[1])); }
        int32 readInt()   { uint8 b[4] {}; read (b, 4); return static_cast<int32> (ByteOrder::littleEndianInt (b)); }
        int32 readIntBigEndian() { uint8 b[4] {}; read (b, 4); return static_cast<int32> (ByteOrder::bigEndianInt (b)); }
        int64 readInt64() { uint8 b[8] {}; read (b, 8); return static_cast<int64> (ByteOrder::littleEndianInt64 (b)); }
        int64 readInt64BigEndian() { uint8 b[8] {}; read (b, 8); return static_cast<int64> (ByteOrder::bigEndianInt64 (b)); }
        float readFloat() { int32 i = readInt(); float f = 0; std::memcpy (&f, &i, 4); return f; }
        double readDouble() { int64 i = readInt64(); double d = 0; std::memcpy (&d, &i, 8); return d; }

        size_t readIntoMemoryBlock (MemoryBlock& dest, ssize_t maxBytes = -1)
        {
            size_t total = 0;
            uint8 chunk[8192];
            while (maxBytes < 0 || static_cast<ssize_t> (total) < maxBytes)
            {
                const int want = maxBytes < 0 ? static_cast<int> (sizeof (chunk))
                                              : static_cast<int> (jmin<ssize_t> (sizeof (chunk), maxBytes - static_cast<ssize_t> (total)));
                const int got = read (chunk, want);
                if (got <= 0) break;
                dest.append (chunk, static_cast<size_t> (got));
                total += static_cast<size_t> (got);
            }
            return total;
        }
        [[nodiscard]] String readEntireStreamAsString()
        {
            MemoryBlock mb;
            readIntoMemoryBlock (mb);
            return mb.toString();
        }
        [[nodiscard]] String readNextLine()
        {
            std::string line;
            char c = 0;
            while (read (&c, 1) == 1)
            {
                if (c == '\n') break;
                if (c != '\r') line.push_back (c);
            }
            return String (std::move (line));
        }
        [[nodiscard]] String readString()
        {
            std::string s;
            char c = 0;
            while (read (&c, 1) == 1 && c != '\0') s.push_back (c);
            return String (std::move (s));
        }
    };

    class OutputStream
    {
    public:
        virtual ~OutputStream() = default;
        virtual void flush() = 0;
        virtual bool setPosition (int64 newPosition) = 0;
        virtual int64 getPosition() = 0;
        virtual bool write (const void* dataToWrite, size_t numberOfBytes) = 0;

        bool writeByte (char b) { return write (&b, 1); }
        bool writeShort (int16 v) { uint8 b[2] { static_cast<uint8> (v & 0xff), static_cast<uint8> ((v >> 8) & 0xff) }; return write (b, 2); }
        bool writeShortBigEndian (int16 v) { uint8 b[2] { static_cast<uint8> ((v >> 8) & 0xff), static_cast<uint8> (v & 0xff) }; return write (b, 2); }
        bool writeInt (int32 v) { uint8 b[4]; ByteOrder::writeLittleEndianInt (b, static_cast<uint32> (v)); return write (b, 4); }
        bool writeIntBigEndian (int32 v) { uint8 b[4]; ByteOrder::writeBigEndianInt (b, static_cast<uint32> (v)); return write (b, 4); }
        bool writeInt64 (int64 v) { uint8 b[8]; ByteOrder::writeLittleEndianInt64 (b, static_cast<uint64> (v)); return write (b, 8); }
        bool writeFloat (float f) { int32 i = 0; std::memcpy (&i, &f, 4); return writeInt (i); }
        bool writeDouble (double d) { int64 i = 0; std::memcpy (&i, &d, 8); return writeInt64 (i); }
        bool writeText (const String& s, bool asUtf16 = false, bool writeBom = false, const char* = nullptr)
        {
            (void) asUtf16; (void) writeBom;
            return write (s.toRawUTF8(), s.getNumBytesAsUTF8());
        }
        bool writeString (const String& s)
        {
            return write (s.toRawUTF8(), s.getNumBytesAsUTF8() + 1);
        }
        OutputStream& operator<< (const MemoryBlock& mb)
        {
            if (! mb.isEmpty()) write (mb.getData(), mb.getSize());
            return *this;
        }
        OutputStream& operator<< (const String& s)
        {
            write (s.toRawUTF8(), s.getNumBytesAsUTF8());
            return *this;
        }
        int64 writeFromInputStream (InputStream& src, int64 maxBytes)
        {
            int64 total = 0;
            uint8 chunk[8192];
            while (maxBytes < 0 || total < maxBytes)
            {
                const int want = maxBytes < 0 ? static_cast<int> (sizeof (chunk))
                                              : static_cast<int> (jmin<int64> (sizeof (chunk), maxBytes - total));
                const int got = src.read (chunk, want);
                if (got <= 0) break;
                if (! write (chunk, static_cast<size_t> (got))) break;
                total += got;
            }
            return total;
        }
    };

    class MemoryInputStream final : public InputStream
    {
    public:
        MemoryInputStream (const void* sourceData, size_t dataSize, bool keepCopy)
        {
            if (keepCopy && sourceData && dataSize > 0)
            {
                owned.assign (static_cast<const uint8*> (sourceData), static_cast<const uint8*> (sourceData) + dataSize);
                ptr = owned.data();
                len = owned.size();
            }
            else
            {
                ptr = static_cast<const uint8*> (sourceData);
                len = sourceData ? dataSize : 0;
            }
        }
        MemoryInputStream (const MemoryBlock& mb, bool keepCopy)
            : MemoryInputStream (mb.getData(), mb.getSize(), keepCopy) {}

        int64 getTotalLength() override { return static_cast<int64> (len); }
        bool isExhausted() override     { return pos >= len; }
        int64 getPosition() override    { return static_cast<int64> (pos); }
        bool setPosition (int64 newPos) override
        {
            pos = static_cast<size_t> (jlimit<int64> (0, static_cast<int64> (len), newPos));
            return true;
        }
        int read (void* dest, int maxBytes) override
        {
            if (! dest || maxBytes <= 0 || pos >= len) return 0;
            const size_t n = jmin (static_cast<size_t> (maxBytes), len - pos);
            std::memcpy (dest, ptr + pos, n);
            pos += n;
            return static_cast<int> (n);
        }
        [[nodiscard]] const void* getData() const noexcept { return ptr; }
        [[nodiscard]] size_t getDataSize() const noexcept  { return len; }

    private:
        std::vector<uint8> owned;
        const uint8* ptr = nullptr;
        size_t len = 0;
        size_t pos = 0;
    };

    class MemoryOutputStream final : public OutputStream
    {
    public:
        explicit MemoryOutputStream (size_t initialCapacity = 256) : target (&owned) { owned.ensureSize (0); (void) initialCapacity; }
        explicit MemoryOutputStream (MemoryBlock& dest, bool appendToExisting = false) : target (&dest)
        {
            pos = appendToExisting ? dest.getSize() : 0;
            if (! appendToExisting) dest.setSize (0);
        }

        void flush() override {}
        int64 getPosition() override { return static_cast<int64> (pos); }
        bool setPosition (int64 newPos) override
        {
            pos = static_cast<size_t> (jmax<int64> (0, newPos));
            if (pos > target->getSize()) target->setSize (pos, true);
            return true;
        }
        bool write (const void* data, size_t n) override
        {
            if (! data || n == 0) return true;
            if (pos + n > target->getSize()) target->setSize (pos + n);
            std::memcpy (static_cast<uint8*> (target->getData()) + pos, data, n);
            pos += n;
            return true;
        }

        [[nodiscard]] const void* getData() const noexcept { return target->getData(); }
        [[nodiscard]] size_t getDataSize() const noexcept  { return target->getSize(); }
        [[nodiscard]] MemoryBlock getMemoryBlock() const   { return *target; }
        [[nodiscard]] String toString() const              { return target->toString(); }
        [[nodiscard]] String toUTF8() const                { return target->toString(); }
        void reset() { target->reset(); pos = 0; }

    private:
        MemoryBlock owned;
        MemoryBlock* target = nullptr;
        size_t pos = 0;
    };

    class BufferedInputStream final : public InputStream
    {
    public:
        BufferedInputStream (InputStream* source, int, bool deleteSourceWhenDeleted)
            : src (source), owns (deleteSourceWhenDeleted) {}
        ~BufferedInputStream() override { if (owns) delete src; }

        int64 getTotalLength() override { return src ? src->getTotalLength() : 0; }
        bool isExhausted() override     { return ! src || src->isExhausted(); }
        int64 getPosition() override    { return src ? src->getPosition() : 0; }
        bool setPosition (int64 p) override { return src && src->setPosition (p); }
        int read (void* d, int n) override { return src ? src->read (d, n) : 0; }
    private:
        InputStream* src = nullptr;
        bool owns = false;
    };

    class GZIPDecompressorInputStream final : public InputStream
    {
    public:
        enum Format { zlibFormat = 0, deflateFormat, gzipFormat };

        GZIPDecompressorInputStream (InputStream* source, bool deleteSource, Format fmt = gzipFormat, int64 = -1)
        {
            std::unique_ptr<InputStream> owned (deleteSource ? source : nullptr);
            if (source)
            {
                MemoryBlock comp;
                source->readIntoMemoryBlock (comp);
                const auto span = std::span<const uint8_t> (static_cast<const uint8_t*> (comp.getData()), comp.getSize());
                std::optional<std::vector<uint8_t>> dec;
                if (fmt == gzipFormat && span.size() >= 18 && span[0] == 0x1fu && span[1] == 0x8bu && span[2] == 8u)
                {
                    const uint8_t flg = span[3];
                    size_t off = 10;
                    if ((flg & 4u) != 0 && off + 2 <= span.size())
                        off += 2u + static_cast<size_t> (span[off] | (span[off + 1] << 8));
                    if ((flg & 8u) != 0) { while (off < span.size() && span[off] != 0) ++off; if (off < span.size()) ++off; }
                    if ((flg & 16u) != 0) { while (off < span.size() && span[off] != 0) ++off; if (off < span.size()) ++off; }
                    if ((flg & 2u) != 0 && off + 2 <= span.size()) off += 2;
                    if (off + 8 <= span.size())
                        dec = tq::inflateRaw (span.subspan (off, span.size() - off - 8));
                }
                else if (fmt == zlibFormat)
                {
                    dec = tq::inflateZlib (span);
                }
                else
                {
                    dec = tq::inflateRaw (span);
                }
                if (dec) data = std::move (*dec);
            }
        }

        int64 getTotalLength() override { return static_cast<int64> (data.size()); }
        bool isExhausted() override     { return pos >= data.size(); }
        int64 getPosition() override    { return static_cast<int64> (pos); }
        bool setPosition (int64 p) override { pos = static_cast<size_t> (jlimit<int64> (0, static_cast<int64> (data.size()), p)); return true; }
        int read (void* d, int n) override
        {
            if (! d || n <= 0 || pos >= data.size()) return 0;
            const size_t k = jmin (static_cast<size_t> (n), data.size() - pos);
            std::memcpy (d, data.data() + pos, k);
            pos += k;
            return static_cast<int> (k);
        }

    private:
        std::vector<uint8_t> data;
        size_t pos = 0;
    };

    //==========================================================================
    // File, FileInputStream, FileOutputStream, TemporaryFile, RangedDirectoryIterator, FileSearchPath
    class FileInputStream;
    class FileOutputStream;

    class File
    {
    public:
        enum TypesOfFileToFind
        {
            findDirectories = 1,
            findFiles       = 2,
            findFilesAndDirectories = 3,
            ignoreHiddenFiles = 4
        };

        enum class FollowSymlinks { no = 0, yes, noCycles };

        enum SpecialLocationType
        {
            userHomeDirectory = 0,
            userDocumentsDirectory,
            userDesktopDirectory,
            userMusicDirectory,
            userMoviesDirectory,
            userApplicationDataDirectory,
            commonApplicationDataDirectory,
            commonDocumentsDirectory,
            tempDirectory,
            currentExecutableFile,
            currentApplicationFile,
            invokedExecutableFile,
            hostApplicationPath,
            globalApplicationsDirectory
        };

        File() = default;
        File (const String& fullPath) : inner (std::string_view (fullPath.toStdString())) {}
        File (const char* fullPath) : inner (std::string_view (fullPath ? fullPath : "")) {}
        explicit File (const tq::File& f) : inner (f) {}
        explicit File (const std::filesystem::path& p) : inner (p) {}

        [[nodiscard]] const tq::File& rawFile() const noexcept { return inner; }
        [[nodiscard]] const std::filesystem::path& nativePath() const noexcept { return inner.nativePath(); }

        [[nodiscard]] static bool isAbsolutePath (const String& path)
        {
            if (path.isEmpty()) return false;
            return std::filesystem::path (path.toStdString()).is_absolute();
        }
        [[nodiscard]] static String createLegalFileName (const String& name)
        {
            return name.removeCharacters ("\"#@,;:<>*^|?\\/");
        }
        [[nodiscard]] static String descriptionOfSizeInBytes (int64 bytes)
        {
            if (bytes < 1024) return String (bytes) + " bytes";
            if (bytes < 1024 * 1024) return String (static_cast<double> (bytes) / 1024.0, 1) + " KB";
            if (bytes < 1024ll * 1024ll * 1024ll) return String (static_cast<double> (bytes) / (1024.0 * 1024.0), 1) + " MB";
            return String (static_cast<double> (bytes) / (1024.0 * 1024.0 * 1024.0), 2) + " GB";
        }
        [[nodiscard]] static String addTrailingSeparator (const String& path)
        {
            if (path.isEmpty()) return path;
            const char sep = getSeparatorChar();
            return (path.endsWithChar (static_cast<torq_wchar> (sep)) || path.endsWithChar ('/')) ? path : (path + sep);
        }
        [[nodiscard]] static char getSeparatorChar() noexcept
        {
           #if TORQ_WINDOWS
            return '\\';
           #else
            return '/';
           #endif
        }
        [[nodiscard]] static String getSeparatorString() { return String (getSeparatorChar()); }
        [[nodiscard]] static File getCurrentWorkingDirectory()
        {
            std::error_code ec;
            return File (std::filesystem::current_path (ec));
        }
        [[nodiscard]] static File createTempFile (const String& fileNameEnding)
        {
            static std::atomic<uint64_t> counter { 0 };
            const uint64_t id = ++counter;
            const auto base = getSpecialLocation (tempDirectory);
            const String suffix = fileNameEnding.isEmpty() ? String (".tmp")
                                                           : (fileNameEnding.startsWithChar ('.') ? fileNameEnding : ("." + fileNameEnding));
            return base.getChildFile ("tq_tmp_" + String (static_cast<int64> (Time::currentTimeMillis())) + "_" + String (static_cast<uint64> (id)) + suffix);
        }
        [[nodiscard]] static File getSpecialLocation (SpecialLocationType loc)
        {
            switch (loc)
            {
                case userHomeDirectory:        return File (tq::File::getUserHomeDirectory());
                case userDocumentsDirectory:   return File (tq::File::getUserHomeDirectory().getChildFile ("Documents"));
                case userDesktopDirectory:     return File (tq::File::getUserHomeDirectory().getChildFile ("Desktop"));
                case userMusicDirectory:       return File (tq::File::getUserHomeDirectory().getChildFile ("Music"));
                case userMoviesDirectory:      return File (tq::File::getUserHomeDirectory().getChildFile ("Movies"));
                case userApplicationDataDirectory: return File (tq::File::getUserApplicationDataDirectory());
                case commonApplicationDataDirectory:
                   #if TORQ_MAC
                    return File ("/Library");
                   #elif TORQ_WINDOWS || TORQ_IOS
                    return File (tq::File::getUserApplicationDataDirectory());
                   #else
                    return File ("/usr/share");
                   #endif
                case commonDocumentsDirectory: return File (tq::File::getUserHomeDirectory().getChildFile ("Documents"));
                case tempDirectory:            return File (tq::File::getSpecialTempDirectory());
                case currentExecutableFile:
                case invokedExecutableFile:
                case hostApplicationPath:      return File (tq::File::getCurrentExecutableFile());
                case currentApplicationFile:
                {
                    auto exe = File (tq::File::getCurrentExecutableFile());
                   #if TORQ_APPLE
                    auto p = exe;
                    for (int i = 0; i < 4; ++i)
                    {
                        if (p.getFileExtension().equalsIgnoreCase (".app")) return p;
                        p = p.getParentDirectory();
                    }
                   #endif
                    return exe;
                }
                case globalApplicationsDirectory:
                   #if TORQ_MAC
                    return File ("/Applications");
                   #elif TORQ_IOS
                    return File (tq::File::getUserHomeDirectory());
                   #elif TORQ_WINDOWS
                    return File ("C:\\Program Files");
                   #else
                    return File ("/usr/bin");
                   #endif
            }
            return {};
        }

        [[nodiscard]] String getFullPathName() const             { return String (inner.getFullPathName()); }
        [[nodiscard]] String getFileName() const                 { return String (inner.getFileName()); }
        [[nodiscard]] String getFileNameWithoutExtension() const { return String (inner.getFileNameWithoutExtension()); }
        [[nodiscard]] String getFileExtension() const            { return String (inner.getFileExtension()); }
        [[nodiscard]] bool hasFileExtension (const String& exts) const { return inner.hasFileExtension (exts.toStdString()); }
        [[nodiscard]] bool exists() const noexcept               { return inner.exists(); }
        [[nodiscard]] bool existsAsFile() const noexcept         { return inner.existsAsFile(); }
        [[nodiscard]] bool isDirectory() const noexcept          { return inner.isDirectory(); }
        [[nodiscard]] bool isHidden() const noexcept             { return getFileName().startsWithChar ('.'); }
        [[nodiscard]] bool hasWriteAccess() const noexcept
        {
            std::error_code ec;
            const auto st = std::filesystem::status (inner.nativePath(), ec);
            if (ec) return true;
            return (st.permissions() & std::filesystem::perms::owner_write) != std::filesystem::perms::none;
        }
        [[nodiscard]] int64 getSize() const noexcept             { return inner.getSize(); }
        [[nodiscard]] Time getLastModificationTime() const noexcept { return Time (inner.getLastModificationTime()); }
        [[nodiscard]] Time getCreationTime() const noexcept         { return getLastModificationTime(); }
        [[nodiscard]] File getParentDirectory() const            { return File (inner.getParentDirectory()); }
        [[nodiscard]] File getChildFile (const String& rel) const { return File (inner.getChildFile (rel.toStdString())); }
        [[nodiscard]] File getSiblingFile (const String& rel) const { return getParentDirectory().getChildFile (rel); }
        [[nodiscard]] File withFileExtension (const String& ext) const { return File (inner.withFileExtension (ext.toStdString())); }
        [[nodiscard]] String getRelativePathFrom (const File& dir) const
        {
            std::error_code ec;
            auto rel = std::filesystem::relative (inner.nativePath(), dir.inner.nativePath(), ec);
            return ec ? getFullPathName() : String (rel.make_preferred().string());
        }
        [[nodiscard]] bool isAChildOf (const File& potentialParent) const
        {
            const String me = getFullPathName();
            const String parRaw = potentialParent.getFullPathName();
            if (me.isEmpty() || parRaw.isEmpty()) return false;
            const String par = addTrailingSeparator (parRaw);
            return me.startsWith (par) && me != parRaw;
        }
        [[nodiscard]] File getNonexistentChildFile (const String& prefix, const String& suffix, bool putNumbersInBrackets = true) const
        {
            File f = getChildFile (prefix + suffix);
            for (int n = 1; f.exists(); ++n)
            {
                const String num = putNumbersInBrackets ? (" (" + String (n) + ")") : String (n);
                f = getChildFile (prefix + num + suffix);
            }
            return f;
        }
        [[nodiscard]] File getNonexistentSibling (bool putNumbersInBrackets = true) const
        {
            return getParentDirectory().getNonexistentChildFile (getFileNameWithoutExtension(), getFileExtension(), putNumbersInBrackets);
        }

        Result createDirectory() const noexcept { return inner.createDirectory() ? Result::ok() : Result::fail ("Could not create directory"); }
        Result create() const
        {
            getParentDirectory().createDirectory();
            std::ofstream out (inner.nativePath(), std::ios::binary | std::ios::app);
            return out ? Result::ok() : Result::fail ("Could not create file");
        }
        bool deleteFile() const noexcept          { return inner.deleteFile(); }
        bool deleteRecursively() const noexcept   { return inner.deleteRecursively(); }
        bool moveToTrash() const noexcept         { return inner.deleteRecursively(); }
        bool moveFileTo (const File& dst) const noexcept { return inner.moveFileTo (dst.inner); }
        bool replaceFileIn (const File& dst) const noexcept
        {
            std::error_code ec;
            std::filesystem::rename (inner.nativePath(), dst.inner.nativePath(), ec);
            if (! ec) return true;
            if (copyFileTo (dst))
            {
                deleteFile();
                return true;
            }
            return false;
        }
        bool copyFileTo (const File& dst) const noexcept { return inner.copyFileTo (dst.inner); }
        bool copyDirectoryTo (const File& dst) const noexcept
        {
            std::error_code ec;
            std::filesystem::copy (inner.nativePath(), dst.inner.nativePath(),
                                   std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, ec);
            return ! ec;
        }
        bool setReadOnly (bool readOnly, bool = false) const noexcept
        {
            std::error_code ec;
            auto perms = std::filesystem::status (inner.nativePath(), ec).permissions();
            if (ec) return false;
            if (readOnly)
                perms &= ~(std::filesystem::perms::owner_write | std::filesystem::perms::group_write | std::filesystem::perms::others_write);
            else
                perms |= std::filesystem::perms::owner_write;
            std::filesystem::permissions (inner.nativePath(), perms, ec);
            return ! ec;
        }
        bool setLastModificationTime (Time t) const noexcept
        {
           #if ! TORQ_WINDOWS
            const int64 ms = t.toMilliseconds();
            const int64 sec = ms >= 0 ? (ms / 1000) : ((ms - 999) / 1000);
            const int64 remMs = ms - sec * 1000;
            struct timespec ts[2];
            ts[0].tv_sec = static_cast<time_t> (sec);
            ts[0].tv_nsec = static_cast<long> (remMs * 1000000);
            ts[1] = ts[0];
            return ::utimensat (AT_FDCWD, inner.nativePath().c_str(), ts, 0) == 0;
           #else
            std::error_code ec;
            const auto nowSys = std::chrono::system_clock::now();
            const auto nowFile = std::filesystem::file_time_type::clock::now();
            const auto targetSys = std::chrono::system_clock::time_point (std::chrono::milliseconds (t.toMilliseconds()));
            const auto targetFile = nowFile + std::chrono::duration_cast<std::filesystem::file_time_type::duration> (targetSys - nowSys);
            std::filesystem::last_write_time (inner.nativePath(), targetFile, ec);
            return ! ec;
           #endif
        }
        [[nodiscard]] bool hasIdenticalContentTo (const File& other) const
        {
            if (! existsAsFile() || ! other.existsAsFile()) return false;
            if (getSize() != other.getSize()) return false;
            return inner.loadFileAsBytes() == other.inner.loadFileAsBytes();
        }
        void revealToUser() const;
        bool startAsProcess (const String& params = {}) const;

        [[nodiscard]] String loadFileAsString() const { return String (inner.loadFileAsString()); }
        bool loadFileAsData (MemoryBlock& dest) const
        {
            const auto b = inner.loadFileAsBytes();
            dest.replaceAll (b.data(), b.size());
            return existsAsFile();
        }
        bool replaceWithText (const String& text, bool = false, bool = false, const char* = nullptr) const
        {
            return inner.replaceWithText (text.toStdString());
        }
        bool replaceWithData (const void* data, size_t size) const { return inner.replaceWithData (data, size); }
        bool appendText (const String& text) const
        {
            std::ofstream out (inner.nativePath(), std::ios::binary | std::ios::app);
            if (! out) return false;
            out.write (text.toRawUTF8(), static_cast<std::streamsize> (text.getNumBytesAsUTF8()));
            return static_cast<bool> (out);
        }

        [[nodiscard]] std::unique_ptr<FileInputStream> createInputStream() const;
        [[nodiscard]] std::unique_ptr<FileOutputStream> createOutputStream (size_t = 0) const;

        [[nodiscard]] Array<File> findChildFiles (int whatToLookFor, bool searchRecursively, const String& wildCardPattern = "*",
                                                  FollowSymlinks = FollowSymlinks::yes) const
        {
            Array<File> out;
            const bool wantFiles = (whatToLookFor & findFiles) != 0;
            const bool wantDirs  = (whatToLookFor & findDirectories) != 0;
            const bool skipHidden = (whatToLookFor & ignoreHiddenFiles) != 0;
            StringArray patterns;
            if (wildCardPattern.isNotEmpty() && wildCardPattern != "*")
            {
                for (const auto& tok : StringArray::fromTokens (wildCardPattern, ";,", "\""))
                    if (tok.trim().isNotEmpty())
                        patterns.add (tok.trim());
            }
            for (const auto& f : inner.findChildFiles (wantFiles, wantDirs, searchRecursively))
            {
                File wrapped (f);
                if (skipHidden && wrapped.isHidden()) continue;
                if (! patterns.isEmpty())
                {
                    bool matched = false;
                    const String fname = wrapped.getFileName();
                    for (const auto& pat : patterns)
                        if (fname.matchesWildcard (pat, true)) { matched = true; break; }
                    if (! matched) continue;
                }
                out.add (std::move (wrapped));
            }
            return out;
        }
        int findChildFiles (Array<File>& results, int whatToLookFor, bool searchRecursively, const String& wildCardPattern = "*",
                            FollowSymlinks follow = FollowSymlinks::yes) const
        {
            const auto found = findChildFiles (whatToLookFor, searchRecursively, wildCardPattern, follow);
            results.addArray (found);
            return found.size();
        }
        [[nodiscard]] int getNumberOfChildFiles (int whatToLookFor, const String& wildCardPattern = "*") const
        {
            return findChildFiles (whatToLookFor, false, wildCardPattern).size();
        }

        bool operator== (const File& o) const noexcept { return inner == o.inner; }
        bool operator!= (const File& o) const noexcept { return inner != o.inner; }
        bool operator<  (const File& o) const noexcept { return inner < o.inner; }

    private:
        tq::File inner;
    };

    inline bool ChildProcessCoordinator::launchWorkerProcess (const File& executableToLaunch,
                                                              const String& commandLineUniqueID,
                                                              int timeoutMs, int)
    {
        killWorkerProcess();
        std::string endpoint;
        if (! channel.listen (endpoint)) return false;

        const std::vector<std::string> args {
            executableToLaunch.getFullPathName().toStdString(),
            "--" + commandLineUniqueID.toStdString() + "=" + endpoint
        };
        if (! proc.start (args)) { channel.close(); return false; }

        const int waitMs = timeoutMs > 0 ? timeoutMs : 5000;
        if (! channel.accept (waitMs))
        {
            proc.kill();
            channel.close();
            return false;
        }

        stopping.store (false);
        readerThread = std::thread ([this] {
            std::vector<uint8_t> payload;
            while (! stopping.load())
            {
                if (! channel.receiveMessage (payload, 250))
                {
                    if (! channel.isConnected() || ! proc.isRunning()) break;
                    continue;
                }
                MemoryBlock mb (payload.data(), payload.size());
                handleMessageFromWorker (mb);
            }
            if (! stopping.load())
                handleConnectionLost();
        });
        return true;
    }

    class FileInputStream final : public InputStream
    {
    public:
        explicit FileInputStream (const File& f) : file (f), stream (f.nativePath(), std::ios::binary)
        {
            if (stream.is_open())
            {
                stream.seekg (0, std::ios::end);
                totalLen = static_cast<int64> (stream.tellg());
                stream.seekg (0, std::ios::beg);
            }
        }
        [[nodiscard]] bool openedOk() const noexcept { return stream.is_open(); }
        [[nodiscard]] bool failedToOpen() const noexcept { return ! stream.is_open(); }
        [[nodiscard]] Result getStatus() const { return stream.is_open() ? Result::ok() : Result::fail ("Could not open file for writing"); }
        [[nodiscard]] const File& getFile() const noexcept { return file; }
        int64 getTotalLength() override { return totalLen; }
        bool isExhausted() override     { return ! stream.is_open() || curPos >= totalLen; }
        int64 getPosition() override    { return curPos; }
        bool setPosition (int64 newPos) override
        {
            if (! stream.is_open()) return false;
            curPos = jlimit<int64> (0, totalLen, newPos);
            stream.clear();
            stream.seekg (static_cast<std::streamoff> (curPos), std::ios::beg);
            return static_cast<bool> (stream);
        }
        int read (void* dest, int maxBytes) override
        {
            if (! stream.is_open() || ! dest || maxBytes <= 0) return 0;
            stream.read (static_cast<char*> (dest), static_cast<std::streamsize> (maxBytes));
            const int got = static_cast<int> (stream.gcount());
            curPos += got;
            return got;
        }
    private:
        File file;
        std::ifstream stream;
        int64 totalLen = 0;
        int64 curPos = 0;
    };

    class FileOutputStream final : public OutputStream
    {
    public:
        explicit FileOutputStream (const File& f, size_t = 0) : file (f)
        {
            f.getParentDirectory().createDirectory();
            if (f.existsAsFile())
            {
                stream.open (f.nativePath(), std::ios::binary | std::ios::in | std::ios::out);
                if (stream.is_open())
                    stream.seekp (0, std::ios::end);
            }
            else
            {
                stream.open (f.nativePath(), std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc);
                if (! stream.is_open())
                    stream.open (f.nativePath(), std::ios::binary | std::ios::out | std::ios::trunc);
            }
        }
        [[nodiscard]] bool openedOk() const noexcept { return stream.is_open(); }
        [[nodiscard]] bool failedToOpen() const noexcept { return ! stream.is_open(); }
        [[nodiscard]] Result getStatus() const { return stream.is_open() ? Result::ok() : Result::fail ("Could not open file for writing"); }
        [[nodiscard]] const File& getFile() const noexcept { return file; }
        void flush() override { if (stream.is_open()) stream.flush(); }
        int64 getPosition() override { return stream.is_open() ? static_cast<int64> (stream.tellp()) : 0; }
        bool setPosition (int64 newPos) override
        {
            if (! stream.is_open()) return false;
            stream.clear();
            stream.seekp (static_cast<std::streamoff> (jmax<int64> (0, newPos)), std::ios::beg);
            return static_cast<bool> (stream);
        }
        bool write (const void* data, size_t n) override
        {
            if (! stream.is_open()) return false;
            if (n == 0) return true;
            stream.write (static_cast<const char*> (data), static_cast<std::streamsize> (n));
            return static_cast<bool> (stream);
        }
        Result truncate()
        {
            const int64 p = getPosition();
            flush();
            stream.close();
            std::error_code ec;
            std::filesystem::resize_file (file.nativePath(), static_cast<uintmax_t> (jmax<int64> (0, p)), ec);
            stream.open (file.nativePath(), std::ios::binary | std::ios::in | std::ios::out);
            setPosition (p);
            return ec ? Result::fail ("Truncate failed") : Result::ok();
        }
    private:
        File file;
        std::fstream stream;
    };

    inline std::unique_ptr<FileInputStream> File::createInputStream() const
    {
        auto s = std::make_unique<FileInputStream> (*this);
        return s->openedOk() ? std::move (s) : nullptr;
    }
    inline std::unique_ptr<FileOutputStream> File::createOutputStream (size_t buf) const
    {
        auto s = std::make_unique<FileOutputStream> (*this, buf);
        return s->openedOk() ? std::move (s) : nullptr;
    }

    class TemporaryFile
    {
    public:
        TemporaryFile() : inner (".tmp") {}
        explicit TemporaryFile (const String& suffix) : inner (suffix.toStdString()) {}
        explicit TemporaryFile (const char* suffix) : inner (suffix ? suffix : ".tmp") {}
        explicit TemporaryFile (const File& target, const String& suffix = ".tmp") : inner (target.rawFile(), suffix.toStdString()) {}
        [[nodiscard]] File getFile() const { return File (inner.getFile()); }
        [[nodiscard]] File getTargetFile() const { return File (inner.getTargetFile()); }
        bool overwriteTargetFileWithTemporary() { return inner.overwriteTargetFileWithTemporary(); }
    private:
        tq::TemporaryFile inner;
    };

    struct DirectoryEntry
    {
        File f;
        [[nodiscard]] const File& getFile() const noexcept { return f; }
        [[nodiscard]] bool isDirectory() const noexcept    { return f.isDirectory(); }
        [[nodiscard]] int64 getFileSize() const noexcept   { return f.getSize(); }
        [[nodiscard]] Time getModificationTime() const noexcept { return f.getLastModificationTime(); }
    };

    class RangedDirectoryIterator
    {
    public:
        RangedDirectoryIterator() = default;
        RangedDirectoryIterator (const File& dir, bool isRecursive, const String& wildCard = "*", int whatToLookFor = File::findFiles)
        {
            for (const auto& f : dir.findChildFiles (whatToLookFor, isRecursive, wildCard))
                entries.push_back ({ f });
        }
        auto begin() const noexcept { return entries.begin(); }
        auto end() const noexcept   { return entries.end(); }
    private:
        std::vector<DirectoryEntry> entries;
    };

    class FileSearchPath
    {
    public:
        FileSearchPath() = default;
        explicit FileSearchPath (const String& pathList)
        {
            for (const auto& tok : StringArray::fromTokens (pathList, ";", "\""))
                if (tok.trim().isNotEmpty()) dirs.add (File (tok.trim()));
        }
        void add (const File& dir, int insertIdx = -1)
        {
            if (insertIdx < 0) dirs.add (dir);
            else dirs.insert (insertIdx, dir);
        }
        void addIfNotAlreadyThere (const File& dir) { dirs.addIfNotAlreadyThere (dir); }
        void addPath (const FileSearchPath& other) { for (const auto& d : other.dirs) addIfNotAlreadyThere (d); }
        [[nodiscard]] int getNumPaths() const noexcept { return dirs.size(); }
        [[nodiscard]] File operator[] (int i) const { return dirs[i]; }
        [[nodiscard]] String toString() const
        {
            StringArray s;
            for (const auto& d : dirs) s.add (d.getFullPathName());
            return s.joinIntoString (";");
        }
        [[nodiscard]] Array<File> findChildFiles (int whatToLookFor, bool recursive, const String& wildCard = "*") const
        {
            Array<File> out;
            for (const auto& d : dirs) out.addArray (d.findChildFiles (whatToLookFor, recursive, wildCard));
            return out;
        }
    private:
        Array<File> dirs;
    };

    class WildcardFileFilter
    {
    public:
        WildcardFileFilter (const String& fileWildcards, const String& dirWildcards, const String& desc)
            : filePats (StringArray::fromTokens (fileWildcards, ";,", "\"")),
              dirPats (StringArray::fromTokens (dirWildcards, ";,", "\"")),
              description (desc) {}
        [[nodiscard]] bool isFileSuitable (const File& f) const
        {
            if (filePats.isEmpty()) return true;
            for (const auto& p : filePats) if (f.getFileName().matchesWildcard (p.trim(), true)) return true;
            return false;
        }
        [[nodiscard]] bool isDirectorySuitable (const File& f) const
        {
            if (dirPats.isEmpty()) return true;
            for (const auto& p : dirPats) if (f.getFileName().matchesWildcard (p.trim(), true)) return true;
            return false;
        }
        [[nodiscard]] const String& getDescription() const noexcept { return description; }
    private:
        StringArray filePats, dirPats;
        String description;
    };

    class FileInputSource
    {
    public:
        explicit FileInputSource (const File& f, bool = false) : file (f) {}
        [[nodiscard]] InputStream* createInputStream() const { return file.createInputStream().release(); }
        [[nodiscard]] const File& getFile() const noexcept { return file; }
    private:
        File file;
    };

    class ZipFile
    {
    public:
        struct ZipEntry { String filename; int64 uncompressedSize = 0; };
        class Builder
        {
        public:
            void addFile (const File& fileToAdd, int compressionLevel, const String& storedPathName = {})
            {
                const auto bytes = fileToAdd.rawFile().loadFileAsBytes();
                const String name = storedPathName.isNotEmpty() ? storedPathName : fileToAdd.getFileName();
                inner.addEntry (name.toStdString(), bytes, compressionLevel > 0);
            }
            bool writeToStream (OutputStream& stream, double* progress = nullptr) const
            {
                const auto zipBytes = inner.build();
                if (progress) *progress = 1.0;
                return ! zipBytes.empty() && stream.write (zipBytes.data(), zipBytes.size());
            }
        private:
            tq::ZipArchive::Builder inner;
        };
        explicit ZipFile (const File& f) { const auto b = f.rawFile().loadFileAsBytes(); archive = tq::ZipArchive::open (b); loadEntries(); }
        explicit ZipFile (InputStream& in) { MemoryBlock mb; in.readIntoMemoryBlock (mb); archive = tq::ZipArchive::open (std::span<const uint8_t> (static_cast<const uint8_t*> (mb.getData()), mb.getSize())); loadEntries(); }
        ZipFile (InputStream* in, bool deleteStream)
        {
            std::unique_ptr<InputStream> owned (deleteStream ? in : nullptr);
            if (in) { MemoryBlock mb; in->readIntoMemoryBlock (mb); archive = tq::ZipArchive::open (std::span<const uint8_t> (static_cast<const uint8_t*> (mb.getData()), mb.getSize())); loadEntries(); }
        }
        [[nodiscard]] int getNumEntries() const noexcept { return static_cast<int> (entries.size()); }
        [[nodiscard]] const ZipEntry* getEntry (int idx) const noexcept { return isPositiveAndBelow (idx, getNumEntries()) ? &entries[static_cast<size_t> (idx)] : nullptr; }
        [[nodiscard]] int getIndexOfFileName (const String& name, bool ignoreCase = false) const
        {
            for (int i = 0; i < getNumEntries(); ++i)
                if (ignoreCase ? entries[static_cast<size_t> (i)].filename.equalsIgnoreCase (name) : (entries[static_cast<size_t> (i)].filename == name))
                    return i;
            return -1;
        }
        [[nodiscard]] InputStream* createStreamForEntry (int idx) const
        {
            if (! archive || ! isPositiveAndBelow (idx, getNumEntries())) return nullptr;
            auto data = archive->extract (static_cast<size_t> (idx));
            if (! data) return nullptr;
            return new MemoryInputStream (data->data(), data->size(), true);
        }
        Result uncompressTo (const File& targetDir, bool overwrite = true) const
        {
            if (! archive) return Result::fail ("Invalid zip archive");
            std::string err;
            if (! archive->extractToDirectory (targetDir.nativePath(), overwrite, &err))
                return Result::fail (String (err.empty() ? "Unzip failed" : err));
            return Result::ok();
        }
    private:
        std::optional<tq::ZipArchive> archive;
        std::vector<ZipEntry> entries;
        void loadEntries()
        {
            if (! archive) return;
            for (const auto& e : archive->entries())
                entries.push_back ({ String (e.name), static_cast<int64> (e.uncompressedSize) });
        }
    };

    //==========================================================================
    // XmlElement & XmlDocument (clean-room DOM returning torq::String)
    class XmlElement
    {
    public:
        struct TextFormat
        {
            String customEncoding;
            String dtd;
            int maximumLineLength = 60;
            bool addDefaultHeader = true;
            bool isSingleLine = false;
            [[nodiscard]] TextFormat singleLine() const { auto f = *this; f.isSingleLine = true; return f; }
            [[nodiscard]] TextFormat withoutHeader() const { auto f = *this; f.addDefaultHeader = false; return f; }
        };

        explicit XmlElement (const String& tagName) : tag (tagName) {}
        XmlElement (const XmlElement& other)
            : tag (other.tag), textNode (other.textNode), textContent (other.textContent), attrs (other.attrs)
        {
            for (const auto& c : other.children)
                children.push_back (std::make_unique<XmlElement> (*c));
        }

        [[nodiscard]] const String& getTagName() const noexcept { return tag; }
        void setTagName (const String& newTagName) { tag = newTagName; }
        [[nodiscard]] bool hasTagName (const String& name) const noexcept { return tag == name; }

        void setAttribute (const String& name, const String& value)
        {
            for (auto& [k, v] : attrs) if (k == name) { v = value; return; }
            attrs.emplace_back (name, value);
        }
        void setAttribute (const String& name, const char* value) { setAttribute (name, String (value ? value : "")); }
        void setAttribute (const String& name, int v)    { setAttribute (name, String (v)); }
        void setAttribute (const String& name, int64 v)  { setAttribute (name, String (v)); }
        void setAttribute (const String& name, double v)
        {
            if (std::isnan (v)) { setAttribute (name, String ("nan")); return; }
            if (std::isinf (v)) { setAttribute (name, String (v < 0 ? "-inf" : "inf")); return; }
            std::ostringstream os;
            os << std::setprecision (17) << v;
            setAttribute (name, String (os.str()));
        }
        void setAttribute (const String& name, bool v)   { setAttribute (name, String (v ? "1" : "0")); }
        void removeAttribute (const String& name)
        {
            attrs.erase (std::remove_if (attrs.begin(), attrs.end(), [&] (const auto& p) { return p.first == name; }), attrs.end());
        }
        void removeAllAttributes() { attrs.clear(); }

        [[nodiscard]] int getNumAttributes() const noexcept { return static_cast<int> (attrs.size()); }
        [[nodiscard]] const String& getAttributeName (int i) const noexcept  { return attrs[static_cast<size_t> (i)].first; }
        [[nodiscard]] const String& getAttributeValue (int i) const noexcept { return attrs[static_cast<size_t> (i)].second; }
        [[nodiscard]] bool hasAttribute (const String& name) const noexcept
        {
            for (const auto& [k, v] : attrs) if (k == name) return true;
            return false;
        }
        [[nodiscard]] String getStringAttribute (const String& name, const String& def = {}) const
        {
            for (const auto& [k, v] : attrs) if (k == name) return v;
            return def;
        }
        [[nodiscard]] int getIntAttribute (const String& name, int def = 0) const noexcept
        {
            for (const auto& [k, v] : attrs) if (k == name) return v.getIntValue();
            return def;
        }
        [[nodiscard]] int64 getInt64Attribute (const String& name, int64 def = 0) const noexcept
        {
            for (const auto& [k, v] : attrs) if (k == name) return v.getLargeIntValue();
            return def;
        }
        [[nodiscard]] double getDoubleAttribute (const String& name, double def = 0.0) const noexcept
        {
            for (const auto& [k, v] : attrs) if (k == name) return v.getDoubleValue();
            return def;
        }
        [[nodiscard]] bool getBoolAttribute (const String& name, bool def = false) const noexcept
        {
            for (const auto& [k, v] : attrs)
                if (k == name) return v == "1" || v.equalsIgnoreCase ("true") || v.equalsIgnoreCase ("yes");
            return def;
        }

        void addTextElement (const String& text)
        {
            auto t = std::make_unique<XmlElement> (String());
            t->textNode = true;
            t->textContent = text;
            children.push_back (std::move (t));
        }
        [[nodiscard]] bool isTextElement() const noexcept { return textNode; }
        [[nodiscard]] const String& getText() const noexcept { return textContent; }
        [[nodiscard]] String getAllSubText() const
        {
            String out;
            for (const auto& c : children)
                out += c->isTextElement() ? c->getText() : c->getAllSubText();
            return out;
        }

        void addChildElement (XmlElement* child) { if (child) children.emplace_back (child); }
        XmlElement* createNewChildElement (const String& tagName)
        {
            auto c = std::make_unique<XmlElement> (tagName);
            auto* raw = c.get();
            children.push_back (std::move (c));
            return raw;
        }
        void deleteAllChildElements() { children.clear(); }
        void deleteAllTextElements()
        {
            children.erase (std::remove_if (children.begin(), children.end(), [] (const auto& c) { return c->isTextElement(); }), children.end());
        }
        [[nodiscard]] bool isEquivalentTo (const XmlElement* other, bool ignoreOrderOfAttributes) const noexcept
        {
            if (other == nullptr) return false;
            if (tag != other->tag || textNode != other->textNode || textContent != other->textContent) return false;
            if (attrs.size() != other->attrs.size() || children.size() != other->children.size()) return false;
            if (ignoreOrderOfAttributes)
            {
                for (const auto& [k, v] : attrs)
                    if (! other->hasAttribute (k) || other->getStringAttribute (k) != v) return false;
            }
            else
            {
                if (attrs != other->attrs) return false;
            }
            for (size_t i = 0; i < children.size(); ++i)
                if (! children[i]->isEquivalentTo (other->children[i].get(), ignoreOrderOfAttributes)) return false;
            return true;
        }
        void deleteAllChildElementsWithTagName (const String& tagName)
        {
            children.erase (std::remove_if (children.begin(), children.end(), [&] (const auto& c) { return c->hasTagName (tagName); }), children.end());
        }
        [[nodiscard]] int getNumChildElements() const noexcept { return static_cast<int> (children.size()); }
        [[nodiscard]] XmlElement* getChildElement (int idx) const noexcept
        {
            return isPositiveAndBelow (idx, getNumChildElements()) ? children[static_cast<size_t> (idx)].get() : nullptr;
        }
        [[nodiscard]] XmlElement* getChildByName (const String& name) const noexcept
        {
            for (const auto& c : children) if (! c->isTextElement() && c->hasTagName (name)) return c.get();
            return nullptr;
        }
        [[nodiscard]] XmlElement* getChildByAttribute (const String& attrName, const String& attrVal) const noexcept
        {
            for (const auto& c : children)
                if (! c->isTextElement() && c->hasAttribute (attrName) && c->getStringAttribute (attrName) == attrVal)
                    return c.get();
            return nullptr;
        }
        void removeChildElement (XmlElement* childToRemove, bool shouldDelete)
        {
            for (auto it = children.begin(); it != children.end(); ++it)
            {
                if (it->get() == childToRemove)
                {
                    if (! shouldDelete) it->release();
                    children.erase (it);
                    return;
                }
            }
        }
        [[nodiscard]] XmlElement* getFirstChildElement() const noexcept
        {
            for (const auto& c : children) if (! c->isTextElement()) return c.get();
            return nullptr;
        }

        struct ChildRange
        {
            std::vector<XmlElement*> list;
            auto begin() const noexcept { return list.begin(); }
            auto end() const noexcept   { return list.end(); }
        };
        [[nodiscard]] ChildRange getChildIterator() const
        {
            ChildRange r;
            for (const auto& c : children) if (! c->isTextElement()) r.list.push_back (c.get());
            return r;
        }
        [[nodiscard]] ChildRange getChildWithTagNameIterator (const String& tagName) const
        {
            ChildRange r;
            for (const auto& c : children) if (! c->isTextElement() && c->hasTagName (tagName)) r.list.push_back (c.get());
            return r;
        }

        [[nodiscard]] String toString() const { return toString (TextFormat {}); }
        [[nodiscard]] String toString (const TextFormat& fmt) const
        {
            return String (toTqXml()->toString (fmt.addDefaultHeader, fmt.isSingleLine ? 0 : 2));
        }
        bool writeTo (const File& file) const { return writeTo (file, TextFormat {}); }
        bool writeTo (const File& file, const TextFormat& fmt) const
        {
            return file.replaceWithText (toString (fmt));
        }

        static std::unique_ptr<XmlElement> fromTqXml (const tq::XmlElement& src)
        {
            auto dst = std::make_unique<XmlElement> (String (src.getTagName()));
            dst->textNode = src.isTextElement();
            dst->textContent = String (src.getText());
            for (const auto& a : src.getAttributes())
                dst->setAttribute (String (a.name), String (a.value));
            for (const auto& c : src.getChildren())
                dst->children.push_back (fromTqXml (*c));
            return dst;
        }

        [[nodiscard]] std::unique_ptr<tq::XmlElement> toTqXml() const
        {
            auto dst = std::make_unique<tq::XmlElement> (tag.toStdString());
            for (const auto& [k, v] : attrs)
                dst->setAttribute (k.toStdString(), v.toStdString());
            for (const auto& c : children)
            {
                if (c->isTextElement()) dst->addTextElement (c->getText().toStdString());
                else dst->addChild (c->toTqXml());
            }
            return dst;
        }

    private:
        String tag;
        bool textNode = false;
        String textContent;
        std::vector<std::pair<String, String>> attrs;
        std::vector<std::unique_ptr<XmlElement>> children;
    };

    class XmlDocument
    {
    public:
        explicit XmlDocument (const String& text) : xmlText (text) {}
        explicit XmlDocument (const File& f) : xmlText (f.loadFileAsString()) {}
        [[nodiscard]] std::unique_ptr<XmlElement> getDocumentElement (bool = false)
        {
            std::string err;
            auto parsed = tq::XmlElement::parse (xmlText.toStdString(), &err);
            lastError = String (err);
            return parsed ? XmlElement::fromTqXml (*parsed) : nullptr;
        }
        [[nodiscard]] const String& getLastParseError() const noexcept { return lastError; }
        [[nodiscard]] static std::unique_ptr<XmlElement> parse (const String& text) { XmlDocument d (text); return d.getDocumentElement(); }
        [[nodiscard]] static std::unique_ptr<XmlElement> parse (const File& f) { XmlDocument d (f); return d.getDocumentElement(); }
    private:
        String xmlText;
        String lastError;
    };

    [[nodiscard]] inline std::unique_ptr<XmlElement> parseXML (const String& text) { return XmlDocument::parse (text); }
    [[nodiscard]] inline std::unique_ptr<XmlElement> parseXML (const char* text)   { return XmlDocument::parse (String (text)); }
    [[nodiscard]] inline std::unique_ptr<XmlElement> parseXML (const File& f)      { return XmlDocument::parse (f); }

    //==========================================================================
    // PropertySet, PropertiesFile, ApplicationProperties
    class PropertySet
    {
    public:
        virtual ~PropertySet() = default;
        void setValue (const String& k, const var& v) { props.set (k, v.toString()); }
        void setValue (const String& k, const String& v) { props.set (k, v); }
        void setValue (const String& k, const char* v) { props.set (k, String (v ? v : "")); }
        void setValue (const String& k, int v) { props.set (k, String (v)); }
        void setValue (const String& k, double v) { props.set (k, String (v)); }
        void setValue (const String& k, bool v) { props.set (k, v ? "1" : "0"); }
        void setValue (const String& k, const XmlElement* xml) { props.set (k, xml ? xml->toString() : String()); }
        void removeValue (const String& k) { props.remove (k); }
        void clear() { props.clear(); }

        [[nodiscard]] bool containsKey (const String& k) const { return props.containsKey (k); }
        [[nodiscard]] String getValue (const String& k, const String& def = {}) const { return props.getValue (k, def); }
        [[nodiscard]] int getIntValue (const String& k, int def = 0) const { return containsKey (k) ? getValue (k).getIntValue() : def; }
        [[nodiscard]] double getDoubleValue (const String& k, double def = 0.0) const { return containsKey (k) ? getValue (k).getDoubleValue() : def; }
        [[nodiscard]] bool getBoolValue (const String& k, bool def = false) const
        {
            if (! containsKey (k)) return def;
            const auto v = getValue (k);
            return v == "1" || v.equalsIgnoreCase ("true");
        }
        [[nodiscard]] std::unique_ptr<XmlElement> getXmlValue (const String& k) const
        {
            const auto s = getValue (k);
            return s.isNotEmpty() ? parseXML (s) : nullptr;
        }
        [[nodiscard]] StringPairArray& getAllProperties() noexcept { return props; }
        [[nodiscard]] const StringPairArray& getAllProperties() const noexcept { return props; }

    protected:
        StringPairArray props { false };
    };

    class PropertiesFile : public PropertySet
    {
    public:
        struct Options
        {
            String applicationName;
            String filenameSuffix { "settings" };
            String folderName;
            String osxLibrarySubFolder { "Application Support" };
            bool commonToAllUsers = false;
            bool ignoreCaseOfKeyNames = false;
            int millisecondsBeforeSaving = 2000;
            enum StorageFormat { storeAsBinary = 0, storeAsCompressedBinary, storeAsXML };
            StorageFormat storageFormat = storeAsXML;

            [[nodiscard]] File getDefaultFile() const
            {
                const String dirName = folderName.isNotEmpty() ? folderName : applicationName;
                const auto base = File::getSpecialLocation (File::userApplicationDataDirectory).getChildFile (dirName);
                const String ext = filenameSuffix.startsWithChar ('.') ? filenameSuffix : ("." + filenameSuffix);
                return base.getChildFile (applicationName + ext);
            }
        };

        explicit PropertiesFile (const Options& opts) : file (opts.getDefaultFile()) { reload(); }
        PropertiesFile (const File& f, const Options&) : file (f) { reload(); }
        ~PropertiesFile() override { saveIfNeeded(); }

        [[nodiscard]] const File& getFile() const noexcept { return file; }
        bool saveIfNeeded() { return save(); }
        bool save()
        {
            XmlElement root ("PROPERTIES");
            for (int i = 0; i < props.size(); ++i)
            {
                auto* v = root.createNewChildElement ("VALUE");
                v->setAttribute ("name", props.getAllKeys()[i]);
                v->setAttribute ("val", props.getAllValues()[i]);
            }
            file.getParentDirectory().createDirectory();
            return root.writeTo (file);
        }
        bool reload()
        {
            props.clear();
            if (! file.existsAsFile()) return false;
            auto xml = parseXML (file);
            if (! xml) return false;
            for (auto* c : xml->getChildWithTagNameIterator ("VALUE"))
                props.set (c->getStringAttribute ("name"), c->getStringAttribute ("val"));
            return true;
        }
    private:
        File file;
    };

    class ApplicationProperties
    {
    public:
        void setStorageParameters (const PropertiesFile::Options& o) { options = o; }
        [[nodiscard]] PropertiesFile* getUserSettings()
        {
            if (! userSettings) userSettings = std::make_unique<PropertiesFile> (options);
            return userSettings.get();
        }
        bool saveIfNeeded() { return userSettings ? userSettings->saveIfNeeded() : true; }
        void closeFiles() { userSettings.reset(); }
    private:
        PropertiesFile::Options options;
        std::unique_ptr<PropertiesFile> userSettings;
    };

    //==========================================================================
    // Logger & FileLogger
    class Logger
    {
    public:
        virtual ~Logger() = default;
        virtual void logMessage (const String& message) = 0;
        static void setCurrentLogger (Logger* newLogger) noexcept { current().store (newLogger); }
        static Logger* getCurrentLogger() noexcept { return current().load(); }
        static void writeToLog (const String& message)
        {
            if (auto* l = current().load()) l->logMessage (message);
        }
    private:
        static std::atomic<Logger*>& current() noexcept { static std::atomic<Logger*> p { nullptr }; return p; }
    };

    class FileLogger final : public Logger
    {
    public:
        FileLogger (const File& logFile, const String& welcomeMessage, int64 = 128 * 1024) : file (logFile)
        {
            file.getParentDirectory().createDirectory();
            if (welcomeMessage.isNotEmpty()) logMessage (welcomeMessage);
        }
        static FileLogger* createDefaultAppLogger (const String& logFileSubDirectoryName,
                                                   const String& logFileName,
                                                   const String& welcomeMessage,
                                                   int64 maxInitialFileSizeBytes = 128 * 1024)
        {
            const auto dir = File::getSpecialLocation (File::userHomeDirectory)
                                 .getChildFile (
                                    #if TORQ_APPLE
                                     "Library/Logs/" + logFileSubDirectoryName
                                    #else
                                     logFileSubDirectoryName
                                    #endif
                                 );
            return new FileLogger (dir.getChildFile (logFileName), welcomeMessage, maxInitialFileSizeBytes);
        }
        void logMessage (const String& msg) override
        {
            std::lock_guard<std::mutex> lock (mu);
            file.appendText (Time::getCurrentTime().toISO8601 (true) + " " + msg + "\n");
        }
        [[nodiscard]] const File& getLogFile() const noexcept { return file; }
    private:
        File file;
        std::mutex mu;
    };

    //==========================================================================
    // URL, StreamingSocket, DynamicLibrary, SystemStats, Process
    class URL
    {
    public:
        URL() = default;
        explicit URL (const String& u) : urlStr (u) {}
        explicit URL (const File& f) : urlStr ("file://" + f.getFullPathName()), localFile (f) {}
        [[nodiscard]] String toString (bool = true) const { return urlStr; }
        [[nodiscard]] bool isEmpty() const noexcept { return urlStr.isEmpty(); }
        [[nodiscard]] bool isLocalFile() const noexcept { return localFile.exists() || urlStr.startsWith ("file://"); }
        [[nodiscard]] File getLocalFile() const
        {
            if (localFile != File()) return localFile;
            if (urlStr.startsWith ("file://")) return File (urlStr.substring (7));
            return File (urlStr);
        }
        bool launchInDefaultBrowser() const;
    private:
        String urlStr;
        File localFile;
    };

    class StreamingSocket
    {
    public:
        StreamingSocket() : inner (std::make_unique<tq::StreamingSocket>()) {}
        explicit StreamingSocket (std::unique_ptr<tq::StreamingSocket> s) : inner (std::move (s)) {}
        ~StreamingSocket() = default;
        StreamingSocket (const StreamingSocket&) = delete;
        StreamingSocket& operator= (const StreamingSocket&) = delete;

        bool createListener (int portNumber, const String& localHostName = "127.0.0.1")
        {
            return inner && inner->createListener (portNumber, localHostName.toStdString());
        }
        [[nodiscard]] StreamingSocket* waitForNextConnection() const
        {
            if (! inner) return nullptr;
            auto next = inner->waitForNextConnection();
            return next ? new StreamingSocket (std::move (next)) : nullptr;
        }
        bool connect (const String& remoteHostname, int remotePortNumber, int timeoutMs = 3000)
        {
            return inner && inner->connect (remoteHostname.toStdString(), remotePortNumber, timeoutMs);
        }
        void close() { if (inner) inner->close(); }
        int read (void* dest, int maxBytes, bool blockUntilAll) { return inner ? inner->read (dest, maxBytes, blockUntilAll) : -1; }
        int write (const void* src, int numBytes) { return inner ? inner->write (src, numBytes) : -1; }
        int waitUntilReady (bool readyForReading, int timeoutMs) const { return inner ? inner->waitUntilReady (readyForReading, timeoutMs) : -1; }
        [[nodiscard]] bool isConnected() const noexcept { return inner && inner->isConnected(); }
        [[nodiscard]] int getBoundPort() const noexcept { return inner ? inner->getBoundPort() : 0; }
    private:
        std::unique_ptr<tq::StreamingSocket> inner;
    };

    class DynamicLibrary
    {
    public:
        bool open (const String& path) { return inner.open (path.toStdString()); }
        void close() { inner.close(); }
        [[nodiscard]] void* getFunction (const String& sym) const { return inner.getFunction (sym.toStdString()); }
    private:
        tq::DynamicLibrary inner;
    };

    namespace SystemStats
    {
        [[nodiscard]] inline int getNumCpus() noexcept { return tq::SystemStats::getNumCpus(); }
        [[nodiscard]] inline String getOperatingSystemName() { return String (tq::SystemStats::getOperatingSystemName()); }
        [[nodiscard]] inline String getStackBacktrace() { return String (tq::SystemStats::getStackBacktrace()); }
        [[nodiscard]] inline String getEnvironmentVariable (const String& name, const String& def)
        {
            const char* v = std::getenv (name.toRawUTF8());
            return v ? String (v) : def;
        }
        using CrashHandlerFunction = void (*)(void*);
        void setApplicationCrashHandler (CrashHandlerFunction handler);
    }

    namespace Process
    {
        void setDockIconVisible (bool visible);
        bool openDocument (const String& docUrl, const String& params = {});
        [[nodiscard]] bool isRunningUnderDebugger() noexcept;
    }

    namespace JSON
    {
        [[nodiscard]] inline var parse (const char* text) { return parse (String (text)); }
        [[nodiscard]] inline var parse (const File& file) { return parse (file.loadFileAsString()); }
    }
}
