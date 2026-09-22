#include "nfsmw/platform/file.hpp"
#include <fcntl.h>
#include <cstdarg>
#include <cstdio>
#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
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
void log(const char* format, ...) {
    va_list args; va_start(args, format);
    std::vfprintf(stderr, format, args); va_end(args);
}
} // namespace nfsmw::platform
