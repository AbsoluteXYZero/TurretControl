#include "widget.h"
#include "log.h"

#include <objbase.h>
#include <ole2.h>
#include <d2d1.h>
#include <dwrite_3.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
// GDI+ uses min and max, which NOMINMAX removes.
namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

#include "battery_look.h"

#include <chrono>
#include <cmath>
#include <memory>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT kUpdate = WM_APP + 1;
constexpr UINT kQuit = WM_APP + 2;
constexpr UINT_PTR kTickTimer = 1;
constexpr UINT kTickMs = 500;
constexpr auto kMeasureInterval = std::chrono::seconds(2);

TaskbarWidget* g_widget = nullptr;

// The layout, in design units. kUnitAt96Dpi turns a unit into pixels at 100% display scale and 100% widget size.
constexpr float kUnitAt96Dpi = 0.8f / 2.25f;
constexpr float kGlyphWidth = 62.0f;
constexpr float kGlyphHeight = 34.7f;
constexpr float kGlyphGap = 14.0f;
constexpr float kNumberSize = 46.0f;
constexpr float kRowHeight = 36.0f;
constexpr float kBarTop = 48.0f;
constexpr float kBarHeight = 14.0f;          // at 100% thickness
constexpr float kDeviceGap = 34.0f;
constexpr float kLineWidth = 3.1f;           // at 100% thickness
constexpr float kThickestLine = 5.6f;        // at 200%: a thicker outline touches the keys
// Clear space on each side, so the widget does not touch an app button or the tray.
constexpr int kSideMargin = 8;              // at 96 DPI
// With little room, the widget shrinks to this part of its 100% size before it gives up.
constexpr float kSmallestScale = 0.5f;

// [ZeroLabs] 2026-12-20 11:04 PM - added: number, glyph and bar thickness
float BarHeight(const WidgetOptions& options) {
    return kBarHeight * options.barPercent / 100.0f;
}

// The value at a thickness: from one point to the next, 50% -> 100% -> 200%.
float AtThickness(int thicknessPercent, float at50, float at100, float at200) {
    float percent = float(thicknessPercent);
    if (percent < 100.0f) {
        return at50 + (at100 - at50) * (percent - 50.0f) / 50.0f;
    }
    return at100 + (at200 - at100) * (percent - 100.0f) / 100.0f;
}

float LineWidth(const WidgetOptions& options) {
    return AtThickness(options.glyphPercent, kLineWidth * 0.5f, kLineWidth, kThickestLine);
}

// The font's own range: 300 is Light, 400 is Regular (the taskbar clock), 700 is Bold.
float FontWeight(const WidgetOptions& options) {
    return AtThickness(options.numberPercent, 300.0f, 400.0f, 700.0f);
}

float ContentHeight(const WidgetOptions& options) {
    return kBarTop + BarHeight(options);
}

WidgetOptions Limited(WidgetOptions options) {
    options.sizePercent = std::clamp(options.sizePercent, kMinWidgetSize, kMaxWidgetSize);
    for (int* percent : {&options.numberPercent, &options.glyphPercent, &options.barPercent}) {
        *percent = std::clamp(*percent, kMinWidgetThickness, kMaxWidgetThickness);
    }
    return options;
}

std::wstring StatusText(const BatteryIcon& state) {
    if (state.status == BatteryIcon::kAsleep) {
        return L"--";
    }
    if (state.status == BatteryIcon::kMissing) {
        return L"?";
    }
    return std::to_wstring(state.percent) + L"%";
}

bool HasPercent(const BatteryIcon& state) {
    return state.status == BatteryIcon::kOk || state.status == BatteryIcon::kCharging;
}

// Collects a DirectWrite glyph outline in a GDI+ path. It lives on the stack, so the reference count does nothing.
class PathSink : public IDWriteGeometrySink {
public:
    explicit PathSink(Gdiplus::GraphicsPath& path) : path_(path) {}

