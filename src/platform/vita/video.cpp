#include "nfsmw/vita_video.hpp"

#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/cpu.h>
#include <libavutil/error.h>
#include <libavutil/samplefmt.h>
}

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "nfsmw/vita_io.hpp"

namespace nfsmw::vita {
namespace {

constexpr char kMovieDirectory[] = "MOVIES/";
constexpr char kEnglishLanguage[] = "English";
constexpr std::size_t kAudioFifoFrames = 32768;

struct MovieIo {
    SceUID file = -1;
    SceOff size = 0;
};

struct VideoState {
    MovieIo io{};
    AVFormatContext* format = nullptr;
    AVIOContext* avio = nullptr;
    AVCodecContext* codec = nullptr;
    AVCodecContext* audio_codec = nullptr;
    AVFrame* frame = nullptr;
    AVFrame* audio_frame = nullptr;
    AVPacket* packet = nullptr;
    std::uint8_t* avio_buffer = nullptr;
    int video_stream_index = -1;
    int audio_stream_index = -1;
    std::uint32_t frame_index = 0;
    std::int16_t audio_fifo[kAudioFifoFrames * 2]{};
    std::size_t audio_fifo_read = 0;
    std::size_t audio_fifo_write = 0;
    std::size_t audio_fifo_frames = 0;
    bool audio_eof_sent = false;
    bool eof_sent = false;
    bool finished = false;
};

void print_ffmpeg_error(const char* operation, int error) {
    char message[128]{};
    av_strerror(error, message, sizeof(message));
    sceClibPrintf("[nfsmw-video] %s failed: %d (%s)\n", operation, error,
                  message);
}

int read_packet(void* opaque, std::uint8_t* buffer, int buffer_size) {
    MovieIo* io = static_cast<MovieIo*>(opaque);
    if (io == nullptr || io->file < 0 || buffer == nullptr || buffer_size <= 0) {
        return AVERROR(EINVAL);
    }
    const SceSSize read = sceIoRead(io->file, buffer,
                                    static_cast<SceSize>(buffer_size));
    if (read == 0) {
        return AVERROR_EOF;
    }
    if (read < 0) {
        return AVERROR(EIO);
    }
    return static_cast<int>(read);
}

std::int64_t seek_packet(void* opaque, std::int64_t offset, int whence) {
    MovieIo* io = static_cast<MovieIo*>(opaque);
    if (io == nullptr || io->file < 0) {
        return -1;
    }
    if ((whence & AVSEEK_SIZE) != 0) {
        return static_cast<std::int64_t>(io->size);
    }

    int base = SCE_SEEK_SET;
    if ((whence & 0x3) == SEEK_CUR) {
        base = SCE_SEEK_CUR;
    } else if ((whence & 0x3) == SEEK_END) {
        base = SCE_SEEK_END;
    }
    const SceOff result = sceIoLseek(io->file, static_cast<SceOff>(offset), base);
    return result < 0 ? -1 : static_cast<std::int64_t>(result);
}

void release_state(VideoState* state) {
    if (state == nullptr) {
        return;
    }
    if (state->packet != nullptr) {
        av_packet_free(&state->packet);
    }
    if (state->frame != nullptr) {
        av_frame_free(&state->frame);
    }
    if (state->audio_frame != nullptr) {
        av_frame_free(&state->audio_frame);
    }
    if (state->codec != nullptr) {
        avcodec_free_context(&state->codec);
    }
    if (state->audio_codec != nullptr) {
        avcodec_free_context(&state->audio_codec);
    }
    if (state->format != nullptr) {
        // The custom AVIO belongs to this state and is released below.
        state->format->pb = nullptr;
        avformat_close_input(&state->format);
    }
    if (state->avio != nullptr) {
        av_freep(&state->avio->buffer);
        avio_context_free(&state->avio);
    }
    if (state->io.file >= 0) {
        sceIoClose(state->io.file);
        state->io.file = -1;
    }
    delete state;
}

bool copy_path(const char* relative, char* output, std::size_t capacity) {
    if (relative == nullptr || output == nullptr || capacity == 0) {
        return false;
    }
    char resolved[160]{};
    if (!resolve_data_path(relative, resolved, sizeof(resolved)) ||
        std::strlen(resolved) + 1 > capacity) {
        return false;
    }
    std::strcpy(output, resolved);
    return true;
}

const char* language_stem(const char* language_id, const char*& short_code) {
    short_code = nullptr;
    if (language_id == nullptr) {
        return nullptr;
    }
    if (std::strcmp(language_id, "Danish") == 0) {
        short_code = "da"; return "danish";
    }
    if (std::strcmp(language_id, "Dutch") == 0) {
        short_code = "nl"; return "dutch";
    }
    if (std::strcmp(language_id, "Finnish") == 0) {
        short_code = "fi"; return "finnish";
    }
    if (std::strcmp(language_id, "French") == 0) {
        short_code = "fr"; return "french";
    }
    if (std::strcmp(language_id, "German") == 0) {
        short_code = "de"; return "german";
    }
    if (std::strcmp(language_id, "Italian") == 0) {
        short_code = "it"; return "italian";
    }
    if (std::strcmp(language_id, "Polish") == 0) {
        short_code = "pl"; return "polish";
    }
    if (std::strcmp(language_id, "Russian") == 0) {
        short_code = "ru"; return "russian";
    }
    if (std::strcmp(language_id, "Spanish") == 0) {
        short_code = "es"; return "spanish";
    }
    if (std::strcmp(language_id, "Swedish") == 0) {
        short_code = "sv"; return "swedish";
    }
    if (std::strcmp(language_id, "Japanese") == 0) {
        short_code = "ja"; return "japanese";
    }
    if (std::strcmp(language_id, "Korean") == 0) {
        short_code = "ko"; return "korean";
    }
    if (std::strcmp(language_id, "ChineseSimplified") == 0) {
        short_code = "zh_cn"; return "chinese_simplified";
    }
    if (std::strcmp(language_id, "ChineseTraditional") == 0) {
        short_code = "zh_tw"; return "chinese_traditional";
    }
    if (std::strcmp(language_id, "Thai") == 0) {
        short_code = "th"; return "thai";
    }
    return nullptr;
}

bool choose_movie(const char* movie_name, const char* language_id,
                  char* output, std::size_t capacity,
                  bool& language_fallback) {
    language_fallback = false;
    if (movie_name == nullptr || movie_name[0] == '\0') {
        return false;
    }
    const char* short_code = nullptr;
    const char* stem = language_stem(language_id, short_code);
    const char* extensions[] = {"avi", "vp6"};
    // The PC release names NTSC English movies with _ntsc and PAL
    // localized movies with _pal. The Spanish assets supplied by the user
    // are the original *_spanish_pal.avi files, so do not force every
    // language through the English region suffix.
    const char* regions[] = {"ntsc", "pal"};
    char relative[128]{};

    if (stem != nullptr) {
        for (const char* extension : extensions) {
            for (const char* region : regions) {
                std::snprintf(relative, sizeof(relative),
                              "%s%s_%s_%s.%s", kMovieDirectory,
                              movie_name, stem, region, extension);
                if (copy_path(relative, output, capacity)) {
                    return true;
                }
                if (short_code != nullptr) {
                    std::snprintf(relative, sizeof(relative),
                                  "%s%s_%s_%s.%s", kMovieDirectory,
                                  movie_name, short_code, region, extension);
                    if (copy_path(relative, output, capacity)) {
                        return true;
                    }
                }
            }
        }
    }

    for (const char* extension : extensions) {
        std::snprintf(relative, sizeof(relative), "%s%s_english_ntsc.%s",
                      kMovieDirectory, movie_name, extension);
        if (copy_path(relative, output, capacity)) {
            language_fallback = language_id != nullptr &&
                                std::strcmp(language_id, kEnglishLanguage) != 0;
            return true;
        }
    }
    return false;
}

bool setup_avi(VideoState& state) {
    // Vita3K versions commonly used for development do not implement all
    // ARM NEON instructions emitted by FFmpeg's optimized paths. The real
    // Vita can use them, but disabling CPU dispatch here keeps the port
    // deterministic on both the emulator and the console. The framebuffer
    // conversion below is scalar as well, so swscale is not needed.
    av_force_cpu_flags(0);

    constexpr int kAvioBufferSize = 64 * 1024;
    state.avio_buffer = static_cast<std::uint8_t*>(
        av_malloc(kAvioBufferSize));
    if (state.avio_buffer == nullptr) {
        sceClibPrintf("[nfsmw-video] avio buffer allocation failed\n");
        return false;
    }
    state.avio = avio_alloc_context(
        state.avio_buffer, kAvioBufferSize, 0, &state.io, read_packet,
        nullptr, seek_packet);
    if (state.avio == nullptr) {
        sceClibPrintf("[nfsmw-video] avio_alloc_context failed\n");
        return false;
    }
    state.format = avformat_alloc_context();
    if (state.format == nullptr) {
        sceClibPrintf("[nfsmw-video] avformat_alloc_context failed\n");
        return false;
    }
    state.format->pb = state.avio;
    state.format->flags |= AVFMT_FLAG_CUSTOM_IO;
    int result = avformat_open_input(&state.format, nullptr, nullptr, nullptr);
    if (result < 0) {
        print_ffmpeg_error("avformat_open_input", result);
        return false;
    }
    // The packaged AVI files have complete stream headers. Calling
    // avformat_find_stream_info here makes the Vita3K interpreter scan the
    // entire video (and the unused MP3 stream), which adds about a minute to
    // every movie. The codec parameters are already available from the AVI
    // header, so skip that unbounded analysis for this controlled input.

    state.video_stream_index = av_find_best_stream(
        state.format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (state.video_stream_index < 0) {
        print_ffmpeg_error("av_find_best_stream", state.video_stream_index);
        return false;
    }
    AVStream* stream = state.format->streams[state.video_stream_index];
    const AVCodec* decoder = avcodec_find_decoder(stream->codecpar->codec_id);
    if (decoder == nullptr) {
        sceClibPrintf("[nfsmw-video] video decoder missing: codec=%d\n",
                      stream->codecpar->codec_id);
        return false;
    }
    state.codec = avcodec_alloc_context3(decoder);
    if (state.codec == nullptr) {
        sceClibPrintf("[nfsmw-video] avcodec_alloc_context3 failed\n");
        return false;
    }
    result = avcodec_parameters_to_context(state.codec, stream->codecpar);
    if (result < 0) {
        print_ffmpeg_error("avcodec_parameters_to_context", result);
        return false;
    }
    result = avcodec_open2(state.codec, decoder, nullptr);
    if (result < 0) {
        print_ffmpeg_error("avcodec_open2", result);
        return false;
    }
    state.frame = av_frame_alloc();
    state.packet = av_packet_alloc();
    if (state.frame == nullptr || state.packet == nullptr) {
        sceClibPrintf("[nfsmw-video] frame/packet allocation failed\n");
        return false;
    }

    // The package writer stores stereo PCM at 48 kHz in the AVI. Keeping
    // this as a separate decoder lets the video loop feed audio without
    // doing MP3 work or resampling on the Vita CPU.
    state.audio_stream_index = av_find_best_stream(
        state.format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (state.audio_stream_index >= 0) {
        AVStream* audio_stream = state.format->streams[state.audio_stream_index];
        const AVCodec* audio_decoder =
            avcodec_find_decoder(audio_stream->codecpar->codec_id);
        if (audio_decoder != nullptr) {
            state.audio_codec = avcodec_alloc_context3(audio_decoder);
            if (state.audio_codec != nullptr) {
                result = avcodec_parameters_to_context(
                    state.audio_codec, audio_stream->codecpar);
                if (result < 0 || avcodec_open2(
                    state.audio_codec, audio_decoder, nullptr) < 0) {
                    avcodec_free_context(&state.audio_codec);
                    state.audio_stream_index = -1;
                } else {
                    state.audio_frame = av_frame_alloc();
                    if (state.audio_frame == nullptr) {
                        avcodec_free_context(&state.audio_codec);
                        state.audio_stream_index = -1;
                    }
                }
            }
        }
    }
    if (state.audio_stream_index >= 0) {
        sceClibPrintf("[nfsmw-video] audio stream ready: %d Hz, %d channels\n",
                      state.audio_codec->sample_rate,
                      state.audio_codec->ch_layout.nb_channels);
    } else {
        sceClibPrintf("[nfsmw-video] AVI has no usable audio stream\n");
    }
    return true;
}

std::int16_t float_to_s16(float value) {
    if (value < -1.0f) {
        value = -1.0f;
    } else if (value > 1.0f) {
        value = 1.0f;
    }
    const int converted = static_cast<int>(value * 32767.0f);
    return static_cast<std::int16_t>(converted);
}

void append_audio_frame(VideoState& state) {
    if (state.audio_frame == nullptr || state.audio_codec == nullptr ||
        state.audio_frame->data[0] == nullptr ||
        state.audio_frame->nb_samples <= 0) {
        return;
    }
    const int channels = state.audio_frame->ch_layout.nb_channels > 0
        ? state.audio_frame->ch_layout.nb_channels
        : state.audio_codec->ch_layout.nb_channels;
    if (channels <= 0) {
        return;
    }
    const enum AVSampleFormat format =
        static_cast<enum AVSampleFormat>(state.audio_frame->format);
    const bool planar = av_sample_fmt_is_planar(format) != 0;
    const bool signed_16 = format == AV_SAMPLE_FMT_S16 ||
                           format == AV_SAMPLE_FMT_S16P;
    const bool float_samples = format == AV_SAMPLE_FMT_FLT ||
                                format == AV_SAMPLE_FMT_FLTP;
    if (!signed_16 && !float_samples) {
        sceClibPrintf("[nfsmw-video] unsupported audio format: %d\n",
                      state.audio_frame->format);
        return;
    }

    const std::size_t available = kAudioFifoFrames - state.audio_fifo_frames;
    const std::size_t count = std::min<std::size_t>(
        static_cast<std::size_t>(state.audio_frame->nb_samples), available);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t destination = state.audio_fifo_write * 2u;
        auto read_channel = [&](int channel) -> std::int16_t {
            const int source_channel = channel < channels ? channel : 0;
            if (signed_16) {
                if (planar) {
                    const std::int16_t* source =
                        reinterpret_cast<const std::int16_t*>(
                            state.audio_frame->data[source_channel]);
                    return source == nullptr ? 0 : source[i];
                }
                const std::int16_t* source =
                    reinterpret_cast<const std::int16_t*>(
                        state.audio_frame->data[0]);
                return source[i * static_cast<std::size_t>(channels) +
                             static_cast<std::size_t>(source_channel)];
            }
            if (planar) {
                const float* source = reinterpret_cast<const float*>(
                    state.audio_frame->data[source_channel]);
                return source == nullptr ? 0 : float_to_s16(source[i]);
            }
            const float* source = reinterpret_cast<const float*>(
                state.audio_frame->data[0]);
            return float_to_s16(
                source[i * static_cast<std::size_t>(channels) +
                       static_cast<std::size_t>(source_channel)]);
        };
        state.audio_fifo[destination] = read_channel(0);
        state.audio_fifo[destination + 1u] =
            channels > 1 ? read_channel(1) : state.audio_fifo[destination];
        state.audio_fifo_write = (state.audio_fifo_write + 1u) %
                                 kAudioFifoFrames;
    }
    state.audio_fifo_frames += count;
}

void receive_audio_frames(VideoState& state) {
    if (state.audio_codec == nullptr || state.audio_frame == nullptr) {
        return;
    }
    while (true) {
        const int result = avcodec_receive_frame(state.audio_codec,
                                                 state.audio_frame);
        if (result == 0) {
            append_audio_frame(state);
            continue;
        }
        if (result != AVERROR(EAGAIN) && result != AVERROR_EOF) {
            print_ffmpeg_error("avcodec_receive_frame(audio)", result);
        }
        return;
    }
}

std::uint8_t clamp_channel(int value) {
    if (value < 0) {
        return 0;
    }
    if (value > 255) {
        return 255;
    }
    return static_cast<std::uint8_t>(value);
}

bool convert_frame(VideoState& state, std::uint32_t* rgba,
                   std::size_t capacity, std::uint32_t width,
                   std::uint32_t height) {
    if (state.frame == nullptr || state.codec == nullptr || rgba == nullptr ||
        width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > capacity) {
        return false;
    }
    if (state.frame->data[0] == nullptr || state.frame->data[1] == nullptr ||
        state.frame->data[2] == nullptr || state.codec->width <= 0 ||
        state.codec->height <= 0 ||
        (state.frame->format != AV_PIX_FMT_YUV420P &&
         state.frame->format != AV_PIX_FMT_YUVJ420P)) {
        sceClibPrintf("[nfsmw-video] unsupported decoded pixel format: %d\n",
                      state.frame->format);
        return false;
    }

    // The converted AVI files are YUV420P. Use nearest-neighbour sampling
    // and an integer YUV->RGBA conversion so this path never enters the
    // ARM-optimized swscale code that crashes older Vita3K builds.
    const int source_width = state.codec->width;
    const int source_height = state.codec->height;
    const bool full_range = state.frame->format == AV_PIX_FMT_YUVJ420P;
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint32_t source_y =
            (y * static_cast<std::uint32_t>(source_height)) / height;
        const std::uint8_t* y_row =
            state.frame->data[0] + source_y * state.frame->linesize[0];
        const std::uint8_t* u_row = state.frame->data[1] +
            (source_y / 2u) * state.frame->linesize[1];
        const std::uint8_t* v_row = state.frame->data[2] +
            (source_y / 2u) * state.frame->linesize[2];
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint32_t source_x =
                (x * static_cast<std::uint32_t>(source_width)) / width;
            const int y_value = y_row[source_x];
            const int u_value = u_row[source_x / 2u];
            const int v_value = v_row[source_x / 2u];
            const int d = u_value - 128;
            const int e = v_value - 128;
            int red;
            int green;
            int blue;
            if (full_range) {
                red = (256 * y_value + 358 * e + 128) >> 8;
                green = (256 * y_value - 88 * d - 182 * e + 128) >> 8;
                blue = (256 * y_value + 454 * d + 128) >> 8;
            } else {
                const int c = std::max(0, y_value - 16);
                red = (298 * c + 409 * e + 128) >> 8;
                green = (298 * c - 100 * d - 208 * e + 128) >> 8;
                blue = (298 * c + 516 * d + 128) >> 8;
            }
            rgba[y * width + x] =
                static_cast<std::uint32_t>(clamp_channel(red)) |
                (static_cast<std::uint32_t>(clamp_channel(green)) << 8u) |
                (static_cast<std::uint32_t>(clamp_channel(blue)) << 16u) |
                (0xffu << 24u);
        }
    }
    return true;
}

bool receive_frame(VideoState& state, std::uint32_t* rgba,
                   std::size_t capacity, std::uint32_t width,
                   std::uint32_t height) {
    const int result = avcodec_receive_frame(state.codec, state.frame);
    if (result == 0) {
        const bool converted = convert_frame(state, rgba, capacity, width,
                                             height);
        if (converted && state.frame_index == 0) {
            sceClibPrintf("[nfsmw-video] first AVI/MPEG-4 frame decoded\n");
        }
        ++state.frame_index;
        return converted;
    }
    if (result == AVERROR_EOF) {
        state.finished = true;
    } else if (result != AVERROR(EAGAIN)) {
        print_ffmpeg_error("avcodec_receive_frame", result);
    }
    return false;
}

} // namespace

