#pragma once

// Read-only bytes of a file, preferably memory-mapped (POSIX mmap / Windows
// file mapping), with a plain-read fallback so platform mapping quirks can
// never block correctness. Knows nothing about NSDB — this class's only
// responsibility is getting bytes from the OS and giving them back.

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace nse::data {

class MappedFile {
public:
    // Map `path` read-only; falls back to read() if mapping fails.
    // Throws IoError if the file cannot be opened or read at all.
    static MappedFile map(const std::filesystem::path& path);

    // Read `path` whole into an owned heap buffer. Same interface,
    // no OS mapping involved. Throws IoError on failure.
    static MappedFile read(const std::filesystem::path& path);

    // Wrap an in-memory buffer (tests build synthetic files this way).
    static MappedFile from_buffer(std::vector<std::byte> buffer,
                                  std::string name = "<memory>");

    MappedFile() noexcept = default;
    ~MappedFile();
    MappedFile(MappedFile&& other) noexcept;
    MappedFile& operator=(MappedFile&& other) noexcept;
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    std::span<const std::byte> bytes() const noexcept { return {data_, size_}; }
    std::size_t size() const noexcept { return size_; }
    const std::string& path() const noexcept { return path_; }

    // True when backed by an OS mapping (false: owned buffer or empty).
    bool is_mapped() const noexcept { return map_base_ != nullptr; }

private:
    const std::byte* data_ = nullptr;
    std::size_t size_ = 0;
    std::string path_;
    std::vector<std::byte> buffer_;  // owns the bytes when not mapped
    void* map_base_ = nullptr;       // OS mapping to release, if any
    std::size_t map_length_ = 0;

    void release() noexcept;
};

}  // namespace nse::data
