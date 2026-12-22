// The colors and the font that the tray icons and the taskbar widget share. Include it after <gdiplus.h>.
#pragma once
#include "device.h"

#include <memory>

bool LightTaskbar();
// White, then the warning and danger colors as the level drops. Green while charging only when SetChargingGreen is on.
void IconColors(const BatteryIcon& state, Gdiplus::Color& label, Gdiplus::Color& number);
bool ChargingGreen();
std::unique_ptr<Gdiplus::FontFamily> Family(const wchar_t* name);
bool EncoderClsid(const wchar_t* mimeType, CLSID* clsid);
