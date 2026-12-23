// [ZeroLabs] 2026-11-26 - Settings window. Same sections, labels and choices as the PowerShell window.
#include "ui.h"
#include "log.h"
#include "theme.h"
#include "tray.h"
#include "widget.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace {

// Font sizes in pixels at 100% display scale.
constexpr float kBodySize = 16.0f;
constexpr float kHeadingSize = 17.0f;
constexpr float kSmallSize = 13.0f;      // the key labels in the keyboard picture

// Debounce times, as in the PowerShell window.
constexpr Uint64 kBrightnessDelay = 300;
constexpr Uint64 kDpiDelay = 400;
// [ZeroLabs] 2026-12-23 3:40 PM - added: sleep timeouts sent after the last change; check mark times
constexpr Uint64 kSleepDelay = 700;
constexpr Uint64 kMarkSavedMs = 1500;
constexpr Uint64 kMarkAsleepMs = 3000;
constexpr Uint64 kColorDelay = 250;
constexpr Uint64 kWidgetSizeDelay = 300;

constexpr int kMinDpi = 100;
constexpr int kMaxDpi = 16000;
// 65535 seconds is the largest value the 2-byte timeout holds: 1092 whole minutes.
constexpr int kMaxTimeoutMinutes = 1092;

struct Effect {
    const char* key;
    const char* name;
};

// The order is the order in the window.
const Effect kEffects[] = {
    {"spectrum", "Spectrum cycling"},
    {"static", "Static"},
    {"breath-single", "Breathing, one color"},
    {"breath-dual", "Breathing, two colors"},
    {"breath-random", "Breathing, random colors"},
    {"reactive", "Reactive"},
    {"wave", "Wave (keyboard), mouse cycles"},
    {"starlight", "Starlight (keyboard), mouse breathes"},
    {"off", "Off"},
};
constexpr int kEffectCount = int(sizeof kEffects / sizeof kEffects[0]);

const int kResyncChoices[] = {0, 1, 2, 5, 15, 30, 60};
const int kSpectrumCycleChoices[] = {12, 24, 36, 60};
const int kPollRates[] = {1000, 500};

bool Uses(const std::string& effect, std::initializer_list<const char*> effects) {
    for (const char* name : effects) {
        if (effect == name) {
            return true;
        }
    }
    return false;
}

void HexToColor(const std::string& hex, float color[3]) {
    unsigned int value = 0;
    if (hex.size() == 6 && std::sscanf(hex.c_str(), "%x", &value) == 1) {
        color[0] = ((value >> 16) & 0xFF) / 255.0f;
        color[1] = ((value >> 8) & 0xFF) / 255.0f;
        color[2] = (value & 0xFF) / 255.0f;
    }
}

std::string ColorToHex(const float color[3]) {
    char hex[8];
    std::snprintf(hex, sizeof hex, "%02X%02X%02X", int(std::lround(color[0] * 255)), int(std::lround(color[1] * 255)),
                  int(std::lround(color[2] * 255)));
    return hex;
}

int IndexOf(const int* values, int count, int value) {
    for (int i = 0; i < count; i++) {
        if (values[i] == value) {
            return i;
        }
    }
    return 0;
}

void ApplyTheme() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.WindowBorderSize = 0.0f;
    style.FrameRounding = 3.0f;
    style.GrabRounding = 3.0f;
    style.PopupRounding = 3.0f;
    style.FrameBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.ItemSpacing = ImVec2(10, 8);
    style.ItemInnerSpacing = ImVec2(6, 6);
    style.FramePadding = ImVec2(10, 5);
    style.WindowPadding = ImVec2(20, 16);

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kMutedText;
    c[ImGuiCol_WindowBg] = kBackground;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = kSurface;
    c[ImGuiCol_Border] = kBorder;
    c[ImGuiCol_FrameBg] = kSurface;
    c[ImGuiCol_FrameBgHovered] = kSurfaceHover;
    c[ImGuiCol_FrameBgActive] = kGreenDeep;
    c[ImGuiCol_Button] = kSurface;
    c[ImGuiCol_ButtonHovered] = kSurfaceHover;
    c[ImGuiCol_ButtonActive] = kGreenDim;
    c[ImGuiCol_Header] = kGreenDeep;
    c[ImGuiCol_HeaderHovered] = kGreenDim;
    c[ImGuiCol_HeaderActive] = kGreenDim;
    c[ImGuiCol_CheckMark] = kGreen;
    c[ImGuiCol_SliderGrab] = kGreen;
    c[ImGuiCol_SliderGrabActive] = kGreen;
    c[ImGuiCol_Separator] = kBorder;
    c[ImGuiCol_NavHighlight] = kGreen;
    c[ImGuiCol_ScrollbarBg] = kBackground;
    // [ZeroLabs] 2026-11-26 - The key recording dialog: its title bar, and the dimmed window behind it.
    c[ImGuiCol_TitleBg] = kSurface;
    c[ImGuiCol_TitleBgActive] = kSurface;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.55f);
}

}  // namespace

bool MainWindow::Create(SettingsStore& store) {
    store_ = &store;
    if (!SDL_CreateWindowAndRenderer("Turret Control", 480, 640, SDL_WINDOW_HIDDEN, &window_, &renderer_)) {
        WriteLog(std::string("SDL window: ") + SDL_GetError());
        return false;
    }
    SDL_SetRenderVSync(renderer_, 1);

    // A dark title bar (DWMWA_USE_IMMERSIVE_DARK_MODE), as in the PowerShell window.
    HWND hwnd = static_cast<HWND>(
        SDL_GetPointerProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (hwnd) {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof dark);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ApplyTheme();
    ImGui_ImplSDL3_InitForSDLRenderer(window_, renderer_);
    ImGui_ImplSDLRenderer3_Init(renderer_);
    LoadFonts();
    RefreshFromSettings(true);
    // [ZeroLabs] 2026-12-16 12:22 PM - added: focus-lost watch for the tray toggle
    SDL_AddEventWatch(WatchEvent, this);
    return true;
}

void MainWindow::Destroy() {
    if (!window_) {
        return;
    }
    // [ZeroLabs] 2026-12-16 12:22 PM - added: remove the tray toggle's event watch
    SDL_RemoveEventWatch(WatchEvent, this);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer_);
    SDL_DestroyWindow(window_);
    window_ = nullptr;
}

