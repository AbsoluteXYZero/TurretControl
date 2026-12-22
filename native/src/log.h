// [ZeroLabs] 2026-11-26 - The app log: %APPDATA%\TurretControl\log.txt, one time-stamped line per entry.
#pragma once
#include <filesystem>
#include <string>

std::filesystem::path AppDataFolder();
void WriteLog(const std::string& message);
