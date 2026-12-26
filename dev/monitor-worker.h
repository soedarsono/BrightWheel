// SPDX-License-Identifier: Apache-2.0
#pragma once

// Serialize DDC/CI operations on one short-lived thread. The UI supplies a
// snapshot of the driver functions, handle and requested absolute level.
// Only the latest request and result are retained. No driver call holds lock.
class MonitorWorker {
  public:
    enum Task { Scan, Read, Write };
    struct Job {
        Task task;
        HANDLE handle;
        decltype(&GetMonitorBrightness) read;
        decltype(&SetMonitorBrightness) write;
        DWORD minimum, value, maximum;
        bool valid;
    };
    static constexpr UINT completion = WM_APP + 43;

    bool submit(HWND destination, const Job& next) {
        AcquireSRWLockExclusive(&lock);
        if (!running) {
            HANDLE thread = CreateThread(nullptr, 0, run, this, 0, nullptr);
            if (!thread) {
                ReleaseSRWLockExclusive(&lock);
                return false;
            }
            CloseHandle(thread);
            running = true;
        }
        window = destination;
        request = next;
        queued = true;
        ready = false;
        ReleaseSRWLockExclusive(&lock);
        return true;
    }

    bool take(Job& result) {
        AcquireSRWLockExclusive(&lock);
        bool available = ready;
        if (available) {
            result = output;
            ready = false;
        }
        ReleaseSRWLockExclusive(&lock);
        return available;
    }

    // Selection changes leave the old handle in its inventory. A queued scan
    // retires the entire inventory after any already-running driver call.
    void cancel() {
        AcquireSRWLockExclusive(&lock);
        window = nullptr;
        queued = ready = false;
        ReleaseSRWLockExclusive(&lock);
    }

    // Disconnect the UI before destroying its HWND. If an operation is already
    // in flight, that thread owns final cleanup and never posts to the old HWND.
    void shutdown(void (*cleanup)()) {
        AcquireSRWLockExclusive(&lock);
        window = nullptr;
        queued = ready = false;
        bool deferred = running;
        if (deferred)
            onStop = cleanup;
        ReleaseSRWLockExclusive(&lock);
        if (!deferred)
            cleanup();
    }
    // Called only after UI teardown. The final process exit belongs to the
    // last thread out of the driver, even if system helper threads are alive.
    bool deferExit(DWORD code) {
        AcquireSRWLockExclusive(&lock);
        exitCode = code;
        exitOnStop = running;
        bool deferred = running;
        ReleaseSRWLockExclusive(&lock);
        return deferred;
    }
    bool busy() {
        AcquireSRWLockShared(&lock);
        const bool wasRunning = running;
        ReleaseSRWLockShared(&lock);
        return wasRunning;
    }

  private:
    SRWLOCK lock = SRWLOCK_INIT;
    HWND window = nullptr;
    DWORD exitCode = 0;
    bool exitOnStop = false;
    bool running = false, queued = false, ready = false;
    Job request = {}, output = {};
    void (*onStop)() = nullptr;
    static void perform(Job& job);
    static DWORD WINAPI run(void* context) {
        auto& self = *static_cast<MonitorWorker*>(context);
        AcquireSRWLockExclusive(&self.lock);
        while (self.queued) {
            Job current = self.request;
            self.queued = false;
            ReleaseSRWLockExclusive(&self.lock);
            perform(current);
            AcquireSRWLockExclusive(&self.lock);
            if (!self.queued && self.window) {
                self.output = current;
                self.ready = true;
                if (!PostMessageW(self.window, completion, 0, 0)) {
                    // A saturated posted-message queue must not strand a pending scan.
                    SendNotifyMessageW(self.window, completion, 0, 0);
                }
            }
        }
        if (self.onStop) {
            ReleaseSRWLockExclusive(&self.lock);
            self.onStop();
            AcquireSRWLockExclusive(&self.lock);
        }
        self.running = false;
        bool close = self.exitOnStop;
        ReleaseSRWLockExclusive(&self.lock);
        if (close)
            ExitProcess(self.exitCode);
        return 0;
    }
};
