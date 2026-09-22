#include "nfsmw/platform/file.hpp"
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <cstdarg>
#include <cstdio>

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
void log(const char* format, ...) {
    char message[2048];
    va_list args; va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    sceClibPrintf("%s", message);
}
} // namespace nfsmw::platform
