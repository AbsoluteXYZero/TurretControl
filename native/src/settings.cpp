// [ZeroLabs] 2026-11-26 - Settings JSON: a small reader for the flat object the app writes (strings, numbers,
// true/false, and one array of strings), and a writer in the same layout. Unknown keys are ignored.
#include "settings.h"
#include "log.h"

#include <cctype>
#include <fstream>
#include <map>
#include <sstream>

namespace {

struct JsonValue {
    std::string text;                   // a string's text, or a number's or a bool's spelling
    bool isString = false;
    std::vector<std::string> list;      // an array of strings
    bool isList = false;
};

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : text_(text) {}

    bool ReadObject(std::map<std::string, JsonValue>& out) {
        SkipSpace();
        if (!Take('{')) {
            return false;
        }
        while (true) {
            SkipSpace();
            if (Take('}')) {
                return true;
            }
            std::string key;
            if (!ReadString(key)) {
                return false;
            }
            SkipSpace();
            if (!Take(':')) {
                return false;
            }
            SkipSpace();
            JsonValue value;
            if (!ReadValue(value)) {
                return false;
            }
            out[key] = value;
            SkipSpace();
            Take(',');
        }
    }

private:
    void SkipSpace() {
        // A UTF-8 byte order mark at the start is skipped as well.
        while (pos_ < text_.size()) {
            unsigned char c = static_cast<unsigned char>(text_[pos_]);
            if (std::isspace(c) || c == 0xEF || c == 0xBB || c == 0xBF) {
                pos_++;
            } else {
                break;
            }
        }
    }

    bool Take(char c) {
        if (pos_ < text_.size() && text_[pos_] == c) {
            pos_++;
            return true;
        }
        return false;
    }

    bool ReadString(std::string& out) {
        if (!Take('"')) {
            return false;
        }
        while (pos_ < text_.size()) {
            char c = text_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\' && pos_ < text_.size()) {
                char escaped = text_[pos_++];
                if (escaped == 'n') {
                    out += '\n';
                } else if (escaped == 't') {
                    out += '\t';
                } else if (escaped == 'u' && pos_ + 4 <= text_.size()) {
                    // Only ASCII escapes are expected (PowerShell writes ' as ').
                    int code = std::stoi(text_.substr(pos_, 4), nullptr, 16);
                    pos_ += 4;
                    if (code < 0x80) {
                        out += static_cast<char>(code);
                    }
                } else {
                    out += escaped;
                }
                continue;
            }
            out += c;
        }
        return false;
    }

    bool ReadValue(JsonValue& value) {
        if (pos_ < text_.size() && text_[pos_] == '"') {
            value.isString = true;
            return ReadString(value.text);
        }
        if (Take('[')) {
            value.isList = true;
            while (true) {
                SkipSpace();
                if (Take(']')) {
                    return true;
                }
                std::string item;
                if (!ReadString(item)) {
                    return false;
                }
                value.list.push_back(item);
                SkipSpace();
                Take(',');
            }
        }
        // A number, true, false or null: read up to the next separator.
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c == ',' || c == '}' || std::isspace(static_cast<unsigned char>(c))) {
                break;
            }
            value.text += c;
            pos_++;
        }
        return !value.text.empty();
    }

    const std::string& text_;
    size_t pos_ = 0;
};

std::string Escape(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    return out;
}

int ToInt(const JsonValue& value, int fallback) {
    try {
        return static_cast<int>(std::stod(value.text));
    } catch (...) {
        return fallback;
    }
}

}  // namespace

