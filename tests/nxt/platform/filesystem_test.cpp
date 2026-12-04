#include <atomic>
#include <chrono>
#include <cstddef>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace fs = std::filesystem;
using nxt::platform::filesystem::FileReadError;
using nxt::platform::filesystem::isSafeRelativePath;
using nxt::platform::filesystem::readFile;
using nxt::platform::filesystem::resolveContainedPath;

struct TempDir {
    fs::path path;

    TempDir() {
        static std::atomic<unsigned> counter{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() /
               ("nxt_filesystem_test_" + std::to_string(stamp) + "_" + std::to_string(counter.fetch_add(1)));
        std::error_code error;
        fs::create_directories(path, error);
        REQUIRE_FALSE(error);
    }

    ~TempDir() {
        std::error_code error;
        fs::remove_all(path, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

void writeFile(const fs::path& path, std::string_view contents) {
    std::ofstream stream{path, std::ios::binary};
    REQUIRE(stream.is_open());
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    REQUIRE(stream.good());
}

} // namespace

TEST_CASE("상대 경로 검사는 절대 경로·상위 이동·드라이브 문자를 거부한다") {
    CHECK(isSafeRelativePath("triangle.gltf"));
    CHECK(isSafeRelativePath("fixtures/gltf/triangle.gltf"));
    CHECK(isSafeRelativePath("a.b/c-d_e"));

    CHECK_FALSE(isSafeRelativePath(""));
    CHECK_FALSE(isSafeRelativePath("/absolute.gltf"));
    CHECK_FALSE(isSafeRelativePath("../escape.gltf"));
    CHECK_FALSE(isSafeRelativePath("a/../b.gltf"));
    CHECK_FALSE(isSafeRelativePath("a//b.gltf"));
    CHECK_FALSE(isSafeRelativePath("C:/contents/a.gltf"));
    CHECK_FALSE(isSafeRelativePath("a\\b.gltf"));
    CHECK_FALSE(isSafeRelativePath("https://example.com/a.gltf"));
}

TEST_CASE("resolveContainedPath는 루트 안의 파일만 정규화해 돌려준다") {
    TempDir temp;
    fs::create_directories(temp.path / "sub");
    writeFile(temp.path / "sub" / "buffer.bin", "data");

    const auto resolved = resolveContainedPath(temp.path, "sub/buffer.bin");
    REQUIRE(resolved.has_value());
    CHECK(fs::exists(*resolved));
    CHECK(*resolved == fs::weakly_canonical(temp.path / "sub" / "buffer.bin"));

    CHECK_FALSE(resolveContainedPath(temp.path, "../outside.bin").has_value());
    CHECK_FALSE(resolveContainedPath(temp.path, "sub/../../outside.bin").has_value());
    CHECK_FALSE(resolveContainedPath(temp.path, "/etc/passwd").has_value());
}

TEST_CASE("readFile은 내용을 그대로 읽고 실패 원인을 구분한다") {
    TempDir temp;
    const fs::path file = temp.path / "content.bin";
    writeFile(file, "nxt");

    const auto read = readFile(file, 16);
    REQUIRE(read.ok());
    REQUIRE(read.bytes.size() == 3);
    CHECK(read.bytes[0] == static_cast<std::byte>('n'));
    CHECK(read.bytes[1] == static_cast<std::byte>('x'));
    CHECK(read.bytes[2] == static_cast<std::byte>('t'));

    const auto missing = readFile(temp.path / "missing.bin", 16);
    CHECK(missing.error == FileReadError::NotFound);

    const auto tooLarge = readFile(file, 2);
    CHECK(tooLarge.error == FileReadError::TooLarge);

    const auto directory = readFile(temp.path, 16);
    CHECK(directory.error == FileReadError::Unreadable);
}
