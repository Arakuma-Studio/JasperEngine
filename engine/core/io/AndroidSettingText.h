// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ANDROIDSETTINGTEXT_H
#define ANDROIDSETTINGTEXT_H

#include "System.h"
#include "util/NumberText.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace jasperengine {

    // The type a getter asks for, as UserSettings.java names it
    inline char androidSettingLetter(System::SettingType wanted){
        switch (wanted){
            case System::SettingType::BOOL: return 'b';
            case System::SettingType::INTEGER: return 'i';
            case System::SettingType::LONG: return 'l';
            case System::SettingType::FLOAT: return 'f';
            case System::SettingType::DOUBLE: return 'd';
            case System::SettingType::STRING: return 's';
        }
        return 's';
    }

    // The text of a stored setting (System::getStoredText) from what UserSettings.java
    // getTextForKey gives for a SharedPreferences value: a letter for its type, then the value.
    // SharedPreferences has no double: setDoubleForKey stores the bits as a long, and '?' is a long of
    // before its type was stored beside it, which only its own two getters can read
    inline bool androidSettingText(const std::string& stored, System::SettingType wanted, std::string& text){
        if (stored.empty()) return false;
        const std::string value = stored.substr(1);
        long long bits = 0;
        switch (stored[0]){
            case 's': case 'b': case 'i': case 'l':
                text = value;
                return true;
            case 'f': {
                if (!NumberText::parseInteger(value, bits)) return false;
                const int32_t narrow = static_cast<int32_t>(bits);
                float number = 0.0f;
                std::memcpy(&number, &narrow, sizeof(number));
                text = NumberText::formatFloat(number);
                return true;
            }
            case '?':
                if (wanted == System::SettingType::LONG){
                    text = value;
                    return true;
                }
                if (wanted != System::SettingType::DOUBLE) return false;
                [[fallthrough]];
            case 'd': {
                if (!NumberText::parseInteger(value, bits)) return false;
                double number = 0.0;
                std::memcpy(&number, &bits, sizeof(number));
                text = NumberText::formatDouble(number);
                return true;
            }
            default:
                return false;
        }
    }

}

#endif // ANDROIDSETTINGTEXT_H
