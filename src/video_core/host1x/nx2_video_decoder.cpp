// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <optional>
#include <set>
#include <string_view>

#include "common/logging.h"
#include "common/settings.h"
#include "video_core/host1x/ffmpeg.h"
#include "video_core/host1x/h264_packet.h"
#include "video_core/host1x/nx2_video_decoder.h"

#ifdef __ANDROID__
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#endif

extern "C" {
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#endif

#include <libswscale/swscale.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
}

namespace Tegra::Host1x {

namespace {

std::optional<NvdecCommon::VideoCodec> CodecFromMime(std::string_view mime) {
    if (mime.find("vp9") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::VP9;
    }
    if (mime.find("vp8") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::VP8;
    }
    // "video/av01" or "video/av1". FFmpeg decodes AV1 with libdav1d.
    if (mime.find("av01") != std::string_view::npos || mime.find("av1") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::AV1;
    }
    if (mime.find("avc") != std::string_view::npos || mime.find("264") != std::string_view::npos) {
        return NvdecCommon::VideoCodec::H264;
    }
    return std::nullopt;
}

#ifdef __ANDROID__

// The host's own decoder through MediaCodec, for codecs the bundled FFmpeg lacks (AV1: Switch 2
// movies are AV1 WebM). Pictures come out as NV12 FFmpeg frames, so rendering is unchanged.
class HostMediaDecoder {
public:
    explicit HostMediaDecoder(const char* mime) {
        codec = AMediaCodec_createDecoderByType(mime);
        if (codec == nullptr) {
            LOG_ERROR(HW_GPU, "nx2 video: the host has no {} decoder", mime);
            return;
        }
        AMediaFormat* format = AMediaFormat_new();
        AMediaFormat_setString(format, AMEDIAFORMAT_KEY_MIME, mime);
        // The stream's sequence header sets the real size; the decoder adapts to it.
        AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_WIDTH, 1920);
        AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_HEIGHT, 1080);
        AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_COLOR_FORMAT, ColorFormatYuv420Flexible);
        AMediaFormat_setInt32(format, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, 4 << 20);
        const media_status_t configured = AMediaCodec_configure(codec, format, nullptr, nullptr, 0);
        AMediaFormat_delete(format);
        if (configured != AMEDIA_OK || AMediaCodec_start(codec) != AMEDIA_OK) {
            LOG_ERROR(HW_GPU, "nx2 video: the host {} decoder failed to start ({})", mime,
                      static_cast<int>(configured));
            AMediaCodec_delete(codec);
            codec = nullptr;
            return;
        }
        char* name{};
        if (AMediaCodec_getName(codec, &name) == AMEDIA_OK) {
            LOG_INFO(HW_GPU, "nx2 video: {} decoded by the host's {}", mime, name);
            AMediaCodec_releaseName(codec, name);
        }
    }

    ~HostMediaDecoder() {
        if (codec != nullptr) {
            AMediaCodec_stop(codec);
            AMediaCodec_delete(codec);
        }
    }

    bool IsOpen() const {
        return codec != nullptr;
    }

    void Decode(std::span<const u8> data, u64 pts, std::vector<Nx2Picture>& pictures) {
        if (!Queue(data, pts, 0, pictures)) {
            return;
        }
        ++in_flight;
        Receive(pictures, 0);
        // The service decodes only when an input arrives: don't let the host's latency hold back
        // more than a couple of pictures, or a client that waits for one before sending more stops.
        if (in_flight > 2) {
            Receive(pictures, 20'000);
        }
    }

    void Drain(std::vector<Nx2Picture>& pictures) {
        if (Queue({}, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM, pictures)) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{1};
            while (!Receive(pictures, 10'000) && std::chrono::steady_clock::now() < deadline) {
            }
        }
        Reset();
    }

    void Reset() {
        if (codec != nullptr) {
            AMediaCodec_flush(codec);
        }
        in_flight = 0;
    }

private:
    static constexpr s32 ColorFormatYuv420Planar = 19;
    static constexpr s32 ColorFormatYuv420SemiPlanar = 21;
    static constexpr s32 ColorFormatYuv420Flexible = 0x7F420888;

    // android::MediaImage2, the layout Codec2 attaches to each output buffer as "image-data".
    struct MediaImage2 {
        struct Plane {
            u32 offset;
            s32 col_inc;
            s32 row_inc;
            u32 horiz_subsampling;
            u32 vert_subsampling;
        };
        u32 type;
        u32 num_planes;
        u32 width;
        u32 height;
        u32 bit_depth;
        u32 bit_depth_allocated;
        std::array<Plane, 4> planes;
    };

    bool Queue(std::span<const u8> data, u64 pts, u32 flags, std::vector<Nx2Picture>& pictures) {
        if (codec == nullptr) {
            return false;
        }
        ssize_t index = -1;
        for (int attempt = 0; attempt < 50 && index < 0; ++attempt) {
            index = AMediaCodec_dequeueInputBuffer(codec, 10'000);
            if (index < 0) {
                // Full: outputs must be taken for inputs to free up.
                Receive(pictures, 0);
            }
        }
        if (index < 0) {
            LOG_WARNING(HW_GPU, "nx2 video: the host decoder took no input for 500 ms");
            return false;
        }
        size_t capacity{};
        u8* buffer = AMediaCodec_getInputBuffer(codec, static_cast<size_t>(index), &capacity);
        size_t size = data.size();
        if (buffer == nullptr || size > capacity) {
            LOG_ERROR(HW_GPU, "nx2 video: {}-byte frame does not fit the host's {}-byte buffer",
                      size, capacity);
            size = 0;
        } else if (size != 0) {
            std::memcpy(buffer, data.data(), size);
        }
        AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0, size, pts, flags);
        return true;
    }

    /// Takes the decoded pictures; true once the end of stream came out.
    bool Receive(std::vector<Nx2Picture>& pictures, s64 timeout_us) {
        while (true) {
            AMediaCodecBufferInfo info{};
            const ssize_t index = AMediaCodec_dequeueOutputBuffer(codec, &info, timeout_us);
            if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED ||
                index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
                continue;
            }
            if (index < 0) {
                return false;
            }
            timeout_us = 0;
            if (info.size > 0) {
                in_flight = std::max(in_flight - 1, 0);
                size_t capacity{};
                const u8* buffer =
                    AMediaCodec_getOutputBuffer(codec, static_cast<size_t>(index), &capacity);
                AMediaFormat* format = AMediaCodec_getBufferFormat(codec, static_cast<size_t>(index));
                if (format == nullptr) {
                    format = AMediaCodec_getOutputFormat(codec);
                }
                if (buffer != nullptr && format != nullptr) {
                    Convert(buffer + info.offset, capacity - info.offset, format,
                            static_cast<u64>(info.presentationTimeUs), pictures);
                }
                if (format != nullptr) {
                    AMediaFormat_delete(format);
                }
            }
            AMediaCodec_releaseOutputBuffer(codec, static_cast<size_t>(index), false);
            if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) {
                return true;
            }
        }
    }

    void Convert(const u8* data, size_t size, AMediaFormat* format, u64 pts,
                 std::vector<Nx2Picture>& pictures) {
        s32 width{}, height{};
        AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_WIDTH, &width);
        AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_HEIGHT, &height);
        s32 left{}, top{}, right{}, bottom{};
        if (AMediaFormat_getRect(format, AMEDIAFORMAT_KEY_DISPLAY_CROP, &left, &top, &right,
                                 &bottom)) {
            width = right - left + 1;
            height = bottom - top + 1;
        }

        MediaImage2 image{};
        void* image_data{};
        size_t image_size{};
        if (AMediaFormat_getBuffer(format, "image-data", &image_data, &image_size) &&
            image_size >= sizeof(MediaImage2)) {
            std::memcpy(&image, image_data, sizeof(image));
        } else {
            // No layout attached: the classic YUV420 formats, with stride and slice height.
            s32 color{}, stride{}, slice{};
            AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_COLOR_FORMAT, &color);
            AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_STRIDE, &stride);
            AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_SLICE_HEIGHT, &slice);
            stride = stride > 0 ? stride : width + left;
            slice = slice > 0 ? slice : height + top;
            image.type = 1;
            image.num_planes = 3;
            image.bit_depth = 8;
            image.planes[0] = {0, 1, stride, 1, 1};
            const u32 chroma = static_cast<u32>(stride * slice);
            if (color == ColorFormatYuv420Planar) {
                image.planes[1] = {chroma, 1, stride / 2, 2, 2};
                image.planes[2] = {chroma + static_cast<u32>(stride / 2 * ((slice + 1) / 2)), 1,
                                   stride / 2, 2, 2};
            } else {
                image.planes[1] = {chroma, 2, stride, 2, 2};
                image.planes[2] = {chroma + 1, 2, stride, 2, 2};
            }
        }
        if (width <= 0 || height <= 0 || image.type != 1 || image.num_planes < 3 ||
            image.bit_depth != 8) {
            if (!warned_layout) {
                warned_layout = true;
                LOG_ERROR(HW_GPU, "nx2 video: unsupported host picture {}x{} type {} depth {}",
                          width, height, image.type, image.bit_depth);
            }
            return;
        }
        const auto& y = image.planes[0];
        const auto& u = image.planes[1];
        const auto& v = image.planes[2];
        const auto end = [&](const MediaImage2::Plane& p, s32 rows, s32 cols) {
            return p.offset + static_cast<s64>(rows - 1) * p.row_inc +
                   static_cast<s64>(cols - 1) * p.col_inc + 1;
        };
        const s32 chroma_w = (width + 1) / 2;
        const s32 chroma_h = (height + 1) / 2;
        const s32 cl = left / 2, ct = top / 2;
        if (static_cast<size_t>(end(y, top + height, left + width)) > size ||
            static_cast<size_t>(end(u, ct + chroma_h, cl + chroma_w)) > size ||
            static_cast<size_t>(end(v, ct + chroma_h, cl + chroma_w)) > size) {
            LOG_ERROR(HW_GPU, "nx2 video: host picture layout overruns its {}-byte buffer", size);
            return;
        }

        auto frame = std::make_shared<FFmpeg::Frame>();
        AVFrame* f = frame->GetFrame();
        f->format = AV_PIX_FMT_NV12;
        f->width = width;
        f->height = height;
        if (av_frame_get_buffer(f, 0) < 0) {
            return;
        }
        for (s32 row = 0; row < height; ++row) {
            const u8* src = data + y.offset + static_cast<s64>(top + row) * y.row_inc +
                            static_cast<s64>(left) * y.col_inc;
            u8* dst = f->data[0] + static_cast<s64>(row) * f->linesize[0];
            if (y.col_inc == 1) {
                std::memcpy(dst, src, static_cast<size_t>(width));
            } else {
                for (s32 x = 0; x < width; ++x) {
                    dst[x] = src[static_cast<s64>(x) * y.col_inc];
                }
            }
        }
        const bool interleaved = u.col_inc == 2 && v.col_inc == 2 && v.offset == u.offset + 1 &&
                                 u.row_inc == v.row_inc;
        for (s32 row = 0; row < chroma_h; ++row) {
            const u8* su = data + u.offset + static_cast<s64>(ct + row) * u.row_inc +
                           static_cast<s64>(cl) * u.col_inc;
            const u8* sv = data + v.offset + static_cast<s64>(ct + row) * v.row_inc +
                           static_cast<s64>(cl) * v.col_inc;
            u8* dst = f->data[1] + static_cast<s64>(row) * f->linesize[1];
            if (interleaved) {
                std::memcpy(dst, su, static_cast<size_t>(chroma_w) * 2);
            } else {
                for (s32 x = 0; x < chroma_w; ++x) {
                    dst[2 * x] = su[static_cast<s64>(x) * u.col_inc];
                    dst[2 * x + 1] = sv[static_cast<s64>(x) * v.col_inc];
                }
            }
        }
        pictures.push_back({static_cast<u32>(width), static_cast<u32>(height), pts,
                            std::move(frame)});
    }

    AMediaCodec* codec{};
    s32 in_flight{};
    bool warned_layout{};
};

