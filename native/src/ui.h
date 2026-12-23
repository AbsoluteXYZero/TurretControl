// [ZeroLabs] 2026-11-26 - The settings window: Dear ImGui over SDL3, the stack of the Dirge of Cerberus launcher.
// One column of sections (the main body). Closing the window hides it; Exit is in the tray menu.
#pragma once
#include "device.h"
#include "settings.h"

#include "imgui.h"

#include <SDL3/SDL.h>

#include <functional>
#include <string>
#include <vector>

class MainWindow {
public:
    bool Create(SettingsStore& store);
    void Destroy();

    // Null in the screenshot test: the window then shows fakeView and sends nothing.
    void SetDevice(Device* device) { device_ = device; }
    DeviceView fakeView;

    // [ZeroLabs] 2026-12-20 10:51 PM - added: a taskbar widget or battery color setting changed
    std::function<void(const Settings& settings)> onLookChanged;

    void Show();
    void Hide();
    // [ZeroLabs] 2026-12-16 12:22 PM - added: tray click toggles the window
    // Hides the window when it was in front at the click, else shows it.
    void Toggle();
    bool IsVisible() const { return visible_; }
    bool IsDrawing() const;

    void HandleEvent(const SDL_Event& event);
    void Frame();
    bool SavePicture(const std::string& path);

    // The screenshot test: the mapping panel fully out, on a page (0 both, 1 mouse, 2 keyboard).
    void OpenPanelNow(int page);
    // The screenshot test: the key recording dialog for a target, with a key already "pressed".
    void OpenCaptureDialogNow(int target, const std::string& pressed);
    // The screenshot test: the taskbar widget dialog.
    void OpenWidgetDialogNow() { openWidgetDialog_ = true; }

private:
    void LoadFonts();
    void RefreshFromSettings(bool everything);
    void RunDebounces();
    ImVec2 BuildFrame();
    ImVec2 DrawBody();
    void FitWindowToBody(float width, float height);
    void DrawPanelHandle(ImVec2 at, float width, float height);
    float HandleWidth() const { return 30.0f * scale_; }
    float contentRight_ = 0.0f;             // the body content's right edge, window-relative

    // [ZeroLabs] 2026-11-26 - The mapping panel (panel.cpp): slides out to the right of the main body.
    ImVec2 DrawPanel();
    void DrawMousePage();
    void DrawKeyboardPage();
    float MouseNameWidth() const;
    float MouseDropWidth() const;
    float KeyUnit() const { return 40.0f * scale_; }
    void DrawKeyMenu();
    void PollCapture();
    void StartCapture(int target);
    void EndCapture();
    void DrawCaptureDialog();
    void SetButtonAction(int button, const std::string& action);
    void SetKeyAction(int vk, const std::string& action);
    std::string KeyAction(int vk) const;
    std::string ActionText(const std::string& action, int button) const;
    void ActionCombo(const char* id, int button, float width);

    void DrawWidgetDialog(float listWidth);
    bool PercentSlider(const char* label, const char* id, int& percent, int lowest, int highest, float width);
    void Section(const char* title);
    void SleepMark(bool keyboard, int resultId, bool saved);
    // [ZeroLabs] 2026-12-23 4:02 PM - added: the taskbar widget's device glyphs in the Battery section
    void DrawBatteryRow(const DeviceView& view);
    void RowLabel(const char* text);
    void SkipLabel();
    bool Combo(const char* id, int& index, const std::vector<std::string>& items, float width);
    float ComboWidth(const std::vector<std::string>& items) const;
    bool ColorRow(const char* label, const char* id, float color[3]);

    SettingsStore* store_ = nullptr;
    Device* device_ = nullptr;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    bool visible_ = false;
    float scale_ = 1.0f;
    float fontScale_ = 0.0f;
    ImFont* bodyFont_ = nullptr;
    ImFont* headingFont_ = nullptr;
    ImFont* smallFont_ = nullptr;

    // Panel: panelOpen_ is where it is going, panelAmount_ how far out it is (0 to 1, animated).
    bool panelOpen_ = false;
    float panelAmount_ = 0.0f;
    // The panel's page: 0 both (mouse on top, keyboard under it; the default), 1 mouse, 2 keyboard.
    int page_ = 0;
    Uint64 lastTick_ = 0;
    float mainWidth_ = 0.0f;
    float mainHeight_ = 0.0f;
    float panelWidth_ = 0.0f;
    float panelHeight_ = 0.0f;
    // [ZeroLabs] 2026-12-23 3:24 PM - added: window limited to the screen, content scrolls
    // The largest client area that fits the screen's usable area (0 = not known yet). Set by FitWindowToBody.
    float maxClientWidth_ = 0.0f;
    float maxClientHeight_ = 0.0f;
    int menuKey_ = 0;                       // the key whose action menu is open
    // Key recording: -1 none, 0-3 a mouse button, 1000 + VK a keyboard key. The recording dialog shows the key or
    // combination pressed (pendingAction_), and saves it only when the user confirms.
    int captureTarget_ = -1;
    std::string pendingAction_;
    bool openCaptureDialog_ = false;
    Uint64 captureFrom_ = 0;
    bool heldBefore_[256] = {};
    int framesSinceShow_ = 0;

    // [ZeroLabs] 2026-12-16 12:22 PM - added: focus-lost time for the tray toggle
    // A tray click takes the focus from the window at mouse-down, before the tray callback arrives at mouse-up.
    // So "had the focus a moment ago" is the test for "was in front". An event watch records the time at once,
    // because the queued FOCUS_LOST event can still be unread when the tray callback runs in the same pump.
    static bool SDLCALL WatchEvent(void* self, SDL_Event* event);
    Uint64 focusLostAt_ = 0;

    // The window's copy of the settings, read again when the store has a new version.
    Settings ui_;
    int seenVersion_ = -1;

    // Values typed but not sent yet (sent a moment after the last change, so one change sends one command).
    int brightnessPercent_ = 0;
    int dpi_ = 1300;
    int widgetSize_ = 100;
    int widgetThickness_ = 100;             // the overall thickness, then each part's
    int widgetNumber_ = 100;
    int widgetGlyph_ = 100;
    int widgetBar_ = 100;
    bool openWidgetDialog_ = false;
    float color1_[3] = {};
    float color2_[3] = {};
    Uint64 brightnessAt_ = 0;
    Uint64 dpiAt_ = 0;
    Uint64 widgetSizeAt_ = 0;
    Uint64 colorAt_ = 0;

    // [ZeroLabs] 2026-12-23 3:40 PM - edited: sleep timeouts sent a moment after the last change (no Apply button)
    int keyboardMinutes_ = 60;
    int mouseMinutes_ = 60;
    Uint64 sleepAt_ = 0;
    // The check mark (or "asleep") beside each timeout: the result it shows, and when it appeared.
    int seenSleepResultId_ = 0;
    Uint64 sleepMarkAt_ = 0;
    bool sleepMarkFor_[2] = {};               // which rows changed in the send being shown

    bool startWithWindows_ = false;
    float labelColumn_ = 0.0f;
};
