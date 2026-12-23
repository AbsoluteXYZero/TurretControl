// [ZeroLabs] 2026-11-26 - The mapping panel: it slides out to the right of the main body ("Button mapping >") and
// back in ("< Done"). A Mouse | Keyboard toggle shows one picture at a time:
//   Mouse     the mouse with callout lines to its buttons; a dropdown for each of the 4 extra buttons, and the left,
//             right and wheel clicks shown as fixed.
//   Keyboard  a clickable keyboard; a click opens the key's action menu; a changed key is green and shows its job.
// Layout from the approved preview (scratchpad mappingpreview.png, 2026-11-26).
#include "ui.h"
#include "theme.h"

#include "imgui_internal.h"

#include <windows.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <sstream>

namespace {

struct Choice {
    const char* text;
    const char* action;
};

// The fixed choices, as in the PowerShell window.
const Choice kChoices[] = {
    {"Disabled", "disabled"},
    {"Middle click", "mouse:3"},
    {"Back", "mouse:4"},
    {"Forward", "mouse:5"},
    {"Play/Pause", "keys:179"},
    {"Next track", "keys:176"},
    {"Previous track", "keys:177"},
    {"Volume up", "keys:175"},
    {"Volume down", "keys:174"},
    {"Mute", "keys:173"},
    {"Copy (Ctrl+C)", "keys:17,67"},
    {"Paste (Ctrl+V)", "keys:17,86"},
};

const char* const kRecordText = "Key or combination...";

// Mouse buttons by index (as in the InputBridge): 0 side 1, 1 side 2, 2 top 1, 3 top 2.
const char* const kButtonDefaults[4] = {"Default (forward)", "Default (back)", "Default (does nothing)",
                                        "Default (does nothing)"};

// Keyboard picture: one entry per key, in key units. vk 0 = an empty gap, -1 = the Fn key (it has no key code).
struct Key {
    const char* label;
    int vk;
    float width;
};

const Key kRow0[] = {{"Esc", 0x1B, 1}, {nullptr, 0, 1},
                     {"F1", 0x70, 1}, {"F2", 0x71, 1}, {"F3", 0x72, 1}, {"F4", 0x73, 1}, {nullptr, 0, 0.5f},
                     {"F5", 0x74, 1}, {"F6", 0x75, 1}, {"F7", 0x76, 1}, {"F8", 0x77, 1}, {nullptr, 0, 0.5f},
                     {"F9", 0x78, 1}, {"F10", 0x79, 1}, {"F11", 0x7A, 1}, {"F12", 0x7B, 1}, {nullptr, 0, 0.25f},
                     {"PrtSc", 0x2C, 1}, {"ScrLk", 0x91, 1}, {"Pause", 0x13, 1}};
const Key kRow1[] = {{"`", 0xC0, 1}, {"1", 0x31, 1}, {"2", 0x32, 1}, {"3", 0x33, 1}, {"4", 0x34, 1},
                     {"5", 0x35, 1}, {"6", 0x36, 1}, {"7", 0x37, 1}, {"8", 0x38, 1}, {"9", 0x39, 1},
                     {"0", 0x30, 1}, {"-", 0xBD, 1}, {"=", 0xBB, 1}, {"Backspace", 0x08, 2}, {nullptr, 0, 0.25f},
                     {"Ins", 0x2D, 1}, {"Home", 0x24, 1}, {"PgUp", 0x21, 1}};
const Key kRow2[] = {{"Tab", 0x09, 1.5f}, {"Q", 0x51, 1}, {"W", 0x57, 1}, {"E", 0x45, 1}, {"R", 0x52, 1},
                     {"T", 0x54, 1}, {"Y", 0x59, 1}, {"U", 0x55, 1}, {"I", 0x49, 1}, {"O", 0x4F, 1},
                     {"P", 0x50, 1}, {"[", 0xDB, 1}, {"]", 0xDD, 1}, {"\\", 0xDC, 1.5f}, {nullptr, 0, 0.25f},
                     {"Del", 0x2E, 1}, {"End", 0x23, 1}, {"PgDn", 0x22, 1}};
const Key kRow3[] = {{"Caps", 0x14, 1.75f}, {"A", 0x41, 1}, {"S", 0x53, 1}, {"D", 0x44, 1}, {"F", 0x46, 1},
                     {"G", 0x47, 1}, {"H", 0x48, 1}, {"J", 0x4A, 1}, {"K", 0x4B, 1}, {"L", 0x4C, 1},
                     {";", 0xBA, 1}, {"'", 0xDE, 1}, {"Enter", 0x0D, 2.25f}};
const Key kRow4[] = {{"Shift", 0xA0, 2.25f}, {"Z", 0x5A, 1}, {"X", 0x58, 1}, {"C", 0x43, 1}, {"V", 0x56, 1},
                     {"B", 0x42, 1}, {"N", 0x4E, 1}, {"M", 0x4D, 1}, {",", 0xBC, 1}, {".", 0xBE, 1},
                     {"/", 0xBF, 1}, {"Shift", 0xA1, 2.75f}, {nullptr, 0, 1.25f}, {"Up", 0x26, 1}};
const Key kRow5[] = {{"Ctrl", 0xA2, 1.25f}, {"Win", 0x5B, 1.25f}, {"Alt", 0xA4, 1.25f}, {"Space", 0x20, 6.25f},
                     {"Alt", 0xA5, 1.25f}, {"Fn", -1, 1.25f}, {"Menu", 0x5D, 1.25f}, {"Ctrl", 0xA3, 1.25f},
                     {nullptr, 0, 0.25f}, {"Left", 0x25, 1}, {"Down", 0x28, 1}, {"Right", 0x27, 1}};

struct Row {
    const Key* keys;
    int count;
};

template <int N>
Row MakeRow(const Key (&keys)[N]) {
    return Row{keys, N};
}

const Row kRows[] = {MakeRow(kRow0), MakeRow(kRow1), MakeRow(kRow2), MakeRow(kRow3), MakeRow(kRow4), MakeRow(kRow5)};
constexpr float kKeyboardUnits = 18.25f;    // the widest row, in key units
constexpr float kKeyboardRows = 6.25f;      // 6 rows and the gap under the function row

// A key's name, as Windows spells it on this keyboard layout.
std::string KeyName(int vk) {
    switch (vk) {
        case VK_SHIFT: return "Shift";
        case VK_CONTROL: return "Ctrl";
        case VK_MENU: return "Alt";
        case VK_LWIN: return "Win";
        case VK_LSHIFT: return "Left Shift";
        case VK_RSHIFT: return "Right Shift";
        case VK_LCONTROL: return "Left Ctrl";
        case VK_RCONTROL: return "Right Ctrl";
        case VK_LMENU: return "Left Alt";
        case VK_RMENU: return "Right Alt";
        case VK_VOLUME_MUTE: return "Mute";
        case VK_VOLUME_DOWN: return "Volume down";
        case VK_VOLUME_UP: return "Volume up";
        case VK_MEDIA_NEXT_TRACK: return "Next track";
        case VK_MEDIA_PREV_TRACK: return "Previous track";
        case VK_MEDIA_PLAY_PAUSE: return "Play/Pause";
        case VK_MEDIA_STOP: return "Stop";
        default: break;
    }
    UINT scanCode = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    bool navigation = vk >= VK_PRIOR && vk <= VK_DELETE;
    bool extended = navigation || vk == VK_SNAPSHOT || vk == VK_APPS || vk == VK_DIVIDE || vk == VK_NUMLOCK;
    LONG keyData = static_cast<LONG>(scanCode << 16);
    if (extended) {
        keyData |= 1 << 24;
    }
    wchar_t name[64] = {};
    int length = GetKeyNameTextW(keyData, name, 64);
    if (length <= 0) {
        char hex[16];
        std::snprintf(hex, sizeof hex, "Key 0x%02X", vk);
        return hex;
    }
    char narrow[128] = {};
    WideCharToMultiByte(CP_UTF8, 0, name, length, narrow, sizeof narrow - 1, nullptr, nullptr);
    return narrow;
}

// 'keys:17,75' -> 'Ctrl+K'.
std::string FormatKeys(const std::string& action) {
    std::stringstream list(action.substr(5));
    std::string code;
    std::string text;
    while (std::getline(list, code, ',')) {
        if (!text.empty()) {
            text += "+";
        }
        try {
            text += KeyName(std::stoi(code));
        } catch (...) {
            text += "?";
        }
    }
    return text;
}

// Draws text at the size that fits maxWidth, never larger than size: the text is scaled, never cut.
void FittedText(ImDrawList* list, ImFont* font, float size, ImVec2 at, float maxWidth, ImU32 color, const char* text) {
    float width = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
    if (width > maxWidth && width > 0.0f) {
        size *= maxWidth / width;
    }
    list->AddText(font, size, at, color, text);
}

std::string* ButtonField(Settings& settings, int button) {
    switch (button) {
        case 0: return &settings.buttonSide1;
        case 1: return &settings.buttonSide2;
        case 2: return &settings.buttonTop1;
        default: return &settings.buttonTop2;
    }
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Actions.

// What an action does, in words. button: 0-3 for a mouse button (its own default name), -1 for a keyboard key.
std::string MainWindow::ActionText(const std::string& action, int button) const {
    if (action == "default") {
        if (button >= 0) {
            return kButtonDefaults[button];
        }
        return "Default (no change)";
    }
    for (const Choice& choice : kChoices) {
        if (action == choice.action) {
            return choice.text;
        }
    }
    if (action == "mouse:1") {
        return "Left click";
    }
    if (action == "mouse:2") {
        return "Right click";
    }
    if (action.rfind("keys:", 0) == 0) {
        return "Key: " + FormatKeys(action);
    }
    return action;
}

// The action of a keyboard key, from the "VK=action" list.
std::string MainWindow::KeyAction(int vk) const {
    std::string prefix = std::to_string(vk) + "=";
    for (const std::string& remap : ui_.keyRemaps) {
        if (remap.rfind(prefix, 0) == 0) {
            return remap.substr(prefix.size());
        }
    }
    return "default";
}

void MainWindow::SetButtonAction(int button, const std::string& action) {
    store_->Change([button, action](Settings& settings) { *ButtonField(settings, button) = action; });
    *ButtonField(ui_, button) = action;
    if (device_) {
        // A mapped top button also needs the keyboard's driver mode.
        device_->RequestButtons();
    }
}

void MainWindow::SetKeyAction(int vk, const std::string& action) {
    std::string prefix = std::to_string(vk) + "=";
    auto edit = [prefix, action](Settings& settings) {
        auto& remaps = settings.keyRemaps;
        remaps.erase(std::remove_if(remaps.begin(), remaps.end(),
                                    [&prefix](const std::string& remap) { return remap.rfind(prefix, 0) == 0; }),
                     remaps.end());
        if (action != "default") {
            remaps.push_back(prefix + action);
        }
    };
    store_->Change(edit);
    edit(ui_);
    if (device_) {
        device_->RequestButtons();
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Key recording: the next key newly pressed, with Ctrl, Shift and Alt held as modifiers. Esc alone cancels.
// GetAsyncKeyState, as the Dirge of Cerberus launcher records its keys.

// [ZeroLabs] 2026-11-26 - Recording opens a dialog (it was a silent wait with a small prompt line, so the app looked
// broken: clicks on other keys did nothing until a key was pressed).
void MainWindow::StartCapture(int target) {
    captureTarget_ = target;
    captureFrom_ = SDL_GetTicks();
    pendingAction_.clear();
    openCaptureDialog_ = true;
    for (int vk = 0; vk < 256; vk++) {
        heldBefore_[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }
    // Arrows, Space and Enter must not move or press anything in the window while a key is recorded.
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
}

void MainWindow::EndCapture() {
    captureTarget_ = -1;
    pendingAction_.clear();
    openCaptureDialog_ = false;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
}

// Records the newest key or combination into pendingAction_. A later press replaces it. Esc alone cancels.
void MainWindow::PollCapture() {
    if (captureTarget_ < 0) {
        return;
    }
    // The click that started the recording is not a key.
    if (SDL_GetTicks() - captureFrom_ < 250) {
        return;
    }
    for (int vk = 1; vk < 255; vk++) {
        bool mouseButton = vk <= VK_XBUTTON2;
        bool modifier = (vk >= VK_SHIFT && vk <= VK_MENU) || (vk >= VK_LSHIFT && vk <= VK_RMENU);
        if (mouseButton || modifier) {
            continue;
        }
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (!down) {
            heldBefore_[vk] = false;
        }
        if (!down || heldBefore_[vk]) {
            continue;
        }

        heldBefore_[vk] = true;
        bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;

        if (vk == VK_ESCAPE && !ctrl && !shift && !alt) {
            EndCapture();
            return;
        }
        std::string action = "keys:";
        if (ctrl) {
            action += "17,";
        }
        if (shift) {
            action += "16,";
        }
        if (alt) {
            action += "18,";
        }
        action += std::to_string(vk);
        pendingAction_ = action;
        return;
    }
}

// The recording dialog: what is being changed, the key or combination pressed, and Save / Try again / Cancel.
void MainWindow::DrawCaptureDialog() {
    const char* title = "Record a key";
    if (openCaptureDialog_) {
        ImGui::OpenPopup(title);
        openCaptureDialog_ = false;
    }
    ImVec2 center(ImGui::GetIO().DisplaySize.x / 2.0f, ImGui::GetIO().DisplaySize.y / 2.0f);
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings;
    if (!ImGui::BeginPopupModal(title, nullptr, flags)) {
        return;
    }
    // The dialog closed some other way (the panel closed): stop recording.
    if (captureTarget_ < 0) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    std::string targetName;
    if (captureTarget_ < 1000) {
        const char* const buttonNames[4] = {"Side 1 (front)", "Side 2 (rear)", "Top 1", "Top 2"};
        targetName = std::string("the mouse button ") + buttonNames[captureTarget_];
    } else {
        targetName = "the " + KeyName(captureTarget_ - 1000) + " key";
    }
    ImGui::Text("Press the key or key combination for %s.", targetName.c_str());
    ImGui::TextDisabled("Hold Ctrl, Shift or Alt for a combination. Esc cancels.");
    ImGui::Dummy(ImVec2(0.0f, 8.0f * scale_));

    // The key pressed, large, in the accent green.
    ImGui::PushFont(headingFont_);
    if (pendingAction_.empty()) {
        ImGui::TextDisabled("Waiting for a key...");
    } else {
        ImGui::TextColored(kGreen, "%s", FormatKeys(pendingAction_).c_str());
    }
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f, 8.0f * scale_));

    bool canSave = !pendingAction_.empty();
    ImGui::BeginDisabled(!canSave);
    ImGui::PushStyleColor(ImGuiCol_Button, canSave ? kGreenDim : kSurface);
    if (ImGui::Button("Save")) {
        int target = captureTarget_;
        std::string action = pendingAction_;
        EndCapture();
        if (target < 1000) {
            SetButtonAction(target, action);
        } else {
            SetKeyAction(target - 1000, action);
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Button("Try again")) {
        pendingAction_.clear();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        EndCapture();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// ---------------------------------------------------------------------------------------------------------------
// The panel.

float MainWindow::MouseNameWidth() const {
    float widest = 0.0f;
    for (const char* name : {"Left click", "Right click", "Wheel click", "Top 1", "Top 2", "Side 1 (front)",
                             "Side 2 (rear)"}) {
        widest = std::max(widest, headingFont_->CalcTextSizeA(headingFont_->FontSize, FLT_MAX, 0.0f, name).x);
    }
    return widest;
}

// One width for the four dropdowns, so their right edges line up: the widest choice of any of them.
float MainWindow::MouseDropWidth() const {
    std::vector<std::string> texts = {kRecordText, "Default (does nothing)", "Default (forward)", "Default (back)"};
    for (const Choice& choice : kChoices) {
        texts.push_back(choice.text);
    }
    Settings copy = ui_;
    for (int button = 0; button < 4; button++) {
        texts.push_back(ActionText(*ButtonField(copy, button), button));
    }
    return ComboWidth(texts);
}

ImVec2 MainWindow::DrawPanel() {
    const ImGuiStyle& style = ImGui::GetStyle();
    ImGuiWindow* panel = ImGui::GetCurrentWindow();

    if (ImGui::Button("< Done")) {
        panelOpen_ = false;
        EndCapture();
    }

    // The Both | Mouse | Keyboard toggle: joined buttons, the shown page in green.
    ImGui::SameLine(0.0f, 28.0f * scale_);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, style.ItemSpacing.y));
    const char* const pageNames[3] = {"Both", "Mouse", "Keyboard"};
    for (int page = 0; page < 3; page++) {
        bool shown = page == page_;
        ImGui::PushStyleColor(ImGuiCol_Button, shown ? kGreenDim : kSurface);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, shown ? kGreenDim : kSurfaceHover);
        if (ImGui::Button(pageNames[page])) {
            page_ = page;
        }
        ImGui::PopStyleColor(2);
        if (page < 2) {
            ImGui::SameLine();
        }
    }
    ImGui::PopStyleVar();

    const char* mouseHint = "Left click, right click and wheel click cannot be changed.";
    const char* keyboardHint = "Click a key to change it. Grey keys (Fn) and the Xbox key cannot be changed.";
    ImGui::Dummy(ImVec2(0.0f, 2.0f * scale_));
    DrawCaptureDialog();

    // Each picture with its hint line above it.
    bool showMouse = page_ != 2;
    bool showKeyboard = page_ != 1;
    if (showMouse) {
        ImGui::TextDisabled("%s", mouseHint);
        ImGui::Dummy(ImVec2(0.0f, 4.0f * scale_));
        DrawMousePage();
    }
    if (showMouse && showKeyboard) {
        ImGui::Dummy(ImVec2(0.0f, 12.0f * scale_));
    }
    if (showKeyboard) {
        ImGui::TextDisabled("%s", keyboardHint);
        ImGui::Dummy(ImVec2(0.0f, 4.0f * scale_));
        DrawKeyboardPage();
    }

    // Both pages share one width (the wider one), so the window does not jump when the toggle changes.
    float mouseWidth = 260.0f * scale_ + MouseNameWidth() + 24.0f * scale_ + MouseDropWidth();
    float keyboardWidth = kKeyboardUnits * KeyUnit();
    float hintWidth = ImGui::CalcTextSize(keyboardHint).x;
    float contentWidth = std::max({mouseWidth, keyboardWidth, hintWidth});
    // [ZeroLabs] 2026-12-23 3:24 PM - edited: full content height, also while scrolled
    float contentBottom = panel->DC.CursorMaxPos.y - panel->Pos.y + ImGui::GetScrollY();
    return ImVec2(style.WindowPadding.x * 2.0f + contentWidth, contentBottom + style.WindowPadding.y);
}

// One mouse button's dropdown: its default, the fixed choices, a recorded key, and "Key or combination...".
void MainWindow::ActionCombo(const char* id, int button, float width) {
    std::string current = *ButtonField(ui_, button);
    std::vector<std::string> actions = {"default"};
    for (const Choice& choice : kChoices) {
        actions.push_back(choice.action);
    }
    bool custom = std::find(actions.begin(), actions.end(), current) == actions.end();
    if (custom) {
        actions.push_back(current);
    }

    bool mapped = current != "default";
    ImGui::SetNextItemWidth(width);
    ImGui::PushStyleColor(ImGuiCol_Text, mapped ? kGreen : kText);
    bool open = ImGui::BeginCombo(id, ActionText(current, button).c_str());
    ImGui::PopStyleColor();
    if (!open) {
        return;
    }
    for (const std::string& action : actions) {
        if (ImGui::Selectable(ActionText(action, button).c_str(), action == current) && action != current) {
            SetButtonAction(button, action);
        }
    }
    if (ImGui::Selectable(kRecordText)) {
        StartCapture(button);
    }
    ImGui::EndCombo();
}

void MainWindow::DrawMousePage() {
    ImDrawList* list = ImGui::GetWindowDrawList();
    const float s = scale_;
    ImVec2 origin = ImGui::GetCursorScreenPos();
    // [ZeroLabs] 2026-11-26 - Centered in the panel, which is as wide as the keyboard page.
    float pageWidth = 260.0f * s + MouseNameWidth() + 24.0f * s + MouseDropWidth();
    float centering = std::max(0.0f, (ImGui::GetContentRegionAvail().x - pageWidth) / 2.0f);
    ImVec2 reserveFrom = origin;
    origin.x += centering;
    ImU32 outline = ImGui::GetColorU32(kOutline);
    ImU32 surface = ImGui::GetColorU32(kSurface);
    ImU32 part = ImGui::GetColorU32(kSurfaceHover);
    ImU32 green = ImGui::GetColorU32(kGreen);
    ImU32 callout = ImGui::GetColorU32(ImVec4(110 / 255.0f, 110 / 255.0f, 110 / 255.0f, 1.0f));
    float line = std::max(1.0f, std::round(1.5f * s));

    // The mouse, seen from above: a body with rounded ends, the button split, the wheel, the two top buttons behind
    // the wheel, and the two side buttons on the left (thumb) side.
    float mx = origin.x + 30.0f * s;
    float my = origin.y + 16.0f * s;
    float mw = 150.0f * s;
    float mh = 250.0f * s;
    float centerX = mx + mw / 2.0f;
    list->AddRectFilled(ImVec2(mx, my), ImVec2(mx + mw, my + mh), surface, 70.0f * s);
    list->AddRect(ImVec2(mx, my), ImVec2(mx + mw, my + mh), outline, 70.0f * s, 0, line);
    float splitY = my + 95.0f * s;
    list->AddLine(ImVec2(centerX, my), ImVec2(centerX, splitY), outline, line);
    list->AddLine(ImVec2(mx + 8.0f * s, splitY), ImVec2(mx + mw - 8.0f * s, splitY), outline, line);

    auto mapped = [this](int button) { return *ButtonField(ui_, button) != "default"; };
    auto draw_part = [&](float x, float y, float w, float h, float rounding, bool isMapped) {
        list->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), isMapped ? green : part, rounding);
        if (!isMapped) {
            list->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), outline, rounding, 0, line);
        }
    };
    draw_part(centerX - 9.0f * s, my + 22.0f * s, 18.0f * s, 40.0f * s, 8.0f * s, false);   // wheel
    draw_part(centerX - 8.0f * s, my + 68.0f * s, 16.0f * s, 10.0f * s, 3.0f * s, mapped(2));   // top 1
    draw_part(centerX - 8.0f * s, my + 82.0f * s, 16.0f * s, 10.0f * s, 3.0f * s, mapped(3));   // top 2
    draw_part(mx - 6.0f * s, my + 105.0f * s, 12.0f * s, 34.0f * s, 4.0f * s, mapped(0));      // side 1
    draw_part(mx - 6.0f * s, my + 143.0f * s, 12.0f * s, 34.0f * s, 4.0f * s, mapped(1));      // side 2

    // The rows: name, then the fixed job or the dropdown. button -1 = a fixed click.
    struct Callout {
        const char* name;
        const char* fixedJob;
        int button;
        float x;
        float y;
    };
    const Callout callouts[] = {
        {"Left click", "Left click (fixed)", -1, mx + 40.0f * s, my + 40.0f * s},
        {"Right click", "Right click (fixed)", -1, mx + mw - 40.0f * s, my + 40.0f * s},
        {"Wheel click", "Middle click (fixed)", -1, centerX + 9.0f * s, my + 42.0f * s},
        {"Top 1", nullptr, 2, centerX + 8.0f * s, my + 73.0f * s},
        {"Top 2", nullptr, 3, centerX + 8.0f * s, my + 87.0f * s},
        {"Side 1 (front)", nullptr, 0, mx - 6.0f * s, my + 122.0f * s},
        {"Side 2 (rear)", nullptr, 1, mx - 6.0f * s, my + 160.0f * s},
    };
    float labelX = origin.x + 260.0f * s;
    float dropX = labelX + MouseNameWidth() + 24.0f * s;
    float dropWidth = MouseDropWidth();
    float frame = ImGui::GetFrameHeight();
    float rowStep = std::max(38.0f * s, frame + 8.0f * s);
    float firstRow = my + 4.0f * s + frame / 2.0f;

    for (int row = 0; row < 7; row++) {
        const Callout& c = callouts[row];
        float rowY = firstRow + row * rowStep;
        bool isMapped = c.button >= 0 && mapped(c.button);
        ImU32 pen = isMapped ? green : callout;

        if (c.button == 0 || c.button == 1) {
            // Side buttons: around the left of the body, under it, then up to the row. Side 1 takes the outer lane,
            // so the two lines cross only once.
            float lane = c.button == 0 ? 28.0f * s : 14.0f * s;
            float under = c.button == 0 ? 22.0f * s : 10.0f * s;
            float rise = c.button == 0 ? labelX - 24.0f * s : labelX - 36.0f * s;
            ImVec2 points[] = {ImVec2(c.x, c.y), ImVec2(mx - lane, c.y), ImVec2(mx - lane, my + mh + under),
                               ImVec2(rise, my + mh + under), ImVec2(rise, rowY), ImVec2(labelX - 6.0f * s, rowY)};
            list->AddPolyline(points, 6, pen, ImDrawFlags_None, line);
        } else {
            ImVec2 points[] = {ImVec2(c.x, c.y), ImVec2(labelX - 40.0f * s, rowY), ImVec2(labelX - 6.0f * s, rowY)};
            list->AddPolyline(points, 3, pen, ImDrawFlags_None, line);
        }
        list->AddCircleFilled(ImVec2(c.x, c.y), 2.5f * s, ImGui::GetColorU32(kMutedText));

        ImVec2 nameSize = headingFont_->CalcTextSizeA(headingFont_->FontSize, FLT_MAX, 0.0f, c.name);
        list->AddText(headingFont_, headingFont_->FontSize, ImVec2(labelX, rowY - nameSize.y / 2.0f),
                      ImGui::GetColorU32(kText), c.name);

        if (c.button < 0) {
            ImVec2 jobSize = ImGui::CalcTextSize(c.fixedJob);
            list->AddText(ImVec2(dropX + ImGui::GetStyle().FramePadding.x, rowY - jobSize.y / 2.0f),
                          ImGui::GetColorU32(kMutedText), c.fixedJob);
        } else {
            ImGui::SetCursorScreenPos(ImVec2(dropX, rowY - frame / 2.0f));
            ImGui::PushID(c.button);
            ActionCombo("##action", c.button, dropWidth);
            ImGui::PopID();
        }
    }

    // Reserve the drawn area, so the panel's size includes it.
    float bottom = std::max(my + mh + 30.0f * s, firstRow + 6 * rowStep + frame / 2.0f);
    ImGui::SetCursorScreenPos(reserveFrom);
    ImGui::Dummy(ImVec2(dropX + dropWidth - reserveFrom.x, bottom - reserveFrom.y));
}

