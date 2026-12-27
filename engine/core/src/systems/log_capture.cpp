#include "log_capture.hpp"

#include "log.hpp"

#include <io.h>
#include <fcntl.h>
#include <share.h>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <iterator>
#include <system_error>

// ── Start / Stop ───────────────────────────────────────────────────────────

bool LogCapture::Start(const LogCaptureOptions& options) {
    if (m_running) return true;
    m_options = options;

    // Before the streams: from then on the reader threads use the file
    const bool fileReady = m_options.file.empty() || OpenFile();

    if (!StartStream(m_out, stdout, false)) {
        CloseFile();
        return false;
    }
    if (!StartStream(m_err, stderr, true)) {
        StopStream(m_out);
        CloseFile();
        return false;
    }

    m_running = true;
    if (!fileReady) Log::Warning("The log file can't be opened: another copy is running, or its folder is read-only");
    return true;
}

void LogCapture::Stop() {
    if (!m_running) return;
    m_running = false;

    StopStream(m_err);
    StopStream(m_out);
    CloseFile(); // after the reader threads ended
}

bool LogCapture::StartStream(Stream& stream, FILE* file, const bool isStderr) {
    fflush(file);

    stream.file     = file;
    stream.isStderr = isStderr;
    stream.fd       = _fileno(file);
    if (stream.fd < 0) return false; // no console attached (_fileno returns -2)

    // Keep a handle to wherever the output currently goes, so it can be
    // forwarded there and restored on Stop(). Binary mode so the "\r\n" the
    // CRT already produced isn't translated a second time.
    stream.originalFd = _dup(stream.fd);
    if (stream.originalFd < 0) return false;
    // Binary mode so the "\r\n" the CRT already produced isn't translated a
    // second time. Not fatal if it fails: forwarded output may get doubled CRs.
    if (_setmode(stream.originalFd, _O_BINARY) == -1) {
        fprintf(stderr, "[LogCapture] _setmode failed on fd %d; console output may show doubled line breaks\n",
                stream.originalFd);
    }

    int fds[2] = {-1, -1};
    if (_pipe(fds, 64 * 1024, _O_BINARY | _O_NOINHERIT) != 0) {
        _close(stream.originalFd);
        stream.originalFd = -1;
        return false;
    }

    // Point fd 1/2 at the pipe's write end. After this the pipe's own write
    // descriptor is redundant — closing it leaves fd 1/2 as the only writer,
    // so restoring fd 1/2 in Stop() is what makes the reader see end-of-file.
    if (_dup2(fds[1], stream.fd) != 0) {
        _close(fds[0]);
        _close(fds[1]);
        _close(stream.originalFd);
        stream.originalFd = -1;
        return false;
    }
    _close(fds[1]);
    stream.readFd = fds[0];

    // A pipe isn't a console, so the CRT would switch to full buffering and
    // hold output back. Unbuffered keeps both the console and the panel live.
    setvbuf(file, nullptr, _IONBF, 0);

    stream.reader = std::thread(&LogCapture::ReaderLoop, this, std::ref(stream));
    return true;
}

void LogCapture::StopStream(Stream& stream) {
    if (stream.file) fflush(stream.file);

    // Restore the original target. This closes the pipe's last write end, so
    // the reader's _read returns 0 and the thread exits.
    if (stream.originalFd >= 0 && stream.fd >= 0) {
        if (_dup2(stream.originalFd, stream.fd) != 0) {
            // Restore failed: fd still points at the pipe. Close it so the
            // reader sees end-of-file instead of join() blocking forever.
            _close(stream.fd);
            stream.fd = -1;
        }
    }

    if (stream.reader.joinable()) stream.reader.join();

    if (stream.readFd >= 0)     _close(stream.readFd);
    if (stream.originalFd >= 0) _close(stream.originalFd);
    stream.readFd     = -1;
    stream.originalFd = -1;
    stream.partial.clear();
}

// ── Log file ───────────────────────────────────────────────────────────────

std::filesystem::path LogCapture::DefaultFile() {
    wchar_t     path[MAX_PATH] = {};
    const DWORD length         = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    const std::filesystem::path exe = path;
    return exe.parent_path() / "logs" / exe.filename().replace_extension(".log");
}

bool LogCapture::OpenFile() {
    std::error_code error; // a folder that can't be created shows up as a file that can't be opened
    std::filesystem::create_directories(m_options.file.parent_path(), error);
    // Others may read the file while it's written, but a second copy of the
    // program can't open it and spoil this one's log
    m_file = _wfsopen(m_options.file.c_str(), L"wb", _SH_DENYWR);
    return m_file != nullptr;
}

void LogCapture::CloseFile() {
    if (m_file) fclose(m_file);
    m_file = nullptr;
}

