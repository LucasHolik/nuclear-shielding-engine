#include "nse/data/mapped_file.hpp"

#include "nse/data/errors.hpp"

#include <fstream>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#endif

namespace nse::data {

namespace {

[[noreturn]] void throw_io(const std::filesystem::path& path,
                           const std::string& action, int os_error) {
    throw IoError(path.string() + ": " + action + ": " +
                  std::error_code(os_error, std::system_category()).message());
}

}  // namespace

MappedFile::~MappedFile() { release(); }

MappedFile::MappedFile(MappedFile&& other) noexcept
    : data_(std::exchange(other.data_, nullptr)),
      size_(std::exchange(other.size_, 0)),
      path_(std::move(other.path_)),
      buffer_(std::move(other.buffer_)),
      map_base_(std::exchange(other.map_base_, nullptr)),
      map_length_(std::exchange(other.map_length_, 0)) {}

MappedFile& MappedFile::operator=(MappedFile&& other) noexcept {
    if (this != &other) {
        release();
        data_ = std::exchange(other.data_, nullptr);
        size_ = std::exchange(other.size_, 0);
        path_ = std::move(other.path_);
        buffer_ = std::move(other.buffer_);
        map_base_ = std::exchange(other.map_base_, nullptr);
        map_length_ = std::exchange(other.map_length_, 0);
    }
    return *this;
}

void MappedFile::release() noexcept {
    if (map_base_ != nullptr) {
#if defined(_WIN32)
        UnmapViewOfFile(map_base_);
#else
        munmap(map_base_, map_length_);
#endif
        map_base_ = nullptr;
        map_length_ = 0;
    }
    data_ = nullptr;
    size_ = 0;
    buffer_.clear();
}

MappedFile MappedFile::from_buffer(std::vector<std::byte> buffer,
                                   std::string name) {
    MappedFile f;
    f.buffer_ = std::move(buffer);
    f.data_ = f.buffer_.data();
    f.size_ = f.buffer_.size();
    f.path_ = std::move(name);
    return f;
}

MappedFile MappedFile::read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw IoError(path.string() + ": cannot open for reading");
    in.seekg(0, std::ios::end);
    const auto end = in.tellg();
    if (end < 0) throw IoError(path.string() + ": cannot determine file size");
    in.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(end));
    if (!buffer.empty() &&
        !in.read(reinterpret_cast<char*>(buffer.data()),
                 static_cast<std::streamsize>(buffer.size()))) {
        throw IoError(path.string() + ": short read");
    }
    return from_buffer(std::move(buffer), path.string());
}

#if defined(_WIN32)

MappedFile MappedFile::map(const std::filesystem::path& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        throw_io(path, "CreateFileW", static_cast<int>(GetLastError()));

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size)) {
        const int err = static_cast<int>(GetLastError());
        CloseHandle(file);
        throw_io(path, "GetFileSizeEx", err);
    }
    if (size.QuadPart == 0) {  // zero-length mappings are not allowed
        CloseHandle(file);
        MappedFile f;
        f.path_ = path.string();
        return f;
    }

    HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0,
                                        nullptr);
    if (mapping == nullptr) {
        CloseHandle(file);
        return read(path);  // mapping quirk: fall back, correctness first
    }
    void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    // The view holds its own references; the handles can be closed now,
    // which also releases the open-file lock as far as we are able to.
    CloseHandle(mapping);
    CloseHandle(file);
    if (view == nullptr) return read(path);

    MappedFile f;
    f.map_base_ = view;
    f.map_length_ = static_cast<std::size_t>(size.QuadPart);
    f.data_ = static_cast<const std::byte*>(view);
    f.size_ = f.map_length_;
    f.path_ = path.string();
    return f;
}

#else  // POSIX

MappedFile MappedFile::map(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) throw_io(path, "open", errno);

    struct stat st{};
    if (fstat(fd, &st) != 0) {
        const int err = errno;
        ::close(fd);
        throw_io(path, "fstat", err);
    }
    if (st.st_size == 0) {  // mmap(len = 0) is EINVAL; empty file is valid here
        ::close(fd);
        MappedFile f;
        f.path_ = path.string();
        return f;
    }

    const auto length = static_cast<std::size_t>(st.st_size);
    void* base = mmap(nullptr, length, PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);  // the mapping keeps its own reference
    if (base == MAP_FAILED)
        return read(path);  // mapping quirk: fall back, correctness first

    MappedFile f;
    f.map_base_ = base;
    f.map_length_ = length;
    f.data_ = static_cast<const std::byte*>(base);
    f.size_ = length;
    f.path_ = path.string();
    return f;
}

#endif

}  // namespace nse::data
