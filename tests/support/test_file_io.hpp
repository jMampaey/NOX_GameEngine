#pragma once

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>

// ── Checked file I/O for tests ─────────────────────────────────────────────
// Tests used to write fixture files with raw fopen_s / fwrite / fclose after a
// REQUIRE(f != nullptr). doctest's REQUIRE throws on failure, but MSVC /analyze
// can't see that, so it reported every following call as "f could be 0"
// (C6387, 27 warnings — Phase 16). File never touches a null FILE*, and it
// remembers whether every operation succeeded, so a test checks once:
//
//     TestFiles::File file(path, "wb");
//     REQUIRE(file.IsOpen());
//     file.Write(header);
//     file.WriteBytes(pixels, sizeof(pixels));
//     REQUIRE(file.Close());       // false if any write failed or fclose failed

namespace TestFiles {

    class File {
    public:
        File(const char* path, const char* mode) {
            if (!path || !mode || fopen_s(&m_file, path, mode) != 0) m_file = nullptr;
            m_ok = m_file != nullptr;
        }
        File(const std::string& path, const char* mode) : File(path.c_str(), mode) {}
        File(const std::filesystem::path& path, const char* mode) : File(path.string(), mode) {}

        ~File() { Close(); }

        File(const File&)            = delete;
        File& operator=(const File&) = delete;

        [[nodiscard]] bool IsOpen() const { return m_file != nullptr; }
        // True if the file was opened and every operation so far succeeded
        [[nodiscard]] bool Ok() const { return m_ok; }

        File& WriteBytes(const void* data, const size_t size) {
            if (!m_file) { m_ok = false; return *this; }
            if (size > 0 && fwrite(data, 1, size, m_file) != size) m_ok = false;
            return *this;
        }

        template <typename T>
        File& Write(const T& value) { return WriteBytes(&value, sizeof(T)); }

        File& Puts(const char* text) {
            if (!m_file || !text || fputs(text, m_file) < 0) m_ok = false;
            return *this;
        }

        [[nodiscard]] bool ReadBytes(void* data, const size_t size) {
            if (!m_file || fread(data, 1, size, m_file) != size) { m_ok = false; return false; }
            return true;
        }

        template <typename T>
        [[nodiscard]] bool Read(T& value) { return ReadBytes(&value, sizeof(T)); }

        [[nodiscard]] bool Seek(const long offset, const int origin = SEEK_SET) {
            if (!m_file || fseek(m_file, offset, origin) != 0) { m_ok = false; return false; }
            return true;
        }

        // Closes the file (safe to call twice). True if the file was opened and
        // every write/read/seek and the close itself succeeded.
        bool Close() {
            if (m_file) {
                if (fclose(m_file) != 0) m_ok = false;
                m_file = nullptr;
            }
            return m_ok;
        }

    private:
        FILE* m_file = nullptr;
        bool  m_ok   = false;
    };

} // namespace TestFiles