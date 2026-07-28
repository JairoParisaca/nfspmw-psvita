#pragma once

#include <cstddef>
#include <cstdint>

namespace nfsmw::vita {

struct VideoInfo {
    bool opened = false;
    bool language_fallback = false;
    std::uint32_t source_width = 0;
    std::uint32_t source_height = 0;
    std::uint32_t frame_count = 0;
    std::uint32_t frame_rate_num = 0;
    std::uint32_t frame_rate_den = 1;
    char language_id[20]{};
    char path[160]{};
};

// Small pull-based player for the Vita-compatible movie files generated from
// the original EA VP6 assets. The port keeps the source movies external at
// ux0:/data/nfsmw/MOVIES and plays the supplied AVI/VP60 stream there.
class VitaVideo final {
public:
    VitaVideo();
    ~VitaVideo();

    VitaVideo(const VitaVideo&) = delete;
    VitaVideo& operator=(const VitaVideo&) = delete;

    // Opens the EA logo using the selected language and English fallback.
    bool open_ealogo(const char* language_id);

    // Opens a named movie such as "ealogo", "psa" or "attract_movie".
    // Converted .avi files are preferred; .vp6 remains a diagnostic fallback
    // and is not expected to decode on a stock VitaSDK build.
    bool open_movie(const char* movie_name, const char* language_id);
    void close();

    // Converts the next decoded frame to RGBA8888. Returns false only when
    // the movie has ended or decoding failed. The caller controls the output
    // size; this lets the Vita path preserve the source aspect ratio.
    bool decode_next(std::uint32_t* rgba, std::size_t pixel_capacity,
                     std::uint32_t output_width,
                     std::uint32_t output_height);

    // Retrieves interleaved signed 16-bit stereo samples decoded from the
    // movie's audio stream. sample_frames is measured per channel, matching
    // the length passed to sceAudioOutOpenPort. The function is non-blocking;
    // it returns false when the internal audio queue is temporarily empty.
    bool take_audio(std::int16_t* samples, std::size_t sample_frame_capacity,
                    std::size_t& sample_frames);

    bool has_audio() const;

    bool is_open() const;
    bool is_finished() const;
    const VideoInfo& info() const;

private:
    void* state_ = nullptr;
    VideoInfo info_{};
};

} // namespace nfsmw::vita
