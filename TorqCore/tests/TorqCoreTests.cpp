#include "tq/Deflate.h"
#include "tq/Fft.h"
#include "tq/ImageCodec.h"
#include "tq/Json.h"
#include "tq/Math.h"
#include "tq/WireFormat.h"
#include "tq/Xml.h"
#include "TorqCoreAssets.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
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

    std::cout << "TorqCoreTests: " << gPassed << " passed, " << gFailed << " failed.\n";
    return gFailed == 0 ? 0 : 1;
}