    IFACEMETHODIMP QueryInterface(REFIID id, void** object) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteGeometrySink)) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return 1; }
    IFACEMETHODIMP_(ULONG) Release() override { return 1; }

    IFACEMETHODIMP_(void) SetFillMode(D2D1_FILL_MODE) override {}
    IFACEMETHODIMP_(void) SetSegmentFlags(D2D1_PATH_SEGMENT) override {}
    IFACEMETHODIMP_(void) BeginFigure(D2D1_POINT_2F start, D2D1_FIGURE_BEGIN) override {
        path_.StartFigure();
        at_ = start;
    }
    IFACEMETHODIMP_(void) AddLines(const D2D1_POINT_2F* points, UINT32 count) override {
        for (UINT32 i = 0; i < count; i++) {
            path_.AddLine(at_.x, at_.y, points[i].x, points[i].y);
            at_ = points[i];
        }
    }
    IFACEMETHODIMP_(void) AddBeziers(const D2D1_BEZIER_SEGMENT* curves, UINT32 count) override {
        for (UINT32 i = 0; i < count; i++) {
            const D2D1_BEZIER_SEGMENT& curve = curves[i];
            path_.AddBezier(at_.x, at_.y, curve.point1.x, curve.point1.y, curve.point2.x, curve.point2.y,
                            curve.point3.x, curve.point3.y);
            at_ = curve.point3;
        }
    }
    IFACEMETHODIMP_(void) EndFigure(D2D1_FIGURE_END) override { path_.CloseFigure(); }
    IFACEMETHODIMP Close() override { return S_OK; }

private:
    Gdiplus::GraphicsPath& path_;
    D2D1_POINT_2F at_ = {};
};

// Segoe UI Variable at any weight. GDI+ gives only its Regular weight. Null on a PC without the font (Windows 10).
ComPtr<IDWriteFontFace5> VariableFace(float weight) {
    thread_local ComPtr<IDWriteFontResource> font;
    thread_local bool looked = false;
    thread_local ComPtr<IDWriteFontFace5> face;
    thread_local float faceWeight = 0.0f;
    if (!looked) {
        looked = true;
        wchar_t windowsFolder[MAX_PATH] = {};
        GetWindowsDirectoryW(windowsFolder, MAX_PATH);
        std::wstring fontPath = std::wstring(windowsFolder) + L"\\Fonts\\SegUIVar.ttf";
        ComPtr<IDWriteFactory6> factory;
        ComPtr<IDWriteFontFile> file;
        HRESULT result = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory6),
                                             reinterpret_cast<IUnknown**>(factory.GetAddressOf()));
        if (SUCCEEDED(result)) {
            result = factory->CreateFontFileReference(fontPath.c_str(), nullptr, &file);
        }
        if (SUCCEEDED(result)) {
            result = factory->CreateFontResource(file.Get(), 0, &font);
        }
        if (FAILED(result)) {
            WriteLog("Taskbar widget: no Segoe UI Variable font, the number has one weight.");
        }
    }
    if (font && (!face || weight != faceWeight)) {
        // Optical size 10.5 is the "Text" style, the taskbar clock's.
        const DWRITE_FONT_AXIS_VALUE axes[] = {
            {DWRITE_FONT_AXIS_TAG_WEIGHT, weight},
            {DWRITE_FONT_AXIS_TAG_OPTICAL_SIZE, 10.5f},
        };
        face.Reset();
        font->CreateFontFace(DWRITE_FONT_SIMULATIONS_NONE, axes, 2, &face);
        faceWeight = weight;
    }
    return face;
}

bool AddVariableText(Gdiplus::GraphicsPath& path, const std::wstring& text, float weight) {
    ComPtr<IDWriteFontFace5> face = VariableFace(weight);
    if (!face) {
        return false;
    }
    std::vector<UINT32> codes(text.begin(), text.end());
    UINT32 count = UINT32(codes.size());
    std::vector<UINT16> glyphs(count);
    if (FAILED(face->GetGlyphIndices(codes.data(), count, glyphs.data()))) {
        return false;
    }
    PathSink sink(path);
    HRESULT result = face->GetGlyphRunOutline(kNumberSize, glyphs.data(), nullptr, nullptr, count, FALSE, FALSE,
                                              &sink);
    return SUCCEEDED(result);
}

