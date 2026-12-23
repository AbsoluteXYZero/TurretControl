// [ZeroLabs] 2026-11-26 - HID transport, ported from the PowerShell version (tested there since 2026-10-13).
#include "hid.h"
#include "log.h"

#include <cstdio>

#include <hidsdi.h>
#include <hidpi.h>

#include <algorithm>
#include <cwctype>

namespace {

constexpr int kReportLength = 91;   // report ID byte + 90-byte Razer packet
thread_local uint8_t g_lastStatus = TurretHid::kStatusTransportError;

std::wstring ToUpper(std::wstring text) {
    for (wchar_t& c : text) {
        c = static_cast<wchar_t>(std::towupper(c));
    }
    return text;
}

// Every known MI_00 path of the receiver, from the HID interface registry. "MI_00#" excludes the Col
// sub-collections, which have no 91-byte feature report.
std::vector<std::wstring> FindReceiverPaths() {
    std::vector<std::wstring> paths;
    const wchar_t* keyPath =
        L"SYSTEM\\CurrentControlSet\\Control\\DeviceClasses\\{4d1e55b2-f16f-11cf-88cb-001111000030}";
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keyPath, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return paths;
    }
    wchar_t name[512];
    for (DWORD index = 0;; index++) {
        DWORD length = static_cast<DWORD>(std::size(name));
        if (RegEnumKeyExW(key, index, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        std::wstring keyName(name, length);
        if (ToUpper(keyName).find(L"VID_1532&PID_0904&MI_00#") == std::wstring::npos) {
            continue;
        }
        // The key name is the device path with "\\?\" written as "##?#".
        if (keyName.rfind(L"##?#", 0) == 0) {
            keyName = L"\\\\?\\" + keyName.substr(4);
        }
        paths.push_back(keyName);
    }
    RegCloseKey(key);
    return paths;
}

int FeatureLength(HANDLE handle) {
    PHIDP_PREPARSED_DATA data = nullptr;
    if (!HidD_GetPreparsedData(handle, &data)) {
        return 0;
    }
    HIDP_CAPS caps = {};
    HidP_GetCaps(data, &caps);
    HidD_FreePreparsedData(data);
    return caps.FeatureReportByteLength;
}

}  // namespace

TurretHid::~TurretHid() {
    Close();
}

uint8_t TurretHid::LastStatus() {
    return g_lastStatus;
}

bool TurretHid::IsOpen() const {
    std::lock_guard<std::mutex> guard(lock_);
    return handle_ != INVALID_HANDLE_VALUE;
}

std::wstring TurretHid::Path() const {
    std::lock_guard<std::mutex> guard(lock_);
    return path_;
}

bool TurretHid::Connect() {
    for (const std::wstring& path : FindReceiverPaths()) {
        if (Open(path)) {
            std::string narrow(path.begin(), path.end());
            WriteLog("Connected: " + narrow);
            return true;
        }
    }
    return false;
}

bool TurretHid::Open(const std::wstring& path) {
    Close();
    // Access 0 (query only): Windows denies read/write access on a system mouse collection, but feature reports
    // still work with this handle.
    HANDLE candidate = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                                   nullptr);
    if (candidate == INVALID_HANDLE_VALUE) {
        return false;
    }
    if (FeatureLength(candidate) != kReportLength) {
        CloseHandle(candidate);
        return false;
    }
    std::lock_guard<std::mutex> guard(lock_);
    handle_ = candidate;
    path_ = path;
    return true;
}

void TurretHid::Close() {
    std::lock_guard<std::mutex> guard(lock_);
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
}

uint8_t TurretHid::NextTransactionId(bool keyboard) {
    if (keyboard) {
        keyboardTx_ = static_cast<uint8_t>(0xF0 | ((keyboardTx_ + 1) & 0x0F));
        return keyboardTx_;
    }
    if (mouseTx_ >= 0x01 && mouseTx_ < 0x1F) {
        mouseTx_++;
    } else {
        mouseTx_ = 0x01;
    }
    return mouseTx_;
}

