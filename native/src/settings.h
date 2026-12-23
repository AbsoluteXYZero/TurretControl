// [ZeroLabs] 2026-11-26 - The user's settings, in %APPDATA%\TurretControl\settings.json. Same file and same keys as
// the PowerShell version, so switching between the two keeps every setting.
#pragma once
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

struct Settings {
    std::string effect = "spectrum";
    std::string color1 = "00FF00";
    std::string color2 = "0000FF";
    int brightness = 13;                // 0-255; 13 = 5%
    int waveDirection = 1;
    int effectSpeed = 2;
    int keyboardTimeout = 3600;         // seconds
    int mouseTimeout = 3600;            // seconds
    int autoResyncMinutes = 5;
    int mouseDpi = 1300;
    int mousePollRate = 1000;
    int spectrumCycleSeconds = 36;
    bool xboxKeyDisabled = false;
    // [ZeroLabs] 2026-12-20 10:51 PM - added: taskbar widget and battery colors
    bool taskbarWidget = true;
    int widgetSize = 100;               // percent
    // [ZeroLabs] 2026-12-20 11:05 PM - added: overall and separate thickness
    // In percent. Each part's thickness is multiplied by the overall one.
    int widgetThickness = 100;
    int widgetNumberThickness = 100;
    int widgetGlyphThickness = 100;
    // [ZeroLabs] 2026-12-20 11:09 PM - edited: default bar thickness and charging color
    int widgetBarThickness = 70;
    bool widgetGlyphColor = false;      // the glyph takes its number's color
    // [ZeroLabs] 2026-12-21 8:50 PM - added: diagnostic log, off by default
    bool loggingEnabled = false;
    // [ZeroLabs] 2026-12-23 2:42 PM - added: keep both devices awake while either is in use
    bool keepBothAwake = true;
    bool chargingGreen = true;          // green while charging, for the widget and the tray icons
    // Mouse button remaps: 'default' | 'disabled' | 'mouse:N' | 'keys:VK,VK,...' (modifiers first).
    std::string buttonSide1 = "default";
    std::string buttonSide2 = "default";
    std::string buttonTop1 = "default";
    std::string buttonTop2 = "default";
    // Keyboard key remaps: "VK=action", the action in the same format as the mouse buttons.
    std::vector<std::string> keyRemaps;

    void Load();
    void Save() const;
};

// [ZeroLabs] 2026-11-26 - The settings shared by the UI thread and the device thread. Change() edits, saves, and
// counts a new version, so the other thread sees that its copy is old.
class SettingsStore {
public:
    void Load();
    Settings Get() const;
    void Change(const std::function<void(Settings&)>& edit);
    int Version() const { return version_; }

    // True in the screenshot test: nothing is written to settings.json.
    bool readOnly = false;

private:
    mutable std::mutex lock_;
    Settings settings_;
    std::atomic<int> version_{0};
};
