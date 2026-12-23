// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The Audio Clip Inspector's words for the import settings: the analysis notes and the settings'
// errors, which agents read too, name them by their keys ("fade_in_ms 0.5 in its import settings
// fixes it"); a person reads the names of the rows ("Fade In 0.5 ms in its import settings fixes it").

#include <cctype>
#include <string>

namespace jasperengine::editor::audiocliptext {

    inline std::string settingNames(std::string text) {
        struct Setting { const char* key; const char* name; const char* unit; };
        static constexpr Setting settings[] = {
            {"trim_head_ms", "Trim Head", " ms"}, {"trim_tail_ms", "Trim Tail", " ms"}, {"fade_in_ms", "Fade In", " ms"},
            {"fade_out_ms", "Fade Out", " ms"}, {"loop_start_ms", "Loop Start", " ms"}, {"loop_end_ms", "Loop End", " ms"},
            {"gain_db", "Gain", " dB"}, {"force_to_mono", "Force To Mono", ""}, {"load_type", "Load Type", ""},
            {"music.bpm", "BPM", ""}, {"music.beats_per_bar", "Beats per Bar", ""}, {"music.first_beat_ms", "First Beat", " ms"}};
        for (const Setting& setting : settings) {
            const std::string key = setting.key, name = setting.name;
            for (size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + name.size())) {
                text.replace(at, key.size(), name);
                // the key carried the number's unit
                size_t end = at + name.size();
                if (end + 1 >= text.size() || text[end] != ' ') continue;
                const size_t number = ++end;
                if (text[end] == '-') end++;
                while (end < text.size() && (std::isdigit((unsigned char)text[end]) || (text[end] == '.' && end + 1 < text.size() && std::isdigit((unsigned char)text[end + 1])))) end++;
                if (end > number && std::isdigit((unsigned char)text[end - 1])) text.insert(end, setting.unit);
            }
        }
        return text;
    }

}