void AddText(Gdiplus::GraphicsPath& path, const std::wstring& text, float weight) {
    if (AddVariableText(path, text, weight)) {
        return;
    }
    path.Reset();
    path.SetFillMode(Gdiplus::FillModeWinding);
    auto family = Family(L"Segoe UI Variable Text");
    path.AddString(text.c_str(), -1, family.get(), Gdiplus::FontStyleRegular, kNumberSize, Gdiplus::PointF(0, 0),
                   Gdiplus::StringFormat::GenericTypographic());
}

Gdiplus::RectF TextBounds(const std::wstring& text, float weight) {
    Gdiplus::GraphicsPath path(Gdiplus::FillModeWinding);
    AddText(path, text, weight);
    Gdiplus::RectF bounds;
    path.GetBounds(&bounds);
    return bounds;
}

// Both devices have the same width: the glyph, the gap, and the widest number. The room is for two digits at least,
// so the width changes only at 100%.
float DeviceWidth(const BatteryIcon& keyboard, const BatteryIcon& mouse, const WidgetOptions& options) {
    float weight = FontWeight(options);
    float widest = TextBounds(L"88%", weight).Width;
    widest = std::max(widest, TextBounds(StatusText(keyboard), weight).Width);
    widest = std::max(widest, TextBounds(StatusText(mouse), weight).Width);
    return kGlyphWidth + kGlyphGap + widest;
}

// The last result is kept: the widget asks twice a second, and measuring text is most of its idle CPU time.
float ContentWidth(const BatteryIcon& keyboard, const BatteryIcon& mouse, const WidgetOptions& options) {
    thread_local std::wstring measuredFor;
    thread_local float measured = 0.0f;
    std::wstring texts = StatusText(keyboard) + L"|" + StatusText(mouse) + L"|" +
                         std::to_wstring(options.numberPercent);
    if (texts != measuredFor) {
        measured = DeviceWidth(keyboard, mouse, options) * 2.0f + kDeviceGap;
        measuredFor = texts;
    }
    return measured;
}

void RoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float width, float height, float radius) {
    float diameter = std::min(radius * 2.0f, std::min(width, height));
    path.AddArc(x, y, diameter, diameter, 180, 90);
    path.AddArc(x + width - diameter, y, diameter, diameter, 270, 90);
    path.AddArc(x + width - diameter, y + height - diameter, diameter, diameter, 0, 90);
    path.AddArc(x, y + height - diameter, diameter, diameter, 90, 90);
    path.CloseFigure();
}

void FillRounded(Gdiplus::Graphics& graphics, const Gdiplus::Color& color, float x, float y, float width,
                 float height, float radius) {
    Gdiplus::GraphicsPath path;
    RoundedRect(path, x, y, width, height, radius);
    Gdiplus::SolidBrush brush(color);
    graphics.FillPath(&brush, &path);
}

// The outline lies fully inside the rectangle, so the glyph's edge lines up with the bar's edge.
void OutlineGlyph(Gdiplus::Graphics& graphics, const Gdiplus::Color& color, float x, float y, float radius,
                  float lineWidth) {
    float inset = lineWidth / 2.0f;
    Gdiplus::GraphicsPath path;
    RoundedRect(path, x + inset, y + inset, kGlyphWidth - lineWidth, kGlyphHeight - lineWidth, radius - inset);
    Gdiplus::Pen pen(color, lineWidth);
    graphics.DrawPath(&pen, &path);
}