#endif

} // namespace

bool IsH264Stream(std::span<const u8> data) {
    if (data.size() >= 4) {
        // Annex-B 3-byte start code: 00 00 01 <nal_header>
        if (data[0] == 0 && data[1] == 0 && data[2] == 1) {
            const u8 nal_type = data[3] & 0x1F;
            if ((data[3] & 0x80) == 0 && nal_type >= 1 && nal_type <= 23) {
                return true;
            }
        }
    }
    if (data.size() >= 5) {
        // Annex-B 4-byte start code: 00 00 00 01 <nal_header>
        if (data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 1) {
            const u8 nal_type = data[4] & 0x1F;
            if ((data[4] & 0x80) == 0 && nal_type >= 1 && nal_type <= 23) {
                return true;
            }
        }
        // avcC / MP4 length-prefixed NAL unit: [u32 be length] <nal_header>
        const u32 nalu_len = (static_cast<u32>(data[0]) << 24) |
                             (static_cast<u32>(data[1]) << 16) |
                             (static_cast<u32>(data[2]) << 8) |
                             static_cast<u32>(data[3]);
        if (nalu_len > 0 && nalu_len <= data.size() - 4) {
            const u8 nal_type = data[4] & 0x1F;
            if ((data[4] & 0x80) == 0 && nal_type >= 1 && nal_type <= 23) {
                return true;
            }
        }
    }
    if (data.size() >= 7) {
        // avcC configuration record: version=1, profile, compat, level, lengthSizeMinusOne | 0xFC, numSPS | 0xE0
        if (data[0] == 1 && (data[4] & 0xFC) == 0xFC && (data[5] & 0xE0) == 0xE0 && (data[5] & 0x1F) > 0) {
            return true;
        }
    }
    return false;
}