// The fonts at the display's exact pixel size (sharp at 225%), and every style length scaled to match. Loaded again
// when the window moves to a display with another scale.
void MainWindow::LoadFonts() {
    float scale = SDL_GetWindowDisplayScale(window_);
    if (scale <= 0.0f) {
        scale = 1.0f;
    }
    if (std::abs(scale - fontScale_) < 0.01f) {
        return;
    }
    scale_ = scale;
    fontScale_ = scale;

    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    const char* const kBody = "C:\\Windows\\Fonts\\segoeui.ttf";
    const char* const kHeading = "C:\\Windows\\Fonts\\seguisb.ttf";
    std::error_code ignored;
    bodyFont_ = nullptr;
    headingFont_ = nullptr;
    if (std::filesystem::exists(kBody, ignored)) {
        bodyFont_ = io.Fonts->AddFontFromFileTTF(kBody, std::round(kBodySize * scale));
    }
    if (!bodyFont_) {
        ImFontConfig config;
        config.SizePixels = std::round(13.0f * scale);
        bodyFont_ = io.Fonts->AddFontDefault(&config);
    }
    if (std::filesystem::exists(kHeading, ignored)) {
        headingFont_ = io.Fonts->AddFontFromFileTTF(kHeading, std::round(kHeadingSize * scale));
    }
    if (!headingFont_) {
        headingFont_ = bodyFont_;
    }
    smallFont_ = nullptr;
    if (std::filesystem::exists(kBody, ignored)) {
        smallFont_ = io.Fonts->AddFontFromFileTTF(kBody, std::round(kSmallSize * scale));
    }
    if (!smallFont_) {
        smallFont_ = bodyFont_;
    }
    io.Fonts->Build();
    ImGui_ImplSDLRenderer3_DestroyFontsTexture();
    ImGui_ImplSDLRenderer3_CreateFontsTexture();

    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    ApplyTheme();
    style.ScaleAllSizes(scale);
}

// everything: also the values that are only read when the window opens (the sleep minutes, Start with Windows).
void MainWindow::RefreshFromSettings(bool everything) {
    ui_ = store_->Get();
    seenVersion_ = store_->Version();

    if (brightnessAt_ == 0) {
        brightnessPercent_ = int(std::lround(ui_.brightness * 100.0 / 255.0));
    }
    if (dpiAt_ == 0) {
        dpi_ = std::clamp(ui_.mouseDpi, kMinDpi, kMaxDpi);
    }
    // [ZeroLabs] 2026-12-20 10:51 PM - added: taskbar widget size
    if (widgetSizeAt_ == 0) {
        widgetSize_ = std::clamp(ui_.widgetSize, kMinWidgetSize, kMaxWidgetSize);
        widgetThickness_ = std::clamp(ui_.widgetThickness, kMinWidgetThickness, kMaxWidgetThickness);
        widgetNumber_ = std::clamp(ui_.widgetNumberThickness, kMinWidgetThickness, kMaxWidgetThickness);
        widgetGlyph_ = std::clamp(ui_.widgetGlyphThickness, kMinWidgetThickness, kMaxWidgetThickness);
        widgetBar_ = std::clamp(ui_.widgetBarThickness, kMinWidgetThickness, kMaxWidgetThickness);
    }
    if (colorAt_ == 0) {
        HexToColor(ui_.color1, color1_);
        HexToColor(ui_.color2, color2_);
    }
    if (everything) {
        keyboardMinutes_ = std::clamp(ui_.keyboardTimeout / 60, 1, kMaxTimeoutMinutes);
        mouseMinutes_ = std::clamp(ui_.mouseTimeout / 60, 1, kMaxTimeoutMinutes);
        startWithWindows_ = StartWithWindowsEnabled();
    }
}

void MainWindow::Show() {
    RefreshFromSettings(true);
    // The Apply result is for this opening only.
    if (device_) {
        device_->ClearSleepResult();
    }
    framesSinceShow_ = 0;
    // The window opens with the panel in.
    panelOpen_ = false;
    panelAmount_ = 0.0f;
    EndCapture();
    lastTick_ = SDL_GetTicks();
    if (!visible_) {
        SDL_ShowWindow(window_);
        visible_ = true;
    }
    SDL_RestoreWindow(window_);
    SDL_RaiseWindow(window_);
}

void MainWindow::Hide() {
    SDL_HideWindow(window_);
    visible_ = false;
}

// [ZeroLabs] 2026-12-16 12:22 PM - added: tray click toggles the window
void MainWindow::Toggle() {
    // Mouse-down to mouse-up of a slow click is well under this.
    const Uint64 clickWindowMs = 1000;
    bool hasFocus = (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS) != 0;
    bool lostFocusJustNow = focusLostAt_ != 0 && SDL_GetTicks() - focusLostAt_ < clickWindowMs;
    bool wasInFront = IsDrawing() && (hasFocus || lostFocusJustNow);
    if (wasInFront) {
        Hide();
    } else {
        // Hidden, minimized, or behind other windows: bring it up.
        Show();
    }
}

bool SDLCALL MainWindow::WatchEvent(void* self, SDL_Event* event) {
    MainWindow* window = static_cast<MainWindow*>(self);
    if (event->type == SDL_EVENT_WINDOW_FOCUS_LOST && event->window.windowID == SDL_GetWindowID(window->window_)) {
        window->focusLostAt_ = SDL_GetTicks();
    }
    return true;
}

bool MainWindow::IsDrawing() const {
    bool minimized = (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
    return visible_ && !minimized;
}

void MainWindow::HandleEvent(const SDL_Event& event) {
    ImGui_ImplSDL3_ProcessEvent(&event);
    if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window_)) {
        Hide();
    }
    if (event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED) {
        LoadFonts();
    }
}

// Sends the typed values a moment after the last change.
void MainWindow::RunDebounces() {
    Uint64 now = SDL_GetTicks();
    if (brightnessAt_ != 0 && now >= brightnessAt_) {
        brightnessAt_ = 0;
        int brightness = int(std::lround(brightnessPercent_ * 255.0 / 100.0));
        store_->Change([brightness](Settings& settings) { settings.brightness = brightness; });
        if (device_) {
            // The mouse colors carry the brightness, so its effect is sent again.
            device_->RequestLighting();
        }
    }
    if (dpiAt_ != 0 && now >= dpiAt_) {
        dpiAt_ = 0;
        int dpi = dpi_;
        store_->Change([dpi](Settings& settings) { settings.mouseDpi = dpi; });
        if (device_) {
            device_->RequestDpi();
        }
    }
    // [ZeroLabs] 2026-12-20 10:51 PM - added: saves the widget size after a drag
    if (widgetSizeAt_ != 0 && now >= widgetSizeAt_) {
        widgetSizeAt_ = 0;
        int size = widgetSize_;
        int overall = widgetThickness_;
        int number = widgetNumber_;
        int glyph = widgetGlyph_;
        int bar = widgetBar_;
        store_->Change([size, overall, number, glyph, bar](Settings& settings) {
            settings.widgetSize = size;
            settings.widgetThickness = overall;
            settings.widgetNumberThickness = number;
            settings.widgetGlyphThickness = glyph;
            settings.widgetBarThickness = bar;
        });
    }
    // [ZeroLabs] 2026-12-23 3:40 PM - added: sleep timeouts sent a moment after the last change
    if (sleepAt_ != 0 && now >= sleepAt_) {
        sleepAt_ = 0;
        // 1092 minutes is 65520 seconds, inside the 65535 limit.
        int keyboardSeconds = keyboardMinutes_ * 60;
        int mouseSeconds = mouseMinutes_ * 60;
        Settings before = store_->Get();
        sleepMarkFor_[0] = before.keyboardTimeout != keyboardSeconds;
        sleepMarkFor_[1] = before.mouseTimeout != mouseSeconds;
        store_->Change([keyboardSeconds, mouseSeconds](Settings& settings) {
            settings.keyboardTimeout = keyboardSeconds;
            settings.mouseTimeout = mouseSeconds;
        });
        if (device_) {
            device_->RequestSleepTimeouts();
        } else {
            fakeView.sleepResultId++;
            fakeView.keyboardSleepSaved = true;
            fakeView.mouseSleepSaved = true;
        }
    }
    if (colorAt_ != 0 && now >= colorAt_) {
        colorAt_ = 0;
        std::string hex1 = ColorToHex(color1_);
        std::string hex2 = ColorToHex(color2_);
        store_->Change([hex1, hex2](Settings& settings) {
            settings.color1 = hex1;
            settings.color2 = hex2;
        });
        if (device_) {
            device_->RequestResync();
        }
    }
}

