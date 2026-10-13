#pragma once

#include <cstdio>
#include <format>
#include <string>
#include <string_view>
#include <utility>

/// @file
/// Leveled logging with std::format syntax.

/// Leveled logging with std::format syntax.
///
/// @code
/// Log::Debug("Picked entity {} at ({:.1f}, {:.1f})", id, x, y);
/// Log::Info("Loaded {} meshes in {:.2f} ms", count, ms);
/// Log::Warning("Texture '{}' not found, using fallback", path);
/// Log::Error("Shader {} failed to compile", name);
/// @endcode
///
/// Each call writes to stdout with a level tag in front of every line
/// (`[DEBUG] `, `[INFO] `, `[WARN] `, `[ERROR] `). That's all it does: the
/// editor's LogCapture already tees stdout into the Console panel and reads
/// the tag to set each line's level exactly, instead of guessing from the
/// words in it. Outside the editor (game, tests, cooker) the tagged lines just
/// go to the console. Plain printf / std::cout keep working alongside it;
/// untagged lines still go through the old keyword-based classification.
///
/// Header-only, so every module, including hot-reloaded game.dll, can use it
/// without a new link dependency.
///
/// Format strings are checked at compile time (std::format_string), so a wrong
/// argument count or type is a build error rather than garbage output. For a
/// string built at runtime, pass it as an argument: `Log::Info("{}", message)`.
///
/// **Thread-safe:** the whole message is formatted first and written with a
/// single fwrite, which holds the CRT stream lock, so lines from different
/// threads never interleave mid-line.
namespace Log {

/// @cond INTERNAL
namespace detail {

inline constexpr std::string_view kDebugTag   = "[DEBUG] ";
inline constexpr std::string_view kInfoTag    = "[INFO] ";
inline constexpr std::string_view kWarningTag = "[WARN] ";
inline constexpr std::string_view kErrorTag   = "[ERROR] ";

// Prefix every line of message with tag, each ending in '\n'. A single
// trailing newline is ignored, so Log::Info("done\n") doesn't produce an
// extra empty line. Separate from Write so tests can check the exact output
// without printing anything.
inline std::string FormatLines(const std::string_view tag, const std::string_view message) {
    std::string out;
    out.reserve(message.size() + tag.size() + 1);

    size_t start = 0;
    for (;;) {
        const size_t end   = message.find('\n', start);
        const size_t count = (end == std::string_view::npos) ? std::string_view::npos : end - start;

        out += tag;
        out += message.substr(start, count);
        out += '\n';

        if (end == std::string_view::npos || end + 1 == message.size()) break;
        start = end + 1;
    }
    return out;
}

// Write the tagged message to stdout in a single call.
inline void Write(const std::string_view tag, const std::string_view message) {
    const std::string out = FormatLines(tag, message);
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::fflush(stdout);
}

} // namespace detail
/// @endcond

/// Logs a debug message (`[DEBUG]`).
/// @tparam Args Argument types (deduced).
/// @param fmt  std::format string, checked at compile time.
/// @param args Values for the placeholders.
template <typename... Args>
void Debug(std::format_string<Args...> fmt, Args&&... args) {
    detail::Write(detail::kDebugTag, std::format(fmt, std::forward<Args>(args)...));
}

/// Logs an informational message (`[INFO]`).
/// @tparam Args Argument types (deduced).
/// @param fmt  std::format string, checked at compile time.
/// @param args Values for the placeholders.
template <typename... Args>
void Info(std::format_string<Args...> fmt, Args&&... args) {
    detail::Write(detail::kInfoTag, std::format(fmt, std::forward<Args>(args)...));
}

/// Logs a warning (`[WARN]`).
/// @tparam Args Argument types (deduced).
/// @param fmt  std::format string, checked at compile time.
/// @param args Values for the placeholders.
template <typename... Args>
void Warning(std::format_string<Args...> fmt, Args&&... args) {
    detail::Write(detail::kWarningTag, std::format(fmt, std::forward<Args>(args)...));
}

/// Logs an error (`[ERROR]`).
/// @tparam Args Argument types (deduced).
/// @param fmt  std::format string, checked at compile time.
/// @param args Values for the placeholders.
template <typename... Args>
void Error(std::format_string<Args...> fmt, Args&&... args) {
    detail::Write(detail::kErrorTag, std::format(fmt, std::forward<Args>(args)...));
}

} // namespace Log