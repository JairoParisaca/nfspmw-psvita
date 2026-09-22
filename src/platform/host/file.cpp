#include "nfsmw/platform/file.hpp"
#include <fcntl.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#include <cerrno>
#else
#include <unistd.h>
#endif

namespace nfsmw::platform {
FileHandle open_file(const char* path, int flags, int mode) {
    int native = flags & WriteOnly ? O_WRONLY : O_RDONLY;
    if (flags & Create) native |= O_CREAT;
    if (flags & Truncate) native |= O_TRUNC;
#ifdef _WIN32
    (void)mode;
    return _open(path, native | O_BINARY, _S_IREAD | _S_IWRITE);
#else
    return ::open(path, native, mode);
#endif
}
int close_file(FileHandle file) {
#ifdef _WIN32
    return _close(file);
#else
    return ::close(file);
#endif
}
int read_file(FileHandle file, void* output, unsigned bytes) {
#ifdef _WIN32
    return _read(file, output, bytes);
#else
    return static_cast<int>(::read(file, output, bytes));
#endif
}
int write_file(FileHandle file, const void* input, unsigned bytes) {
#ifdef _WIN32
    return _write(file, input, bytes);
#else
    return static_cast<int>(::write(file, input, bytes));
#endif
}
std::int64_t seek_file(FileHandle file, std::int64_t offset, int origin) {
    const int native = origin == SeekEnd ? SEEK_END : SEEK_SET;
#ifdef _WIN32
    return _lseeki64(file, offset, native);
#else
    return ::lseek(file, offset, native);
#endif
}
bool make_directory(const char* path) {
    if (path == nullptr || path[0] == '\0') return false;
#ifdef _WIN32
    char current[512]{};
    const std::size_t length = std::strlen(path);
    if (length == 0u || length >= sizeof(current)) return false;
    std::memcpy(current, path, length + 1u);
    const auto ensure = [](const char* candidate) {
        const int result = _mkdir(candidate);
        if (result == 0 || errno == EEXIST) {
            struct _stat info{};
            const int stat_result = _stat(candidate, &info);
            const bool directory = stat_result == 0 &&
                (info.st_mode & _S_IFDIR) != 0;
            return directory;
        }
        return false;
    };
    for (std::size_t index = 0u; index < length; ++index) {
        if (current[index] != '/' && current[index] != '\\') continue;
        if (index == 0u || current[index - 1u] == ':') continue;
        const char separator = current[index];
        current[index] = '\0';
        const bool created = ensure(current);
        current[index] = separator;
        if (!created) return false;
    }
    return ensure(current);
#else
    return ::mkdir(path, 0777) == 0 || errno == EEXIST;
#endif
}
void log(const char* format, ...) {
    va_list args; va_start(args, format);
    std::vfprintf(stderr, format, args); va_end(args);
}
} // namespace nfsmw::platform