// One ImGui frame, drawn into the renderer (not presented). Returns the size the window needs.
ImVec2 MainWindow::BuildFrame() {
    RunDebounces();
    if (store_->Version() != seenVersion_) {
        RefreshFromSettings(false);
    }
    PollCapture();

    // [ZeroLabs] 2026-11-26 - The panel slides out in 220 ms, eased at both ends (smoothstep).
    Uint64 now = SDL_GetTicks();
    float seconds = std::clamp((now - lastTick_) / 1000.0f, 0.0f, 0.1f);
    lastTick_ = now;
    float step = seconds / 0.22f;
    if (panelOpen_) {
        panelAmount_ = std::min(1.0f, panelAmount_ + step);
    } else {
        panelAmount_ = std::max(0.0f, panelAmount_ - step);
    }
    float eased = panelAmount_ * panelAmount_ * (3.0f - 2.0f * panelAmount_);

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    // [ZeroLabs] 2026-11-26 - Fixed windows, and the content measured from what they draw. An auto-resize window
    // cannot be used: ImGui limits it to the display size, so it never grew past the first window size (tested: the
    // body was cut at 348x508).
    // Two windows: the panel slides out from under the main body.
    // [ZeroLabs] 2026-11-26 - Bug fix: only the PANEL has NoBringToFrontOnFocus. ImGui puts a new window with that
    // flag at the BOTTOM of the drawing order; with the flag on both windows, the body went under the panel and the
    // closed panel covered the whole window. Without the flag the body is created on top, and a click on it keeps it
    // there; a click on the panel cannot raise the panel.
    ImVec2 display = ImGui::GetIO().DisplaySize;
    float bodyWidth = mainWidth_ > 0.0f ? mainWidth_ : display.x;
    float panelWidth = panelWidth_ > 0.0f ? panelWidth_ : display.x;
    // [ZeroLabs] 2026-11-26 - Bug fix: NoScrollWithMouse. The window always fits its content, but the mouse wheel
    // still scrolled it (NoDecoration only hides the scroll bar); the content measured smaller by the scroll
    // amount, and the window shrank with each wheel step.
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoScrollWithMouse;
    ImGuiWindowFlags panelFlags = flags | ImGuiWindowFlags_NoBringToFrontOnFocus;

    // [ZeroLabs] 2026-12-23 3:24 PM - added: window limited to the screen, content scrolls
    // On a small or high-scale screen (1080p at 125% and up, 1366x768) the window was taller than the screen and its
    // bottom was cut off. FitWindowToBody now limits the window to the screen; a body or panel taller than that, or
    // a panel wider than the room left, scrolls (scroll bar and mouse wheel). The sizes are measured from the full
    // content (scroll offset added back), so scrolling cannot shrink the window.
    float maxHeight = maxClientHeight_ > 0.0f ? maxClientHeight_ : display.y;
    float maxWidth = maxClientWidth_ > 0.0f ? maxClientWidth_ : 1.0e9f;
    bool bodyScrolls = mainHeight_ > maxHeight + 0.5f;
    bool panelScrollsDown = panelHeight_ > maxHeight + 0.5f;
    bool panelScrollsAcross = panelOpen_ && mainWidth_ + panelWidth_ > maxWidth + 0.5f;
    auto scrolling = [](ImGuiWindowFlags base, bool down, bool across) {
        ImGuiWindowFlags result = base;
        if (down || across) {
            result &= ~(ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        }
        if (down) {
            result |= ImGuiWindowFlags_AlwaysVerticalScrollbar;
        }
        if (across) {
            result |= ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_AlwaysHorizontalScrollbar;
        }
        return result;
    };
    flags = scrolling(flags, bodyScrolls, false);
    panelFlags = scrolling(panelFlags, panelScrollsDown, panelScrollsAcross);
    // The scroll bars take room of their own, so the window gets wider (or taller) by their size.
    float scrollbar = ImGui::GetStyle().ScrollbarSize;
    if (bodyScrolls) {
        bodyWidth = mainWidth_ + scrollbar;
    }
    if (panelScrollsAcross) {
        panelWidth = std::max(0.0f, maxWidth - bodyWidth);
    } else if (panelScrollsDown) {
        panelWidth = panelWidth_ + scrollbar;
    }
    ImGui::PushFont(bodyFont_);

    ImGui::SetNextWindowPos(ImVec2(bodyWidth - panelWidth * (1.0f - eased), 0));
    ImGui::SetNextWindowSize(ImVec2(panelWidth, display.y));
    ImGui::Begin("##panel", nullptr, panelFlags);
    ImVec2 panel = DrawPanel();
    ImGui::End();
    panelWidth_ = panel.x;
    panelHeight_ = panel.y;
    // [ZeroLabs] 2026-12-23 3:24 PM - added: a horizontal scroll bar takes height of its own
    if (panelScrollsAcross) {
        panelHeight_ += scrollbar;
    }

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(bodyWidth, display.y));
    ImGui::Begin("##body", nullptr, flags);
    ImVec2 body = DrawBody();
    if (eased > 0.0f) {
        // The edge between the body and the panel.
        ImVec2 origin = ImGui::GetWindowPos();
        float thickness = std::max(1.0f, std::round(scale_));
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(origin.x + bodyWidth - thickness, origin.y),
                                                  ImVec2(origin.x + bodyWidth, origin.y + display.y),
                                                  ImGui::GetColorU32(kBorder));
    }
    ImGui::End();
    mainWidth_ = body.x;
    mainHeight_ = body.y;

    ImGui::PopFont();
    ImGui::Render();
    SDL_SetRenderDrawColor(renderer_, 32, 32, 32, 255);
    SDL_RenderClear(renderer_);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer_);

    // [ZeroLabs] 2026-12-23 3:24 PM - edited: scroll bars counted in the size
    float shownMain = mainWidth_ + (bodyScrolls ? scrollbar : 0.0f);
    float shownPanel = panelWidth_ + (panelScrollsDown ? scrollbar : 0.0f);
    float width = shownMain + shownPanel * eased;
    float height = mainHeight_ + std::max(0.0f, panelHeight_ - mainHeight_) * eased;
    return ImVec2(width, height);
}

