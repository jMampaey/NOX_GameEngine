#pragma once

#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ── LogCapture ─────────────────────────────────────────────────────────────
// Tees the process's stdout and stderr: everything still reaches the original
// console (CLion's Run tab, a terminal), and every line is also collected so
// the editor's Console panel can show it.
//
// How it works: at the CRT file-descriptor level, fd 1 and fd 2 are pointed at
// pipes. A reader thread per pipe forwards the raw bytes to the original
// console and splits them into lines for the panel. All engine DLLs share the
// dynamic CRT (/MD), so printf from any module — including hot-reloaded
// game.dll and third-party libraries — ends up here without code changes.
//
// Lines written with Log::Debug / Info / Warning / Error (log.hpp) carry a
// level tag; the tag sets the level and is stripped from the panel text. Plain
// printf lines have no tag and fall back to keyword-based classification.
//
// Not captured: OutputDebugString (e.g. the D3D12 debug layer, which appears in
// CLion's Debug console) and output from modules built with the static CRT (/MT).
//
// Threading: reader threads only append to a mutex-protected pending buffer.
// The main thread takes lines out with Drain() — the same queue-and-drain
// pattern used for cross-thread events elsewhere in the engine.

// Ordered by severity. Debug is only ever set by a Log::Debug tag; plain
// printf lines are never guessed to be Debug. Count must stay last — the
// Console panel sizes its per-level arrays with it.
enum class LogLevel : uint8_t {
    Debug,
    Info,
    Warning,
    Error,
    Count,
};

// Local wall-clock time a line was captured. Stored broken down so the panel
// can format it every frame without calling into the time library.
struct LogTime {
    uint8_t  hour        = 0; // 0-23
    uint8_t  minute      = 0; // 0-59
    uint8_t  second      = 0; // 0-59
    uint16_t millisecond = 0; // 0-999
};

struct LogLine {
    std::string text;
    LogLevel    level = LogLevel::Info;
    LogTime     time;  // local system time when the line was captured
};

class LogCapture {
public:
    LogCapture() = default;
    ~LogCapture() { Stop(); }

    LogCapture(const LogCapture&)            = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    // Start capturing. Call as early as possible (before loading modules) so
    // startup logs are included. Returns false if no console is attached or
    // the pipes can't be created; output then simply isn't captured.
    bool Start();

    // Restore stdout/stderr and join the reader threads. Anything printed
    // afterwards goes straight to the console. Safe to call more than once.
    void Stop();

    [[nodiscard]] bool IsRunning() const { return m_running; }

    // Append every line captured since the last call to out. Main thread only.
    void Drain(std::vector<LogLine>& out);

private:
    struct Stream {
        FILE*       file       = nullptr; // stdout or stderr
        int         fd         = -1;      // CRT fd being captured (1 or 2)
        int         originalFd = -1;      // duplicate of the original target; output is forwarded here
        int         readFd     = -1;      // read end of the pipe
        bool        isStderr   = false;
        std::thread reader;
        std::string partial;              // incomplete line, reader thread only
    };

    bool StartStream(Stream& stream, FILE* file, bool isStderr);
    static void StopStream(Stream& stream);
    void ReaderLoop(Stream& stream);
    void PushLine(std::string&& text, bool fromStderr);

    // If text starts with a Log:: level tag, strip it, set level and return
    // true. Otherwise leave text untouched and return false.
    static bool     TakeTag(std::string& text, LogLevel& level);
    static LogLevel Classify(const std::string& text, bool fromStderr);
    static LogTime  Now();

    // Lines waiting for Drain(). Oldest are dropped past the cap so nothing grows
    // unbounded if the panel isn't draining (e.g. before the UI exists).
    static constexpr size_t kMaxPending = 20000;

    Stream m_out;
    Stream m_err;

    std::mutex           m_mutex;
    std::vector<LogLine> m_pending;

    bool m_running = false;
};