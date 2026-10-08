#include <doctest/doctest.h>
#include "file_utils.hpp"

#include <cstdio>
#include <filesystem>
#include <string>

// ── File utilities ─────────────────────────────────────────────────────────

TEST_SUITE("File utilities") {

    TEST_CASE("WriteFileAtomic writes, replaces, and leaves no temp file") {
        const char* path = "atomic_write_test.txt";
        std::remove(path);

        REQUIRE(WriteFileAtomic(path, "first", 5));
        std::string text;
        REQUIRE(ReadWholeFile(path, &text, 1024));
        CHECK(text == "first");

        REQUIRE(WriteFileAtomic(path, "second!", 7)); // replaces an existing file
        REQUIRE(ReadWholeFile(path, &text, 1024));
        CHECK(text == "second!");
        CHECK_FALSE(std::filesystem::exists("atomic_write_test.txt.tmp"));

        REQUIRE(WriteFileAtomic(path, nullptr, 0)); // an empty file is fine
        REQUIRE(ReadWholeFile(path, &text, 1024));
        CHECK(text.empty());
        std::remove(path);
    }

    TEST_CASE("WriteFileAtomic refuses bad arguments and keeps the old file on failure") {
        const char* path = "atomic_keep_test.txt";
        REQUIRE(WriteFileAtomic(path, "keep", 4));

        CHECK_FALSE(WriteFileAtomic(nullptr, "x", 1));
        CHECK_FALSE(WriteFileAtomic("", "x", 1));
        CHECK_FALSE(WriteFileAtomic(path, nullptr, 3)); // size without data

        // A folder that doesn't exist — the temp file can't be created
        CHECK_FALSE(WriteFileAtomic("no_such_folder/file.txt", "x", 1));

        std::string text;
        REQUIRE(ReadWholeFile(path, &text, 1024));
        CHECK(text == "keep");
        std::remove(path);
    }

    TEST_CASE("ReadWholeFile fails for missing or too-large files and leaves the output alone") {
        const char* path = "read_limit_test.txt";
        REQUIRE(WriteFileAtomic(path, "0123456789", 10));

        std::string text = "untouched";
        CHECK_FALSE(ReadWholeFile("no_such_file.txt", &text, 1024));
        CHECK_FALSE(ReadWholeFile(path, &text, 9)); // one byte over the limit
        CHECK(text == "untouched");

        CHECK(ReadWholeFile(path, &text, 10)); // exactly at the limit
        CHECK(text == "0123456789");
        std::remove(path);
    }
}
