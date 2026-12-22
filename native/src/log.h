// [ZeroLabs] 2026-11-26 - The app log: %APPDATA%\TurretControl\log.txt, one time-stamped line per entry.
#pragma once
#include <filesystem>
#include <string>

std::filesystem::path AppDataFolder();
void WriteLog(const std::string& message);
// [ZeroLabs] 2026-12-21 8:50 PM - added: the log is off unless the user turns it on
// Off: WriteLog writes nothing. The settings store sets this from the "Logging" setting.
void SetLoggingEnabled(bool enabled);