// [ZeroLabs] 2026-12-23 2:29 PM - added: log each change in a device's reply status
// A keyboard that typed normally but timed out on every command (all 16 keyboard IDs, 2026-12-23) left no trace: the
// log recorded only failed sends. Each change of a device's reply status is now logged, with the command that showed
// it, so the log shows when a device stopped answering and what the app sent just before.
bool TurretHid::Exchange(bool keyboard, uint8_t commandClass, uint8_t commandId, uint8_t size,
                         const std::vector<uint8_t>& args, std::vector<uint8_t>* reply) {
    bool ok = ExchangeOnce(keyboard, commandClass, commandId, size, args, reply);
    NoteStatus(keyboard, commandClass, commandId, g_lastStatus);
    return ok;
}

namespace {
const char* StatusName(uint8_t status) {
    switch (status) {
        case 0x01: return "busy";
        case 0x02: return "ok";
        case 0x03: return "failed";
        case 0x04: return "timeout";
        case 0x05: return "not supported";
        case 0xFE: return "receiver error";
        case 0xFF: return "reply to another request";
        default: return "unknown";
    }
}
}  // namespace

void TurretHid::NoteStatus(bool keyboard, uint8_t commandClass, uint8_t commandId, uint8_t status) {
    // Busy and mismatched replies are moments of traffic, not a device state.
    if (status == kStatusBusy || status == kStatusNoMatch) {
        return;
    }
    std::lock_guard<std::mutex> guard(noteLock_);
    uint8_t& last = keyboard ? keyboardStatus_ : mouseStatus_;
    if (status == last) {
        return;
    }
    char line[160];
    std::snprintf(line, sizeof line, "%s replies: %s -> %s (0x%02X), command %02X:%02X.", keyboard ? "Keyboard" : "Mouse",
                  last == 0 ? "first" : StatusName(last), StatusName(status), status, commandClass, commandId);
    WriteLog(line);
    last = status;
}

bool TurretHid::ExchangeOnce(bool keyboard, uint8_t commandClass, uint8_t commandId, uint8_t size,
                             const std::vector<uint8_t>& args, std::vector<uint8_t>* reply) {
    std::lock_guard<std::mutex> guard(lock_);
    g_lastStatus = kStatusTransportError;
    if (handle_ == INVALID_HANDLE_VALUE) {
        return false;
    }

    uint8_t transactionId = NextTransactionId(keyboard);
    uint8_t request[kReportLength] = {};
    request[2] = transactionId;
    request[6] = size;
    request[7] = commandClass;
    request[8] = commandId;
    std::copy_n(args.begin(), std::min<size_t>(args.size(), 80), request + 9);

    // Checksum: XOR of packet bytes 2..87, which are buffer bytes 3..88.
    uint8_t checksum = 0;
    for (int i = 3; i <= 88; i++) {
        checksum ^= request[i];
    }
    request[89] = checksum;

    for (int attempt = 0; attempt < 2; attempt++) {
        if (!HidD_SetFeature(handle_, request, kReportLength)) {
            g_lastStatus = kStatusTransportError;
            return false;
        }
        // The receiver relays each request to its device before it replies.
        Sleep(30);

        uint8_t answer[kReportLength] = {};
        for (int read = 0; read < 10; read++) {
            if (read > 0) {
                Sleep(10);
            }
            if (!HidD_GetFeature(handle_, answer, kReportLength)) {
                g_lastStatus = kStatusTransportError;
                return false;
            }
            if (answer[1] != kStatusBusy) {
                break;
            }
        }
        if (answer[1] == kStatusBusy) {
            g_lastStatus = kStatusBusy;
            continue;
        }

        bool sameTransaction = answer[2] == transactionId;
        bool sameCommand = answer[7] == commandClass && answer[8] == commandId;
        if (!sameTransaction || !sameCommand) {
            g_lastStatus = kStatusNoMatch;
            continue;
        }

        g_lastStatus = answer[1];
        if (answer[1] != kStatusSuccess) {
            return false;
        }
        if (reply) {
            reply->assign(answer + 9, answer + 9 + 80);
        }
        return true;
    }
    return false;
}