VitaVideo::VitaVideo() = default;

VitaVideo::~VitaVideo() {
    close();
}

bool VitaVideo::open_ealogo(const char* language_id) {
    return open_movie("ealogo", language_id);
}

bool VitaVideo::open_movie(const char* movie_name, const char* language_id) {
    close();
    info_ = VideoInfo{};
    if (language_id == nullptr || language_id[0] == '\0') {
        language_id = kEnglishLanguage;
    }
    std::strncpy(info_.language_id, language_id,
                 sizeof(info_.language_id) - 1);

    char path[sizeof(info_.path)]{};
    bool language_fallback = false;
    if (!choose_movie(movie_name, language_id, path, sizeof(path),
                      language_fallback)) {
        sceClibPrintf("[nfsmw-video] movie not found: %s\n",
                      movie_name == nullptr ? "(null)" : movie_name);
        return false;
    }
    const SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) {
        return false;
    }
    const SceOff size = sceIoLseek(file, 0, SCE_SEEK_END);
    if (size <= 0 || sceIoLseek(file, 0, SCE_SEEK_SET) < 0) {
        sceIoClose(file);
        return false;
    }

    VideoState* state = new VideoState{};
    state->io.file = file;
    state->io.size = size;
    if (!setup_avi(*state)) {
        // A raw VP6 file may still be selected before conversion. Keep the
        // error explicit: VitaSDK does not ship that decoder.
        sceClibPrintf("[nfsmw-video] AVI setup failed for %s\n", path);
        release_state(state);
        return false;
    }

    AVStream* stream = state->format->streams[state->video_stream_index];
    const AVRational frame_rate = av_guess_frame_rate(
        state->format, stream, nullptr);
    info_.source_width = static_cast<std::uint32_t>(state->codec->width);
    info_.source_height = static_cast<std::uint32_t>(state->codec->height);
    info_.frame_count = stream->nb_frames > 0
        ? static_cast<std::uint32_t>(stream->nb_frames)
        : 0;
    info_.frame_rate_num = frame_rate.num > 0
        ? static_cast<std::uint32_t>(frame_rate.num)
        : 30;
    info_.frame_rate_den = frame_rate.den > 0
        ? static_cast<std::uint32_t>(frame_rate.den)
        : 1;
    std::strncpy(info_.path, path, sizeof(info_.path) - 1);
    info_.path[sizeof(info_.path) - 1] = '\0';
    info_.language_fallback = language_fallback;
    info_.opened = true;
    sceClibPrintf(
        "[nfsmw-video] opened AVI %s: %ux%u, frames=%u, fps=%u/%u\n",
        info_.path, info_.source_width, info_.source_height,
        info_.frame_count, info_.frame_rate_num, info_.frame_rate_den);
    state_ = state;
    return true;
}

