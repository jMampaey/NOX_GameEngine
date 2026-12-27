#include <doctest/doctest.h>

#include "log.hpp"
#include "log_capture.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

// Every line a capture test writes contains this, so lines from anything else
// that happens to print during the capture window are ignored.
constexpr std::string_view kMarker = "nox-log-test";

// Run fn with stdout/stderr captured and return only the lines containing
// kMarker. Returns false if capture isn't available (no console attached);
// the caller then returns silently.
template <typename Fn>
bool CaptureMarkedLines(Fn&& fn, std::vector<LogLine>& out) {
    LogCapture capture;
    if (!capture.Start()) return false;

    fn();

    // Stop joins the reader threads, so every line written by fn has been
    // pushed by the time Drain runs.
    capture.Stop();

    std::vector<LogLine> all;
    capture.Drain(all);
    for (LogLine& line : all) {
        if (line.text.find(kMarker) != std::string::npos) out.push_back(std::move(line));
    }
    return true;
}

// A log file in a folder of its own, gone after the test
struct TempLogFile {
    std::filesystem::path path = std::filesystem::absolute("test_log_file/capture.log");

    TempLogFile() { Remove(); }
    ~TempLogFile() { Remove(); }

    [[nodiscard]] std::string Read() const {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    void Remove() const {
        std::error_code error;
        std::filesystem::remove_all(path.parent_path(), error);
    }
};

} // namespace

// ── Formatting (no output) ─────────────────────────────────────────────────

TEST_SUITE("Log formatting") {
    TEST_CASE("Single line gets tag and newline") {
        CHECK(Log::detail::FormatLines("[INFO] ", "hello") == "[INFO] hello\n");
    }

    TEST_CASE("Every line of a multi-line message is tagged") {
        CHECK(Log::detail::FormatLines("[WARN] ", "a\nb\nc") == "[WARN] a\n[WARN] b\n[WARN] c\n");
    }

    TEST_CASE("Single trailing newline does not add an empty line") {
        CHECK(Log::detail::FormatLines("[INFO] ", "done\n") == "[INFO] done\n");
    }

    TEST_CASE("Empty lines in the middle are kept") {
        CHECK(Log::detail::FormatLines("[INFO] ", "a\n\nb") == "[INFO] a\n[INFO] \n[INFO] b\n");
    }

    TEST_CASE("Debug tag is applied") {
        CHECK(Log::detail::FormatLines(Log::detail::kDebugTag, "x") == "[DEBUG] x\n");
    }

    TEST_CASE("Empty message produces one tagged line") {
        CHECK(Log::detail::FormatLines("[ERROR] ", "") == "[ERROR] \n");
    }
}

// ── Through LogCapture (what the Console panel sees) ───────────────────────

