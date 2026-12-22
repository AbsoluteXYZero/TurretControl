// [ZeroLabs] 2026-11-26 - Program-driven Spectrum, the way Synapse does it: a background thread sends the same static
// color to both devices about 10 times per second and cycles through the hues, so the devices never drift. The mouse
// ignores the brightness command in a "locked" state (opening and closing Synapse unlocks it, a replug locks it), so
// its colors are scaled to the brightness instead. Port of the PowerShell version's SpectrumEngine.
#pragma once
#include <atomic>
#include <thread>

class TurretHid;

class SpectrumEngine {
public:
    explicit SpectrumEngine(TurretHid& hid) : hid_(hid) {}
    ~SpectrumEngine() { Stop(); }

    void Start();
    void Stop();
    bool IsRunning() const { return running_; }

    std::atomic<bool> keyboardEnabled{false};
    std::atomic<bool> mouseEnabled{false};
    std::atomic<double> mouseScale{1.0};     // mouse color strength, 0.0 to 1.0
    std::atomic<double> cycleSeconds{36.0};

private:
    void Run();

    TurretHid& hid_;
    std::thread thread_;
    std::atomic<bool> running_{false};
};