void MainWindow::DrawKeyboardPage() {
    ImDrawList* list = ImGui::GetWindowDrawList();
    const float s = scale_;
    const float unit = KeyUnit();
    const float gap = 3.0f * s;
    const float rounding = 4.0f * s;
    const float padding = 5.0f * s;
    ImVec2 origin = ImGui::GetCursorScreenPos();

    for (int rowIndex = 0; rowIndex < 6; rowIndex++) {
        const Row& row = kRows[rowIndex];
        // A quarter-unit gap under the function row.
        float y = origin.y + rowIndex * unit;
        if (rowIndex > 0) {
            y += 0.25f * unit;
        }
        float x = origin.x;
        for (int i = 0; i < row.count; i++) {
            const Key& key = row.keys[i];
            float width = key.width * unit;
            if (key.vk == 0) {
                x += width;
                continue;
            }
            ImVec2 a(x + gap / 2.0f, y + gap / 2.0f);
            ImVec2 b(x + width - gap / 2.0f, y + unit - gap / 2.0f);
            x += width;

            // [ZeroLabs] 2026-11-26 - Fn has no key code, so it cannot be remapped: greyed out (darker than the
            // background, dim label, no outline), not clickable, and a tooltip says why.
            if (key.vk < 0) {
                ImVec4 grey(22 / 255.0f, 22 / 255.0f, 22 / 255.0f, 1.0f);
                ImVec4 dimLabel(95 / 255.0f, 95 / 255.0f, 95 / 255.0f, 1.0f);
                list->AddRectFilled(a, b, ImGui::GetColorU32(grey), rounding);
                list->AddText(smallFont_, smallFont_->FontSize, ImVec2(a.x + padding, a.y + padding),
                              ImGui::GetColorU32(dimLabel), key.label);
                if (ImGui::IsMouseHoveringRect(a, b)) {
                    ImGui::SetTooltip("Fn cannot be remapped: it sends no key code to Windows.");
                }
                continue;
            }

            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(key.vk);
            bool clicked = ImGui::InvisibleButton("##key", ImVec2(b.x - a.x, b.y - a.y));
            bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            if (clicked && captureTarget_ < 0) {
                menuKey_ = key.vk;
                ImGui::OpenPopup("keymenu");
            }

            std::string action = KeyAction(key.vk);
            bool isMapped = action != "default";
            ImVec4 fill = hovered ? kSurfaceHover : kSurface;
            if (isMapped) {
                fill = kGreenDeep;
            }
            bool recording = captureTarget_ == 1000 + key.vk;
            list->AddRectFilled(a, b, ImGui::GetColorU32(fill), rounding);
            if (isMapped || recording) {
                list->AddRect(a, b, ImGui::GetColorU32(kGreen), rounding, 0, std::max(1.0f, 2.0f * s));
            } else {
                list->AddRect(a, b, ImGui::GetColorU32(kBorder), rounding);
            }
            list->AddText(smallFont_, smallFont_->FontSize, ImVec2(a.x + padding, a.y + padding),
                          ImGui::GetColorU32(kText), key.label);

            // A changed key shows its new job at the bottom, scaled down to fit the key.
            if (isMapped) {
                std::string job = ActionText(action, -1);
                if (job.rfind("Key: ", 0) == 0) {
                    job = job.substr(5);
                }
                float size = smallFont_->FontSize;
                ImVec2 at(a.x + padding, b.y - padding - size);
                FittedText(list, smallFont_, size, at, b.x - a.x - padding * 2.0f, ImGui::GetColorU32(kGreen),
                           job.c_str());
            }
        }
    }
    DrawKeyMenu();

    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(kKeyboardUnits * unit, kKeyboardRows * unit));
}

// The action menu of the key that was clicked.
void MainWindow::DrawKeyMenu() {
    if (!ImGui::BeginPopup("keymenu")) {
        return;
    }
    std::string current = KeyAction(menuKey_);
    ImGui::TextDisabled("%s key", KeyName(menuKey_).c_str());
    ImGui::Separator();

    std::vector<std::string> actions = {"default"};
    for (const Choice& choice : kChoices) {
        actions.push_back(choice.action);
    }
    if (std::find(actions.begin(), actions.end(), current) == actions.end()) {
        actions.push_back(current);
    }
    for (const std::string& action : actions) {
        if (ImGui::Selectable(ActionText(action, -1).c_str(), action == current) && action != current) {
            SetKeyAction(menuKey_, action);
        }
    }
    if (ImGui::Selectable(kRecordText)) {
        StartCapture(1000 + menuKey_);
    }
    ImGui::EndPopup();
}