void MainWindow::OpenPanelNow(int page) {
    panelOpen_ = true;
    panelAmount_ = 1.0f;
    page_ = page;
}

void MainWindow::OpenCaptureDialogNow(int target, const std::string& pressed) {
    StartCapture(target);
    pendingAction_ = pressed;
}

void MainWindow::Frame() {
    ImVec2 needed = BuildFrame();
    SDL_RenderPresent(renderer_);
    framesSinceShow_++;
    FitWindowToBody(needed.x, needed.y);
}

void MainWindow::FitWindowToBody(float width, float height) {
    int wantedWidth = int(std::ceil(width));
    int wantedHeight = int(std::ceil(height));
    // [ZeroLabs] 2026-12-23 3:24 PM - added: window limited to the screen's usable area (the title bar and borders included)
    SDL_Rect usableArea;
    int borderTop = 0;
    int borderLeft = 0;
    int borderBottom = 0;
    int borderRight = 0;
    if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window_), &usableArea)) {
        SDL_GetWindowBordersSize(window_, &borderTop, &borderLeft, &borderBottom, &borderRight);
        maxClientWidth_ = float(usableArea.w - borderLeft - borderRight);
        maxClientHeight_ = float(usableArea.h - borderTop - borderBottom);
        // The screenshot test can pretend to have a smaller screen.
        if (const char* testHeight = std::getenv("TURRET_SHOTS_MAX_HEIGHT")) {
            maxClientHeight_ = std::min(maxClientHeight_, float(std::atoi(testHeight)));
        }
        if (const char* testWidth = std::getenv("TURRET_SHOTS_MAX_WIDTH")) {
            maxClientWidth_ = std::min(maxClientWidth_, float(std::atoi(testWidth)));
        }
        wantedWidth = std::min(wantedWidth, int(maxClientWidth_));
        wantedHeight = std::min(wantedHeight, int(maxClientHeight_));
    }
    int currentWidth = 0;
    int currentHeight = 0;
    SDL_GetWindowSize(window_, &currentWidth, &currentHeight);
    if (wantedWidth == currentWidth && wantedHeight == currentHeight) {
        return;
    }
    // Keep the window's center where it was, so it does not walk off the screen as rows show and hide.
    SDL_SetWindowSize(window_, wantedWidth, wantedHeight);
    if (framesSinceShow_ <= 3) {
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        return;
    }

    // [ZeroLabs] 2026-11-26 - The left and top edges stay where they are (the panel opens to the right). A window
    // that would leave the screen's usable area is moved back into it.
    int left = 0;
    int top = 0;
    SDL_GetWindowPosition(window_, &left, &top);
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window_), &usable)) {
        int right = usable.x + usable.w;
        int bottom = usable.y + usable.h;
        int newLeft = std::max(usable.x, std::min(left, right - wantedWidth));
        int newTop = std::max(usable.y, std::min(top, bottom - wantedHeight));
        if (newLeft != left || newTop != top) {
            SDL_SetWindowPosition(window_, newLeft, newTop);
        }
    }
}

bool MainWindow::SavePicture(const std::string& path) {
    // The picture is read before Present, while the frame is still in the back buffer.
    BuildFrame();
    bool saved = false;
    if (SDL_Surface* picture = SDL_RenderReadPixels(renderer_, nullptr)) {
        saved = SDL_SaveBMP(picture, path.c_str());
        SDL_DestroySurface(picture);
    }
    SDL_RenderPresent(renderer_);
    return saved;
}

// ---------------------------------------------------------------------------------------------------------------
// Layout helpers.

// A section: its title in the accent green, and a thin rule under it across the body.
void MainWindow::Section(const char* title) {
    if (ImGui::GetCursorPosY() > ImGui::GetStyle().WindowPadding.y + 1.0f) {
        // [ZeroLabs] 2026-12-23 2:42 PM - edited: 6 -> 2, room for the Keep both awake row
        // The window must fit a 4K screen at 225% with the tallest effect layout (two color rows).
        ImGui::Dummy(ImVec2(0, 2.0f * scale_));
    }
    ImGui::PushFont(headingFont_);
    ImGui::PushStyleColor(ImGuiCol_Text, kGreen);
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImVec2 at = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    // [ZeroLabs] 2026-11-26 - The rule ends at the content's right edge (last frame's), not under the panel handle.
    if (contentRight_ > 0.0f) {
        width = std::min(width, contentRight_ - ImGui::GetCursorPosX());
    }
    float thickness = std::max(1.0f, std::round(scale_));
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(at.x, at.y - 2.0f * scale_),
                                              ImVec2(at.x + width, at.y - 2.0f * scale_ + thickness),
                                              ImGui::GetColorU32(kBorder));
    ImGui::Dummy(ImVec2(0, 2.0f * scale_));
}

// A row's label, centered on the control's height, then the control column.
void MainWindow::RowLabel(const char* text) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    ImGui::SameLine(labelColumn_);
}

// A row with no label: the control starts in the control column.
void MainWindow::SkipLabel() {
    ImGui::SetCursorPosX(labelColumn_);
}