void VitaVideo::close() {
    release_state(static_cast<VideoState*>(state_));
    state_ = nullptr;
    info_.opened = false;
}

bool VitaVideo::decode_next(std::uint32_t* rgba, std::size_t pixel_capacity,
                            std::uint32_t output_width,
                            std::uint32_t output_height) {
    VideoState* state = static_cast<VideoState*>(state_);
    if (state == nullptr || state->finished || !info_.opened) {
        return false;
    }

    while (true) {
        if (receive_frame(*state, rgba, pixel_capacity, output_width,
                          output_height)) {
            return true;
        }
        if (state->finished) {
            return false;
        }

        if (state->eof_sent) {
            state->finished = true;
            return false;
        }
        const int read_result = av_read_frame(state->format, state->packet);
        if (read_result < 0) {
            state->eof_sent = true;
            const int flush_result = avcodec_send_packet(state->codec, nullptr);
            if (flush_result < 0 && flush_result != AVERROR_EOF) {
                print_ffmpeg_error("avcodec_send_packet(flush)", flush_result);
                state->finished = true;
            }
            if (state->audio_codec != nullptr && !state->audio_eof_sent) {
                state->audio_eof_sent = true;
                const int audio_flush = avcodec_send_packet(
                    state->audio_codec, nullptr);
                if (audio_flush < 0 && audio_flush != AVERROR_EOF) {
                    print_ffmpeg_error("avcodec_send_packet(audio flush)",
                                       audio_flush);
                }
                receive_audio_frames(*state);
            }
            continue;
        }
        if (state->packet->stream_index == state->audio_stream_index &&
            state->audio_codec != nullptr) {
            const int audio_result = avcodec_send_packet(
                state->audio_codec, state->packet);
            if (audio_result < 0 && audio_result != AVERROR(EAGAIN)) {
                print_ffmpeg_error("avcodec_send_packet(audio)",
                                   audio_result);
            }
            receive_audio_frames(*state);
            av_packet_unref(state->packet);
            continue;
        }
        if (state->packet->stream_index != state->video_stream_index) {
            av_packet_unref(state->packet);
            continue;
        }
        const int send_result = avcodec_send_packet(state->codec, state->packet);
        av_packet_unref(state->packet);
        if (send_result < 0 && send_result != AVERROR(EAGAIN)) {
            print_ffmpeg_error("avcodec_send_packet", send_result);
            state->finished = true;
            return false;
        }
    }
}

