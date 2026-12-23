// [ZeroLabs] 2026-11-26 - HID transport to the Turret receiver (VID 1532, PID 0904), control interface MI_00.
// Razer 90-byte feature reports. Port of the PowerShell version's TurretHid class; same timing and same rules.
#pragma once
#include <windows.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

class TurretHid {
public:
    static constexpr uint8_t kStatusBusy = 0x01;
    static constexpr uint8_t kStatusSuccess = 0x02;
    static constexpr uint8_t kStatusTransportError = 0xFE;
    static constexpr uint8_t kStatusNoMatch = 0xFF;

    ~TurretHid();

    // Opens the first receiver control interface that answers with a 91-byte feature report.
    bool Connect();
    void Close();
    bool IsOpen() const;
    std::wstring Path() const;

    // One request and its matching reply. Returns true with the 80 argument bytes in `reply`, or false;
    // LastStatus() then holds the reply status, kStatusTransportError, or kStatusNoMatch. Thread-safe.
    bool Exchange(bool keyboard, uint8_t commandClass, uint8_t commandId, uint8_t size,
                  const std::vector<uint8_t>& args, std::vector<uint8_t>* reply = nullptr);

    // The status of this thread's last Exchange.
    static uint8_t LastStatus();

private:
    bool Open(const std::wstring& path);
    // [ZeroLabs] 2026-12-23 2:29 PM - added: log each change in a device's reply status
    bool ExchangeOnce(bool keyboard, uint8_t commandClass, uint8_t commandId, uint8_t size,
                      const std::vector<uint8_t>& args, std::vector<uint8_t>* reply);
    void NoteStatus(bool keyboard, uint8_t commandClass, uint8_t commandId, uint8_t status);
    std::mutex noteLock_;
    uint8_t keyboardStatus_ = 0;                 // 0 = no reply seen yet
    uint8_t mouseStatus_ = 0;
    uint8_t NextTransactionId(bool keyboard);

    mutable std::mutex lock_;
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    std::wstring path_;
    // The first IDs sent are 0xF0 (keyboard) and 0x01 (mouse), as in OpenRazer PR #2925.
    uint8_t keyboardTx_ = 0xFF;
    uint8_t mouseTx_ = 0x1F;
};