float MainWindow::ComboWidth(const std::vector<std::string>& items) const {
    float widest = 0.0f;
    for (const std::string& item : items) {
        widest = std::max(widest, ImGui::CalcTextSize(item.c_str()).x);
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    return widest + style.FramePadding.x * 2.0f + style.ItemInnerSpacing.x + ImGui::GetFrameHeight();
}

bool MainWindow::Combo(const char* id, int& index, const std::vector<std::string>& items, float width) {
    bool changed = false;
    index = std::clamp(index, 0, int(items.size()) - 1);
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo(id, items[index].c_str())) {
        for (int i = 0; i < int(items.size()); i++) {
            bool selected = i == index;
            if (ImGui::Selectable(items[i].c_str(), selected)) {
                changed = i != index;
                index = i;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

// A color swatch that opens a color picker. The color is sent a moment after the last change.
bool MainWindow::ColorRow(const char* label, const char* id, float color[3]) {
    RowLabel(label);
    bool changed = false;
    ImGui::PushID(id);
    ImVec4 shown(color[0], color[1], color[2], 1.0f);
    ImGuiColorEditFlags swatchFlags = ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoAlpha;
    if (ImGui::ColorButton("##swatch", shown, swatchFlags, ImVec2(90.0f * scale_, ImGui::GetFrameHeight()))) {
        ImGui::OpenPopup("picker");
    }
    if (ImGui::BeginPopup("picker")) {
        ImGuiColorEditFlags pickerFlags = ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoSidePreview |
                                          ImGuiColorEditFlags_DisplayHex;
        ImGui::SetNextItemWidth(220.0f * scale_);
        if (ImGui::ColorPicker3("##picker", color, pickerFlags)) {
            changed = true;
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return changed;
}

// [ZeroLabs] 2026-12-20 11:04 PM - added: slider row with its value beside it
// The value is not on the slider: the handle covers it there.
bool MainWindow::PercentSlider(const char* label, const char* id, int& percent, int lowest, int highest, float width) {
    RowLabel(label);
    ImGui::SetNextItemWidth(width);
    bool moved = ImGui::SliderInt(id, &percent, lowest, highest, "", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%d%%", percent);
    return moved;
}

// [ZeroLabs] 2026-12-20 10:56 PM - added: taskbar widget and battery colors
// A dialog, not a section of the body: as a section it made the window 2154 px high at 225%, taller than a 4K screen.
void MainWindow::DrawWidgetDialog(float listWidth) {
    const char* title = "Taskbar battery widget";
    if (openWidgetDialog_) {
        ImGui::OpenPopup(title);
        openWidgetDialog_ = false;
    }
    ImVec2 center(mainWidth_ / 2.0f, ImGui::GetIO().DisplaySize.y / 2.0f);
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings;
    if (!ImGui::BeginPopupModal(title, nullptr, flags)) {
        return;
    }
    bool changed = false;
    // The dialog's labels are longer than the body's, so it has its own label column.
    float bodyLabelColumn = labelColumn_;
    float widestLabel = std::max(ImGui::CalcTextSize("Overall thickness").x, ImGui::CalcTextSize("Number thickness").x);
    labelColumn_ = ImGui::GetStyle().WindowPadding.x + widestLabel + 18.0f * scale_;

    SkipLabel();
    if (ImGui::Checkbox("Show the batteries as a taskbar widget", &ui_.taskbarWidget)) {
        bool on = ui_.taskbarWidget;
        store_->Change([on](Settings& settings) { settings.taskbarWidget = on; });
        changed = true;
    }
    if (ui_.taskbarWidget) {
        // The widget follows a slider during the drag; the settings file is written once, after it.
        bool moved = PercentSlider("Widget size", "##widgetSize", widgetSize_, kMinWidgetSize, kMaxWidgetSize,
                                   listWidth);
        moved |= PercentSlider("Overall thickness", "##widgetThickness", widgetThickness_, kMinWidgetThickness,
                               kMaxWidgetThickness, listWidth);
        moved |= PercentSlider("Number thickness", "##widgetNumber", widgetNumber_, kMinWidgetThickness,
                               kMaxWidgetThickness, listWidth);
        moved |= PercentSlider("Glyph thickness", "##widgetGlyph", widgetGlyph_, kMinWidgetThickness,
                               kMaxWidgetThickness, listWidth);
        moved |= PercentSlider("Bar thickness", "##widgetBar", widgetBar_, kMinWidgetThickness, kMaxWidgetThickness,
                               listWidth);
        if (moved) {
            widgetSizeAt_ = SDL_GetTicks() + kWidgetSizeDelay;
            changed = true;
        }
        SkipLabel();
        if (ImGui::Checkbox("Glyph in the same color as the number", &ui_.widgetGlyphColor)) {
            bool on = ui_.widgetGlyphColor;
            store_->Change([on](Settings& settings) { settings.widgetGlyphColor = on; });
            changed = true;
        }
    }
    SkipLabel();
    if (ImGui::Checkbox("Green while charging", &ui_.chargingGreen)) {
        bool on = ui_.chargingGreen;
        store_->Change([on](Settings& settings) { settings.chargingGreen = on; });
        changed = true;
    }

    if (changed && onLookChanged) {
        Settings look = ui_;
        look.widgetSize = widgetSize_;
        look.widgetThickness = widgetThickness_;
        look.widgetNumberThickness = widgetNumber_;
        look.widgetGlyphThickness = widgetGlyph_;
        look.widgetBarThickness = widgetBar_;
        onLookChanged(look);
    }

    ImGui::Dummy(ImVec2(0.0f, 8.0f * scale_));
    SkipLabel();
    if (ImGui::Button("Close")) {
        ImGui::CloseCurrentPopup();
    }
    labelColumn_ = bodyLabelColumn;
    ImGui::EndPopup();
}

// ---------------------------------------------------------------------------------------------------------------
// The main body.

ImVec2 MainWindow::DrawBody() {
    const ImGuiStyle& style = ImGui::GetStyle();
    DeviceView view = device_ ? device_->View() : fakeView;

    // The label column starts past the widest label.
    float widestLabel = 0.0f;
    for (const char* label : {"Keyboard", "Mouse", "Effect", "Color 1", "Color 2", "Speed", "Wave direction",
                              "Spectrum speed", "Brightness", "Sync", "DPI", "Polling rate", "Widget size"}) {
        widestLabel = std::max(widestLabel, ImGui::CalcTextSize(label).x);
    }
    labelColumn_ = style.WindowPadding.x + widestLabel + 18.0f * scale_;

    std::vector<std::string> effectNames;
    int effectIndex = 0;
    for (int i = 0; i < kEffectCount; i++) {
        effectNames.push_back(kEffects[i].name);
        if (ui_.effect == kEffects[i].key) {
            effectIndex = i;
        }
    }
    std::vector<std::string> cycleNames;
    for (int seconds : kSpectrumCycleChoices) {
        cycleNames.push_back("One cycle every " + std::to_string(seconds) + " seconds");
    }
    std::vector<std::string> resyncNames;
    for (int minutes : kResyncChoices) {
        if (minutes == 0) {
            resyncNames.push_back("Auto resync off");
        } else if (minutes == 1) {
            resyncNames.push_back("Every minute");
        } else {
            resyncNames.push_back("Every " + std::to_string(minutes) + " minutes");
        }
    }
    const std::vector<std::string> speedNames = {"1", "2", "3"};
    const std::vector<std::string> directionNames = {"Direction 1", "Direction 2"};
    const std::vector<std::string> pollNames = {"1000 Hz", "500 Hz"};

    // One width for the lists, so their right edges line up.
    float listWidth = 0.0f;
    using NameList = const std::vector<std::string>*;
    for (NameList items : {NameList(&effectNames), NameList(&cycleNames), NameList(&speedNames),
                           NameList(&directionNames), NameList(&pollNames)}) {
        listWidth = std::max(listWidth, ComboWidth(*items));
    }
    float numberBoxWidth = ImGui::CalcTextSize("000000").x + style.FramePadding.x * 2.0f +
                           (ImGui::GetFrameHeight() + style.ItemInnerSpacing.x) * 2.0f;

    // Battery
    // [ZeroLabs] 2026-12-23 4:02 PM - edited: the widget's glyphs beside each battery
    Section("Battery");
    DrawBatteryRow(view);

    // Lighting
    Section("Lighting");
    RowLabel("Effect");
    if (Combo("##effect", effectIndex, effectNames, listWidth)) {
        std::string key = kEffects[effectIndex].key;
        store_->Change([key](Settings& settings) { settings.effect = key; });
        ui_.effect = key;
        if (device_) {
            device_->RequestResync();
        }
    }

    // Only the options that the selected effect uses are shown.
    if (Uses(ui_.effect, {"static", "breath-single", "breath-dual", "reactive", "starlight"})) {
        if (ColorRow("Color 1", "color1", color1_)) {
            colorAt_ = SDL_GetTicks() + kColorDelay;
        }
    }
    if (Uses(ui_.effect, {"breath-dual"})) {
        if (ColorRow("Color 2", "color2", color2_)) {
            colorAt_ = SDL_GetTicks() + kColorDelay;
        }
    }
    if (Uses(ui_.effect, {"reactive", "starlight"})) {
        // The speed numbers are the raw device values. Which end is faster is not confirmed.
        RowLabel("Speed");
        int speedIndex = ui_.effectSpeed - 1;
        if (Combo("##speed", speedIndex, speedNames, listWidth)) {
            int speed = speedIndex + 1;
            store_->Change([speed](Settings& settings) { settings.effectSpeed = speed; });
            if (device_) {
                device_->RequestResync();
            }
        }
    }
    if (Uses(ui_.effect, {"wave"})) {
        // The direction numbers are the raw device values. Which one is left to right is not confirmed.
        RowLabel("Wave direction");
        int directionIndex = ui_.waveDirection - 1;
        if (Combo("##direction", directionIndex, directionNames, listWidth)) {
            int direction = directionIndex + 1;
            store_->Change([direction](Settings& settings) { settings.waveDirection = direction; });
            if (device_) {
                device_->RequestResync();
            }
        }
    }
    if (Uses(ui_.effect, {"spectrum", "wave"})) {
        RowLabel("Spectrum speed");
        int cycleIndex = IndexOf(kSpectrumCycleChoices, 4, ui_.spectrumCycleSeconds);
        if (Combo("##cycle", cycleIndex, cycleNames, listWidth)) {
            int seconds = kSpectrumCycleChoices[cycleIndex];
            store_->Change([seconds](Settings& settings) { settings.spectrumCycleSeconds = seconds; });
            if (device_) {
                device_->RequestResync();
            }
        }
    }

    RowLabel("Brightness");
    ImGui::SetNextItemWidth(numberBoxWidth);
    if (ImGui::InputInt("##brightness", &brightnessPercent_, 1, 10)) {
        brightnessPercent_ = std::clamp(brightnessPercent_, 0, 100);
        brightnessAt_ = SDL_GetTicks() + kBrightnessDelay;
    }
    ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("%");

    RowLabel("Sync");
    // Resync now sends the brightness as well as the effect.
    if (ImGui::Button("Resync now") && device_) {
        device_->RequestLighting();
    }
    ImGui::SameLine();
    float resyncWidth = std::max(ComboWidth(resyncNames), listWidth - ImGui::GetItemRectSize().x - style.ItemSpacing.x);
    int resyncIndex = IndexOf(kResyncChoices, 7, ui_.autoResyncMinutes);
    if (Combo("##resync", resyncIndex, resyncNames, resyncWidth)) {
        int minutes = kResyncChoices[resyncIndex];
        store_->Change([minutes](Settings& settings) { settings.autoResyncMinutes = minutes; });
        if (device_) {
            device_->RequestAutoResyncTimer();
        }
    }

    // Keyboard: disable the Xbox key (keyboard driver mode, Fn media keys by the app).
    // [ZeroLabs] 2026-12-23 3:40 PM - edited: Keyboard and Mouse sections merged into Devices
    Section("Devices");
    RowLabel("Keyboard");
    bool xboxDisabled = ui_.xboxKeyDisabled;
    if (ImGui::Checkbox("Disable the Xbox key (Fn media keys keep working)", &xboxDisabled)) {
        store_->Change([xboxDisabled](Settings& settings) { settings.xboxKeyDisabled = xboxDisabled; });
        ui_.xboxKeyDisabled = xboxDisabled;
        if (device_) {
            device_->RequestKeyboardMode();
        }
    }

    RowLabel("DPI");
    ImGui::SetNextItemWidth(numberBoxWidth);
    if (ImGui::InputInt("##dpi", &dpi_, 50, 100)) {
        dpi_ = std::clamp(dpi_, kMinDpi, kMaxDpi);
        dpiAt_ = SDL_GetTicks() + kDpiDelay;
    }
    RowLabel("Polling rate");
    int pollIndex = IndexOf(kPollRates, 2, ui_.mousePollRate);
    if (Combo("##poll", pollIndex, pollNames, listWidth)) {
        int rate = kPollRates[pollIndex];
        store_->Change([rate](Settings& settings) { settings.mousePollRate = rate; });
        if (device_) {
            device_->RequestPollRate();
        }
    }

    // Sleep timeout
    Section("Sleep timeout (minutes)");
    RowLabel("Keyboard");
    ImGui::SetNextItemWidth(numberBoxWidth);
    // [ZeroLabs] 2026-12-23 3:40 PM - edited: no Apply button; a check mark shows the save, Keep both awake beside the keyboard row
    if (ImGui::InputInt("##keyboardMinutes", &keyboardMinutes_, 1, 10)) {
        keyboardMinutes_ = std::clamp(keyboardMinutes_, 1, kMaxTimeoutMinutes);
        sleepAt_ = SDL_GetTicks() + kSleepDelay;
    }
    if (view.sleepResultId != seenSleepResultId_) {
        seenSleepResultId_ = view.sleepResultId;
        sleepMarkAt_ = SDL_GetTicks();
    }
    SleepMark(true, view.sleepResultId, view.keyboardSleepSaved);
    // [ZeroLabs] 2026-12-23 3:49 PM - edited: lined up with the Diagnostic log checkbox in General
    // Same x: the label column, the Start with Windows checkbox, then the same 40 px gap.
    const ImGuiStyle& checkStyle = ImGui::GetStyle();
    float startCheckWidth = ImGui::GetFrameHeight() + checkStyle.ItemInnerSpacing.x +
                            ImGui::CalcTextSize("Start with Windows").x;
    float alignedX = labelColumn_ + startCheckWidth + 40.0f * scale_;
    ImGui::SameLine(std::max(alignedX, ImGui::GetCursorPosX() + 12.0f * scale_));
    if (ImGui::Checkbox("Keep both awake while either is in use", &ui_.keepBothAwake)) {
        bool on = ui_.keepBothAwake;
        store_->Change([on](Settings& settings) { settings.keepBothAwake = on; });
    }
    RowLabel("Mouse");
    ImGui::SetNextItemWidth(numberBoxWidth);
    if (ImGui::InputInt("##mouseMinutes", &mouseMinutes_, 1, 10)) {
        mouseMinutes_ = std::clamp(mouseMinutes_, 1, kMaxTimeoutMinutes);
        sleepAt_ = SDL_GetTicks() + kSleepDelay;
    }
    SleepMark(false, view.sleepResultId, view.mouseSleepSaved);

    // General
    // [ZeroLabs] 2026-12-23 3:40 PM - edited: the widget settings button moved here from Battery
    Section("General");
    RowLabel("Taskbar");
    if (ImGui::Button("Widget settings")) {
        openWidgetDialog_ = true;
    }
    DrawWidgetDialog(listWidth);
    SkipLabel();
    if (ImGui::Checkbox("Start with Windows", &startWithWindows_)) {
        if (!store_->readOnly) {
            SetStartWithWindows(startWithWindows_);
        }
    }
    // [ZeroLabs] 2026-12-21 8:50 PM - added: diagnostic log switch and its note
    // On the same row as Start with Windows: a row of its own made the window too tall for a 4K screen with some
    // effects selected.
    ImGui::SameLine(0.0f, 40.0f * scale_);
    if (ImGui::Checkbox("Diagnostic log", &ui_.loggingEnabled)) {
        bool on = ui_.loggingEnabled;
        store_->Change([on](Settings& settings) { settings.loggingEnabled = on; });
    }
    // The right edge of the content so far: the credit line is placed by it, not by the window's current width,
    // so the window can also get narrower. Measured before the note, which is scaled to fit inside it: measured
    // after, the note widened the window instead (1283 px instead of 1074 at 225%).
    ImGuiWindow* body = ImGui::GetCurrentWindow();
    float contentRight = body->DC.CursorMaxPos.x - body->Pos.x + ImGui::GetScrollX();

    // One line in the body font, from the section's left edge (the small font scaled to fit was too small to
    // read). Scaled down only if it still does not fit; never wrapped or cut.
    ImGui::SetCursorPosX(style.WindowPadding.x);
    // [ZeroLabs] 2026-12-23 4:20 PM - edited: while the log is on, its path and where else to open it, on two lines
    std::vector<const char*> noteLines = {
        "The log holds only the app's own events, to help fix problems. It never records your keys."};
    if (ui_.loggingEnabled) {
        // The menu belongs to the widget while it shows, and to the tray icons when the widget is off.
        const char* menuLine = ui_.taskbarWidget ? "Also accessible from the taskbar widget context menu."
                                                 : "Also accessible from the tray icon context menu.";
        noteLines = {"Log written to: %APPDATA%\\TurretControl\\log.txt", menuLine};
    }
    ImGui::PushFont(bodyFont_);
    float noteLeft = ImGui::GetCursorPosX();
    for (const char* noteLine : noteLines) {
        ImGui::SetCursorPosX(noteLeft);
        float noteWidth = ImGui::CalcTextSize(noteLine).x;
        float room = contentRight - noteLeft;
        bool shrink = room > 0.0f && noteWidth > room;
        if (shrink) {
            ImGui::SetWindowFontScale(room / noteWidth);
        }
        ImGui::TextDisabled("%s", noteLine);
        if (shrink) {
            ImGui::SetWindowFontScale(1.0f);
        }
    }
    ImGui::PopFont();

    // [ZeroLabs] 2026-12-23 3:49 PM - edited: the credit line back at the bottom right, in the muted text color
    ImGui::Dummy(ImVec2(0, 2.0f * scale_));
    const char* credit = "by ZeroLabs";
    float creditWidth = ImGui::CalcTextSize(credit).x;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), contentRight - creditWidth));
    ImGui::TextDisabled("%s", credit);

    // [ZeroLabs] 2026-12-23 3:24 PM - edited: full content height, also while scrolled
    float contentBottom = body->DC.CursorMaxPos.y - body->Pos.y + ImGui::GetScrollY();
    contentRight_ = contentRight;

    // [ZeroLabs] 2026-11-26 - The mapping panel's handle: a full-height strip on the body's right edge, at the seam
    // where the panel opens. Closed: the arrow points right (open). Open: it points left (close). It replaced a
    // "Button mapping >" button near the bottom of the body, which was hard to find.
    float handleWidth = HandleWidth();
    float handleLeft = contentRight + style.WindowPadding.x;
    DrawPanelHandle(ImVec2(body->Pos.x + handleLeft, body->Pos.y), handleWidth, ImGui::GetIO().DisplaySize.y);

    return ImVec2(handleLeft + handleWidth, contentBottom + style.WindowPadding.y);
}

// [ZeroLabs] 2026-12-23 4:02 PM - added: the taskbar widget's device glyphs in the Battery section
// The same shapes and proportions as the widget (widget.cpp): a keyboard outline with two rows of keys and a space
// bar, and a mouse lying on its side with its wheel, both 62 x 34.7 units, drawn with ImGui so they stay sharp.
namespace {

void DrawGlyph(ImDrawList* list, ImVec2 at, float height, bool keyboard, ImU32 color) {
    const float kGlyphWidth = 62.0f;
    const float kGlyphHeight = 34.7f;
    float unit = height / kGlyphHeight;
    float width = kGlyphWidth * unit;
    float line = 3.1f * unit;
    float inset = line / 2.0f;
    ImVec2 outlineMin(at.x + inset, at.y + inset);
    ImVec2 outlineMax(at.x + width - inset, at.y + height - inset);
    if (keyboard) {
        list->AddRect(outlineMin, outlineMax, color, kGlyphWidth * 0.1f * unit - inset, 0, line);
        float key = kGlyphWidth * 0.09f * unit;
        for (int row = 0; row < 2; row++) {
            for (int column = 0; column < 5; column++) {
                float keyX = at.x + width * (0.15f + column * 0.153f);
                float keyY = at.y + height * (0.22f + row * 0.24f);
                list->AddRectFilled(ImVec2(keyX, keyY), ImVec2(keyX + key, keyY + key), color, key * 0.25f);
            }
        }
        float barY = at.y + height * 0.71f;
        list->AddRectFilled(ImVec2(at.x + width * 0.28f, barY), ImVec2(at.x + width * 0.72f, barY + key * 0.9f), color,
                            key * 0.3f);
    } else {
        list->AddRect(outlineMin, outlineMax, color, height * 0.48f - inset, 0, line);
        float wheelHeight = kGlyphWidth * 0.09f * unit;
        float wheelX = at.x + width * 0.17f;
        float wheelY = at.y + (height - wheelHeight) / 2.0f;
        list->AddRectFilled(ImVec2(wheelX, wheelY), ImVec2(wheelX + height * 0.38f, wheelY + wheelHeight), color,
                            wheelHeight / 2.0f);
    }
}

}  // namespace

// [ZeroLabs] 2026-12-23 4:14 PM - added: the widget's battery colors in the Battery section
// The same rules as the widget and the tray icons (tray.cpp IconColors, dark palette: the window is always dark):
// white, amber at 15% or less, red at 5% or less, green while charging if that setting is on, gray when the device
// does not answer. The glyph follows the number only with "Glyph in the same color as the number", or when gray.
ImVec4 BatteryNumberColor(const BatteryIcon& state, bool chargingGreen) {
    auto rgb = [](int r, int g, int b) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, 1.0f); };
    bool isCharging = state.status == BatteryIcon::kCharging;
    if (isCharging && chargingGreen) {
        return rgb(108, 203, 95);
    }
    if (state.status != BatteryIcon::kOk && !isCharging) {
        return rgb(150, 150, 150);
    }
    if (state.percent <= 5) {
        return rgb(255, 77, 79);
    }
    if (state.percent <= 15) {
        return rgb(255, 185, 0);
    }
    return kText;
}

void MainWindow::DrawBatteryRow(const DeviceView& view) {
    const ImGuiStyle& style = ImGui::GetStyle();
    ImDrawList* list = ImGui::GetWindowDrawList();
    float rowHeight = ImGui::GetFrameHeight();
    float glyphHeight = ImGui::GetTextLineHeight() * 0.8f;
    float glyphWidth = glyphHeight * 62.0f / 34.7f;
    float gap = 14.0f * scale_;

    // One row split into two equal halves; each glyph and its value centered in its half.
    float left = style.WindowPadding.x;
    float right = contentRight_ > left ? contentRight_ : ImGui::GetContentRegionAvail().x + left;
    float half = (right - left) / 2.0f;
    ImVec2 rowStart = ImGui::GetCursorScreenPos();
    float windowX = ImGui::GetWindowPos().x - ImGui::GetScrollX();
    const std::string* values[2] = {&view.keyboardText, &view.mouseText};
    const BatteryIcon* states[2] = {&view.keyboardIcon, &view.mouseIcon};
    for (int i = 0; i < 2; i++) {
        ImVec4 numberColor = BatteryNumberColor(*states[i], ui_.chargingGreen);
        bool answers = states[i]->status == BatteryIcon::kOk || states[i]->status == BatteryIcon::kCharging;
        ImVec4 glyphColor = ui_.widgetGlyphColor || !answers ? numberColor : kText;
        ImU32 color = ImGui::GetColorU32(glyphColor);
        float textWidth = ImGui::CalcTextSize(values[i]->c_str()).x;
        float itemWidth = glyphWidth + gap + textWidth;
        float x = windowX + left + half * i + (half - itemWidth) / 2.0f;
        DrawGlyph(list, ImVec2(x, rowStart.y + (rowHeight - glyphHeight) / 2.0f), glyphHeight, i == 0, color);
        ImGui::SetCursorScreenPos(ImVec2(x + glyphWidth + gap, rowStart.y));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(numberColor, "%s", values[i]->c_str());
        if (i == 0) {
            ImGui::SameLine();
        }
    }
}

// [ZeroLabs] 2026-12-23 3:40 PM - added: the mark beside a sleep timeout after it was sent
// A green check mark that fades out over 1.5 s when the device saved the value. A muted "asleep" for 3 s when it did
// not answer: the app sends the saved value at its next wake. The slot is always reserved, so nothing moves.
void MainWindow::SleepMark(bool keyboard, int resultId, bool saved) {
    ImGui::SameLine(0.0f, 12.0f * scale_);
    ImVec2 at = ImGui::GetCursorScreenPos();
    float slotWidth = ImGui::CalcTextSize("asleep").x;
    float height = ImGui::GetFrameHeight();
    ImGui::Dummy(ImVec2(slotWidth, height));
    if (resultId == 0 || sleepMarkAt_ == 0 || !sleepMarkFor_[keyboard ? 0 : 1]) {
        return;
    }
    Uint64 age = SDL_GetTicks() - sleepMarkAt_;
    ImDrawList* list = ImGui::GetWindowDrawList();
    if (saved && age < kMarkSavedMs) {
        float alpha = 1.0f - float(age) / float(kMarkSavedMs);
        ImVec4 color = kGreen;
        color.w = alpha;
        float size = height * 0.7f;
        ImGui::RenderCheckMark(list, ImVec2(at.x, at.y + (height - size) / 2.0f), ImGui::GetColorU32(color), size);
    }
    if (!saved && age < kMarkAsleepMs) {
        ImVec2 textSize = ImGui::CalcTextSize("asleep");
        list->AddText(ImVec2(at.x, at.y + (height - textSize.y) / 2.0f), ImGui::GetColorU32(kMutedText), "asleep");
    }
}

void MainWindow::DrawPanelHandle(ImVec2 at, float width, float height) {
    // ImGui clips content half a padding in from the window edges; the handle sits on the edge, so the clip
    // rectangle is the strip itself (also for the click test).
    ImGui::PushClipRect(at, ImVec2(at.x + width, at.y + height), false);
    ImGui::SetCursorScreenPos(at);
    bool clicked = ImGui::InvisibleButton("##panelHandle", ImVec2(width, height));
    bool hovered = ImGui::IsItemHovered();
    if (clicked) {
        panelOpen_ = !panelOpen_;
        if (!panelOpen_) {
            EndCapture();
        }
    }

    ImDrawList* list = ImGui::GetWindowDrawList();
    ImU32 fill = ImGui::GetColorU32(hovered ? kSurfaceHover : kSurface);
    list->AddRectFilled(at, ImVec2(at.x + width, at.y + height), fill);
    float thickness = std::max(1.0f, std::round(scale_));
    list->AddRectFilled(at, ImVec2(at.x + thickness, at.y + height), ImGui::GetColorU32(kBorder));

    // The label, turned to read from bottom to top, centered on the strip, with an arrow above and below it.
    ImU32 color = ImGui::GetColorU32(hovered ? kGreen : kText);
    const char* label = "BUTTON MAPPING";
    ImVec2 textSize = ImGui::CalcTextSize(label);
    float centerX = at.x + width / 2.0f;
    float centerY = at.y + height / 2.0f;

    // AddText skips letters outside the clip rectangle BEFORE they are turned, so the label is laid out under a clip
    // rectangle as wide as the text (it cut the label to "ON MA"); after the turn it lies inside the strip.
    int firstVertex = list->VtxBuffer.Size;
    list->PushClipRect(ImVec2(centerX - textSize.x, at.y), ImVec2(centerX + textSize.x, at.y + height), false);
    list->AddText(ImVec2(centerX - textSize.x / 2.0f, centerY - textSize.y / 2.0f), color, label);
    list->PopClipRect();
    // A quarter turn to the left around the center: (x, y) -> (y, -x) relative to the center.
    for (int i = firstVertex; i < list->VtxBuffer.Size; i++) {
        ImDrawVert& vertex = list->VtxBuffer[i];
        float dx = vertex.pos.x - centerX;
        float dy = vertex.pos.y - centerY;
        vertex.pos = ImVec2(centerX + dy, centerY - dx);
    }

    // Arrows: right while the panel is in, left while it is out.
    float arrow = 6.0f * scale_;
    float gapToText = textSize.x / 2.0f + 16.0f * scale_;
    bool pointRight = !panelOpen_;
    for (float y : {centerY - gapToText, centerY + gapToText}) {
        ImVec2 tip = pointRight ? ImVec2(centerX + arrow * 0.6f, y) : ImVec2(centerX - arrow * 0.6f, y);
        float backX = pointRight ? centerX - arrow * 0.6f : centerX + arrow * 0.6f;
        list->AddTriangleFilled(tip, ImVec2(backX, y - arrow), ImVec2(backX, y + arrow), color);
    }
    ImGui::PopClipRect();
}
