// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <atomic>
#include <barrier>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "common/fs/path_util.h"
#include "core/file_sys/vfs/vfs_real.h"

namespace FileSys {

struct RealVfsCacheTestAccess {
    static VirtualFile OpenKnownSize(RealVfsFilesystem& fs, const std::string& path) {
        return fs.OpenFileFromEntry(path, u64{0}, OpenMode::Read);
    }

    static size_t CacheSize(RealVfsFilesystem& fs) {
        std::scoped_lock lock{fs.list_lock};
        return fs.cache.size();
    }

    static void Invalidate(RealVfsFilesystem& fs) {
        std::scoped_lock lock{fs.list_lock};
        fs.cache.clear();
    }
};

} // namespace FileSys

TEST_CASE("Real VFS releases expired cached file references", "[core][vfs][memory]") {
    FileSys::RealVfsFilesystem fs;
    for (int i = 0; i < 8192; ++i) {
        const auto path = "vfs-cache-test/file-" + std::to_string(i);
        auto file = FileSys::RealVfsCacheTestAccess::OpenKnownSize(fs, path);
        REQUIRE(file);
        REQUIRE(FileSys::RealVfsCacheTestAccess::CacheSize(fs) == 1);
        file.reset();
        REQUIRE(FileSys::RealVfsCacheTestAccess::CacheSize(fs) == 0);
    }
}

TEST_CASE("An old VFS file cannot evict a newer reference for the same path", "[core][vfs][memory]") {
    FileSys::RealVfsFilesystem fs;
    const std::string path{"vfs-cache-test/shared-file"};
    auto old_file = FileSys::RealVfsCacheTestAccess::OpenKnownSize(fs, path);
    REQUIRE(old_file);
    FileSys::RealVfsCacheTestAccess::Invalidate(fs);
    auto new_file = FileSys::RealVfsCacheTestAccess::OpenKnownSize(fs, path);
    REQUIRE(new_file);
    REQUIRE(new_file != old_file);
    old_file.reset();
    REQUIRE(FileSys::RealVfsCacheTestAccess::CacheSize(fs) == 1);
    auto reused_file = FileSys::RealVfsCacheTestAccess::OpenKnownSize(fs, path);
    REQUIRE(reused_file == new_file);
    reused_file.reset();
    new_file.reset();
    REQUIRE(FileSys::RealVfsCacheTestAccess::CacheSize(fs) == 0);
}

TEST_CASE("Concurrent VFS opens and releases leave no expired references", "[core][vfs][memory]") {
    FileSys::RealVfsFilesystem fs;
    constexpr size_t workers = 8;
    std::barrier start{workers};
    std::atomic<bool> failed{};
    std::array<std::thread, workers> threads;
    for (auto& thread : threads) {
        thread = std::thread([&] {
            start.arrive_and_wait();
            for (size_t i = 0; i < 1024; ++i) {
                auto file = FileSys::RealVfsCacheTestAccess::OpenKnownSize(
                    fs, "vfs-cache-test/concurrent-file");
                if (!file) {
                    failed.store(true, std::memory_order_relaxed);
                }
                if (i % 16 == 0) {
                    std::this_thread::yield();
                }
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    REQUIRE_FALSE(failed.load(std::memory_order_relaxed));
    REQUIRE(FileSys::RealVfsCacheTestAccess::CacheSize(fs) == 0);
}

TEST_CASE("Real VFS file names match the last nonempty path component", "[core][vfs]") {
    FileSys::RealVfsFilesystem fs;
    for (const std::string path : {"file.bin", "folder/file.bin", "folder\\file.bin",
                                   "folder//child///file.bin", "folder/file.bin/",
                                   "/", "C:\\", "folder/with spaces/\xc3\xa1.bin"}) {
        const auto sanitized = Common::FS::SanitizePath(
            path, Common::FS::DirectorySeparator::PlatformDefault);
        const auto components = Common::FS::SplitPathComponentsCopy(sanitized);
        const auto file = FileSys::RealVfsCacheTestAccess::OpenKnownSize(fs, path);
        REQUIRE(file);
        REQUIRE(file->GetName() == (components.empty() ? "" : components.back()));
    }
}