void DrawKeyboard(Gdiplus::Graphics& graphics, const Gdiplus::Color& color, float x, float y,
                  const WidgetOptions& options) {
    OutlineGlyph(graphics, color, x, y, kGlyphWidth * 0.1f, LineWidth(options));
    // The keys grow around their centers, and less than the lines, so the gaps between them stay open.
    const float normalKey = kGlyphWidth * 0.09f;
    float key = AtThickness(options.glyphPercent, normalKey * 0.72f, normalKey, normalKey * 1.14f);
    float shift = (normalKey - key) / 2.0f;
    for (int row = 0; row < 2; row++) {
        for (int column = 0; column < 5; column++) {
            float keyX = x + kGlyphWidth * (0.15f + column * 0.153f) + shift;
            float keyY = y + kGlyphHeight * (0.22f + row * 0.24f) + shift;
            FillRounded(graphics, color, keyX, keyY, key, key, key * 0.25f);
        }
    }
    FillRounded(graphics, color, x + kGlyphWidth * 0.28f, y + kGlyphHeight * 0.71f + shift, kGlyphWidth * 0.44f, key * 0.9f,
                key * 0.3f);
}

// The mouse lies on its side, with its front to the left: it then fills the same space as the keyboard.
void DrawMouse(Gdiplus::Graphics& graphics, const Gdiplus::Color& color, float x, float y,
               const WidgetOptions& options) {
    OutlineGlyph(graphics, color, x, y, kGlyphHeight * 0.48f, LineWidth(options));
    const float normalWheel = kGlyphWidth * 0.09f;
    float wheelHeight = AtThickness(options.glyphPercent, normalWheel * 0.6f, normalWheel, normalWheel * 1.6f);
    FillRounded(graphics, color, x + kGlyphWidth * 0.17f, y + (kGlyphHeight - wheelHeight) / 2.0f,
                kGlyphHeight * 0.38f, wheelHeight, wheelHeight / 2.0f);
}

void DrawDevice(Gdiplus::Graphics& graphics, bool isKeyboard, const BatteryIcon& state, float x, float width,
                const WidgetOptions& options) {
    Gdiplus::Color glyphColor;
    Gdiplus::Color numberColor;
    IconColors(state, glyphColor, numberColor);
    // A device that does not answer is gray as a whole.
    if (options.glyphFollowsNumber || !HasPercent(state)) {
        glyphColor = numberColor;
    }

    float glyphY = (kRowHeight - kGlyphHeight) / 2.0f;
    if (isKeyboard) {
        DrawKeyboard(graphics, glyphColor, x, glyphY, options);
    } else {
        DrawMouse(graphics, glyphColor, x, glyphY, options);
    }

    // A percentage ends at the bar's right end. The digits' height centers it, so "--" sits at mid height.
    std::wstring text = StatusText(state);
    float weight = FontWeight(options);
    Gdiplus::GraphicsPath path(Gdiplus::FillModeWinding);
    AddText(path, text, weight);
    Gdiplus::RectF bounds = TextBounds(text, weight);
    Gdiplus::RectF digits = TextBounds(L"0123456789", weight);
    float textLeft = x + width - bounds.Width;
    // [ZeroLabs] 2026-12-20 11:06 PM - added: "--" centered in the number's space
    if (!HasPercent(state)) {
        float spaceLeft = x + kGlyphWidth + kGlyphGap;
        float spaceWidth = x + width - spaceLeft;
        textLeft = spaceLeft + (spaceWidth - bounds.Width) / 2.0f;
    }
    Gdiplus::Matrix move;
    move.Translate(textLeft - bounds.X, kRowHeight / 2.0f - (digits.Y + digits.Height / 2.0f));
    path.Transform(&move);
    Gdiplus::SolidBrush brush(numberColor);
    graphics.FillPath(&brush, &path);

    // The bar: the track, then the charged part of the same shape.
    float barHeight = BarHeight(options);
    BYTE shade = LightTaskbar() ? 0 : 255;
    FillRounded(graphics, Gdiplus::Color(60, shade, shade, shade), x, kBarTop, width, barHeight, barHeight / 2.0f);
    if (HasPercent(state) && state.percent > 0) {
        float charged = width * std::min(state.percent, 100) / 100.0f;
        graphics.SetClip(Gdiplus::RectF(x, kBarTop - 1.0f, charged, barHeight + 2.0f));
        FillRounded(graphics, numberColor, x, kBarTop, width, barHeight, barHeight / 2.0f);
        graphics.ResetClip();
    }
}

