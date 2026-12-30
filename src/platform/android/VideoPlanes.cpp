#include <multiplayer/platform/android/VideoPlanes.hpp>

#include <arm_neon.h>

namespace multiplayer::platform::android
{
    namespace
    {
        /// @param plane Component view from MediaCodec.
        /// @param width Visible samples on a row.
        /// @param height Visible rows.
        /// @return True if each sample lies inside the mapping.
        bool Covers(const Plane& plane, int width, int height)
        {
            const auto line = (width - 1) * plane.Pixel + 1;
            return plane.Data && plane.Row >= line && plane.Size >= static_cast<std::size_t>(height - 1) * plane.Row + line;
        }

        /// @param plane Chroma plane, planar or interleaved.
        /// @param x First chroma column.
        /// @param y Chroma row.
        /// @return Eight neighboring samples, without reading a byte past the last sample on NV12 or NV21.
        uint8x8_t Chroma(const Plane& plane, int x, int y)
        {
            const auto* data = plane.Data + static_cast<std::size_t>(y) * plane.Row + x * plane.Pixel;
            if (plane.Pixel == 1)
                return vld1_u8(data);
            return { data[0], data[2], data[4], data[6], data[8], data[10], data[12], data[14] };
        }

        /// @param values Unsigned digital samples.
        /// @param center Black or neutral point.
        /// @return Signed samples around the specified point.
        int16x8_t Shift(uint8x8_t values, std::uint8_t center)
        {
            return vreinterpretq_s16_u16(vsubl_u8(values, vdup_n_u8(center)));
        }

        /// @param luma Scaled luminance.
        /// @param delta Chroma contribution at the same binary scale.
        /// @return Saturated display component.
        uint8x8_t Display(int16x8_t luma, int16x8_t delta)
        {
            return vqrshrun_n_s16(vqaddq_s16(luma, delta), 6);
        }
    }

    bool VideoPlanes::Convert(ShareQuality quality, std::vector<std::byte>& bgra) const
    {
        if (!quality.IsValid() || Luma.Pixel != 1 || (Blue.Pixel != 1 && Blue.Pixel != 2) || Red.Pixel != Blue.Pixel ||
            !Covers(Luma, quality.Width, quality.Height) || !Covers(Blue, quality.Width / 2, quality.Height / 2) || !Covers(Red, quality.Width / 2, quality.Height / 2))
            return false;
        // Six fractional bits keep the chroma products in signed 16 bits. Saturation handles over-range input.
        const auto yScale = static_cast<std::int16_t>(Full ? 64 : 75);
        const auto bScale = static_cast<std::int16_t>(Full ? 113 : 129) + (HD ? 6 : 0);
        const auto redScale = static_cast<std::int16_t>(Full ? 90 : 102) + (HD ? 12 : 0);
        const auto greenBlue = static_cast<std::int16_t>(Full ? -22 : -25) + (HD ? 11 : 0);
        const auto greenRed = static_cast<std::int16_t>(Full ? -46 : -52) + (HD ? 18 : 0);
        bgra.resize(static_cast<std::size_t>(quality.Width) * quality.Height * 4);
        auto* target = reinterpret_cast<std::uint8_t*>(bgra.data());
        for (int y = 0; y < quality.Height; y += 2)
        {
            for (int x = 0; x < quality.Width; x += 16)
            {
                const auto u = Shift(Chroma(Blue, x / 2, y / 2), 128);
                const auto v = Shift(Chroma(Red, x / 2, y / 2), 128);
                const auto b = vmulq_n_s16(u, bScale);
                const auto r = vmulq_n_s16(v, redScale);
                const auto g = vmlaq_n_s16(vmulq_n_s16(u, greenBlue), v, greenRed);
                const auto blue = vzipq_s16(b, b);
                const auto red = vzipq_s16(r, r);
                const auto green = vzipq_s16(g, g);
                for (int row = y; row < y + 2; ++row)
                {
                    const auto* line = Luma.Data + static_cast<std::size_t>(row) * Luma.Row + x;
                    for (int half = 0; half < 2; ++half)
                    {
                        const auto light = vmulq_n_s16(Shift(vld1_u8(line + half * 8), Full ? 0 : 16), yScale);
                        uint8x8x4_t output;
                        output.val[0] = Display(light, blue.val[half]);
                        output.val[1] = Display(light, green.val[half]);
                        output.val[2] = Display(light, red.val[half]);
                        output.val[3] = vdup_n_u8(255);
                        vst4_u8(target + (row * quality.Width + x + half * 8) * 4, output);
                    }
                }
            }
        }
        return true;
    }
}
