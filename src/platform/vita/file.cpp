#include "nfsmw/platform/file.hpp"
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace nfsmw::platform {
FileHandle open_file(const char* path, int flags, int mode) {
    int native = flags & WriteOnly ? SCE_O_WRONLY : SCE_O_RDONLY;
    if (flags & Create) native |= SCE_O_CREAT;
    if (flags & Truncate) native |= SCE_O_TRUNC;
    return sceIoOpen(path, native, mode);
}
int close_file(FileHandle file) { return sceIoClose(file); }
int read_file(FileHandle file, void* output, unsigned bytes) {
    return sceIoRead(file, output, bytes);
}
int write_file(FileHandle file, const void* input, unsigned bytes) {
    return sceIoWrite(file, input, bytes);
}
std::int64_t seek_file(FileHandle file, std::int64_t offset, int origin) {
    return sceIoLseek(file, offset, origin == SeekEnd ? SCE_SEEK_END : SCE_SEEK_SET);
}
bool make_directory(const char* path) {
    if (path == nullptr || path[0] == '\0') return false;
    char current[256]{};
    const std::size_t length = std::strlen(path);
    if (length == 0u || length >= sizeof(current)) return false;
    std::memcpy(current, path, length + 1u);
    const auto ensure = [](const char* candidate) {
        SceIoStat stat{};
        return sceIoMkdir(candidate, 0777) >= 0 ||
            sceIoGetstat(candidate, &stat) >= 0;
    };
    for (std::size_t index = 0u; index < length; ++index) {
        if (current[index] != '/') continue;
        if (index == 0u || (index > 0u && current[index - 1u] == ':')) {
            continue;
        }
        current[index] = '\0';
        const bool created = ensure(current);
        current[index] = '/';
        if (!created) return false;
    }
    return ensure(current);
}
void log(const char* format, ...) {
    char message[2048];
    va_list args; va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    sceClibPrintf("%s", message);
}
} // namespace nfsmw::platform
