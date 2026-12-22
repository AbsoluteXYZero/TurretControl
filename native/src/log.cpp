// [ZeroLabs] 2026-11-26 - The app log. Thread-safe: the device thread and the UI thread both write to it.
#include "log.h"

#include <windows.h>
#include <shlobj.h>

#include <atomic>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>

namespace fs = std::filesystem;

fs::path AppDataFolder() {
    PWSTR roaming = nullptr;
    fs::path folder;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
        folder = fs::path(roaming) / L"TurretControl";
    }
    CoTaskMemFree(roaming);
    std::error_code ignored;
    fs::create_directories(folder, ignored);
    return folder;
}

// [ZeroLabs] 2026-12-21 8:50 PM - added: the log is off unless the user turns it on
namespace {
std::atomic<bool> g_loggingEnabled{false};
}

void SetLoggingEnabled(bool enabled) {
    g_loggingEnabled = enabled;
}

void WriteLog(const std::string& message) {
    if (!g_loggingEnabled) {
        return;
    }
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);

    std::time_t now = std::time(nullptr);
    std::tm local = {};
    localtime_s(&local, &now);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &local);

    // A failed log write must never stop the app.
    std::ofstream file(AppDataFolder() / L"log.txt", std::ios::app);
    if (file) {
        file << stamp << "  " << message << "\n";
    }
}
