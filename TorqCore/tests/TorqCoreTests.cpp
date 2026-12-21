#include "tq/TorqHeader.h"
#include "torq/TorqAudio.h"
#include "TorqCoreAssets.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
    int gPassed = 0;
    int gFailed = 0;

    void check (bool cond, const std::string& label)
    {
        if (cond)
        {
            ++gPassed;
        }
        else
        {
            ++gFailed;
            std::cerr << "FAIL: " << label << "\n";
        }
    }

    std::string readFileText (const std::filesystem::path& path)
    {
        std::ifstream in (path, std::ios::binary);
        if (! in)
            return {};
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    void testMath()
    {
        check (tq::clamp (0, 10, -5) == 0 && tq::clamp (0, 10, 15) == 10 && tq::clamp (0, 10, 7) == 7, "math: clamp");
        check (tq::isPositiveAndBelow (0, 4) && ! tq::isPositiveAndBelow (4, 4) && ! tq::isPositiveAndBelow (-1, 4), "math: isPositiveAndBelow");
        check (tq::approximatelyEqual (tq::Decibels::decibelsToGain (0.0f), 1.0f, 1e-6f), "math: 0 dB == gain 1.0");
        check (tq::approximatelyEqual (tq::Decibels::decibelsToGain (-6.0205999f), 0.5f, 1e-4f), "math: -6 dB == gain 0.5");
        check (tq::approximatelyEqual (tq::Decibels::gainToDecibels (0.0f), -100.0f, 1e-6f), "math: gain 0 == -100 dB");
        check (tq::approximatelyEqual (tq::Decibels::gainToDecibels (2.0f), 6.0206f, 1e-3f), "math: gain 2 == +6.02 dB");

        tq::NormalisableRange<float> r (20.0f, 20000.0f);
        r.setSkewForCentre (1000.0f);
        check (tq::approximatelyEqual (r.convertFrom0to1 (0.5f), 1000.0f, 0.5f), "math: NormalisableRange centre skew");
        check (tq::approximatelyEqual (r.convertTo0to1 (1000.0f), 0.5f, 1e-4f), "math: NormalisableRange inverse skew");

        uint8_t buf[8] {};
        tq::ByteOrder::writeLE32 (buf, 0x21324356u);
        check (tq::ByteOrder::readLE32 (buf) == 0x21324356u && buf[0] == 0x56u && buf[3] == 0x21u, "math: ByteOrder LE32");
        tq::ByteOrder::writeBE32 (buf, 0x89504e47u);
        check (tq::ByteOrder::readBE32 (buf) == 0x89504e47u && buf[0] == 0x89u && buf[3] == 0x47u, "math: ByteOrder BE32");

        bool ran = false;
        {
            auto guard = tq::makeScopeGuard ([&] { ran = true; });
            (void) guard;
        }
        check (ran, "math: ScopeGuard executes on scope exit");

        tq::ScopedNoDenormals noDenormals;
        tq::Random rng (42);
        const uint64_t a = rng.nextUint64();
        tq::Random rng2 (42);
        check (a == rng2.nextUint64(), "math: Random deterministic seed");
    }

    void testWireFormat()
    {
        // Empty payload
        const std::vector<uint8_t> empty;
        const auto encEmpty = tq::WireFormat::encodeLegacyBase64 (empty);
        check (encEmpty == "0.", "wire: empty legacy base64 is '0.'");
        auto decEmpty = tq::WireFormat::decodeLegacyBase64 (encEmpty);
        check (decEmpty.has_value() && decEmpty->empty(), "wire: decode empty legacy base64");

        // All lengths 1..97 bytes round-trip
        tq::Random rng (12345);
        bool allRoundTripped = true;
        for (size_t len = 1; len <= 97; ++len)
        {
            std::vector<uint8_t> raw (len);
            for (auto& b : raw) b = static_cast<uint8_t> (rng.nextUint64() & 0xffu);
            const auto enc = tq::WireFormat::encodeLegacyBase64 (raw);
            const auto dec = tq::WireFormat::decodeLegacyBase64 (enc);
            if (! dec || *dec != raw)
            {
                allRoundTripped = false;
                break;
            }
        }
        check (allRoundTripped, "wire: legacy base64 round-trip across lengths 1..97");

        // Binary XML envelope (0x21324356 + LE len + UTF-8 + NUL)
        const std::string xml = "<TORQWAVE_BASIC_SYNTH version=\"1\" cutoff=\"420.0\"/>";
        const auto wrapped = tq::WireFormat::wrapLegacyBinaryXml (xml);
        check (wrapped.size() == 8 + xml.size() + 1, "wire: binary XML size");
        check (tq::ByteOrder::readLE32 (wrapped.data()) == 0x21324356u, "wire: binary XML magic");
        check (tq::ByteOrder::readLE32 (wrapped.data() + 4) == xml.size(), "wire: binary XML length");
        check (wrapped.back() == 0, "wire: binary XML NUL terminator");
        const auto unwrapped = tq::WireFormat::unwrapLegacyBinaryXml (wrapped);
        check (unwrapped.has_value() && *unwrapped == xml, "wire: binary XML unwrap round-trip");

        // RFC 4648 Base64 known test vectors
        auto asSpan = [] (const std::string& s) {
            return std::span<const uint8_t> (reinterpret_cast<const uint8_t*> (s.data()), s.size());
        };
        check (tq::WireFormat::encodeBase64 (asSpan ("foobar")) == "Zm9vYmFy", "wire: RFC 4648 'foobar'");
        check (tq::WireFormat::encodeBase64 (asSpan ("fooba")) == "Zm9vYmE=", "wire: RFC 4648 'fooba'");
        check (tq::WireFormat::encodeBase64 (asSpan ("foob")) == "Zm9vYg==", "wire: RFC 4648 'foob'");
        auto rfcDec = tq::WireFormat::decodeBase64 ("Zm9vYmFy");
        check (rfcDec.has_value() && std::string (rfcDec->begin(), rfcDec->end()) == "foobar", "wire: RFC 4648 decode");

        // VST3 state envelope unpacking: legacy JUCE VC2! binary XML + "<len>.<6-bit-LE>" tags
        const std::vector<uint8_t> compPayload { 'C', 'c', 'n', 'K', 0, 0, 0, 0, 'F', 'B', 'C', 'h', 'P', 'r', 'd', '3' };
        const std::vector<uint8_t> ctrlPayload { 0x10, 0x20, 0x30, 0x40, 0x50 };
        {
            const std::string legacyXml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?> <VST3PluginState><IComponent>"
                + tq::WireFormat::encodeLegacyBase64 (compPayload)
                + "</IComponent><IEditController>"
                + tq::WireFormat::encodeLegacyBase64 (ctrlPayload)
                + "</IEditController></VST3PluginState>";
            const auto vc2Blob = tq::WireFormat::wrapLegacyBinaryXml (legacyXml);
            const auto unpacked = tq::WireFormat::unpackVst3State (vc2Blob);
            check (unpacked.component == compPayload, "wire: unpackVst3State legacy VC2! IComponent");
            check (unpacked.hasController && unpacked.controller == ctrlPayload, "wire: unpackVst3State legacy VC2! IEditController");
        }
        // Plain XML <VST3PluginState> with RFC 4648 Base64 tags (TorqCore native format)
        {
            const std::string rfcXml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<VST3PluginState><IComponent>"
                + tq::WireFormat::encodeBase64 (compPayload)
                + "</IComponent><IEditController>"
                + tq::WireFormat::encodeBase64 (ctrlPayload)
                + "</IEditController></VST3PluginState>";
            const auto unpacked = tq::WireFormat::unpackVst3State (asSpan (rfcXml));
            check (unpacked.component == compPayload, "wire: unpackVst3State RFC XML IComponent");
            check (unpacked.hasController && unpacked.controller == ctrlPayload, "wire: unpackVst3State RFC XML IEditController");
        }
        // Raw IComponent passthrough
        {
            const auto unpacked = tq::WireFormat::unpackVst3State (compPayload);
            check (unpacked.component == compPayload && ! unpacked.hasController, "wire: unpackVst3State raw passthrough");
        }
        // Reject oversized legacy base64 length prefix before allocating
        {
            const auto bad = tq::WireFormat::decodeLegacyBase64 ("268435456.AAAA");
            check (! bad.has_value(), "wire: decodeLegacyBase64 rejects absurd length prefix");
        }
        // Reject 32-bit unsigned wraparound in MIDI MThd header length and unknown chunk skip
        {
            const std::vector<uint8_t> badHdr = {
                'M', 'T', 'h', 'd', 0xFF, 0xFF, 0xFF, 0xFA,
                0x00, 0x01, 0x00, 0x01, 0x01, 0xE0
            };
            tq::MidiFile mf;
            check (! mf.readFromMemory (badHdr), "midi: reject 32-bit wraparound MThd hdrLen");

            const std::vector<uint8_t> badSkip = {
                'M', 'T', 'h', 'd', 0x00, 0x00, 0x00, 0x06,
                0x00, 0x01, 0x00, 0x02, 0x01, 0xE0,
                'X', 'X', 'X', 'X', 0xFF, 0xFF, 0xFF, 0xF8
            };
            tq::MidiFile mf2;
            check (! mf2.readFromMemory (badSkip) && mf2.tracks.empty(),
                   "midi: bound 32-bit wraparound unknown chunk skip");
        }
    }

    void testXmlAndRealSessionFixtures()
    {
        // Synthetic round-trip with entities, CDATA, comments
        const std::string sample = R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- comment -->
<SESSION name="Rock &amp; Roll &quot;1&quot;" bpm="128.5" active="1">
  <NOTES><![CDATA[Line <1> & Line 2]]></NOTES>
  <EMPTY flag="0"/>
</SESSION>)";
        std::string err;
        auto doc = tq::XmlElement::parse (sample, &err);
        check (doc != nullptr, "xml: parse synthetic document (" + err + ")");
        if (doc)
        {
            check (doc->getTagName() == "SESSION", "xml: root tag");
            check (doc->getStringAttribute ("name") == "Rock & Roll \"1\"", "xml: entity unescape");
            check (tq::approximatelyEqual (doc->getDoubleAttribute ("bpm"), 128.5, 1e-9), "xml: double attr");
            check (doc->getBoolAttribute ("active") == true, "xml: bool attr");
            auto* notes = doc->getChildByName ("NOTES");
            check (notes != nullptr && notes->getAllSubText() == "Line <1> & Line 2", "xml: CDATA content");

            const std::string reserialized = doc->toString();
            auto doc2 = tq::XmlElement::parse (reserialized, &err);
            check (doc2 != nullptr && doc2->getStringAttribute ("name") == "Rock & Roll \"1\"", "xml: round-trip");
        }

        // Parse real Torqwave session fixtures & unwrap embedded legacy plugin STATE blobs!
        const std::filesystem::path repo (TORQCORE_REPO_ROOT);
        const auto sessionPath = repo / "Tests/Fixtures/SynthSessions/session-0.tqsession";
        if (std::filesystem::exists (sessionPath))
        {
            const std::string text = readFileText (sessionPath);
            auto session = tq::XmlElement::parse (text, &err);
            check (session != nullptr, "xml: parse real fixture session-0.tqsession (" + err + ")");

            // Walk tree to verify every <STATE> blob decodes cleanly via legacy base64 + binary XML
            int stateBlobsDecoded = 0;
            auto walk = [&] (auto&& self, const tq::XmlElement& el) -> void {
                if (el.hasTagName ("STATE"))
                {
                    const auto b64 = el.getAllSubText();
                    auto raw = tq::WireFormat::decodeLegacyBase64 (b64);
                    check (raw.has_value(), "wire: decode real session STATE legacy base64");
                    if (raw)
                    {
                        // Re-encode must match byte-for-byte
                        const auto reenc = tq::WireFormat::encodeLegacyBase64 (*raw);
                        check (reenc == b64, "wire: real session STATE re-encode byte-identical");
                        if (auto innerXml = tq::WireFormat::unwrapLegacyBinaryXml (*raw))
                        {
                            auto innerDoc = tq::XmlElement::parse (*innerXml);
                            check (innerDoc != nullptr, "wire: real session STATE inner binary XML parses");
                            ++stateBlobsDecoded;
                        }
                    }
                }
                for (const auto& c : el.getChildren())
                    if (! c->isTextElement())
                        self (self, *c);
            };
            if (session)
                walk (walk, *session);
            check (stateBlobsDecoded > 0, "wire: decoded >= 1 real WaveSynth STATE blob from session-0.tqsession");
        }
    }

    void testJsonAndRealCatalogue()
    {
        std::string err;
        const std::string sample = R"({"ok":true,"n":-42,"f":3.14159,"s":"hello\n\"world\"\u0021\uD83C\uDFB5","arr":[1,null,false]})";
        auto val = tq::JsonValue::parse (sample, &err);
        check (val.has_value(), "json: parse synthetic (" + err + ")");
        if (val)
        {
            check (val->find ("ok")->asBool() == true, "json: bool");
            check (val->find ("n")->asInt64() == -42, "json: int64");
            check (tq::approximatelyEqual (val->find ("f")->asDouble(), 3.14159, 1e-9), "json: double");
            check (val->find ("s")->asString() == "hello\n\"world\"!\xF0\x9F\x8E\xB5", "json: escapes & UTF-16 surrogate pair");
            check (val->find ("arr")->asArray().size() == 3, "json: array size");

            const auto serialized = val->toString (2);
            auto reparsed = tq::JsonValue::parse (serialized, &err);
            check (reparsed.has_value() && *reparsed == *val, "json: pretty round-trip");
        }

        // Parse real Torqwave plugin-knowledge.json
        const std::filesystem::path repo (TORQCORE_REPO_ROOT);
        const auto jsonPath = repo / "Data/plugin-knowledge.json";
        if (std::filesystem::exists (jsonPath))
        {
            const std::string text = readFileText (jsonPath);
            auto parsed = tq::JsonValue::parse (text, &err);
            check (parsed.has_value() && (parsed->isObject() || parsed->isArray()),
                   "json: parse real Data/plugin-knowledge.json (" + err + ")");
        }
    }

    void testDeflateAndZip()
    {
        // IEEE CRC-32 standard check value ("123456789" -> 0xcbf43926)
        const std::string digits = "123456789";
        const std::span<const uint8_t> dSpan (reinterpret_cast<const uint8_t*> (digits.data()), digits.size());
        check (tq::crc32 (dSpan) == 0xcbf43926u, "deflate: IEEE CRC-32 check value");
        check (tq::adler32 (dSpan) == 0x091e01deu, "deflate: RFC 1950 Adler-32 check value");

        // Highly repetitive text (exercises LZ77 RLE + overlapping back-references)
        std::string repetitive;
        for (int i = 0; i < 400; ++i)
            repetitive += "Torqwave clean-room TorqCore zero-third-party DEFLATE test block 0123456789!\n";
        const std::span<const uint8_t> rSpan (reinterpret_cast<const uint8_t*> (repetitive.data()), repetitive.size());

        const auto deflated = tq::deflateRaw (rSpan, 6);
        check (deflated.size() < rSpan.size() / 10, "deflate: achieves >10x compression on repetitive text");
        std::string err;
        const auto inflated = tq::inflateRaw (deflated, &err);
        check (inflated.has_value() && inflated->size() == rSpan.size()
               && std::memcmp (inflated->data(), rSpan.data(), rSpan.size()) == 0,
               "deflate: raw LZ77 round-trip (" + err + ")");

        // Incompressible pseudo-random payload (exercises stored fallback)
        tq::Random rng (777);
        std::vector<uint8_t> noise (4096);
        for (auto& b : noise) b = static_cast<uint8_t> (rng.nextUint64() & 0xffu);
        const auto zNoise = tq::deflateZlib (noise, 6);
        const auto zOut   = tq::inflateZlib (zNoise, &err);
        check (zOut.has_value() && *zOut == noise, "deflate: zlib incompressible round-trip (" + err + ")");

        // PKZIP archive build + open + extract
        tq::ZipArchive::Builder builder;
        builder.addEntry ("hello.txt", dSpan, false);
        builder.addEntry ("nested/repeat.txt", rSpan, true);
        builder.addEntry ("noise.bin", noise, true);
        const auto zipBytes = builder.build();

        auto archive = tq::ZipArchive::open (zipBytes, &err);
        check (archive.has_value() && archive->entries().size() == 3, "zip: build and open (" + err + ")");
        if (archive)
        {
            auto e0 = archive->extract (0, &err);
            auto e1 = archive->extract (1, &err);
            auto e2 = archive->extract (2, &err);
            check (e0.has_value() && std::string (e0->begin(), e0->end()) == digits, "zip: extract stored entry");
            check (e1.has_value() && std::string (e1->begin(), e1->end()) == repetitive, "zip: extract deflated entry");
            check (e2.has_value() && *e2 == noise, "zip: extract incompressible entry");
        }
    }

    void testFftWindowAndBiquad()
    {
        for (int order : { 4, 8, 10, 12 })
        {
            const int n = 1 << order;
            tq::Fft fft (order);

            // Real sine wave at bin 3 -> peak exactly at bin 3, Parseval energy preserved, inverse round-trip exact
            std::vector<float> buf (static_cast<size_t> (n * 2), 0.0f);
            std::vector<float> orig (static_cast<size_t> (n), 0.0f);
            double timeEnergy = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const float s = static_cast<float> (std::sin (tq::twoPi * 3.0 * i / n) + 0.35 * std::cos (tq::twoPi * 7.0 * i / n));
                buf[static_cast<size_t> (i)] = s;
                orig[static_cast<size_t> (i)] = s;
                timeEnergy += static_cast<double> (s) * s;
            }

            fft.performRealOnlyForwardTransform (buf.data(), false);

            double freqEnergy = 0.0;
            int peakBin = 0;
            float peakMag = -1.0f;
            for (int k = 0; k < n; ++k)
            {
                const float re = buf[static_cast<size_t> (2 * k)];
                const float im = buf[static_cast<size_t> (2 * k + 1)];
                const double mag2 = static_cast<double> (re) * re + static_cast<double> (im) * im;
                freqEnergy += mag2;
                if (k <= n / 2)
                {
                    const float m = static_cast<float> (std::sqrt (mag2));
                    if (m > peakMag) { peakMag = m; peakBin = k; }
                }
            }
            freqEnergy /= static_cast<double> (n);
            check (peakBin == 3, "fft: order " + std::to_string (order) + " peak at bin 3");
            check (std::abs (timeEnergy - freqEnergy) < 1e-3 * timeEnergy, "fft: order " + std::to_string (order) + " Parseval");

            fft.performRealOnlyInverseTransform (buf.data());
            float maxErr = 0.0f;
            for (int i = 0; i < n; ++i)
                maxErr = tq::max (maxErr, std::abs (buf[static_cast<size_t> (i)] - orig[static_cast<size_t> (i)]));
            check (maxErr < 1e-5f, "fft: order " + std::to_string (order) + " inverse round-trip (err=" + std::to_string (maxErr) + ")");
        }

        // Hann window symmetry & endpoint zeroes
        std::vector<float> win (256);
        tq::fillWindow (win.data(), win.size(), tq::WindowMethod::hann, false);
        check (std::abs (win.front()) < 1e-6f && std::abs (win.back()) < 1e-6f, "window: Hann endpoints zero");
        check (std::abs (win[127] - win[128]) < 1e-6f && win[127] > 0.999f, "window: Hann symmetry & peak");

        // Biquad low-pass: passes DC (~1.0), -3 dB at cutoff (Q=1/sqrt(2)), attenuates Nyquist
        const auto lp = tq::BiquadCoefficients::makeLowPass (48000.0, 1000.0, 1.0 / tq::sqrt2);
        check (tq::approximatelyEqual (lp.magnitudeForFrequency (1.0, 48000.0), 1.0, 1e-3), "biquad: LP passes DC");
        check (tq::approximatelyEqual (lp.magnitudeForFrequency (1000.0, 48000.0), 1.0 / tq::sqrt2, 2e-3), "biquad: LP -3dB at cutoff");
        check (lp.magnitudeForFrequency (20000.0, 48000.0) < 0.01, "biquad: LP attenuates high freq");

        const auto pk = tq::BiquadCoefficients::makePeakFilter (48000.0, 2000.0, 2.0, 2.0);
        check (tq::approximatelyEqual (pk.magnitudeForFrequency (2000.0, 48000.0), 2.0, 1e-3), "biquad: Peak +6dB at centre");
        check (tq::approximatelyEqual (pk.magnitudeForFrequency (20.0, 48000.0), 1.0, 1e-3), "biquad: Peak unity at DC");
    }

    void testEmbeddedBinaryData()
    {
        int size = 0;
        const auto* ptr = TorqCoreAssets::getNamedResource ("ARCHITECTURE.md", size);
        check (ptr != nullptr && size == TorqCoreAssets::ARCHITECTURE_mdSize && size > 100,
               "binary-data: torqcore_add_binary_data embeds and resolves ARCHITECTURE.md");
        if (ptr)
        {
            const std::string content (reinterpret_cast<const char*> (ptr), static_cast<size_t> (size));
            check (content.find ("TorqCore Architecture") != std::string::npos, "binary-data: embedded content matches");
        }
    }

    void testPngCodec()
    {
        // Synthetic RGBA gradient round-trip
        tq::ImageBuffer img;
        img.width = 64;
        img.height = 48;
        img.rgba.resize (static_cast<size_t> (img.width * img.height * 4));
        for (int y = 0; y < img.height; ++y)
        {
            for (int x = 0; x < img.width; ++x)
            {
                const size_t idx = static_cast<size_t> (y * img.width + x) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t> (x * 4);
                img.rgba[idx + 1] = static_cast<uint8_t> (y * 5);
                img.rgba[idx + 2] = static_cast<uint8_t> ((x ^ y) * 3);
                img.rgba[idx + 3] = static_cast<uint8_t> (255 - y * 2);
            }
        }

        const auto encoded = tq::encodePng (img, true);
        check (encoded.size() > 33, "png: encode RGBA produces valid payload");
        std::string err;
        const auto decoded = tq::decodePng (encoded, &err);
        check (decoded.has_value() && decoded->width == 64 && decoded->height == 48 && decoded->rgba == img.rgba,
               "png: RGBA lossless round-trip (" + err + ")");

        // Decode real Torqwave PNG asset (Art/torqwave-banner.png)
        const std::filesystem::path repo (TORQCORE_REPO_ROOT);
        const auto bannerPath = repo / "Art/torqwave-banner.png";
        if (std::filesystem::exists (bannerPath))
        {
            std::ifstream in (bannerPath, std::ios::binary | std::ios::ate);
            const auto sz = in.tellg();
            std::vector<uint8_t> bytes (static_cast<size_t> (sz));
            in.seekg (0);
            in.read (reinterpret_cast<char*> (bytes.data()), static_cast<std::streamsize> (bytes.size()));

            auto banner = tq::decodePng (bytes, &err);
            check (banner.has_value() && banner->isValid() && banner->width > 100 && banner->height > 40,
                   "png: decode real Art/torqwave-banner.png (" + err + ")");
            if (banner)
            {
                const auto reenc = tq::encodePng (*banner, true);
                const auto redec = tq::decodePng (reenc, &err);
                check (redec.has_value() && redec->rgba == banner->rgba,
                       "png: real Art/torqwave-banner.png re-encode pixel-identical");
            }
        }
    }
    void testJpegCodec()
    {
        tq::ImageBuffer img;
        img.width = 48;
        img.height = 32;
        img.rgba.resize (static_cast<size_t> (img.width * img.height * 4));
        for (int y = 0; y < img.height; ++y)
        {
            for (int x = 0; x < img.width; ++x)
            {
                const size_t idx = static_cast<size_t> (y * img.width + x) * 4u;
                img.rgba[idx + 0] = static_cast<uint8_t> (40 + x * 4);
                img.rgba[idx + 1] = static_cast<uint8_t> (30 + y * 6);
                img.rgba[idx + 2] = static_cast<uint8_t> (180 - x * 2);
                img.rgba[idx + 3] = 255;
            }
        }

        const auto jpg = tq::encodeJpeg (img, 95);
        check (jpg.size() > 100 && jpg[0] == 0xffu && jpg[1] == 0xd8u
               && jpg[jpg.size() - 2] == 0xffu && jpg[jpg.size() - 1] == 0xd9u,
               "jpeg: encode produces valid SOI..EOI stream");

        std::string err;
        const auto dec = tq::decodeJpeg (jpg, &err);
        check (dec.has_value() && dec->width == 48 && dec->height == 32,
               "jpeg: decode round-trip dimensions (" + err + ")");
        if (dec)
        {
            double mae = 0.0;
            for (size_t i = 0; i < img.rgba.size(); i += 4)
            {
                mae += std::abs (static_cast<int> (dec->rgba[i])     - static_cast<int> (img.rgba[i]));
                mae += std::abs (static_cast<int> (dec->rgba[i + 1]) - static_cast<int> (img.rgba[i + 1]));
                mae += std::abs (static_cast<int> (dec->rgba[i + 2]) - static_cast<int> (img.rgba[i + 2]));
            }
            mae /= static_cast<double> (img.width * img.height * 3);
            check (mae < 3.0, "jpeg: quality-95 round-trip MAE < 3.0 (got " + std::to_string (mae) + ")");
        }
    }

    void testAudioCodecsAndSimd()
    {
        // AudioBuffer + SIMD
        tq::AudioBuffer<float> buf (2, 1024);
        for (int i = 0; i < 1024; ++i)
        {
            buf.setSample (0, i, static_cast<float> (0.5 * std::sin (tq::twoPi * 440.0 * i / 48000.0)));
            buf.setSample (1, i, static_cast<float> (0.35 * std::cos (tq::twoPi * 660.0 * i / 48000.0)));
        }
        tq::AudioBuffer<float> copy = buf;
        copy.applyGain (0.5f);
        check (tq::approximatelyEqual (copy.getSample (0, 17), buf.getSample (0, 17) * 0.5f, 1e-6f), "simd: applyGain");

        tq::AudioCodecRegistry reg;
        reg.registerBuiltInCodecs();

        const auto tmpDir = std::filesystem::temp_directory_path() / "torqcore_codec_tests";
        std::filesystem::create_directories (tmpDir);

        // WAV 32-bit float + 24-bit + 16-bit round-trip
        for (int bits : { 16, 24, 32 })
        {
            const auto path = tmpDir / ("test_" + std::to_string (bits) + ".wav");
            auto* wav = reg.findForExtension (".wav");
            check (wav != nullptr, "wav: registered");
            tq::AudioWriteOptions opt;
            opt.sampleRate = 48000.0;
            opt.numChannels = 2;
            opt.bitsPerSample = bits;
            opt.floatingPoint = (bits == 32);
            opt.metadata["INAM"] = "TorqCore Test";
            {
                auto w = wav->createFileWriter (path, opt);
                check (w != nullptr && w->write (buf.getArrayOfReadPointers(), buf.getNumSamples()) && w->finalize(),
                       "wav: write " + std::to_string (bits) + "-bit");
            }
            auto r = reg.openFile (path);
            check (r != nullptr && r->numChannels == 2 && r->lengthInSamples == 1024 && r->bitsPerSample == bits
                   && r->metadata["INAM"] == "TorqCore Test",
                   "wav: read header + INFO metadata " + std::to_string (bits) + "-bit");
            if (r)
            {
                tq::AudioBuffer<float> back (2, 1024);
                check (r->read (back, 0, 1024, 0), "wav: read samples");
                float maxErr = 0.0f;
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 1024; ++i)
                        maxErr = tq::max (maxErr, std::abs (back.getSample (ch, i) - buf.getSample (ch, i)));
                const float tol = (bits == 32) ? 1e-7f : (bits == 24 ? 1e-6f : 1e-4f);
                check (maxErr < tol, "wav: " + std::to_string (bits) + "-bit round-trip err=" + std::to_string (maxErr));
            }
        }

        // AIFF 24-bit round-trip
        {
            const auto path = tmpDir / "test_24.aiff";
            auto* aiff = reg.findForExtension (".aiff");
            tq::AudioWriteOptions opt;
            opt.sampleRate = 48000.0; opt.numChannels = 2; opt.bitsPerSample = 24;
            {
                auto w = aiff->createFileWriter (path, opt);
                check (w != nullptr && w->write (buf.getArrayOfReadPointers(), buf.getNumSamples()) && w->finalize(), "aiff: write 24-bit");
            }
            auto r = reg.openFile (path);
            check (r != nullptr && r->numChannels == 2 && r->lengthInSamples == 1024
                   && std::abs (r->sampleRate - 48000.0) < 0.01, "aiff: read 24-bit + 80-bit extended rate");
            if (r)
            {
                tq::AudioBuffer<float> back (2, 1024);
                r->read (back, 0, 1024, 0);
                float maxErr = 0.0f;
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 1024; ++i)
                        maxErr = tq::max (maxErr, std::abs (back.getSample (ch, i) - buf.getSample (ch, i)));
                check (maxErr < 1e-6f, "aiff: 24-bit round-trip err=" + std::to_string (maxErr));
            }
        }

        // FLAC 16-bit & 24-bit lossless round-trip + decode real Torqwave factory FLAC sample!
        for (int bits : { 16, 24 })
        {
            const auto path = tmpDir / ("test_" + std::to_string (bits) + ".flac");
            auto* flac = reg.findForExtension (".flac");
            tq::AudioWriteOptions opt;
            opt.sampleRate = 48000.0; opt.numChannels = 2; opt.bitsPerSample = bits;
            {
                auto w = flac->createFileWriter (path, opt);
                check (w != nullptr && w->write (buf.getArrayOfReadPointers(), buf.getNumSamples()) && w->finalize(),
                       "flac: write " + std::to_string (bits) + "-bit");
            }
            auto r = reg.openFile (path);
            check (r != nullptr && r->numChannels == 2 && r->lengthInSamples == 1024 && r->bitsPerSample == bits,
                   "flac: decode own " + std::to_string (bits) + "-bit stream");
            if (r)
            {
                tq::AudioBuffer<float> back (2, 1024);
                r->read (back, 0, 1024, 0);
                float maxErr = 0.0f;
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 1024; ++i)
                        maxErr = tq::max (maxErr, std::abs (back.getSample (ch, i) - buf.getSample (ch, i)));
                const float tol = (bits == 24) ? 1e-6f : 1e-4f;
                check (maxErr < tol, "flac: " + std::to_string (bits) + "-bit lossless round-trip err=" + std::to_string (maxErr));
            }
        }

        // Decode real libFLAC-encoded factory sample from Data/Samples/ (exercises LPC + Rice + stereo decorrelation!)
        const std::filesystem::path samplesDir = std::filesystem::path (TORQCORE_REPO_ROOT) / "Data/Samples";
        if (std::filesystem::exists (samplesDir))
        {
            int flacsDecoded = 0;
            for (const auto& entry : std::filesystem::recursive_directory_iterator (samplesDir))
            {
                if (entry.is_regular_file() && entry.path().extension() == ".flac")
                {
                    auto r = reg.openFile (entry.path());
                    check (r != nullptr && r->lengthInSamples > 0 && r->sampleRate > 0.0,
                           "flac: decode real factory sample " + entry.path().filename().string());
                    if (++flacsDecoded >= 5)
                        break;
                }
            }
            check (flacsDecoded > 0, "flac: verified >= 1 real Data/Samples/*.flac file");
        }

        // WAV BWF bext + cue markers + ltxt regions + 7.1 channelMask round-trip
        {
            const auto path = tmpDir / "test_bwf_markers_71.wav";
            auto* wav = reg.findForExtension (".wav");
            tq::AudioBuffer<float> eight (8, 512);
            for (int ch = 0; ch < 8; ++ch)
                for (int i = 0; i < 512; ++i)
                    eight.setSample (ch, i, static_cast<float> (0.1 * (ch + 1) * std::sin (tq::twoPi * 220.0 * i / 48000.0)));
            tq::AudioWriteOptions opt;
            opt.sampleRate = 48000.0;
            opt.numChannels = 8;
            opt.bitsPerSample = 24;
            opt.channelMask = 0x63fu;
            opt.metadata["bwav description"] = "Studio Master";
            opt.metadata["bwav originator"] = "Torqwave";
            opt.metadata["bwav time reference"] = "480000";
            opt.metadata["NumCuePoints"] = "2";
            opt.metadata["Cue0Identifier"] = "1";
            opt.metadata["Cue0Offset"] = "100";
            opt.metadata["Cue1Identifier"] = "2";
            opt.metadata["Cue1Offset"] = "300";
            opt.metadata["NumCueLabels"] = "1";
            opt.metadata["CueLabel0Identifier"] = "1";
            opt.metadata["CueLabel0Text"] = "Chorus";
            opt.metadata["NumCueRegions"] = "1";
            opt.metadata["CueRegion0Identifier"] = "2";
            opt.metadata["CueRegion0SampleLength"] = "150";
            opt.metadata["CueRegion0Text"] = "Solo";
            {
                auto w = wav->createFileWriter (path, opt);
                check (w != nullptr && w->write (eight.getArrayOfReadPointers(), 512) && w->finalize(), "wav: write BWF+markers+7.1");
            }
            auto r = reg.openFile (path);
            check (r != nullptr && r->numChannels == 8 && r->channelMask == 0x63fu
                   && r->metadata["bwav description"] == "Studio Master"
                   && r->metadata["bwav time reference"] == "480000"
                   && r->metadata["NumCuePoints"] == "2"
                   && r->metadata["CueLabel0Text"] == "Chorus"
                   && r->metadata["CueRegion0SampleLength"] == "150"
                   && r->metadata["CueRegion0Text"] == "Solo",
                   "wav: BWF bext + cue markers + ltxt regions + 7.1 channelMask round-trip");
        }

        // AIFF MARK chunk write + read round-trip
        {
            const auto path = tmpDir / "test_markers.aiff";
            auto* aiff = reg.findForExtension (".aiff");
            tq::AudioWriteOptions opt;
            opt.sampleRate = 48000.0; opt.numChannels = 2; opt.bitsPerSample = 16;
            opt.metadata["NumCuePoints"] = "1";
            opt.metadata["Cue0Identifier"] = "1";
            opt.metadata["Cue0Offset"] = "256";
            opt.metadata["NumCueLabels"] = "1";
            opt.metadata["CueLabel0Identifier"] = "1";
            opt.metadata["CueLabel0Text"] = "Bridge";
            {
                auto w = aiff->createFileWriter (path, opt);
                check (w != nullptr && w->write (buf.getArrayOfReadPointers(), 512) && w->finalize(), "aiff: write MARK");
            }
            auto r = reg.openFile (path);
            check (r != nullptr && r->metadata["NumCuePoints"] == "1"
                   && r->metadata["Cue0Offset"] == "256"
                   && r->metadata["CueLabel0Text"] == "Bridge",
                   "aiff: MARK chunk round-trip");
        }

        // Clean-room synthetic Ogg-in-WAV test (FL Studio factory pack format tags 0x674f..0x6771)
        {
            struct BitWriter
            {
                std::vector<uint8_t> bytes;
                uint8_t cur = 0;
                int bitPos = 0;

                void writeBits (uint32_t val, int count)
                {
                    for (int i = 0; i < count; ++i)
                    {
                        cur |= static_cast<uint8_t> (((val >> i) & 1u) << bitPos);
                        if (++bitPos == 8)
                        {
                            bytes.push_back (cur);
                            cur = 0;
                            bitPos = 0;
                        }
                    }
                }

                void flush()
                {
                    if (bitPos > 0)
                    {
                        bytes.push_back (cur);
                        cur = 0;
                        bitPos = 0;
                    }
                }
            };

            auto appendOggPage = [] (std::vector<uint8_t>& out, uint8_t headerType,
                                     int64_t granulePos, uint32_t serial, uint32_t seqNo,
                                     const std::vector<uint8_t>& payload)
            {
                std::vector<uint8_t> segs;
                size_t rem = payload.size();
                while (rem >= 255)
                {
                    segs.push_back (255);
                    rem -= 255;
                }
                segs.push_back (static_cast<uint8_t> (rem));

                const size_t start = out.size();
                out.resize (start + 27 + segs.size() + payload.size(), 0);
                std::memcpy (out.data() + start, "OggS", 4);
                out[start + 4] = 0; // version
                out[start + 5] = headerType;
                tq::ByteOrder::writeLE64 (out.data() + start + 6, static_cast<uint64_t> (granulePos));
                tq::ByteOrder::writeLE32 (out.data() + start + 14, serial);
                tq::ByteOrder::writeLE32 (out.data() + start + 18, seqNo);
                tq::ByteOrder::writeLE32 (out.data() + start + 22, 0u); // CRC placeholder
                out[start + 26] = static_cast<uint8_t> (segs.size());
                std::memcpy (out.data() + start + 27, segs.data(), segs.size());
                if (! payload.empty())
                    std::memcpy (out.data() + start + 27 + segs.size(), payload.data(), payload.size());
            };

            auto buildSyntheticOggTone = [&] (uint32_t sampleRate, int numAudioPackets, int64_t expectedSamples)
            {
                // Packet 0: Vorbis Identification header (1 ch, blocksize 256/256)
                std::vector<uint8_t> idPkt (30, 0);
                idPkt[0] = 1;
                std::memcpy (idPkt.data() + 1, "vorbis", 6);
                tq::ByteOrder::writeLE32 (idPkt.data() + 7, 0u);
                idPkt[11] = 1;
                tq::ByteOrder::writeLE32 (idPkt.data() + 12, sampleRate);
                idPkt[28] = 0x88u; // blocksize_0 = 256 (2^8), blocksize_1 = 256 (2^8)
                idPkt[29] = 1;

                // Packet 1: Vorbis Comment header
                const std::string vendor = "TorqCore";
                const std::string tag = "title=OggInWavTest";
                std::vector<uint8_t> cmtPkt;
                cmtPkt.push_back (3);
                cmtPkt.insert (cmtPkt.end(), { 'v','o','r','b','i','s' });
                auto pushLE32 = [&] (std::vector<uint8_t>& v, uint32_t x) {
                    uint8_t b[4] {};
                    tq::ByteOrder::writeLE32 (b, x);
                    v.insert (v.end(), b, b + 4);
                };
                pushLE32 (cmtPkt, static_cast<uint32_t> (vendor.size()));
                cmtPkt.insert (cmtPkt.end(), vendor.begin(), vendor.end());
                pushLE32 (cmtPkt, 1u);
                pushLE32 (cmtPkt, static_cast<uint32_t> (tag.size()));
                cmtPkt.insert (cmtPkt.end(), tag.begin(), tag.end());
                cmtPkt.push_back (1);

                // Packet 2: Minimal Vorbis Setup header (2 codebooks, flat floor1, 1-partition residue)
                BitWriter setup;
                setup.writeBits (1, 8); // 2 codebooks (count - 1)
                // Codebook 0 (classbook): dim=1, entries=2, lengths=[1,1], lookup=0
                setup.writeBits (0x564342u, 24);
                setup.writeBits (1, 16);
                setup.writeBits (2, 24);
                setup.writeBits (0, 1); // unordered
                setup.writeBits (0, 1); // non-sparse
                setup.writeBits (0, 5); // len = 1
                setup.writeBits (0, 5); // len = 1
                setup.writeBits (0, 4); // lookupType = 0
                // Codebook 1 (residue VQ): dim=1, entries=2, lengths=[1,1], lookup=2, values=[0.0, 1.0]
                setup.writeBits (0x564342u, 24);
                setup.writeBits (1, 16);
                setup.writeBits (2, 24);
                setup.writeBits (0, 1);
                setup.writeBits (0, 1);
                setup.writeBits (0, 5);
                setup.writeBits (0, 5);
                setup.writeBits (2, 4);                  // lookupType = 2
                setup.writeBits (0u, 32);                // minVal = 0.0f
                setup.writeBits ((788u << 21) | 1u, 32); // deltaVal = 1.0f
                setup.writeBits (0, 4);                  // valBits = 1
                setup.writeBits (0, 1);                  // sequence_p = 0
                setup.writeBits (0, 1);                  // mult[0] = 0 -> 0.0f
                setup.writeBits (1, 1);                  // mult[1] = 1 -> 1.0f
                // Time domain transforms (1 placeholder)
                setup.writeBits (0, 6);
                setup.writeBits (0, 16);
                // Floors (1 Floor 1 with 0 partitions, flat amplitude between x=0 and x=128)
                setup.writeBits (0, 6);
                setup.writeBits (1, 16); // type 1
                setup.writeBits (0, 5);  // partitions = 0
                setup.writeBits (0, 2);  // multiplier = 1 (range = 256, 8 bits)
                setup.writeBits (7, 4);  // rangeBits = 7
                // Residues (1 Residue type 1, begin=0, end=4, partitionSize=4, classifications=1, classbook=0)
                setup.writeBits (0, 6);
                setup.writeBits (1, 16); // type 1
                setup.writeBits (0, 24); // begin = 0
                setup.writeBits (4, 24); // end = 4
                setup.writeBits (3, 24); // partitionSize = 4 (encoded as 3)
                setup.writeBits (0, 6);  // classifications = 1 (encoded as 0)
                setup.writeBits (0, 8);  // classbook = 0
                setup.writeBits (1, 3);  // cascade lo = 1 (pass 0)
                setup.writeBits (0, 1);  // cascade hi flag = 0
                setup.writeBits (1, 8);  // books[0][0] = codebook 1
                // Mappings (1 mapping, 1 submap, no coupling)
                setup.writeBits (0, 6);
                setup.writeBits (0, 16); // type 0
                setup.writeBits (0, 1);  // submaps = 1
                setup.writeBits (0, 1);  // coupling = 0
                setup.writeBits (0, 2);  // reserved
                setup.writeBits (0, 8);  // time placeholder
                setup.writeBits (0, 8);  // floor 0
                setup.writeBits (0, 8);  // residue 0
                // Modes (1 mode, short block, mapping 0)
                setup.writeBits (0, 6);
                setup.writeBits (0, 1);  // blockFlag = 0
                setup.writeBits (0, 16); // windowType = 0
                setup.writeBits (0, 16); // transformType = 0
                setup.writeBits (0, 8);  // mapping = 0
                setup.writeBits (1, 1);  // framing = 1
                setup.flush();

                std::vector<uint8_t> setupPkt;
                setupPkt.push_back (5);
                setupPkt.insert (setupPkt.end(), { 'v','o','r','b','i','s' });
                setupPkt.insert (setupPkt.end(), setup.bytes.begin(), setup.bytes.end());

                // Audio packet: excites MDCT bin 2 with floor amplitude Y=200 for a clean non-silent tone
                BitWriter aud;
                aud.writeBits (0, 1);   // audio packet type
                aud.writeBits (1, 1);   // floor1 nonzero
                aud.writeBits (200, 8); // Y[0]
                aud.writeBits (200, 8); // Y[1]
                aud.writeBits (0, 1);   // residue classbook symbol = 0
                aud.writeBits (0, 1);   // bin 0 = 0.0
                aud.writeBits (0, 1);   // bin 1 = 0.0
                aud.writeBits (1, 1);   // bin 2 = 1.0
                aud.writeBits (0, 1);   // bin 3 = 0.0
                aud.flush();

                std::vector<uint8_t> ogg;
                uint32_t seq = 0;
                appendOggPage (ogg, 0x02u, 0, 0x12345678u, seq++, idPkt);
                appendOggPage (ogg, 0x00u, 0, 0x12345678u, seq++, cmtPkt);
                appendOggPage (ogg, 0x00u, 0, 0x12345678u, seq++, setupPkt);
                for (int p = 0; p < numAudioPackets; ++p)
                {
                    const bool isLast = (p + 1 == numAudioPackets);
                    const int64_t gran = isLast ? expectedSamples : static_cast<int64_t> (p * 128);
                    appendOggPage (ogg, isLast ? 0x04u : 0x00u, gran, 0x12345678u, seq++, aud.bytes);
                }
                return ogg;
            };

            auto wrapInRiffWav = [] (uint16_t fmtTag, uint16_t channels, uint32_t sampleRate,
                                     const std::vector<uint8_t>& dataPayload, bool withSmpl)
            {
                std::vector<uint8_t> wav;
                auto appendChunk = [&] (const char id[4], const std::vector<uint8_t>& body) {
                    const size_t off = wav.size();
                    wav.resize (off + 8 + body.size() + (body.size() & 1u), 0);
                    std::memcpy (wav.data() + off, id, 4);
                    tq::ByteOrder::writeLE32 (wav.data() + off + 4, static_cast<uint32_t> (body.size()));
                    if (! body.empty())
                        std::memcpy (wav.data() + off + 8, body.data(), body.size());
                };

                wav.resize (12, 0);
                std::memcpy (wav.data() + 0, "RIFF", 4);
                std::memcpy (wav.data() + 8, "WAVE", 4);

                // Minimal 16-byte fmt chunk with bitsPerSample=0, blockAlign=0 (as FL Studio writes for Vorbis ACM)
                std::vector<uint8_t> fmt (16, 0);
                tq::ByteOrder::writeLE16 (fmt.data() + 0, fmtTag);
                tq::ByteOrder::writeLE16 (fmt.data() + 2, channels);
                tq::ByteOrder::writeLE32 (fmt.data() + 4, sampleRate);
                tq::ByteOrder::writeLE32 (fmt.data() + 8, 16000u); // avgBytesPerSec
                tq::ByteOrder::writeLE16 (fmt.data() + 12, 0u);    // blockAlign = 0 for compressed Vorbis
                tq::ByteOrder::writeLE16 (fmt.data() + 14, 0u);    // bitsPerSample = 0 for compressed Vorbis
                appendChunk ("fmt ", fmt);

                appendChunk ("data", dataPayload);

                if (withSmpl)
                {
                    std::vector<uint8_t> smpl (36, 0);
                    tq::ByteOrder::writeLE32 (smpl.data() + 12, 60u); // MidiUnityNote = 60 (C4)
                    appendChunk ("smpl", smpl);
                }

                tq::ByteOrder::writeLE32 (wav.data() + 4, static_cast<uint32_t> (wav.size() - 8));
                return wav;
            };

            constexpr int64_t kExpectedSamples = 2048;
            const auto oggBytes = buildSyntheticOggTone (48000u, 17, kExpectedSamples);

            // Verify every FL Studio Ogg-in-WAV format tag via both tq::AudioCodecRegistry and torq::AudioFormatManager / WavAudioFormat
            torq::AudioFormatManager fm;
            fm.registerBasicFormats();
            torq::WavAudioFormat wavFmt;

            bool allTagsOk = true;
            for (uint16_t tag : { uint16_t (0x674fu), uint16_t (0x6750u), uint16_t (0x6751u), uint16_t (0x6770u), uint16_t (0x6771u) })
            {
                const auto wavBytes = wrapInRiffWav (tag, 1, 48000u, oggBytes, true);

                // 1) Low-level TorqCore WavCodec / AudioCodecRegistry
                auto tqReader = reg.openMemory (wavBytes, ".wav");
                if (! tqReader || tqReader->lengthInSamples != kExpectedSamples || tqReader->numChannels != 1
                    || std::abs (tqReader->sampleRate - 48000.0) > 1.0
                    || tqReader->metadata["title"] != "OggInWavTest"
                    || tqReader->metadata["MidiUnityNote"] != "60")
                {
                    allTagsOk = false;
                    break;
                }

                // 2) High-level torq::WavAudioFormat via MemoryInputStream
                auto memIn = std::make_unique<torq::MemoryInputStream> (wavBytes.data(), wavBytes.size(), false);
                std::unique_ptr<torq::AudioFormatReader> wavReader (wavFmt.createReaderFor (memIn.release(), true));
                if (! wavReader || wavReader->lengthInSamples != kExpectedSamples || wavReader->numChannels != 1)
                {
                    allTagsOk = false;
                    break;
                }

                // 3) High-level torq::AudioFormatManager via .wav file on disk (for primary 0x6771 tag)
                if (tag == 0x6771u)
                {
                    const auto wavPath = tmpDir / "synthetic_ogg_in_wav_6771.wav";
                    {
                        std::ofstream out (wavPath, std::ios::binary);
                        out.write (reinterpret_cast<const char*> (wavBytes.data()), static_cast<std::streamsize> (wavBytes.size()));
                    }
                    std::unique_ptr<torq::AudioFormatReader> fmReader (fm.createReaderFor (torq::File (wavPath)));
                    if (! fmReader || fmReader->lengthInSamples != kExpectedSamples
                        || fmReader->numChannels != 1 || std::abs (fmReader->sampleRate - 48000.0) > 1.0)
                    {
                        allTagsOk = false;
                        break;
                    }
                    torq::AudioBuffer<float> decoded (1, static_cast<int> (fmReader->lengthInSamples));
                    fmReader->read (&decoded, 0, decoded.getNumSamples(), 0, true, false);
                    float peak = 0.0f;
                    bool finite = true;
                    for (int i = 0; i < decoded.getNumSamples(); ++i)
                    {
                        const float s = decoded.getSample (0, i);
                        if (! std::isfinite (s)) finite = false;
                        peak = tq::max (peak, std::abs (s));
                    }
                    check (finite && peak > 0.01f,
                           "wav-ogg: AudioFormatManager reads synthetic 0x6771 Ogg-in-WAV (samples="
                           + std::to_string (fmReader->lengthInSamples) + ", peak=" + std::to_string (peak) + ")");
                }
            }
            check (allTagsOk, "wav-ogg: all 5 Vorbis ACM fmt tags (0x674f..0x6771) decode with exact length and WAV+Vorbis metadata");

            // Negative / malformed bounds checks
            const std::vector<uint8_t> nonOggData = { 'N', 'O', 'P', 'E', 1, 2, 3, 4 };
            const auto badPayload = wrapInRiffWav (0x6771u, 1, 48000u, nonOggData, false);
            const auto badTag = wrapInRiffWav (0x1234u, 1, 48000u, oggBytes, false);
            const std::vector<uint8_t> truncOgg (oggBytes.begin(), oggBytes.begin() + 16);
            const auto truncWav = wrapInRiffWav (0x6771u, 1, 48000u, truncOgg, false);
            check (reg.openMemory (badPayload, ".wav") == nullptr
                   && reg.openMemory (badTag, ".wav") == nullptr
                   && reg.openMemory (truncWav, ".wav") == nullptr,
                   "wav-ogg: rejects non-OggS payload, unknown fmt tag, and truncated Ogg bitstream cleanly");
        }

        // Clean-room Ogg Vorbis I decoder against real libvorbis-encoded .ogg (if ffmpeg available)
        if (std::filesystem::exists ("/opt/homebrew/bin/ffmpeg"))
        {
            const auto wavIn  = tmpDir / "ogg_src.wav";
            const auto oggOut = tmpDir / "ogg_test.ogg";
            tq::AudioBuffer<float> tone (2, 24000);
            for (int i = 0; i < 24000; ++i)
            {
                tone.setSample (0, i, static_cast<float> (0.4 * std::sin (tq::twoPi * 440.0 * i / 48000.0)));
                tone.setSample (1, i, static_cast<float> (0.4 * std::sin (tq::twoPi * 660.0 * i / 48000.0)));
            }
            {
                tq::AudioWriteOptions opt;
                opt.sampleRate = 48000.0; opt.numChannels = 2; opt.bitsPerSample = 16;
                auto w = reg.findForExtension (".wav")->createFileWriter (wavIn, opt);
                w->write (tone.getArrayOfReadPointers(), 24000);
                w->finalize();
            }
            const std::string cmd = "/opt/homebrew/bin/ffmpeg -y -v error -i \"" + wavIn.string()
                                  + "\" -c:a vorbis -strict -2 -b:a 192k -metadata title=\"TorqVorbis\" \"" + oggOut.string() + "\"";
            if (std::system (cmd.c_str()) == 0 && std::filesystem::exists (oggOut))
            {
                auto r = reg.openFile (oggOut);
                check (r != nullptr && r->numChannels == 2 && std::abs (r->sampleRate - 48000.0) < 1.0
                       && r->lengthInSamples >= 20000,
                       "ogg: clean-room Vorbis I decodes real libvorbis file");
                if (r)
                {
                    tq::AudioBuffer<float> dec (2, static_cast<int> (r->lengthInSamples));
                    r->read (dec, 0, dec.getNumSamples(), 0);
                    // Compare directly against ffmpeg's own reference decode of the exact same .ogg file!
                    const auto refWav = tmpDir / "ogg_ref.wav";
                    const std::string decCmd = "/opt/homebrew/bin/ffmpeg -y -v error -i \"" + oggOut.string()
                                             + "\" -c:a pcm_f32le \"" + refWav.string() + "\"";
                    std::system (decCmd.c_str());
                    auto refReader = reg.openFile (refWav);
                    tq::AudioBuffer<float> ref (2, refReader ? static_cast<int> (refReader->lengthInSamples) : 0);
                    if (refReader) refReader->read (ref, 0, ref.getNumSamples(), 0);

                    const int nCheck = tq::min (dec.getNumSamples(), ref.getNumSamples());
                    double sig0 = 0.0, err0 = 0.0, sig1 = 0.0, err1 = 0.0;
                    for (int i = 0; i < nCheck; ++i)
                    {
                        const double r0 = ref.getSample (0, i), d0 = dec.getSample (0, i);
                        const double r1 = ref.getSample (1, i), d1 = dec.getSample (1, i);
                        sig0 += r0 * r0; err0 += (d0 - r0) * (d0 - r0);
                        sig1 += r1 * r1; err1 += (d1 - r1) * (d1 - r1);
                    }
                    const double snr0 = 10.0 * std::log10 (sig0 / tq::max (1e-12, err0));
                    const double snr1 = 10.0 * std::log10 (sig1 / tq::max (1e-12, err1));
                    check (snr0 > 100.0 && snr1 > 100.0,
                           "ogg: Vorbis I vs ffmpeg ref SNR L=" + std::to_string (snr0)
                           + " dB R=" + std::to_string (snr1) + " dB (>100 dB)");

                    // Also wrap real ffmpeg-encoded Ogg Vorbis stream in a 0x6771 RIFF WAVE and confirm bit-identical decode
                    std::ifstream oggFile (oggOut, std::ios::binary | std::ios::ate);
                    const auto oggLen = static_cast<size_t> (oggFile.tellg());
                    std::vector<uint8_t> rawOgg (oggLen);
                    oggFile.seekg (0, std::ios::beg);
                    oggFile.read (reinterpret_cast<char*> (rawOgg.data()), static_cast<std::streamsize> (oggLen));

                    std::vector<uint8_t> wrapped (12 + 24 + 8 + rawOgg.size() + (rawOgg.size() & 1u), 0);
                    std::memcpy (wrapped.data() + 0, "RIFF", 4);
                    tq::ByteOrder::writeLE32 (wrapped.data() + 4, static_cast<uint32_t> (wrapped.size() - 8));
                    std::memcpy (wrapped.data() + 8, "WAVE", 4);
                    std::memcpy (wrapped.data() + 12, "fmt ", 4);
                    tq::ByteOrder::writeLE32 (wrapped.data() + 16, 16u);
                    tq::ByteOrder::writeLE16 (wrapped.data() + 20, 0x6771u);
                    tq::ByteOrder::writeLE16 (wrapped.data() + 22, 2u);
                    tq::ByteOrder::writeLE32 (wrapped.data() + 24, 48000u);
                    std::memcpy (wrapped.data() + 36, "data", 4);
                    tq::ByteOrder::writeLE32 (wrapped.data() + 40, static_cast<uint32_t> (rawOgg.size()));
                    std::memcpy (wrapped.data() + 44, rawOgg.data(), rawOgg.size());

                    auto oggInWav = reg.openMemory (wrapped, ".wav");
                    bool exactMatch = oggInWav != nullptr && oggInWav->lengthInSamples == r->lengthInSamples
                                   && oggInWav->numChannels == r->numChannels;
                    if (exactMatch)
                    {
                        tq::AudioBuffer<float> wrappedDec (2, static_cast<int> (oggInWav->lengthInSamples));
                        oggInWav->read (wrappedDec, 0, wrappedDec.getNumSamples(), 0);
                        for (int ch = 0; ch < 2 && exactMatch; ++ch)
                            for (int i = 0; i < dec.getNumSamples(); ++i)
                                if (wrappedDec.getSample (ch, i) != dec.getSample (ch, i))
                                    { exactMatch = false; break; }
                    }
                    check (exactMatch, "wav-ogg: real libvorbis Ogg wrapped in 0x6771 RIFF WAVE decodes sample-for-sample identically");
                }
            }
        }

        std::error_code ec;
        std::filesystem::remove_all (tmpDir, ec);
    }

    void testMidiAndTurtle()
    {
        // MIDI SMF Format 1 round-trip
        tq::MidiFile mf;
        mf.ticksPerQuarterNote = 480;
        tq::MidiFile::Track trk;
        auto on = tq::MidiMessage::noteOn (1, 60, uint8_t (100));
        on.setTimeStamp (0.0);
        auto off = tq::MidiMessage::noteOff (1, 60, uint8_t (0));
        off.setTimeStamp (480.0);
        trk.events.push_back (on);
        trk.events.push_back (off);
        mf.tracks.push_back (trk);

        const auto smf = mf.writeToMemory();
        tq::MidiFile mf2;
        check (mf2.readFromMemory (smf) && mf2.tracks.size() == 1 && mf2.ticksPerQuarterNote == 480
               && mf2.tracks[0].events.size() >= 2
               && mf2.tracks[0].events[0].isNoteOn() && mf2.tracks[0].events[0].getNoteNumber() == 60,
               "midi: SMF write/read round-trip");
        mf2.convertTimestampTicksToSeconds();
        check (tq::approximatelyEqual (mf2.tracks[0].events[1].getTimeStamp(), 0.5, 1e-6),
               "midi: ticks-to-seconds conversion at default 120 BPM");

        // Turtle/RDF parser on Torqwave's real LV2 bundle Tests/TestLv2Gain/gain.ttl
        const auto ttlPath = std::filesystem::path (TORQCORE_REPO_ROOT) / "Tests/TestLv2Gain/gain.ttl";
        if (std::filesystem::exists (ttlPath))
        {
            const std::string ttl = readFileText (ttlPath);
            tq::RdfGraph graph;
            std::string err;
            check (graph.parseTurtle (ttl, "file:///TestLv2Gain/", &err) && ! graph.triples().empty(),
                   "turtle: parse real Tests/TestLv2Gain/gain.ttl (" + err + ")");
            const auto plugins = graph.findSubjects ("http://www.w3.org/1999/02/22-rdf-syntax-ns#type",
                                                     "http://lv2plug.in/ns/lv2core#Plugin");
            check (! plugins.empty(), "turtle: discovers LV2 Plugin subject URI");
            if (! plugins.empty())
            {
                const auto name = graph.findFirstValue (plugins[0], "http://usefulinc.com/ns/doap#name");
                check (! name.empty(), "turtle: extracts doap:name (" + name + ")");
            }
        }

        // Deeply nested Turtle lists/blank nodes must fail cleanly without stack overflow
        {
            std::string nestedParens (512, '(');
            nestedParens.append (512, ')');
            tq::RdfGraph g1;
            std::string err1;
            check (! g1.parseTurtle (nestedParens, "file:///fuzz/", &err1),
                   "turtle: deeply nested () list rejected without stack overflow");

            std::string nestedBrackets (512, '[');
            nestedBrackets.append (512, ']');
            tq::RdfGraph g2;
            std::string err2;
            check (! g2.parseTurtle (nestedBrackets, "file:///fuzz/", &err2),
                   "turtle: deeply nested [] blank nodes rejected without stack overflow");
        }
    }

    void testDesignG1GraphicsAndFont()
    {
        tq::ImageBuffer fb;
        fb.width = 256;
        fb.height = 96;
        fb.rgba.assign (static_cast<size_t> (fb.width * fb.height * 4), 0);

        tq::Canvas g (fb);
        g.fillAll (tq::Colour (0xff14161au));
        g.setColour (tq::Colour (0xffff5c1fu));   // Torqwave brand orange
        g.fillRoundedRectangle ({ 10.0f, 10.0f, 236.0f, 76.0f }, 8.0f);
        g.setColour (tq::Colour (0xff14161au));
        g.fillRoundedRectangle ({ 14.0f, 14.0f, 228.0f, 68.0f }, 6.0f);

        // Verify border pixel is brand orange and interior pixel is dark canvas
        const auto px = [&] (int x, int y) { return fb.rgba.data() + static_cast<size_t> (y * fb.width + x) * 4u; };
        check (px (128, 12)[0] > 240 && px (128, 12)[1] > 80 && px (128, 12)[2] < 45,
               "g1: rounded-rect stroke renders Torqwave brand orange");
        check (px (128, 48)[0] == 0x14 && px (128, 48)[1] == 0x16 && px (128, 48)[2] == 0x1a,
               "g1: interior fill matches dark canvas");

        // Load a real system TrueType font and rasterize "TORQWAVE" via our zero-FreeType engine
        tq::FontFace font;
        bool loadedFont = false;
        for (const char* candidate : {
            "/System/Library/Fonts/Supplemental/Arial.ttf",
            "/System/Library/Fonts/Helvetica.ttc",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "C:/Windows/Fonts/arial.ttf"
        })
        {
            if (std::filesystem::exists (candidate) && font.loadFromFile (candidate))
            {
                loadedFont = true;
                break;
            }
        }
        check (loadedFont && font.isValid(), "g1-ttf: loads real OS TrueType font with zero FreeType");
        if (loadedFont)
        {
            const float w = font.measureTextWidth ("TORQWAVE", 28.0f);
            check (w > 80.0f && w < 240.0f, "g1-ttf: measures 'TORQWAVE' advance width (" + std::to_string (w) + " px)");
            g.setColour (tq::Colour (0xffffffffu));
            g.drawText (font, 28.0f, "TORQWAVE", 24.0f, 58.0f);
            int litPixels = 0;
            for (int y = 24; y < 68; ++y)
                for (int x = 20; x < 236; ++x)
                    if (px (x, y)[0] > 180 && px (x, y)[1] > 180 && px (x, y)[2] > 180)
                        ++litPixels;
            check (litPixels > 300, "g1-ttf: rasterizes antialiased 'TORQWAVE' glyphs (" + std::to_string (litPixels) + " lit px)");
        }

        // FUZZ-012 regression: a crafted TrueType font with exponential compound-glyph fan-out
        // (glyph 0..8 each referencing 4 copies of glyph+1) must terminate in milliseconds via
        // componentBudget / pointBudget without stalling.
        {
            std::vector<uint8_t> ttf;
            auto put16 = [&] (uint16_t v) { ttf.push_back ((uint8_t) (v >> 8)); ttf.push_back ((uint8_t) (v & 0xff)); };
            auto put32 = [&] (uint32_t v) { put16 ((uint16_t) (v >> 16)); put16 ((uint16_t) (v & 0xffff)); };
            auto putTag = [&] (const char s[4]) { for (int i = 0; i < 4; ++i) ttf.push_back ((uint8_t) s[i]); };
            auto set32 = [&] (size_t pos, uint32_t v)
            {
                ttf[pos] = (uint8_t) (v >> 24); ttf[pos + 1] = (uint8_t) (v >> 16);
                ttf[pos + 2] = (uint8_t) (v >> 8); ttf[pos + 3] = (uint8_t) (v & 0xff);
            };

            // Minimal 7-table sfnt: cmap, glyf, head, hhea, hmtx, loca, maxp
            const uint16_t numTables = 7;
            put32 (0x00010000u); put16 (numTables); put16 (64); put16 (2); put16 (48);
            const char* tags[7] = { "cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp" };
            size_t dirPos[7] {};
            for (int i = 0; i < 7; ++i)
            {
                putTag (tags[i]); put32 (0);
                dirPos[i] = ttf.size();
                put32 (0); put32 (0); // offset, length
            }
            auto beginTable = [&] (int idx) -> size_t { const size_t p = ttf.size(); set32 (dirPos[idx], (uint32_t) p); return p; };
            auto endTable = [&] (int idx, size_t start) { set32 (dirPos[idx] + 4, (uint32_t) (ttf.size() - start)); while (ttf.size() & 3u) ttf.push_back (0); };

            {
                const size_t st = beginTable (0); // cmap (1 Unicode format-4 subtable)
                put16 (0); put16 (1);             // version=0, numTables=1
                put16 (3); put16 (1); put32 (12); // platform=3, encoding=1, offset=12
                // Format 4 subtable (1 segment: 0xFFFF sentinel)
                put16 (4); put16 (24); put16 (0); // format=4, length=24, language=0
                put16 (2); put16 (2); put16 (0); put16 (0); // segCountX2=2, searchRange=2, entrySelector=0, rangeShift=0
                put16 (0xffffu); put16 (0); put16 (0xffffu); put16 (1); put16 (0);
                endTable (0, st);
            }

            // Build 9 compound glyphs (gid 0..8 -> 4x next gid) + 1 simple glyph (gid 9)
            const uint16_t numGlyphs = 10;
            std::vector<uint32_t> glyphOffs;
            {
                const size_t st = beginTable (1); // glyf
                for (uint16_t gIdx = 0; gIdx < 9; ++gIdx)
                {
                    glyphOffs.push_back ((uint32_t) (ttf.size() - st));
                    put16 (0xffffu); // numContours = -1 (compound)
                    put16 (0); put16 (0); put16 (100); put16 (100); // bbox
                    for (int c = 0; c < 4; ++c)
                    {
                        const uint16_t flags = (c < 3) ? 0x0022u : 0x0002u; // MORE_COMPONENTS + ARGS_ARE_XY_VALUES
                        put16 (flags);
                        put16 ((uint16_t) (gIdx + 1));
                        ttf.push_back (1); ttf.push_back (1); // dx, dy
                    }
                }
                // Simple glyph (gid 9): 1 triangle contour
                glyphOffs.push_back ((uint32_t) (ttf.size() - st));
                put16 (1); put16 (0); put16 (0); put16 (100); put16 (100);
                put16 (2); // endPts[0] = 2 (3 pts)
                put16 (0); // instrLen = 0
                ttf.push_back (0x31); ttf.push_back (0x31); ttf.push_back (0x31); // on-curve, short positive x/y
                ttf.push_back (10); ttf.push_back (40); ttf.push_back (10);       // dx
                ttf.push_back (10); ttf.push_back (10); ttf.push_back (40);       // dy
                glyphOffs.push_back ((uint32_t) (ttf.size() - st));
                endTable (1, st);
            }
            {
                const size_t st = beginTable (2); // head (54 bytes, indexToLocFormat=1 -> 32-bit loca)
                ttf.resize (st + 54, 0);
                ttf[st + 18] = 0x04; ttf[st + 19] = 0x00; // unitsPerEm = 1024
                ttf[st + 51] = 1; // indexToLocFormat = 1
                endTable (2, st);
            }
            {
                const size_t st = beginTable (3); // hhea (36 bytes, numberOfHMetrics=10)
                ttf.resize (st + 36, 0);
                ttf[st + 4] = 0x03; // ascent = 768
                ttf[st + 35] = (uint8_t) numGlyphs;
                endTable (3, st);
            }
            {
                const size_t st = beginTable (4); // hmtx
                for (uint16_t i = 0; i < numGlyphs; ++i) { put16 (512); put16 (0); }
                endTable (4, st);
            }
            {
                const size_t st = beginTable (5); // loca (32-bit)
                for (uint32_t o : glyphOffs) put32 (o);
                endTable (5, st);
            }
            {
                const size_t st = beginTable (6); // maxp
                put32 (0x00010000u); put16 (numGlyphs);
                endTable (6, st);
            }

            tq::FontFace bomb;
            const bool loadedBomb = bomb.loadFromMemory (ttf, 0);
            const auto t0 = std::chrono::steady_clock::now();
            tq::Path outPath;
            bomb.appendGlyphOutline (0, 24.0f, 0.0f, 24.0f, outPath);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now() - t0).count();
            check (loadedBomb && ms < 200, "g1-ttf (FUZZ-012): compound glyph exponential fan-out bounded (" + std::to_string (ms) + " ms)");
        }
    }

    void testIpcAndHardwareHal()
    {
       #if !defined(_WIN32)
        // ChildProcess test
        tq::ChildProcess proc;
        check (proc.start ({ "/bin/echo", "TorqCore-IPC-OK" }), "ipc: ChildProcess starts /bin/echo");
        const auto out = proc.readAllOutput();
        check (out.find ("TorqCore-IPC-OK") != std::string::npos && proc.exitCode() == 0,
               "ipc: ChildProcess captures stdout and exit code 0");

        // Framed Unix domain socket IpcChannel test
        tq::IpcChannel server, client;
        std::string endpoint;
        check (server.listen (endpoint) && ! endpoint.empty(), "ipc: server listens on Unix socket");
        bool clientOk = false;
        std::thread clientThread ([&] {
            if (client.connect (endpoint))
            {
                const std::string ping = "SCAN_PLUGIN_V1";
                client.sendMessage ({ reinterpret_cast<const uint8_t*> (ping.data()), ping.size() });
                std::vector<uint8_t> reply;
                if (client.receiveMessage (reply, 3000))
                    clientOk = (std::string (reply.begin(), reply.end()) == "SCAN_OK");
                client.close();
            }
        });
        check (server.accept (3000), "ipc: server accepts client connection");
        std::vector<uint8_t> req;
        check (server.receiveMessage (req, 3000) && std::string (req.begin(), req.end()) == "SCAN_PLUGIN_V1",
               "ipc: server receives framed request");
        const std::string pong = "SCAN_OK";
        check (server.sendMessage ({ reinterpret_cast<const uint8_t*> (pong.data()), pong.size() }),
               "ipc: server sends framed reply");
        clientThread.join();
        server.close();
        check (clientOk, "ipc: client received framed reply cleanly");
       #endif

       #if defined(__APPLE__)
        // Native CoreAudio enumeration (non-invasive, does not touch microphone)
        const auto devs = tq::AudioDevice::enumerateDevices();
        check (! devs.empty(), "coreaudio: enumerates macOS audio devices (" + std::to_string (devs.size()) + " found)");

        // Native CoreMIDI enumeration + virtual port creation
        (void) tq::MidiInputPort::enumerateInputs();
        (void) tq::MidiOutputPort::enumerateOutputs();
        auto vOut = tq::MidiOutputPort::createVirtual ("TorqCoreTestOut");
        auto vIn  = tq::MidiInputPort::createVirtual ("TorqCoreTestIn", [] (const tq::MidiMessage&) {});
        check (vOut != nullptr && vIn != nullptr, "coremidi: creates virtual input and output ports");
       #endif
    }

    void testAudioGraphAndPluginHosts()
    {
        // Topological AudioGraph with a custom GainProcessor node
        struct GainProc final : public tq::AudioProcessor
        {
            explicit GainProc (float g) : gain (g) {}
            std::string getName() const override { return "Gain"; }
            void prepareToPlay (double, int) override {}
            void processBlock (tq::AudioBuffer<float>& audio, tq::MidiBuffer&) override { audio.applyGain (gain); }
            float gain = 1.0f;
        };

        tq::AudioGraph graph;
        const auto inId  = graph.addAudioInputNode (2);
        const auto g1Id  = graph.addNode (std::make_unique<GainProc> (0.5f));
        const auto g2Id  = graph.addNode (std::make_unique<GainProc> (0.5f));
        const auto outId = graph.addAudioOutputNode (2);
        for (int ch = 0; ch < 2; ++ch)
        {
            graph.addConnection ({ inId, ch, g1Id, ch, false });
            graph.addConnection ({ g1Id, ch, g2Id, ch, false });
            graph.addConnection ({ g2Id, ch, outId, ch, false });
        }
        graph.prepareToPlay (48000.0, 256);

        tq::AudioBuffer<float> buf (2, 256);
        for (int i = 0; i < 256; ++i)
        {
            buf.setSample (0, i, 1.0f);
            buf.setSample (1, i, -0.8f);
        }
        tq::MidiBuffer midi;
        graph.processBlock (buf, midi);
        check (tq::approximatelyEqual (buf.getSample (0, 100), 0.25f, 1e-6f)
               && tq::approximatelyEqual (buf.getSample (1, 100), -0.20f, 1e-6f),
               "audiograph: cascaded gain nodes process audio accurately");

        // Zero-lilv LV2 host against Torqwave's compiled TestBundles/TorqwaveTestGain.lv2
        auto lv2Bundle = tq::File::getCurrentExecutableFile().getParentDirectory().getParentDirectory()
                             .getChildFile ("TestBundles/TorqwaveTestGain.lv2").nativePath();
        if (! std::filesystem::exists (lv2Bundle))
            lv2Bundle = std::filesystem::path (TORQCORE_REPO_ROOT) / "build/TestBundles/TorqwaveTestGain.lv2";
        if (std::filesystem::exists (lv2Bundle))
        {
            std::string err;
            const auto plugins = tq::scanLv2Bundle (lv2Bundle, &err);
            check (plugins.size() == 1, "lv2-host: scans TorqwaveTestGain.lv2 without lilv (" + err + ")");
            if (! plugins.empty())
            {
                auto inst = tq::instantiateLv2Plugin (plugins[0], 48000.0, &err);
                check (inst != nullptr && ! inst->parameters().empty(), "lv2-host: instantiates TorqwaveTestGain.lv2 (" + err + ")");
                if (inst)
                {
                    inst->parameters()[0]->setValue (0.5f);
                    tq::AudioBuffer<float> audio (2, 128);
                    for (int i = 0; i < 128; ++i) { audio.setSample (0, i, 0.8f); audio.setSample (1, i, -0.4f); }
                    tq::MidiBuffer mb;
                    inst->processBlock (audio, mb);
                    check (tq::approximatelyEqual (audio.getSample (0, 64), 0.4f, 1e-5f)
                           && tq::approximatelyEqual (audio.getSample (1, 64), -0.2f, 1e-5f),
                           "lv2-host: live LV2 audio processing applies gain=0.5 cleanly");

                    // State save/restore round-trip for LV2 control ports
                    const auto savedState = inst->getState();
                    inst->parameters()[0]->setValue (1.5f);
                    check (! savedState.empty() && inst->setState (savedState)
                           && tq::approximatelyEqual (inst->parameters()[0]->getValue(), 0.5f, 1e-5f),
                           "lv2-host: state save/restore round-trips control port value");
                }
            }
        }

       #if defined(__APPLE__)
        // Clean-room AudioToolbox AUv2 host against real macOS Apple AUDelay
        const auto aus = tq::enumerateAudioUnits();
        check (! aus.empty(), "au-host: enumerates macOS Audio Units (" + std::to_string (aus.size()) + " found)");
        const tq::AuPluginInfo* delayInfo = nullptr;
        for (const auto& a : aus)
            if (a.name == "AUDelay" && a.manufacturer == "Apple")
                { delayInfo = &a; break; }
        if (delayInfo)
        {
            std::string err;
            auto au = tq::instantiateAudioUnit (*delayInfo, 48000.0, 256, &err);
            check (au != nullptr && ! au->parameters().empty(), "au-host: instantiates Apple AUDelay (" + err + ")");
            if (au)
            {
                tq::AudioBuffer<float> audio (2, 256);
                for (int i = 0; i < 256; ++i)
                {
                    audio.setSample (0, i, static_cast<float> (0.3 * std::sin (tq::twoPi * 440.0 * i / 48000.0)));
                    audio.setSample (1, i, static_cast<float> (0.3 * std::cos (tq::twoPi * 440.0 * i / 48000.0)));
                }
                tq::MidiBuffer mb;
                au->processBlock (audio, mb);
                bool finite = true;
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 256; ++i)
                        if (! std::isfinite (audio.getSample (ch, i))) finite = false;
                check (finite, "au-host: Apple AUDelay processes audio block cleanly");

                const auto state = au->getState();
                check (! state.empty() && au->setState (state), "au-host: Apple AUDelay XML plist state save/restore");
            }
        }

        // Clean-room zero-SDK VST3 COM host against real installed VST3 bundle (if present)
        const std::filesystem::path vst3Candidate ("/Library/Audio/Plug-Ins/VST3/Kilohearts/kHs Gain.vst3");
        if (std::filesystem::exists (vst3Candidate))
        {
            std::string err;
            const auto plugins = tq::scanVst3Bundle (vst3Candidate, &err);
            check (! plugins.empty(), "vst3-host: scans real kHs Gain.vst3 without Steinberg SDK (" + err + ")");
            if (! plugins.empty())
            {
                auto inst = tq::instantiateVst3Plugin (plugins[0], 48000.0, 256, &err);
                check (inst != nullptr, "vst3-host: instantiates " + plugins[0].name + " (" + err + ")");
                if (inst)
                {
                    check (! inst->parameters().empty(), "vst3-host: IEditController exposes parameters (" + std::to_string (inst->parameters().size()) + ")");
                    tq::PlayHeadInfo ph; ph.bpm = 128.0; ph.isPlaying = true;
                    inst->setPlayHeadInfo (ph);
                    tq::AudioBuffer<float> audio (2, 256);
                    for (int i = 0; i < 256; ++i)
                    {
                        audio.setSample (0, i, static_cast<float> (0.4 * std::sin (tq::twoPi * 440.0 * i / 48000.0)));
                        audio.setSample (1, i, static_cast<float> (0.4 * std::cos (tq::twoPi * 440.0 * i / 48000.0)));
                    }
                    tq::MidiBuffer mb;
                    mb.addEvent (tq::MidiMessage::noteOn (1, 60, uint8_t (100)), 0);
                    inst->processBlock (audio, mb);
                    bool finite = true;
                    float peak = 0.0f;
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 256; ++i)
                        {
                            const float s = audio.getSample (ch, i);
                            if (! std::isfinite (s)) finite = false;
                            peak = tq::max (peak, std::abs (s));
                        }
                    check (finite && peak > 0.01f, "vst3-host: live VST3 audio processing + MIDI + transport produces finite signal");
                    const auto st = inst->getState();
                    check (! st.empty() && inst->setState (st), "vst3-host: IBStream state save/restore round-trip");
                }
            }
        }
       #endif
    }

    void testEvents()
    {
        // AbstractFifo wrap-around & SPSC verification
        tq::AbstractFifo fifo (16);
        std::vector<int> ring (16, 0);
        int s1 = 0, n1 = 0, s2 = 0, n2 = 0;
        fifo.prepareToWrite (10, s1, n1, s2, n2);
        check (n1 == 10 && n2 == 0, "events: AbstractFifo initial write range");
        for (int i = 0; i < n1; ++i) ring[static_cast<size_t> (s1 + i)] = i + 1;
        fifo.finishedWrite (n1);
        check (fifo.getNumReady() == 10 && fifo.getFreeSpace() == 5, "events: AbstractFifo ready/free counts");

        fifo.prepareToRead (6, s1, n1, s2, n2);
        int sum = 0;
        for (int i = 0; i < n1; ++i) sum += ring[static_cast<size_t> (s1 + i)];
        fifo.finishedRead (n1);
        check (sum == 21 && fifo.getNumReady() == 4, "events: AbstractFifo read first 6");

        // Write 9 more to force wrap-around across index 15 -> 0
        fifo.prepareToWrite (9, s1, n1, s2, n2);
        check (n1 == 6 && n2 == 3, "events: AbstractFifo wrap-around split");
        for (int i = 0; i < n1; ++i) ring[static_cast<size_t> (s1 + i)] = 100 + i;
        for (int i = 0; i < n2; ++i) ring[static_cast<size_t> (s2 + i)] = 200 + i;
        fifo.finishedWrite (n1 + n2);
        check (fifo.getNumReady() == 13, "events: AbstractFifo count after wrap");

        // WaitableEvent
        tq::WaitableEvent ev (false);
        check (! ev.wait (2), "events: WaitableEvent timeout returns false");
        std::thread signaler ([&] {
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
            ev.signal();
        });
        check (ev.wait (500), "events: WaitableEvent woken by worker thread");
        signaler.join();
        check (! ev.wait (1), "events: auto-reset WaitableEvent resets after wait");

        // MessageLoop + Timer + AsyncUpdater + ChangeBroadcaster
        int asyncCounter = 0;
        tq::MessageLoop::instance().callAsync ([&] { asyncCounter += 7; });
        tq::MessageLoop::instance().dispatchPending();
        check (asyncCounter == 7, "events: MessageLoop::callAsync dispatches");

        struct CountingTimer : tq::Timer
        {
            int ticks = 0;
            void timerCallback() override { ++ticks; }
        } timer;
        timer.startTimer (5);
        tq::MessageLoop::instance().runUntil (35);
        timer.stopTimer();
        check (timer.ticks >= 2, "events: Timer fires periodically under runUntil");

        struct CountingUpdater : tq::AsyncUpdater
        {
            int calls = 0;
            void handleAsyncUpdate() override { ++calls; }
        } updater;
        updater.triggerAsyncUpdate();
        updater.triggerAsyncUpdate();
        updater.triggerAsyncUpdate();
        check (updater.isUpdatePending(), "events: AsyncUpdater marks pending");
        tq::MessageLoop::instance().dispatchPending();
        check (updater.calls == 1 && ! updater.isUpdatePending(), "events: AsyncUpdater coalesces multiple triggers");

        // Safe destruction while async message is queued
        {
            CountingUpdater ephemeral;
            ephemeral.triggerAsyncUpdate();
        }
        tq::MessageLoop::instance().dispatchPending();

        struct Listener : tq::ChangeListener
        {
            int count = 0;
            void changeListenerCallback (tq::ChangeBroadcaster*) override { ++count; }
        } listener;
        tq::ChangeBroadcaster bc;
        bc.addChangeListener (&listener);
        bc.sendSynchronousChangeMessage();
        bc.sendChangeMessage();
        tq::MessageLoop::instance().dispatchPending();
        check (listener.count == 2, "events: ChangeBroadcaster sync + async delivery");
    }

    void testGuiAndNativeWindow()
    {
        struct Panel : tq::Component
        {
            void paint (tq::Canvas& g) override
            {
                tq::UiPalette pal;
                g.setColour (pal.base);
                g.fillRect (getLocalBounds().toFloat());
            }
        };

        tq::FontFace font;
        const std::vector<std::string> fontCandidates = {
            "/System/Library/Fonts/Supplemental/Arial.ttf",
            "/System/Library/Fonts/Helvetica.ttc",
            "/Library/Fonts/Arial.ttf"
        };
        for (const auto& p : fontCandidates)
            if (std::filesystem::exists (p) && font.loadFromFile (p))
                break;

        Panel root;
        tq::Label title ("TORQWAVE", font.isValid() ? &font : nullptr);
        tq::TextButton btn ("Play", font.isValid() ? &font : nullptr);
        tq::Slider sliderH (tq::Slider::Style::linearHorizontal);
        tq::Slider knob (tq::Slider::Style::rotary);

        root.addAndMakeVisible (&title);
        root.addAndMakeVisible (&btn);
        root.addAndMakeVisible (&sliderH);
        root.addAndMakeVisible (&knob);

        title.setBounds (12, 10, 160, 28);
        btn.setBounds (12, 48, 90, 32);
        sliderH.setBounds (12, 92, 200, 24);
        knob.setBounds (230, 48, 64, 64);

        btn.setClickingTogglesState (true);
        int clicks = 0;
        btn.onClick = [&] { ++clicks; };

        sliderH.setRange (0.0, 100.0);
        double lastVal = -1.0;
        sliderH.onValueChange = [&] (double v) { lastVal = v; };
        sliderH.setValue (50.0);
        check (tq::approximatelyEqual (lastVal, 50.0, 1e-6), "gui: Slider setValue notifies callback");

        // Headless NativeWindow rendering
        tq::NativeWindow win ("Torqwave Test", 320, 140, /*headless=*/ true);
        win.setContentComponent (&root);
        check (root.getWidth() == 320 && root.getHeight() == 140, "gui: NativeWindow sizes content component");

        // Hit-testing
        check (root.findComponentAt ({ 50.0f, 60.0f }) == &btn, "gui: findComponentAt hits TextButton");
        check (root.findComponentAt ({ 260.0f, 80.0f }) == &knob, "gui: findComponentAt hits rotary Slider");
        check (root.findComponentAt ({ 310.0f, 130.0f }) == &root, "gui: findComponentAt falls back to root");

        // Simulate button click
        tq::MouseEvent clickEv;
        clickEv.position = { 20.0f, 15.0f };
        btn.mouseDown (clickEv);
        btn.mouseUp (clickEv);
        check (clicks == 1 && btn.getToggleState(), "gui: TextButton click toggles state and fires onClick");

        // Render full subtree and verify non-empty pixels + Torqwave hot orange present
        tq::ImageBuffer img;
        root.renderToImage (img, 1.0f);
        check (img.width == 320 && img.height == 140, "gui: renderToImage matches dimensions");
        int orangePixels = 0;
        for (size_t i = 0; i + 3 < img.rgba.size(); i += 4)
            if (img.rgba[i] > 220 && img.rgba[i + 1] > 70 && img.rgba[i + 1] < 120 && img.rgba[i + 2] < 50)
                ++orangePixels;
        check (orangePixels > 200, "gui: Design G1 widgets render Torqwave hot orange (" + std::to_string (orangePixels) + " px)");
    }

    void testCoreTypesSocketDspAndWidgets()
    {
        // Str utilities
        check (tq::Str::toLower ("TorqWave") == "torqwave" && tq::Str::toUpper ("abc") == "ABC", "core: Str case conversion");
        check (tq::Str::equalsIgnoreCase ("WAV", "wav") && tq::Str::containsIgnoreCase ("Hello Torqwave", "torq"), "core: Str ignoreCase");
        check (tq::Str::replaceAll ("a-b-c", "-", "::") == "a::b::c", "core: Str replaceAll");
        check (tq::Str::toInt64 (" 42000 ") == 42000 && tq::approximatelyEqual (tq::Str::toDouble ("3.14"), 3.14, 1e-9), "core: Str parse nums");

        // File + TemporaryFile + PropertiesFile
        const auto tmpRoot = tq::File::getSpecialTempDirectory().getChildFile ("torqcore_coretypes_test");
        tmpRoot.createDirectory();
        const auto target = tmpRoot.getChildFile ("settings.xml");
        {
            tq::TemporaryFile tf (target);
            check (tf.getFile().replaceWithText ("hello torqcore") && tf.overwriteTargetFileWithTemporary(), "core: atomic TemporaryFile replace");
        }
        check (target.existsAsFile() && target.loadFileAsString() == "hello torqcore", "core: File read/write");
        check (target.hasFileExtension ("xml;json"), "core: File::hasFileExtension");

        const auto propsFile = tmpRoot.getChildFile ("app.settings");
        {
            tq::PropertiesFile pf (propsFile);
            pf.setValue ("theme", std::string ("dark"));
            pf.setValue ("rate", 48000);
            pf.setValue ("enabled", true);
            check (pf.save(), "core: PropertiesFile saves XML");
        }
        {
            tq::PropertiesFile pf (propsFile);
            check (pf.getValue ("theme") == "dark" && pf.getIntValue ("rate") == 48000 && pf.getBoolValue ("enabled"),
                   "core: PropertiesFile reloads XML values");
        }

        // Thread + SpinLock + CriticalSection
        struct CounterThread : tq::Thread
        {
            std::atomic<int> count { 0 };
            tq::WaitableEvent started;
            CounterThread() : tq::Thread ("TorqCoreTestThread") {}
            void run() override
            {
                while (! threadShouldExit() && count.load() < 5)
                {
                    ++count;
                    started.signal();
                    sleep (1);
                }
            }
        } thr;
        thr.startThread();
        check (thr.started.wait (2000) && thr.stopThread (2000) && thr.count.load() >= 1, "core: Thread lifecycle");
        check (tq::SystemStats::getNumCpus() >= 1 && ! tq::SystemStats::getOperatingSystemName().empty(), "core: SystemStats");
        tmpRoot.deleteRecursively();

        // StreamingSocket loopback TCP test
        tq::StreamingSocket listener;
        check (listener.createListener (0, "127.0.0.1") && listener.getBoundPort() > 0, "socket: creates loopback listener");
        const int port = listener.getBoundPort();
        std::string received;
        std::thread server ([&] {
            if (auto client = listener.waitForNextConnection())
            {
                char buf[32] {};
                const int n = client->read (buf, 5, true);
                if (n > 0) received.assign (buf, static_cast<size_t> (n));
                client->write ("PONG!", 5);
            }
        });
        tq::StreamingSocket client;
        check (client.connect ("127.0.0.1", port, 2000), "socket: connects to loopback server");
        client.write ("PING!", 5);
        char reply[16] {};
        const int got = client.read (reply, 5, true);
        server.join();
        check (received == "PING!" && got == 5 && std::memcmp (reply, "PONG!", 5) == 0, "socket: TCP round-trip PING/PONG");

        // DspExtras: LagrangeInterpolator, SmoothedValue, SchroederReverb, MidiMessageCollector
        tq::LagrangeInterpolator interp;
        std::vector<float> rampIn (256), rampOut (128);
        for (int i = 0; i < 256; ++i) rampIn[static_cast<size_t> (i)] = static_cast<float> (i) / 256.0f;
        const int used = interp.process (2.0, rampIn.data(), rampOut.data(), 64);
        check (used == 128 && tq::approximatelyEqual (rampOut[10], 20.0f / 256.0f, 1e-2f), "dsp: LagrangeInterpolator 2x");

        tq::SmoothedValue<float> smooth (0.0f);
        smooth.reset (10);
        smooth.setTargetValue (1.0f);
        float last = 0.0f;
        for (int i = 0; i < 10; ++i) last = smooth.getNextValue();
        check (tq::approximatelyEqual (last, 1.0f, 1e-6f) && ! smooth.isSmoothing(), "dsp: SmoothedValue reaches target");

        tq::SchroederReverb rev;
        rev.setSampleRate (48000.0);
        std::vector<float> revL (2048, 0.0f), revR (2048, 0.0f);
        revL[0] = revR[0] = 1.0f;
        rev.processStereo (revL.data(), revR.data(), 2048);
        float tailEnergy = 0.0f;
        for (int i = 1000; i < 2048; ++i) tailEnergy += std::abs (revL[static_cast<size_t> (i)]);
        check (tailEnergy > 0.01f, "dsp: SchroederReverb produces stereo impulse tail");

        tq::MidiMessageCollector col;
        col.reset (48000.0);
        auto m = tq::MidiMessage::noteOn (1, 60, uint8_t (100));
        m.setTimeStamp (0.002);
        col.addMessageToQueue (m);
        tq::MidiBuffer mb;
        col.removeNextBlockOfMessages (mb, 256);
        int evCount = 0, firstSample = -1;
        for (const auto& ev : mb) { ++evCount; if (firstSample < 0) firstSample = ev.samplePosition; }
        check (evCount == 1 && firstSample == 96, "dsp: MidiMessageCollector maps timestamp to sample offset");

        // High uptime timestamps (and re-anchoring after an idle jump) preserve sub-block offsets
        // without overflowing into a single collapsed sample at numSamples - 1.
        {
            tq::MidiMessageCollector hi;
            hi.reset (48000.0);
            hi.addMessageToQueue (tq::MidiMessage::noteOn (1, 60, uint8_t (100)).withTimeStamp (100000.0));
            hi.addMessageToQueue (tq::MidiMessage::noteOff (1, 60, uint8_t (0)).withTimeStamp (100000.005));
            tq::MidiBuffer out1;
            hi.removeNextBlockOfMessages (out1, 512);
            int sOn1 = -1, sOff1 = -1;
            for (const auto& ev : out1)
            {
                if (ev.getMessage().isNoteOn()) sOn1 = ev.samplePosition;
                if (ev.getMessage().isNoteOff()) sOff1 = ev.samplePosition;
            }
            for (int i = 0; i < 8; ++i)
            {
                tq::MidiBuffer empty;
                hi.removeNextBlockOfMessages (empty, 512);
            }
            hi.addMessageToQueue (tq::MidiMessage::noteOn (1, 64, uint8_t (100)).withTimeStamp (200000.0));
            hi.addMessageToQueue (tq::MidiMessage::noteOff (1, 64, uint8_t (0)).withTimeStamp (200000.002));
            tq::MidiBuffer out2;
            hi.removeNextBlockOfMessages (out2, 512);
            int sOn2 = -1, sOff2 = -1;
            for (const auto& ev : out2)
            {
                if (ev.getMessage().isNoteOn()) sOn2 = ev.samplePosition;
                if (ev.getMessage().isNoteOff()) sOff2 = ev.samplePosition;
            }
            check (sOn1 == 0 && sOff1 == 240 && sOn2 == 0 && sOff2 == 96,
                   "dsp: MidiMessageCollector preserves sub-block spacing for high uptime timestamps and after gaps");
        }

        // AudioDeviceManager XML state round-trip
        tq::AudioDeviceManager adm;
        auto stateXml = adm.createStateXml();
        check (stateXml != nullptr && stateXml->getTagName() == "DEVICESETUP", "audio-mgr: creates DEVICESETUP XML");

        // Design G1 Extended Widgets
        tq::ToggleButton tog ("Bypass");
        tog.setBounds (0, 0, 100, 24);
        int togClicks = 0;
        tog.onClick = [&] { ++togClicks; };
        tog.setToggleState (true, true);
        check (tog.getToggleState() && togClicks == 1, "widgets: ToggleButton toggles and notifies");

        tq::ComboBox cb;
        cb.addItem ("44.1 kHz", 1);
        cb.addItem ("48 kHz", 2);
        cb.setSelectedId (2, false);
        check (cb.getText() == "48 kHz", "widgets: ComboBox selection");

        tq::TextEditor te;
        te.insertTextAtCaret ("Torq");
        tq::KeyEvent ke; ke.unicodeChar = '!';
        te.keyPressed (ke);
        check (te.getText() == "Torq!", "widgets: TextEditor typing");

        tq::PopupMenu menu;
        int chosen = 0;
        menu.addItem ("Export WAV", [&] { chosen = 42; });
        check (menu.triggerItem (1) && chosen == 42, "widgets: PopupMenu triggers action");

        tq::CommandManager cm;
        int cmdRan = 0;
        cm.registerCommand ({ 101, "Play", "Transport", 32, 0, [&] { ++cmdRan; } });
        tq::KeyEvent spaceKey; spaceKey.keyCode = 32;
        check (cm.handleKeyPress (spaceKey) && cmdRan == 1, "widgets: CommandManager dispatches shortcut");

        tq::Component tabBodyA, tabBodyB;
        tq::TabbedComponent tabs;
        tabs.setBounds (0, 0, 200, 120);
        tabs.addTab ("Osc", &tabBodyA);
        tabs.addTab ("FX", &tabBodyB);
        tabs.setCurrentTabIndex (1);
        check (tabs.getCurrentTabIndex() == 1 && tabBodyB.isVisible() && ! tabBodyA.isVisible(), "widgets: TabbedComponent switches tabs");

        // TorqHeader unified API smoke verification
        tq::String s ("Torqwave");
        check (s.toUpperCase() == "TORQWAVE" && s.startsWith ("Torq") && s.endsWith ("wave"), "compat: tq::String");
        tq::StringArray sa = tq::StringArray::fromTokens ("wav;aif;flac", ";", "");
        check (sa.size() == 3 && sa.contains ("flac"), "compat: tq::StringArray");
        tq::MemoryBlock memBlk ("hello", 5);
        const tq::String b64 = memBlk.toBase64Encoding();
        tq::MemoryBlock mb2;
        check (mb2.fromBase64Encoding (b64) && mb2 == memBlk, "compat: tq::MemoryBlock Base64");
        tq::BigInteger bi; bi.setRange (0, 6, true);
        check (bi.countNumberOfSetBits() == 6 && bi.getHighestBit() == 5, "compat: tq::BigInteger");
        const auto cs71 = tq::AudioChannelSet::create7point1();
        check (cs71.size() == 8 && ! cs71.isDisabled(), "compat: tq::AudioChannelSet 7.1");
        tq::PluginDescription pd;
        pd.name = "TorqGain"; pd.pluginFormatName = "LV2"; pd.uniqueId = 0x1234;
        auto pdXml = pd.createXml();
        tq::PluginDescription pd2;
        check (pdXml != nullptr && pd2.loadFromXml (*pdXml) && pd2.name == "TorqGain" && pd2.uniqueId == 0x1234,
               "compat: tq::PluginDescription XML round-trip");
        tq::AudioParameterFloat pf ("gain", "Gain", 0.0f, 2.0f, 1.0f);
        pf = 1.5f;
        check (tq::approximatelyEqual (pf.get(), 1.5f, 1e-5f), "compat: tq::AudioParameterFloat");
        tq::Image img (tq::Image::ARGB, 32, 32, true);
        {
            tq::Graphics g (img);
            g.fillAll (tq::Colours::orange);
        }
        check (img.getPixelAt (16, 16) == tq::Colours::orange, "compat: tq::Image + tq::Graphics Design G1 fill");
    }
}

int main()
{
    testMath();
    testWireFormat();
    testXmlAndRealSessionFixtures();
    testJsonAndRealCatalogue();
    testDeflateAndZip();
    testFftWindowAndBiquad();
    testEmbeddedBinaryData();
    testPngCodec();
    testJpegCodec();
    testAudioCodecsAndSimd();
    testMidiAndTurtle();
    testDesignG1GraphicsAndFont();
    testIpcAndHardwareHal();
    testAudioGraphAndPluginHosts();
    testEvents();
    testGuiAndNativeWindow();
    testCoreTypesSocketDspAndWidgets();

    std::cout << "TorqCoreTests: " << gPassed << " passed, " << gFailed << " failed.\n";
    return gFailed == 0 ? 0 : 1;
}
