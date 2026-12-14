// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// How an export cooks a clip (Unity's AudioImporterSampleSettings, in our names): its Compression
// Format, the Vorbis Quality and the Sample Rate Setting, for each export platform. A clip sets them
// in its import.audioImporter section (AudioImportSettings: its own values and a platform block that
// overrides them), the project per platform in Project Settings > Audio (AudioSettings::importDefaults).
// Each value is optional: absent, the next level decides (the clip's platform block, the clip, the
// project's platform default, the built-in one). The built-in Compression Format is Original: the
// file ships as it did before the cook existed, so a project that sets nothing exports the same bytes.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine::editor {

    // the export platforms the cook tells apart: Android and iOS share Mobile
    enum class AudioPlatform : uint8_t { Desktop, Mobile, Web };
    constexpr size_t kAudioPlatformCount = 3;
    const char* audioPlatformName(AudioPlatform platform);      // "desktop", "mobile", "web"
    const char* audioPlatformLabel(AudioPlatform platform);     // "Desktop", "Mobile", "Web"
    bool audioPlatformFromName(const std::string& name, AudioPlatform& out);

    // Original ships the file as it is (a Force To Mono WAV still ships mono); Vorbis re-encodes it
    // as Ogg Vorbis at the same path (SoLoud picks its decoder by the bytes, not the extension)
    enum class AudioCompression : uint8_t { Original, Vorbis };
    // Unity's Sample Rate Setting: Preserve keeps the file's rate; Optimize takes the lowest standard
    // rate that keeps the clip's content (AudioCook); Override takes Sample Rate. Neither raises a rate.
    enum class SampleRateSetting : uint8_t { Preserve, Optimize, Override };

    const char* audioCompressionName(AudioCompression value);   // "original", "vorbis"
    const char* audioCompressionLabel(AudioCompression value);  // "Original", "Vorbis"
    const char* sampleRateSettingName(SampleRateSetting value); // "preserve", "optimize", "override"
    const char* sampleRateSettingLabel(SampleRateSetting value);// "Preserve Sample Rate"...
    // Override Sample Rate's choices, Hz (Unity's list)
    const std::vector<unsigned int>& audioSampleRates();

    // libvorbis's quality x 100 (q0.4), not Unity's scale: a typical source Ogg is about q0.5, so a
    // higher built-in would mostly end in "not smaller"
    constexpr int AUDIO_QUALITY_DEFAULT = 40;
    constexpr unsigned int AUDIO_SAMPLE_RATE_DEFAULT = 22050;

    struct AudioCookValues {
        std::optional<AudioCompression> compression;
        std::optional<int> quality;                         // 0 .. 100
        std::optional<SampleRateSetting> sampleRateSetting;
        std::optional<unsigned int> sampleRate;             // one of audioSampleRates()

        bool empty() const { return !compression && !quality && !sampleRateSetting && !sampleRate; }
        bool operator==(const AudioCookValues&) const = default;
    };

    // a clip's block for one platform: its values win only with override on
    struct AudioCookPlatform {
        bool override = false;
        AudioCookValues values;

        bool empty() const { return !override && values.empty(); }
        bool operator==(const AudioCookPlatform&) const = default;
    };

    // every value one cook uses
    struct ResolvedAudioCook {
        AudioCompression compression = AudioCompression::Original;
        int quality = AUDIO_QUALITY_DEFAULT;
        SampleRateSetting sampleRateSetting = SampleRateSetting::Preserve;
        unsigned int sampleRate = AUDIO_SAMPLE_RATE_DEFAULT;

        bool operator==(const ResolvedAudioCook&) const = default;
        // the values a cook reads, as stable text (the cache key, the report)
        std::string canonical() const;
    };

    // Each value from the first level that sets it: the clip's platform block (with override on),
    // the clip, the project's default for the platform, the built-in
    ResolvedAudioCook resolveAudioCook(const AudioCookValues& clip, const AudioCookPlatform& platform, const AudioCookValues& projectDefault);

    // The keys as a .meta and MCP write them, in order: compression_format, quality,
    // sample_rate_setting, sample_rate
    const std::vector<std::string>& audioCookKeys();
    // the same key as project.yaml writes it (compressionFormat...)
    std::string audioCookCamelKey(const std::string& key);
    // Sets one key from its scalar text ("vorbis", "40", "22050"); false, values unchanged, with an
    // error that names the key and its choices
    bool setAudioCookValue(AudioCookValues& values, const std::string& key, const std::string& text, std::string& error);
    void resetAudioCookValue(AudioCookValues& values, const std::string& key);
    // the set keys and their scalar text, in audioCookKeys() order
    std::vector<std::pair<std::string, std::string>> audioCookEntries(const AudioCookValues& values);

}