struct PixelSize {
    int width = 0;
    int height = 0;
};

PixelSize SizeAt(float pixelsPerUnit, const BatteryIcon& keyboard, const BatteryIcon& mouse,
                 const WidgetOptions& options) {
    PixelSize size;
    size.width = int(std::ceil(ContentWidth(keyboard, mouse, options) * pixelsPerUnit));
    size.height = int(std::ceil(ContentHeight(options) * pixelsPerUnit));
    return size;
}

std::unique_ptr<Gdiplus::Bitmap> DrawWidget(float pixelsPerUnit, const BatteryIcon& keyboard,
                                            const BatteryIcon& mouse, const WidgetOptions& options) {
    PixelSize size = SizeAt(pixelsPerUnit, keyboard, mouse, options);
    auto bitmap = std::make_unique<Gdiplus::Bitmap>(size.width, size.height, PixelFormat32bppPARGB);
    Gdiplus::Graphics graphics(bitmap.get());
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    // Alpha 1, not 0: a click on a fully clear pixel of a layered window goes through to the taskbar.
    graphics.Clear(Gdiplus::Color(1, 0, 0, 0));
    graphics.ScaleTransform(pixelsPerUnit, pixelsPerUnit);

    float deviceWidth = DeviceWidth(keyboard, mouse, options);
    DrawDevice(graphics, true, keyboard, 0.0f, deviceWidth, options);
    DrawDevice(graphics, false, mouse, deviceWidth + kDeviceGap, deviceWidth, options);
    return bitmap;
}

bool PushPicture(HWND window, Gdiplus::Bitmap& bitmap) {
    int width = int(bitmap.GetWidth());
    int height = int(bitmap.GetHeight());
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof info.bmiHeader;
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;      // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void* pixels = nullptr;
    HBITMAP dib = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!dib) {
        return false;
    }
    Gdiplus::BitmapData target = {};
    target.Width = UINT(width);
    target.Height = UINT(height);
    target.Stride = width * 4;
    target.PixelFormat = PixelFormat32bppPARGB;
    target.Scan0 = pixels;
    Gdiplus::Rect all(0, 0, width, height);
    UINT lockMode = Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeUserInputBuf;
    bitmap.LockBits(&all, lockMode, PixelFormat32bppPARGB, &target);
    bitmap.UnlockBits(&target);

    HDC memory = CreateCompatibleDC(nullptr);
    HGDIOBJ previous = SelectObject(memory, dib);
    SIZE size = {width, height};
    POINT source = {0, 0};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    BOOL pushed = UpdateLayeredWindow(window, nullptr, nullptr, &size, memory, &source, 0, &blend, ULW_ALPHA);
    DWORD error = GetLastError();
    SelectObject(memory, previous);
    DeleteDC(memory);
    DeleteObject(dib);
    SetLastError(error);
    return pushed != FALSE;
}

HWND FindTray(HWND taskbar) {
    return FindWindowExW(taskbar, nullptr, L"TrayNotifyWnd", nullptr);
}