std::optional<Nx2VideoConfiguration> ParseNx2VideoConfiguration(std::span<const u8> configuration) {
    if (configuration.empty()) {
        return std::nullopt;
    }
    const auto name_end = std::find(configuration.begin(), configuration.end(), u8{});
    const std::string_view mime{reinterpret_cast<const char*>(configuration.data()),
                               static_cast<size_t>(name_end - configuration.begin())};
    if (const auto codec = CodecFromMime(mime)) {
        return Nx2VideoConfiguration{*codec, {}};
    }
    const auto prefix_size = [&](size_t offset) -> size_t {
        const auto remaining = configuration.subspan(offset);
        if (remaining.size() >= 4 && remaining[0] == 0 && remaining[1] == 0 &&
            remaining[2] == 0 && remaining[3] == 1) {
            return 4;
        }
        if (remaining.size() >= 3 && remaining[0] == 0 && remaining[1] == 0 && remaining[2] == 1) {
            return 3;
        }
        return 0;
    };
    bool has_sps{};
    bool has_pps{};
    for (size_t offset = 0; offset < configuration.size();) {
        const size_t prefix = prefix_size(offset);
        if (prefix == 0 || offset + prefix == configuration.size()) {
            return std::nullopt;
        }
        const size_t start = offset + prefix;
        size_t end = start + 1;
        while (end < configuration.size() && prefix_size(end) == 0) {
            ++end;
        }
        const u8 header = configuration[start];
        const u8 type = header & 0x1f;
        if ((header & 0x80) != 0 || (type != 7 && type != 8) ||
            end - start < (type == 7 ? 4U : 2U)) {
            return std::nullopt;
        }
        has_sps |= type == 7;
        has_pps |= type == 8;
        offset = end;
    }
    if (!has_sps || !has_pps) {
        return std::nullopt;
    }
    return Nx2VideoConfiguration{NvdecCommon::VideoCodec::H264, configuration};
}

