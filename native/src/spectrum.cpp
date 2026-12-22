// [ZeroLabs] 2026-11-26 - Spectrum engine. Same frame time (90 ms) and hue math as the PowerShell version.
#include "spectrum.h"
#include "hid.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

namespace {

constexpr int kFrameMilliseconds = 90;

void HueToRgb(double hue, uint8_t rgb[3]) {
    double position = hue / 60.0;
    int sector = static_cast<int>(std::floor(position)) % 6;
    double fraction = position - std::floor(position);
    uint8_t rising = static_cast<uint8_t>(std::lround(255 * fraction));
    uint8_t falling = static_cast<uint8_t>(255 - rising);
    switch (sector) {
        case 0: rgb[0] = 255;     rgb[1] = rising;  rgb[2] = 0;       break;
        case 1: rgb[0] = falling; rgb[1] = 255;     rgb[2] = 0;       break;
        case 2: rgb[0] = 0;       rgb[1] = 255;     rgb[2] = rising;  break;
        case 3: rgb[0] = 0;       rgb[1] = falling; rgb[2] = 255;     break;
        case 4: rgb[0] = rising;  rgb[1] = 0;       rgb[2] = 255;     break;
        default: rgb[0] = 255;    rgb[1] = 0;       rgb[2] = falling; break;
    }
}

// Static effect request: [NOSTORE, LED 0, static, 0, 0, one color, r, g, b].
std::vector<uint8_t> StaticArgs(uint8_t red, uint8_t green, uint8_t blue) {
    return {0x00, 0x00, 0x01, 0x00, 0x00, 0x01, red, green, blue};
}

}  // namespace

void SpectrumEngine::Start() {
    if (running_) {
        return;
    }
    running_ = true;
    thread_ = std::thread(&SpectrumEngine::Run, this);
}

void SpectrumEngine::Stop() {
    running_ = false;
    if (thread_.joinable()) {
        thread_.join();
    }
}

void SpectrumEngine::Run() {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start = Clock::now();

    while (running_) {
        Clock::time_point frameStart = Clock::now();
        double elapsed = std::chrono::duration<double>(frameStart - start).count();
        double hue = std::fmod(elapsed / cycleSeconds.load() * 360.0, 360.0);
        uint8_t rgb[3];
        HueToRgb(hue, rgb);

        if (keyboardEnabled) {
            hid_.Exchange(true, 0x0F, 0x02, 0x09, StaticArgs(rgb[0], rgb[1], rgb[2]));
        }
        if (mouseEnabled) {
            double scale = std::clamp(mouseScale.load(), 0.0, 1.0);
            uint8_t red = static_cast<uint8_t>(std::lround(rgb[0] * scale));
            uint8_t green = static_cast<uint8_t>(std::lround(rgb[1] * scale));
            uint8_t blue = static_cast<uint8_t>(std::lround(rgb[2] * scale));
            hid_.Exchange(false, 0x0F, 0x02, 0x09, StaticArgs(red, green, blue));
        }

        auto used = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - frameStart).count();
        int wait = static_cast<int>(std::max<long long>(10, kFrameMilliseconds - used));
        Sleep(wait);
    }
}