// The right edge of the last taskbar button (Start, Search, the apps), from UI Automation: the Windows 11 taskbar has
// no window per button, and its old MSTaskSwWClass window reports a wrong width. Returns -1 when it is not known.
int MeasureButtons(IUIAutomation* automation, IUIAutomationCondition* buttons, IUIAutomationCacheRequest* cache) {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    HWND tray = taskbar ? FindTray(taskbar) : nullptr;
    RECT trayRect = {};
    if (!tray || !GetWindowRect(tray, &trayRect)) {
        return -1;
    }
    ComPtr<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(taskbar, &root)) || !root) {
        return -1;
    }
    ComPtr<IUIAutomationElementArray> found;
    if (FAILED(root->FindAllBuildCache(TreeScope_Descendants, buttons, cache, &found)) || !found) {
        return -1;
    }
    int count = 0;
    found->get_Length(&count);
    int right = -1;
    for (int i = 0; i < count; i++) {
        ComPtr<IUIAutomationElement> element;
        RECT rect = {};
        if (FAILED(found->GetElement(i, &element)) || FAILED(element->get_CachedBoundingRectangle(&rect))) {
            continue;
        }
        // The tray's own buttons start at the tray's left edge, give or take a pixel.
        bool inTray = rect.left >= trayRect.left - 2;
        if (!inTray) {
            right = std::max(right, int(rect.right));
        }
    }
    return right;
}

}  // namespace

void TaskbarWidget::SavePicture(const BatteryIcon& keyboard, const BatteryIcon& mouse, const WidgetOptions& options,
                                const wchar_t* path) {
    float pixelsPerUnit = kUnitAt96Dpi * 2.25f * options.sizePercent / 100.0f;
    auto bitmap = DrawWidget(pixelsPerUnit, keyboard, mouse, options);
    CLSID png;
    if (EncoderClsid(L"image/png", &png)) {
        bitmap->Save(path, &png, nullptr);
    }
}

void TaskbarWidget::Start(const WidgetOptions& options) {
    g_widget = this;
    options_ = Limited(options);
    thread_ = std::thread([this] { Run(); });
    measureThread_ = std::thread([this] { MeasureLoop(); });
}

void TaskbarWidget::Stop() {
    {
        std::lock_guard<std::mutex> guard(lock_);
        stopping_ = true;
    }
    wake_.notify_all();
    if (HWND control = control_) {
        PostMessageW(control, kQuit, 0, 0);
    }
    if (measureThread_.joinable()) {
        measureThread_.join();
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    g_widget = nullptr;
}

void TaskbarWidget::RequestUpdate() {
    if (HWND control = control_) {
        PostMessageW(control, kUpdate, 0, 0);
    }
}

void TaskbarWidget::Configure(const WidgetOptions& options) {
    bool switched = false;
    {
        std::lock_guard<std::mutex> guard(lock_);
        switched = options.enabled != options_.enabled;
        options_ = Limited(options);
    }
    // Not on every step of a size drag: each wake is a new measurement of the taskbar.
    if (switched) {
        wake_.notify_all();
    }
    RequestUpdate();
}

void TaskbarWidget::SetStatus(const BatteryIcon& keyboard, const BatteryIcon& mouse) {
    {
        std::lock_guard<std::mutex> guard(lock_);
        keyboard_ = keyboard;
        mouse_ = mouse;
    }
    RequestUpdate();
}

// The widget has its own thread: a child of the taskbar shares its input queue with Explorer, so on the UI thread a
// hung Explorer would also hang the settings window.
void TaskbarWidget::Run() {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW controlClass = {};
    controlClass.lpfnWndProc = ControlProc;
    controlClass.hInstance = instance;
    controlClass.lpszClassName = L"TurretControlWidgetControl";
    RegisterClassW(&controlClass);

    WNDCLASSW widgetClass = {};
    widgetClass.lpfnWndProc = WidgetProc;
    widgetClass.hInstance = instance;
    widgetClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    widgetClass.lpszClassName = L"TurretControlWidget";
    RegisterClassW(&widgetClass);

    // The control window outlives the widget window, which dies with the taskbar when Explorer restarts.
    HWND control = CreateWindowExW(0, controlClass.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                   instance, nullptr);
    if (!control) {
        WriteLog("Taskbar widget: cannot create its control window.");
        ReportShown(false);
        return;
    }
    control_ = control;
    SetTimer(control, kTickTimer, kTickMs, nullptr);
    {
        // A Stop() from before control_ was set could not post kQuit.
        std::lock_guard<std::mutex> guard(lock_);
        if (stopping_) {
            PostMessageW(control, kQuit, 0, 0);
        }
    }
    Update();

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    RemoveWindow();
    control_ = nullptr;
    DestroyWindow(control);
}

// UI Automation runs on a thread with no windows, as Microsoft requires: on the widget's thread, its calls into
// Explorer could deadlock with the shared input queue.
void TaskbarWidget::MeasureLoop() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        ComPtr<IUIAutomation2> automation;
        ComPtr<IUIAutomationCondition> buttons;
        ComPtr<IUIAutomationCacheRequest> cache;
        HRESULT result = CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                                          IID_PPV_ARGS(&automation));
        if (SUCCEEDED(result)) {
            automation->put_ConnectionTimeout(2000);
            automation->put_TransactionTimeout(2000);
            VARIANT buttonType;
            VariantInit(&buttonType);
            buttonType.vt = VT_I4;
            buttonType.lVal = UIA_ButtonControlTypeId;
            automation->CreatePropertyCondition(UIA_ControlTypePropertyId, buttonType, &buttons);
            automation->CreateCacheRequest(&cache);
        }
        bool ready = buttons && cache;
        if (ready) {
            cache->AddProperty(UIA_BoundingRectanglePropertyId);
        } else {
            WriteLog("Taskbar widget: UI Automation is not available.");
        }

        std::unique_lock<std::mutex> guard(lock_);
        while (!stopping_ && ready) {
            if (!options_.enabled) {
                occupiedRight_ = -1;
                wake_.wait(guard);
                continue;
            }
            guard.unlock();
            int right = MeasureButtons(automation.Get(), buttons.Get(), cache.Get());
            guard.lock();
            bool changed = right != occupiedRight_;
            occupiedRight_ = right;
            if (changed) {
                RequestUpdate();
            }
            if (!stopping_) {
                wake_.wait_for(guard, kMeasureInterval);
            }
        }
    }
    CoUninitialize();
}