struct Nx2VideoDecoder::Impl {
    std::vector<u8> configuration;
    NvdecCommon::VideoCodec codec{};
    std::optional<FFmpeg::Decoder> decoder;
    std::optional<FFmpeg::HardwareContext> hardware;
    std::optional<FFmpeg::DecoderContext> context;
    SwsContext* scaler{};
    bool open{};
    H264PacketConverter h264_packets;
    /// Timestamps of submitted frames not yet output. Frames copied back from a host GPU decoder
    /// lose theirs and take the earliest one instead.
    std::multiset<u64> pending_pts;
    std::vector<u8> packet; ///< FFmpeg reads up to AV_INPUT_BUFFER_PADDING_SIZE past the data
#ifdef __ANDROID__
    std::optional<HostMediaDecoder> host;
#endif

    ~Impl() {
        sws_freeContext(scaler);
        context.reset();
        hardware.reset();
    }

    void Receive(std::vector<Nx2Picture>& pictures) {
        while (auto frame = context->ReceiveFrame()) {
            const AVFrame* f = frame->GetFrame();
            const s64 stamp = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp
                                                                         : f->pts;
            u64 pts{};
            if (stamp != AV_NOPTS_VALUE) {
                pts = static_cast<u64>(stamp);
                if (const auto it = pending_pts.find(pts); it != pending_pts.end()) {
                    pending_pts.erase(it);
                }
            } else if (!pending_pts.empty()) {
                pts = *pending_pts.begin();
                pending_pts.erase(pending_pts.begin());
            }
            pictures.push_back({static_cast<u32>(f->width), static_cast<u32>(f->height), pts,
                                std::move(frame)});
        }
    }
};

