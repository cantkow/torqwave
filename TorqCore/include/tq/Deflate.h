#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace tq
{
    /** IEEE 802.3 CRC-32 (used by PKZIP, PNG, gzip). */
    [[nodiscard]] uint32_t crc32 (std::span<const uint8_t> data, uint32_t initial = 0u) noexcept;

    /** RFC 1950 Adler-32 checksum (used by zlib / PNG IDAT). */
    [[nodiscard]] uint32_t adler32 (std::span<const uint8_t> data, uint32_t initial = 1u) noexcept;

    /** Raw RFC 1951 DEFLATE decompression (stored, fixed Huffman, and dynamic Huffman blocks). */
    [[nodiscard]] std::optional<std::vector<uint8_t>> inflateRaw (std::span<const uint8_t> compressed,
                                                                  std::string* errorOut = nullptr);

    /** Raw RFC 1951 DEFLATE compression (LZ77 + fixed Huffman, with automatic stored fallback). */
    [[nodiscard]] std::vector<uint8_t> deflateRaw (std::span<const uint8_t> uncompressed, int level = 6);

    /** RFC 1950 zlib wrapper around DEFLATE (header + compressed stream + Adler-32). */
    [[nodiscard]] std::optional<std::vector<uint8_t>> inflateZlib (std::span<const uint8_t> compressed,
                                                                   std::string* errorOut = nullptr);
    [[nodiscard]] std::vector<uint8_t> deflateZlib (std::span<const uint8_t> uncompressed, int level = 6);

    //==========================================================================
    /** Clean-room PKZIP archive reader & writer (stored + DEFLATE entries). */
    class ZipArchive
    {
    public:
        struct Entry
        {
            std::string name;
            uint16_t compressionMethod = 0;   // 0 = stored, 8 = deflated
            uint32_t crc = 0;
            uint32_t compressedSize = 0;
            uint32_t uncompressedSize = 0;
            uint32_t localHeaderOffset = 0;
            bool isSymbolicLink = false;
        };

        /** Parses an in-memory PKZIP buffer (central directory + entry index). */
        [[nodiscard]] static std::optional<ZipArchive> open (std::span<const uint8_t> archiveBytes,
                                                             std::string* errorOut = nullptr);

        /** Opens and parses a PKZIP file from disk. */
        [[nodiscard]] static std::optional<ZipArchive> openFile (const std::filesystem::path& filePath,
                                                                 std::string* errorOut = nullptr);

        [[nodiscard]] const std::vector<Entry>& entries() const noexcept { return index; }
        [[nodiscard]] const Entry* findEntry (std::string_view name) const noexcept;

        /** Extracts entry at index i, verifying CRC-32 and uncompressed size. */
        [[nodiscard]] std::optional<std::vector<uint8_t>> extract (size_t entryIndex,
                                                                   std::string* errorOut = nullptr) const;

        /** Extracts all non-symlink entries into targetDir (rejecting path traversal). */
        [[nodiscard]] bool extractToDirectory (const std::filesystem::path& targetDir,
                                               bool overwriteExisting,
                                               std::string* errorOut = nullptr) const;

        /** Builder for creating PKZIP archives in memory. */
        class Builder
        {
        public:
            void addEntry (std::string name, std::span<const uint8_t> data, bool compress = true);
            [[nodiscard]] std::vector<uint8_t> build() const;

        private:
            struct Pending
            {
                std::string name;
                std::vector<uint8_t> raw;
                bool compress = true;
            };
            std::vector<Pending> items;
        };

    private:
        std::vector<uint8_t> storage;
        std::vector<Entry> index;
    };
}