TEST_SUITE("Log capture") {
    TEST_CASE("Each Log call maps to its level and the tag is stripped") {
        std::vector<LogLine> lines;
        const bool captured = CaptureMarkedLines([] {
            Log::Debug("{} debug", kMarker);
            Log::Info("{} info", kMarker);
            Log::Warning("{} warning", kMarker);
            Log::Error("{} error", kMarker);
        }, lines);
        if (!captured) return;

        REQUIRE(lines.size() == 4);
        CHECK(lines[0].level == LogLevel::Debug);
        CHECK(lines[0].text == std::format("{} debug", kMarker));
        CHECK(lines[1].level == LogLevel::Info);
        CHECK(lines[1].text == std::format("{} info", kMarker));
        CHECK(lines[2].level == LogLevel::Warning);
        CHECK(lines[2].text == std::format("{} warning", kMarker));
        CHECK(lines[3].level == LogLevel::Error);
        CHECK(lines[3].text == std::format("{} error", kMarker));
    }

    TEST_CASE("Format arguments are applied") {
        std::vector<LogLine> lines;
        const bool captured = CaptureMarkedLines([] {
            Log::Info("{} loaded {} meshes in {:.2f} ms", kMarker, 3, 1.5);
        }, lines);
        if (!captured) return;

        REQUIRE(lines.size() == 1);
        CHECK(lines[0].text == std::format("{} loaded 3 meshes in 1.50 ms", kMarker));
    }

    TEST_CASE("Tag overrides keyword classification") {
        // Without tags, "failures" would classify as Error and the second line
        // (no "warn" in it) as Error as well.
        std::vector<LogLine> lines;
        const bool captured = CaptureMarkedLines([] {
            Log::Info("{} 0 failures", kMarker);
            Log::Warning("{} fallback after load error", kMarker);
        }, lines);
        if (!captured) return;

        REQUIRE(lines.size() == 2);
        CHECK(lines[0].level == LogLevel::Info);
        CHECK(lines[1].level == LogLevel::Warning);
    }

    TEST_CASE("Untagged output still uses keyword classification") {
        std::vector<LogLine> lines;
        const bool captured = CaptureMarkedLines([] {
            std::fputs("nox-log-test plain line\n", stdout);
            std::fputs("nox-log-test warning: plain\n", stdout);
            std::fputs("nox-log-test load failed\n", stdout);
        }, lines);
        if (!captured) return;

        REQUIRE(lines.size() == 3);
        CHECK(lines[0].level == LogLevel::Info);
        CHECK(lines[1].level == LogLevel::Warning);
        CHECK(lines[2].level == LogLevel::Error);
    }

    TEST_CASE("Untagged output is never classified as Debug") {
        std::vector<LogLine> lines;
        const bool captured = CaptureMarkedLines([] {
            std::fputs("nox-log-test debug draw initialized\n", stdout);
        }, lines);
        if (!captured) return;

        REQUIRE(lines.size() == 1);
        CHECK(lines[0].level == LogLevel::Info);
    }

    TEST_CASE("Tag text in the middle of a line is not treated as a tag") {
        std::vector<LogLine> lines;
        const bool captured = CaptureMarkedLines([] {
            Log::Info("{} saw [WARN] in a file", kMarker);
        }, lines);
        if (!captured) return;

        REQUIRE(lines.size() == 1);
        CHECK(lines[0].level == LogLevel::Info);
        CHECK(lines[0].text == std::format("{} saw [WARN] in a file", kMarker));
    }

    TEST_CASE("Multi-line message gives one captured line per line, same level") {
        std::vector<LogLine> lines;
        const bool captured = CaptureMarkedLines([] {
            Log::Warning("{} first\n{} second", kMarker, kMarker);
        }, lines);
        if (!captured) return;

        REQUIRE(lines.size() == 2);
        CHECK(lines[0].level == LogLevel::Warning);
        CHECK(lines[1].level == LogLevel::Warning);
        CHECK(lines[0].text == std::format("{} first", kMarker));
        CHECK(lines[1].text == std::format("{} second", kMarker));
    }

    TEST_CASE("Concurrent Log calls never interleave mid-line") {
        constexpr int kThreads        = 4;
        constexpr int kLinesPerThread = 250;

        std::vector<LogLine> lines;
        const bool captured = CaptureMarkedLines([] {
            std::vector<std::thread> threads;
            for (int t = 0; t < kThreads; ++t) {
                threads.emplace_back([t] {
                    for (int i = 0; i < kLinesPerThread; ++i) Log::Warning("{} t{} i{}", kMarker, t, i);
                });
            }
            for (std::thread& thread : threads) thread.join();
        }, lines);
        if (!captured) return;

        REQUIRE(lines.size() == static_cast<size_t>(kThreads * kLinesPerThread));

        std::vector<std::string> expected;
        expected.reserve(kThreads * kLinesPerThread);
        for (int t = 0; t < kThreads; ++t)
            for (int i = 0; i < kLinesPerThread; ++i) expected.push_back(std::format("{} t{} i{}", kMarker, t, i));

        std::vector<std::string> actual;
        actual.reserve(lines.size());
        bool allWarnings = true;
        for (const LogLine& line : lines) {
            actual.push_back(line.text);
            allWarnings = allWarnings && line.level == LogLevel::Warning;
        }

        std::sort(expected.begin(), expected.end());
        std::sort(actual.begin(), actual.end());
        CHECK(allWarnings);
        CHECK(actual == expected);
    }

    TEST_CASE("The log file has every line with its level, and starts empty") {
        const TempLogFile file;
        LogCapture        capture;
        if (!capture.Start({.file = file.path})) return;
        Log::Warning("{} first", kMarker);
        std::fputs("nox-log-test load failed\n", stdout);
        capture.Stop();

        const std::string first = file.Read();
        CHECK(first.find("] [WARN] nox-log-test first\n") != std::string::npos);
        CHECK(first.find("] [ERROR] nox-log-test load failed\n") != std::string::npos);

        std::vector<LogLine> lines;
        capture.Drain(lines);
        CHECK(lines.size() >= 2); // the Console panel still gets them

        REQUIRE(capture.Start({.file = file.path}));
        Log::Info("{} second", kMarker);
        capture.Stop();
        const std::string second = file.Read();
        CHECK(second.find("] [INFO] nox-log-test second\n") != std::string::npos);
        CHECK(second.find("first") == std::string::npos);
    }

    TEST_CASE("The log file can be read while it is written") {
        const TempLogFile file;
        LogCapture        capture;
        if (!capture.Start({.file = file.path})) return;
        Log::Info("{} live", kMarker);

        // A reader thread writes the line, so it may take a moment
        bool found = false;
        for (int i = 0; i < 200 && !found; ++i) {
            found = file.Read().find("nox-log-test live") != std::string::npos;
            if (!found) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        capture.Stop();
        CHECK(found);
    }

    TEST_CASE("A log file that cannot be opened does not stop the capture") {
        const TempLogFile file;
        std::filesystem::create_directories(file.path); // a folder with the name of the file

        LogCapture capture;
        if (!capture.Start({.file = file.path})) return;
        Log::Info("{} still captured", kMarker);
        capture.Stop();

        std::vector<LogLine> lines;
        capture.Drain(lines);
        const auto has = [&](const std::string_view text, const LogLevel level) {
            return std::any_of(lines.begin(), lines.end(), [&](const LogLine& line) {
                return line.level == level && line.text.find(text) != std::string::npos;
            });
        };
        CHECK(has("nox-log-test still captured", LogLevel::Info));
        CHECK(has("log file can't be opened", LogLevel::Warning));
    }

    TEST_CASE("Without keepLines there is nothing to drain") {
        LogCapture capture;
        if (!capture.Start({.keepLines = false})) return;
        Log::Info("{} not kept", kMarker);
        capture.Stop();

        std::vector<LogLine> lines;
        capture.Drain(lines);
        CHECK(lines.empty());
    }

    TEST_CASE("The default log file is in logs next to the program") {
        const std::filesystem::path file = LogCapture::DefaultFile();
        CHECK(file.is_absolute());
        CHECK(file.parent_path().filename() == "logs");
        CHECK(file.extension() == ".log");
    }
}