Nx2VideoDecoder::Nx2VideoDecoder(std::span<const u8> configuration)
    : impl{std::make_unique<Impl>()} {
    impl->configuration.assign(configuration.begin(), configuration.end());
    const auto parsed = ParseNx2VideoConfiguration(impl->configuration);
    if (!parsed) {
        LOG_ERROR(HW_GPU, "nx2 video: unsupported {}-byte codec configuration", configuration.size());
        return;
    }
    impl->codec = parsed->codec;
#ifdef __ANDROID__
    if (parsed->codec == NvdecCommon::VideoCodec::AV1) {
        impl->host.emplace("video/av01");
        impl->open = impl->host->IsOpen();
        return;
    }
#endif
    impl->decoder.emplace(parsed->codec);
    if (impl->decoder->GetCodec() == nullptr) {
        LOG_ERROR(HW_GPU, "nx2 video: FFmpeg has no decoder for codec {}",
                  static_cast<u64>(parsed->codec));
        return;
    }
    impl->context.emplace(*impl->decoder);
    if (Settings::values.nvdec_emulation.GetValue() == Settings::NvdecEmulation::Gpu) {
        impl->hardware.emplace();
        impl->hardware->InitializeForDecoder(*impl->context, *impl->decoder);
    } else {
        // 2560x1440 VP9 movies decoded below 60 fps on one thread, and the client aborts when no
        // frame is ready. Frame threads add a few frames of latency, covered by the client's
        // queued inputs.
        AVCodecContext* codec_context = impl->context->GetCodecContext();
        codec_context->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
        codec_context->thread_count = 4;
    }
    impl->open = impl->context->OpenContext(*impl->decoder, parsed->extradata);
    LOG_INFO(HW_GPU, "nx2 video: decoder for codec {} ({} configuration bytes) {}",
             static_cast<u64>(parsed->codec), parsed->extradata.size(),
             impl->open ? "open" : "failed to open");
}

Nx2VideoDecoder::~Nx2VideoDecoder() = default;

bool Nx2VideoDecoder::IsOpen() const {
    return impl->open;
}

std::span<const u8> Nx2VideoDecoder::Configuration() const {
    return impl->configuration;
}

void Nx2VideoDecoder::Decode(std::span<const u8> data, u64 pts, std::vector<Nx2Picture>& pictures) {
    if (!impl->open || data.empty()) {
        return;
    }
#ifdef __ANDROID__
    if (impl->host) {
        impl->host->Decode(data, pts, pictures);
        return;
    }
#endif
    impl->packet.assign(data.size() + AV_INPUT_BUFFER_PADDING_SIZE, 0);
    std::memcpy(impl->packet.data(), data.data(), data.size());

    // Convert MP4/avcC length-prefixed NALUs to Annex-B start codes for FFmpeg if needed.
    if (impl->codec == NvdecCommon::VideoCodec::H264) {
        impl->h264_packets.Convert(std::span<u8>{impl->packet.data(), data.size()});
    }

    FFmpeg::Packet packet{std::span<const u8>{impl->packet.data(), data.size()}};
    packet.GetPacket()->pts = static_cast<s64>(pts);
    // Hidden VP9 frames never come out: keep the set from growing over a long movie.
    if (impl->pending_pts.size() >= 64) {
        impl->pending_pts.erase(impl->pending_pts.begin());
    }
    impl->pending_pts.insert(pts);
    impl->context->SendPacket(packet);
    impl->Receive(pictures);
}