void Settings::Load() {
    std::ifstream file(AppDataFolder() / L"settings.json", std::ios::binary);
    if (!file) {
        return;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    std::string text = buffer.str();

    std::map<std::string, JsonValue> values;
    JsonReader reader(text);
    if (!reader.ReadObject(values)) {
        WriteLog("Cannot read settings.json. Using the defaults for anything not read.");
    }

    auto text_of = [&](const char* key, std::string& target) {
        auto found = values.find(key);
        if (found != values.end() && found->second.isString) {
            target = found->second.text;
        }
    };
    auto int_of = [&](const char* key, int& target) {
        auto found = values.find(key);
        if (found != values.end() && !found->second.isString && !found->second.isList) {
            target = ToInt(found->second, target);
        }
    };
    auto bool_of = [&](const char* key, bool& target) {
        auto found = values.find(key);
        if (found != values.end()) {
            target = found->second.text == "true";
        }
    };

    text_of("Effect", effect);
    text_of("Color1", color1);
    text_of("Color2", color2);
    int_of("Brightness", brightness);
    int_of("WaveDirection", waveDirection);
    int_of("EffectSpeed", effectSpeed);
    int_of("KeyboardTimeout", keyboardTimeout);
    int_of("MouseTimeout", mouseTimeout);
    int_of("AutoResyncMinutes", autoResyncMinutes);
    int_of("MouseDpi", mouseDpi);
    int_of("MousePollRate", mousePollRate);
    int_of("SpectrumCycleSeconds", spectrumCycleSeconds);
    bool_of("XboxKeyDisabled", xboxKeyDisabled);
    // [ZeroLabs] 2026-12-20 10:51 PM - added: taskbar widget and battery colors
    bool_of("TaskbarWidget", taskbarWidget);
    int_of("WidgetSize", widgetSize);
    // [ZeroLabs] 2026-12-20 11:05 PM - added: overall and separate thickness
    int_of("WidgetThickness", widgetThickness);
    int_of("WidgetNumberThickness", widgetNumberThickness);
    int_of("WidgetGlyphThickness", widgetGlyphThickness);
    int_of("WidgetBarThickness", widgetBarThickness);
    bool_of("WidgetGlyphColor", widgetGlyphColor);
    bool_of("ChargingGreen", chargingGreen);
    // [ZeroLabs] 2026-12-21 8:50 PM - added: diagnostic log
    bool_of("Logging", loggingEnabled);
    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
    bool_of("KeepBothAwake", keepBothAwake);
    text_of("ButtonSide1", buttonSide1);
    text_of("ButtonSide2", buttonSide2);
    text_of("ButtonTop1", buttonTop1);
    text_of("ButtonTop2", buttonTop2);

    auto remaps = values.find("KeyRemaps");
    if (remaps != values.end() && remaps->second.isList) {
        keyRemaps = remaps->second.list;
    }
}

void Settings::Save() const {
    std::ostringstream out;
    auto text_line = [&](const char* key, const std::string& value, bool comma) {
        out << "    \"" << key << "\":  \"" << Escape(value) << "\"" << (comma ? "," : "") << "\n";
    };
    auto int_line = [&](const char* key, int value) {
        out << "    \"" << key << "\":  " << value << ",\n";
    };

    out << "{\n";
    text_line("Effect", effect, true);
    text_line("Color1", color1, true);
    text_line("Color2", color2, true);
    int_line("Brightness", brightness);
    int_line("WaveDirection", waveDirection);
    int_line("EffectSpeed", effectSpeed);
    int_line("KeyboardTimeout", keyboardTimeout);
    int_line("MouseTimeout", mouseTimeout);
    int_line("AutoResyncMinutes", autoResyncMinutes);
    int_line("MouseDpi", mouseDpi);
    int_line("MousePollRate", mousePollRate);
    int_line("SpectrumCycleSeconds", spectrumCycleSeconds);
    out << "    \"XboxKeyDisabled\":  " << (xboxKeyDisabled ? "true" : "false") << ",\n";
    // [ZeroLabs] 2026-12-20 10:51 PM - added: taskbar widget and battery colors
    out << "    \"TaskbarWidget\":  " << (taskbarWidget ? "true" : "false") << ",\n";
    int_line("WidgetSize", widgetSize);
    // [ZeroLabs] 2026-12-20 11:05 PM - added: overall and separate thickness
    int_line("WidgetThickness", widgetThickness);
    int_line("WidgetNumberThickness", widgetNumberThickness);
    int_line("WidgetGlyphThickness", widgetGlyphThickness);
    int_line("WidgetBarThickness", widgetBarThickness);
    out << "    \"WidgetGlyphColor\":  " << (widgetGlyphColor ? "true" : "false") << ",\n";
    // [ZeroLabs] 2026-12-21 8:50 PM - added: diagnostic log
    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both awake
    out << "    \"KeepBothAwake\":  " << (keepBothAwake ? "true" : "false") << ",\n";
    out << "    \"Logging\":  " << (loggingEnabled ? "true" : "false") << ",\n";
    out << "    \"ChargingGreen\":  " << (chargingGreen ? "true" : "false") << ",\n";
    text_line("ButtonSide1", buttonSide1, true);
    text_line("ButtonSide2", buttonSide2, true);
    text_line("ButtonTop1", buttonTop1, true);
    text_line("ButtonTop2", buttonTop2, true);
    out << "    \"KeyRemaps\":  [";
    for (size_t i = 0; i < keyRemaps.size(); i++) {
        out << (i == 0 ? "" : ", ") << "\"" << Escape(keyRemaps[i]) << "\"";
    }
    out << "]\n}\n";

    std::ofstream file(AppDataFolder() / L"settings.json", std::ios::binary | std::ios::trunc);
    if (!file) {
        WriteLog("Cannot save settings.json.");
        return;
    }
    file << out.str();
}

// [ZeroLabs] 2026-11-26
void SettingsStore::Load() {
    std::lock_guard<std::mutex> guard(lock_);
    settings_.Load();
    // [ZeroLabs] 2026-12-21 8:50 PM - added: diagnostic log follows its setting
    SetLoggingEnabled(settings_.loggingEnabled);
    version_++;
}

Settings SettingsStore::Get() const {
    std::lock_guard<std::mutex> guard(lock_);
    return settings_;
}

void SettingsStore::Change(const std::function<void(Settings&)>& edit) {
    std::lock_guard<std::mutex> guard(lock_);
    bool loggedBefore = settings_.loggingEnabled;
    edit(settings_);
    // [ZeroLabs] 2026-12-21 8:50 PM - added: diagnostic log follows its setting
    if (settings_.loggingEnabled != loggedBefore) {
        if (!settings_.loggingEnabled) {
            WriteLog("Logging turned off.");
        }
        SetLoggingEnabled(settings_.loggingEnabled);
        if (settings_.loggingEnabled) {
            WriteLog("Logging turned on.");
        }
    }
    if (!readOnly) {
        settings_.Save();
    }
    version_++;
}
