#pragma once
#include <cstddef>
#include <cstdint>

namespace nfsmw::platform {
using FileHandle = int;
enum OpenFlags { ReadOnly = 1, WriteOnly = 2, Create = 4, Truncate = 8 };
enum SeekOrigin { SeekSet = 0, SeekEnd = 2 };

// Platform boundary: callers never depend on SceUID or Sony headers.
FileHandle open_file(const char* path, int flags, int mode);
int close_file(FileHandle file);
int read_file(FileHandle file, void* output, unsigned bytes);
int write_file(FileHandle file, const void* input, unsigned bytes);
std::int64_t seek_file(FileHandle file, std::int64_t offset, int origin);
bool make_directory(const char* path);
void log(const char* format, ...);
} // namespace nfsmw::platform