void Nx2VideoDecoder::Drain(std::vector<Nx2Picture>& pictures) {
    if (!impl->open) {
        return;
    }
#ifdef __ANDROID__
    if (impl->host) {
        impl->host->Drain(pictures);
        return;
    }
#endif
    avcodec_send_packet(impl->context->GetCodecContext(), nullptr);
    impl->Receive(pictures);
    Reset();
}

void Nx2VideoDecoder::Reset() {
#ifdef __ANDROID__
    if (impl->host) {
        impl->host->Reset();
        return;
    }
#endif
    if (impl->open) {
        avcodec_flush_buffers(impl->context->GetCodecContext());
    }
    impl->pending_pts.clear();
}

void Nx2VideoDecoder::Render(const Nx2Picture& picture, Nx2PictureFormat format, u32 width,
                             u32 height, u64 pitch, u64 chroma_offset, std::span<u8> out) {
    const AVFrame* f = picture.frame->GetFrame();
    const u64 needed = format == Nx2PictureFormat::Nv12
                           ? chroma_offset + pitch * ((u64{height} + 1) / 2)
                           : pitch * height;
    if (width == 0 || height == 0 || out.size() < needed) {
        return;
    }
    const AVPixelFormat target = format == Nx2PictureFormat::Nv12    ? AV_PIX_FMT_NV12
                                 : format == Nx2PictureFormat::Rgba8 ? AV_PIX_FMT_RGBA
                                                                     : AV_PIX_FMT_BGRA;
    // Frames copied back from a host GPU decoder are already NV12. Copy them as they are:
    // FFmpeg 6.1's swscale leaves the chroma plane of an NV12 to NV12 copy at zero, which shows
    // the movies green.
    if (target == AV_PIX_FMT_NV12 && f->format == AV_PIX_FMT_NV12 &&
        static_cast<u32>(f->width) == width && static_cast<u32>(f->height) == height) {
        for (u32 y = 0; y < height; ++y) {
            std::memcpy(out.data() + y * pitch, f->data[0] + y * f->linesize[0], width);
        }
        for (u32 y = 0; y < (height + 1) / 2; ++y) {
            std::memcpy(out.data() + chroma_offset + y * pitch, f->data[1] + y * f->linesize[1],
                        width);
        }
        return;
    }
    impl->scaler = sws_getCachedContext(impl->scaler, f->width, f->height,
                                        static_cast<AVPixelFormat>(f->format),
                                        static_cast<int>(width), static_cast<int>(height), target,
                                        SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (impl->scaler == nullptr) {
        LOG_ERROR(HW_GPU, "nx2 video: cannot convert {} to {}",
                  av_get_pix_fmt_name(static_cast<AVPixelFormat>(f->format)),
                  av_get_pix_fmt_name(target));
        return;
    }
    if (format != Nx2PictureFormat::Nv12) {
        // The stream's matrix and range; untagged HD video is BT.709.
        int space = SWS_CS_ITU601;
        if (f->colorspace == AVCOL_SPC_BT709 ||
            (f->colorspace == AVCOL_SPC_UNSPECIFIED && f->height >= 720)) {
            space = SWS_CS_ITU709;
        } else if (f->colorspace == AVCOL_SPC_BT2020_NCL || f->colorspace == AVCOL_SPC_BT2020_CL) {
            space = SWS_CS_BT2020;
        }
        const int* coefficients = sws_getCoefficients(space);
        sws_setColorspaceDetails(impl->scaler, coefficients, f->color_range == AVCOL_RANGE_JPEG,
                                 coefficients, 1, 0, 1 << 16, 1 << 16);
    }
    std::array<u8*, 4> planes{out.data(), nullptr, nullptr, nullptr};
    std::array<int, 4> strides{static_cast<int>(pitch), 0, 0, 0};
    if (format == Nx2PictureFormat::Nv12) {
        planes[1] = out.data() + chroma_offset;
        strides[1] = static_cast<int>(pitch);
    }
    sws_scale(impl->scaler, f->data, f->linesize, 0, f->height, planes.data(), strides.data());
}

} // namespace Tegra::Host1x