void LogCapture::WriteToFile(const LogLine& line) {
    if (!m_file) return;
    static constexpr const char* kTags[] = {"[DEBUG]", "[INFO]", "[WARN]", "[ERROR]"}; // LogLevel's order
    static_assert(std::size(kTags) == static_cast<size_t>(LogLevel::Count));

    std::lock_guard lock(m_fileMutex);
    fprintf(m_file, "[%02d:%02d:%02d.%03d] %s %s\n", line.time.hour, line.time.minute, line.time.second,
            line.time.millisecond, kTags[static_cast<size_t>(line.level)], line.text.c_str());
    fflush(m_file); // a crash right after this line doesn't lose it
}

// ── Reader thread ──────────────────────────────────────────────────────────
// Never printf from here: that would write into the pipe this thread reads.

void LogCapture::Drain(std::vector<LogLine>& out) {
    std::lock_guard lock(m_mutex);
    if (m_pending.empty()) return;

    out.insert(out.end(), std::make_move_iterator(m_pending.begin()), std::make_move_iterator(m_pending.end()));
    m_pending.clear();
}

void LogCapture::ReaderLoop(Stream& stream) {
    char buffer[4096];

    for (;;) {
        const int bytes = _read(stream.readFd, buffer, sizeof(buffer));
        if (bytes <= 0) break; // end-of-file: Stop() restored the original target

        // Tee: the original console gets exactly what was written
        _write(stream.originalFd, buffer, static_cast<unsigned int>(bytes));

        for (int i = 0; i < bytes; ++i) {
            const char c = buffer[i];
            if (c == '\n') {
                if (!stream.partial.empty() && stream.partial.back() == '\r') stream.partial.pop_back();
                PushLine(std::move(stream.partial), stream.isStderr);
                stream.partial.clear();
            } else {
                stream.partial.push_back(c);
            }
        }
    }

    // Output that never ended with a newline
    if (!stream.partial.empty()) {
        PushLine(std::move(stream.partial), stream.isStderr);
        stream.partial.clear();
    }
}

void LogCapture::PushLine(std::string&& text, const bool fromStderr) {
    LogLine line;
    if (!TakeTag(text, line.level)) line.level = Classify(text, fromStderr);
    line.time  = Now();
    line.text  = std::move(text);

    WriteToFile(line);
    if (!m_options.keepLines) return;

    std::lock_guard lock(m_mutex);
    if (m_pending.size() >= kMaxPending) {
        // Drop the oldest 10% in one go rather than shifting on every line
        m_pending.erase(m_pending.begin(), m_pending.begin() + kMaxPending / 10);
    }
    m_pending.push_back(std::move(line));
}

// ── Timestamp ──────────────────────────────────────────────────────────────
// Local time, not UTC, so it matches the clock on screen and file timestamps.
// Taken on the reader thread as the line arrives, which is within
// microseconds of when it was printed.

LogTime LogCapture::Now() {
    using namespace std::chrono;

    const auto   now  = system_clock::now();
    const time_t secs = system_clock::to_time_t(now);

    tm local = {};
    localtime_s(&local, &secs); // thread-safe variant (MSVC argument order)

    LogTime time;
    time.hour        = static_cast<uint8_t>(local.tm_hour);
    time.minute      = static_cast<uint8_t>(local.tm_min);
    time.second      = static_cast<uint8_t>(local.tm_sec);
    time.millisecond = static_cast<uint16_t>(duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000);
    return time;
}

// ── Level detection ────────────────────────────────────────────────────────
// Log:: calls tag their lines, so the level is known exactly and the tag is
// stripped (the panel already shows the level through color and the filter
// toggles; the raw console keeps the tag).

bool LogCapture::TakeTag(std::string& text, LogLevel& level) {
    struct Tag {
        std::string_view prefix;
        LogLevel         level;
    };
    static constexpr Tag kTags[] = {
        {Log::detail::kDebugTag,   LogLevel::Debug},
        {Log::detail::kInfoTag,    LogLevel::Info},
        {Log::detail::kWarningTag, LogLevel::Warning},
        {Log::detail::kErrorTag,   LogLevel::Error},
    };

    for (const Tag& tag : kTags) {
        if (text.starts_with(tag.prefix)) {
            text.erase(0, tag.prefix.size());
            level = tag.level;
            return true;
        }
    }
    return false;
}

// Plain printf lines have no tag, so the level is inferred from the text:
// anything on stderr, or mentioning error/fail/fatal/exception/assert, is an
// error; anything mentioning "warn" is a warning.

LogLevel LogCapture::Classify(const std::string& text, const bool fromStderr) {
    if (fromStderr) return LogLevel::Error;

    std::string lower(text.size(), '\0');
    std::transform(text.begin(), text.end(), lower.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });

    auto contains = [&](const char* word) { return lower.find(word) != std::string::npos; };

    if (contains("error") || contains("fail") || contains("fatal") || contains("exception") ||
        contains("assert"))
        return LogLevel::Error;
    if (contains("warn")) return LogLevel::Warning;
    return LogLevel::Info;
}