bool VitaVideo::is_open() const {
    return info_.opened && state_ != nullptr;
}

bool VitaVideo::is_finished() const {
    const VideoState* state = static_cast<const VideoState*>(state_);
    return state == nullptr || state->finished;
}

const VideoInfo& VitaVideo::info() const {
    return info_;
}

bool VitaVideo::take_audio(std::int16_t* samples,
                           std::size_t sample_frame_capacity,
                           std::size_t& sample_frames) {
    sample_frames = 0;
    VideoState* state = static_cast<VideoState*>(state_);
    if (state == nullptr || samples == nullptr || sample_frame_capacity == 0 ||
        state->audio_fifo_frames == 0) {
        return false;
    }
    sample_frames = std::min(sample_frame_capacity, state->audio_fifo_frames);
    for (std::size_t i = 0; i < sample_frames; ++i) {
        samples[i * 2u] = state->audio_fifo[state->audio_fifo_read * 2u];
        samples[i * 2u + 1u] =
            state->audio_fifo[state->audio_fifo_read * 2u + 1u];
        state->audio_fifo_read = (state->audio_fifo_read + 1u) %
                                 kAudioFifoFrames;
    }
    state->audio_fifo_frames -= sample_frames;
    return sample_frames != 0;
}

bool VitaVideo::has_audio() const {
    const VideoState* state = static_cast<const VideoState*>(state_);
    return state != nullptr && state->audio_codec != nullptr &&
           state->audio_stream_index >= 0;
}

} // namespace nfsmw::vita