void TaskbarWidget::ReportShown(bool shown) {
    int value = shown ? 1 : 0;
    if (value == shown_) {
        return;
    }
    shown_ = value;
    if (onShown) {
        onShown(shown);
    }
}

void TaskbarWidget::RemoveWindow() {
    if (window_ && IsWindow(window_)) {
        DestroyWindow(window_);
    }
    window_ = nullptr;
    taskbar_ = nullptr;
    drawnKey_.clear();
}

bool TaskbarWidget::Dock(HWND taskbar) {
    RemoveWindow();
    DWORD exStyle = WS_EX_LAYERED | WS_EX_NOACTIVATE;
    window_ = CreateWindowExW(exStyle, L"TurretControlWidget", L"Turret Control batteries",
                              WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 1, 1, taskbar, nullptr, GetModuleHandleW(nullptr),
                              nullptr);
    if (!window_) {
        return false;
    }
    taskbar_ = taskbar;
    return true;
}

// Draws and places the widget. Returns false when there is no taskbar or no room.
bool TaskbarWidget::Place() {
    BatteryIcon keyboard;
    BatteryIcon mouse;
    WidgetOptions options;
    int occupiedRight = -1;
    {
        std::lock_guard<std::mutex> guard(lock_);
        keyboard = keyboard_;
        mouse = mouse_;
        options = options_;
        occupiedRight = occupiedRight_;
    }
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    HWND tray = taskbar ? FindTray(taskbar) : nullptr;
    RECT taskbarRect = {};
    RECT trayRect = {};
    if (!tray || !GetWindowRect(taskbar, &taskbarRect) || !GetWindowRect(tray, &trayRect) || occupiedRight < 0) {
        return false;
    }

    float dpiScale = GetDpiForWindow(taskbar) / 96.0f;
    int margin = int(std::lround(kSideMargin * dpiScale));
    int right = trayRect.left - margin;
    int room = right - (occupiedRight + margin);
    int taskbarHeight = taskbarRect.bottom - taskbarRect.top;

    float unit = kUnitAt96Dpi * dpiScale;
    float wanted = unit * options.sizePercent / 100.0f;
    float widthLimit = room / ContentWidth(keyboard, mouse, options);
    float heightLimit = taskbarHeight * 0.92f / ContentHeight(options);
    float pixelsPerUnit = std::min({wanted, widthLimit, heightLimit});
    if (pixelsPerUnit < std::min(wanted, unit * kSmallestScale)) {
        return false;
    }

    bool docked = window_ && IsWindow(window_) && taskbar_ == taskbar;
    if (!docked && !Dock(taskbar)) {
        return false;
    }

    std::wstring key;
    for (int part : {int(keyboard.status), keyboard.percent, int(mouse.status), mouse.percent, int(LightTaskbar()),
                     int(ChargingGreen()), int(options.glyphFollowsNumber), options.numberPercent, options.glyphPercent, options.barPercent,
                     int(std::lround(pixelsPerUnit * 10000))}) {
        key += std::to_wstring(part) + L"|";
    }
    PixelSize size = SizeAt(pixelsPerUnit, keyboard, mouse, options);
    if (key != drawnKey_) {
        auto bitmap = DrawWidget(pixelsPerUnit, keyboard, mouse, options);
        if (!PushPicture(window_, *bitmap)) {
            if (shown_ != 0) {
                WriteLog("Taskbar widget: cannot draw, error " + std::to_string(GetLastError()) + ".");
            }
            return false;
        }
        drawnKey_ = key;
    }

    int x = right - size.width - taskbarRect.left;
    int y = (taskbarHeight - size.height) / 2;
    RECT now = {};
    GetWindowRect(window_, &now);
    bool moved = now.left != x + taskbarRect.left || now.top != y + taskbarRect.top ||
                 now.right - now.left != size.width || now.bottom - now.top != size.height;
    // The taskbar's own content window can come to the top and cover the widget.
    bool covered = GetWindow(taskbar, GW_CHILD) != window_;
    if (moved || covered || !IsWindowVisible(window_)) {
        SetWindowPos(window_, HWND_TOP, x, y, size.width, size.height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    return true;
}

void TaskbarWidget::Update() {
    bool enabled = false;
    bool measured = false;
    {
        std::lock_guard<std::mutex> guard(lock_);
        enabled = options_.enabled;
        measured = occupiedRight_ >= 0;
    }
    if (!enabled) {
        RemoveWindow();
        ReportShown(false);
        return;
    }
    bool shown = Place();
    // [ZeroLabs] 2026-12-24 2:38 AM - added: log when the widget shows again after the tray icons stood in for it
    if (shown && shown_ == 0) {
        WriteLog("Taskbar widget: shown again.");
    }
    if (!shown) {
        RemoveWindow();
        if (shown_ == 1) {
            WriteLog(measured ? "Taskbar widget: no room, the tray icons are shown."
                              : "Taskbar widget: the taskbar does not answer, the tray icons are shown.");
        }
    }
    ReportShown(shown);
}

LRESULT CALLBACK TaskbarWidget::ControlProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == kQuit) {
        PostQuitMessage(0);
        return 0;
    }
    if (g_widget && (message == kUpdate || message == WM_TIMER)) {
        g_widget->Update();
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK TaskbarWidget::WidgetProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_MOUSEACTIVATE) {
        return MA_NOACTIVATE;
    }
    if (message == WM_LBUTTONUP) {
        if (g_widget && g_widget->onClick) {
            g_widget->onClick();
        }
        return 0;
    }
    if (message == WM_RBUTTONUP) {
        if (g_widget && g_widget->onMenu) {
            g_widget->onMenu();
        }
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
