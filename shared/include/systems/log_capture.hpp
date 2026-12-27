#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/// @file
/// Collects everything the process prints, for the editor's Console panel and
/// for the log file.

/// How serious a captured line is, ordered by severity.
///
/// Debug is only ever set by a Log::Debug tag; plain printf lines are never
/// guessed to be Debug. Count must stay last — the Console panel sizes its
/// per-level arrays with it.
enum class LogLevel : uint8_t {
    Debug,   ///< Log::Debug.
    Info,    ///< Log::Info, and plain output without a telling word.
    Warning, ///< Log::Warning, or plain output that mentions "warn".
    Error,   ///< Log::Error, anything on stderr, or plain output that mentions an error.
    Count,   ///< Number of levels, not a level.
};

/// Local wall-clock time a line was captured. Stored broken down so the panel
/// can format it every frame without calling into the time library.
struct LogTime {
    uint8_t  hour        = 0; ///< 0-23.
    uint8_t  minute      = 0; ///< 0-59.
    uint8_t  second      = 0; ///< 0-59.
    uint16_t millisecond = 0; ///< 0-999.
};

/// One captured line.
struct LogLine {
    std::string text;                   ///< The line, without its level tag and line ending.
    LogLevel    level = LogLevel::Info; ///< From the tag, or guessed from the text.
    LogTime     time;                   ///< Local system time when the line was captured.
};

/// What LogCapture::Start does with the lines.
struct LogCaptureOptions {
    /// Every line also goes into this file, with its time and level. The file
    /// starts empty on every run; its folder is created. Empty: no file.
    std::filesystem::path file;

    /// Keep the lines for LogCapture::Drain. Off for a program that never calls it.
    bool keepLines = true;
};

/// Tees the process's stdout and stderr: everything still reaches the original
/// console (CLion's Run tab, a terminal), and every line is also collected so
/// the editor's Console panel can show it. With a log file, every line goes
/// there too: always in the editor, with --log-file in nox_game.exe.
///
/// How it works: at the CRT file-descriptor level, fd 1 and fd 2 are pointed at
/// pipes. A reader thread per pipe forwards the raw bytes to the original
/// console and splits them into lines. All engine DLLs share the dynamic CRT
/// (/MD), so printf from any module — including hot-reloaded game.dll and
/// third-party libraries — ends up here without code changes.
///
/// Lines written with Log::Debug / Info / Warning / Error (log.hpp) carry a
/// level tag; the tag sets the level and is stripped from the text. Plain
/// printf lines have no tag and fall back to keyword-based classification.
///
/// Not captured: OutputDebugString (e.g. the D3D12 debug layer, which appears in
/// CLion's Debug console) and output from modules built with the static CRT (/MT).
///
/// Threading: reader threads only append to a mutex-protected pending buffer.
/// The main thread takes lines out with Drain() — the same queue-and-drain
/// pattern used for cross-thread events elsewhere in the engine. The log file
/// is only written by the reader threads and has its own mutex, so Drain()
/// never waits for the disk.
///
/// Part of engine.systems.objects.
class LogCapture {
public:
    LogCapture() = default;
    ~LogCapture() { Stop(); }

    LogCapture(const LogCapture&)            = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    /// Starts capturing. Call as early as possible (before loading modules) so
    /// startup logs are included. A log file that can't be opened gives a
    /// warning; capturing goes on without it.
    /// @param options Where the lines go.
    /// @return False if no console is attached or the pipes can't be created;
    ///         output then simply isn't captured.
    bool Start(const LogCaptureOptions& options = {});

    /// Restores stdout/stderr, joins the reader threads and closes the log
    /// file. Anything printed afterwards goes straight to the console. Safe to
    /// call more than once.
    void Stop();

    /// @return Whether output is being captured.
    [[nodiscard]] bool IsRunning() const { return m_running; }

    /// Appends every line captured since the last call. Main thread only.
    /// @param out Gets the lines; what it already holds stays.
    void Drain(std::vector<LogLine>& out);

    /// @return The file named after the program in logs/ next to its exe, such as
    ///         bin/logs/editor.log. Empty if the exe's path is unknown.
    static std::filesystem::path DefaultFile();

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
    bool OpenFile();
    void CloseFile();
    void WriteToFile(const LogLine& line);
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

    std::mutex        m_fileMutex;      // both reader threads write to the file
    FILE*             m_file = nullptr; // null without a log file
    LogCaptureOptions m_options;        // only changes while no reader thread runs

    bool m_running = false;
};