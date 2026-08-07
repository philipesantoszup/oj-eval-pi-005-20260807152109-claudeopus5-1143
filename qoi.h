#ifndef QOI_FORMAT_CODEC_QOI_H_
#define QOI_FORMAT_CODEC_QOI_H_

#include "utils.h"

constexpr uint8_t QOI_OP_INDEX_TAG = 0x00;
constexpr uint8_t QOI_OP_DIFF_TAG  = 0x40;
constexpr uint8_t QOI_OP_LUMA_TAG  = 0x80;
constexpr uint8_t QOI_OP_RUN_TAG   = 0xc0; 
constexpr uint8_t QOI_OP_RGB_TAG   = 0xfe;
constexpr uint8_t QOI_OP_RGBA_TAG  = 0xff;
constexpr uint8_t QOI_PADDING[8] = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u};
constexpr uint8_t QOI_MASK_2 = 0xc0;

/// maximum number of pixels that can be repeated by a single QOI_OP_RUN
constexpr int QOI_RUN_MAX = 62;
/// number of entries of the running array of previously seen pixels
constexpr int QOI_HISTORY_SIZE = 64;
/// only images with less than this number of pixels are considered valid
constexpr uint64_t QOI_PIXELS_MAX = 400000000ull;

/**
 * @brief speed up the byte-wise stream helpers of utils.h
 *
 * The helpers of `utils.h` transfer a single byte per call, so the default tie
 * between std::cin and std::cout would flush the output on every single input
 * byte. Untying them once turns the codec from quadratic-looking syscall
 * behaviour into plain buffered I/O.
 */
inline void QoiUntieStreams() {
    std::cin.tie(nullptr);
}

/**
 * @brief encode the raw pixel data of an image to qoi format.
 *
 * @param[in] width image width in pixels
 * @param[in] height image height in pixels
 * @param[in] channels number of color channels, 3 = RGB, 4 = RGBA
 * @param[in] colorspace image color space, 0 = sRGB with linear alpha, 1 = all channels linear
 *
 * @return bool true if it is a valid qoi format image, false otherwise
 */
bool QoiEncode(uint32_t width, uint32_t height, uint8_t channels, uint8_t colorspace = 0);

/**
 * @brief decode the qoi format of an image to raw pixel data
 *
 * @param[out] width image width in pixels
 * @param[out] height image height in pixels
 * @param[out] channels number of color channels, 3 = RGB, 4 = RGBA
 * @param[out] colorspace image color space, 0 = sRGB with linear alpha, 1 = all channels linear
 *
 * @return bool true if it is a valid qoi format image, false otherwise
 */
bool QoiDecode(uint32_t &width, uint32_t &height, uint8_t &channels, uint8_t &colorspace);


bool QoiEncode(uint32_t width, uint32_t height, uint8_t channels, uint8_t colorspace) {

    // reject the images whose description does not fit the qoi format
    if (width == 0u || height == 0u || channels < 3u || channels > 4u || colorspace > 1u ||
        1ull * width * height > QOI_PIXELS_MAX) {
        return false;
    }

    QoiUntieStreams();

    // qoi-header part

    // write magic bytes "qoif"
    QoiWriteChar('q');
    QoiWriteChar('o');
    QoiWriteChar('i');
    QoiWriteChar('f');
    // write image width
    QoiWriteU32(width);
    // write image height
    QoiWriteU32(height);
    // write channel number
    QoiWriteU8(channels);
    // write color space specifier
    QoiWriteU8(colorspace);

    /* qoi-data part */
    int run = 0;
    uint64_t px_num = 1ull * width * height;

    uint8_t history[QOI_HISTORY_SIZE][4];
    memset(history, 0, sizeof(history));

    uint8_t r, g, b, a;
    a = 255u;
    uint8_t pre_r, pre_g, pre_b, pre_a;
    pre_r = 0u;
    pre_g = 0u;
    pre_b = 0u;
    pre_a = 255u;

    for (uint64_t i = 0; i < px_num; ++i) {
        r = QoiReadU8();
        g = QoiReadU8();
        b = QoiReadU8();
        if (channels == 4) a = QoiReadU8();

        if (r == pre_r && g == pre_g && b == pre_b && a == pre_a) {
            // QOI_OP_RUN: the current pixel repeats the previous one
            ++run;
            if (run == QOI_RUN_MAX || i + 1 == px_num) {
                QoiWriteU8(QOI_OP_RUN_TAG | static_cast<uint8_t>(run - 1));
                run = 0;
            }
        } else {
            // an interrupted run has to be flushed before the current pixel
            if (run > 0) {
                QoiWriteU8(QOI_OP_RUN_TAG | static_cast<uint8_t>(run - 1));
                run = 0;
            }

            int index = QoiColorHash(r, g, b, a);
            if (history[index][0] == r && history[index][1] == g &&
                history[index][2] == b && history[index][3] == a) {
                // QOI_OP_INDEX: the pixel is already in the history table
                QoiWriteU8(QOI_OP_INDEX_TAG | static_cast<uint8_t>(index));
            } else {
                history[index][0] = r;
                history[index][1] = g;
                history[index][2] = b;
                history[index][3] = a;

                if (a != pre_a) {
                    // QOI_OP_RGBA: the alpha channel changed, all channels are stored
                    QoiWriteU8(QOI_OP_RGBA_TAG);
                    QoiWriteU8(r);
                    QoiWriteU8(g);
                    QoiWriteU8(b);
                    QoiWriteU8(a);
                } else {
                    // the differences wrap around, i.e. they are taken modulo 256
                    int dr = static_cast<int8_t>(r - pre_r);
                    int dg = static_cast<int8_t>(g - pre_g);
                    int db = static_cast<int8_t>(b - pre_b);
                    int dr_dg = static_cast<int8_t>(dr - dg);
                    int db_dg = static_cast<int8_t>(db - dg);

                    if (dr >= -2 && dr <= 1 && dg >= -2 && dg <= 1 && db >= -2 && db <= 1) {
                        // QOI_OP_DIFF: small differences to the previous pixel
                        QoiWriteU8(QOI_OP_DIFF_TAG | static_cast<uint8_t>((dr + 2) << 4) |
                                   static_cast<uint8_t>((dg + 2) << 2) |
                                   static_cast<uint8_t>(db + 2));
                    } else if (dg >= -32 && dg <= 31 && dr_dg >= -8 && dr_dg <= 7 &&
                               db_dg >= -8 && db_dg <= 7) {
                        // QOI_OP_LUMA: green difference plus the two relative differences
                        QoiWriteU8(QOI_OP_LUMA_TAG | static_cast<uint8_t>(dg + 32));
                        QoiWriteU8(static_cast<uint8_t>((dr_dg + 8) << 4) |
                                   static_cast<uint8_t>(db_dg + 8));
                    } else {
                        // QOI_OP_RGB: the three color channels are stored verbatim
                        QoiWriteU8(QOI_OP_RGB_TAG);
                        QoiWriteU8(r);
                        QoiWriteU8(g);
                        QoiWriteU8(b);
                    }
                }
            }
        }

        pre_r = r;
        pre_g = g;
        pre_b = b;
        pre_a = a;
    }

    // qoi-padding part
    for (int i = 0; i < sizeof(QOI_PADDING) / sizeof(QOI_PADDING[0]); ++i) {
        QoiWriteU8(QOI_PADDING[i]);
    }

    return true;
}

bool QoiDecode(uint32_t &width, uint32_t &height, uint8_t &channels, uint8_t &colorspace) {

    QoiUntieStreams();

    char c1 = QoiReadChar();
    char c2 = QoiReadChar();
    char c3 = QoiReadChar();
    char c4 = QoiReadChar();
    if (c1 != 'q' || c2 != 'o' || c3 != 'i' || c4 != 'f') {
        return false;
    }

    // read image width
    width = QoiReadU32();
    // read image height
    height = QoiReadU32();
    // read channel number
    channels = QoiReadU8();
    // read color space specifier
    colorspace = QoiReadU8();

    // reject the headers that do not describe a valid qoi image
    if (width == 0u || height == 0u || channels < 3u || channels > 4u || colorspace > 1u ||
        1ull * width * height > QOI_PIXELS_MAX) {
        return false;
    }

    int run = 0;
    uint64_t px_num = 1ull * width * height;

    uint8_t history[QOI_HISTORY_SIZE][4];
    memset(history, 0, sizeof(history));

    uint8_t r, g, b, a;
    a = 255u;
    r = 0u;
    g = 0u;
    b = 0u;

    for (uint64_t i = 0; i < px_num; ++i) {

        // a truncated stream cannot describe the announced amount of pixels
        if (!std::cin) return false;

        if (run > 0) {
            // the pixel is still repeated by the pending QOI_OP_RUN
            --run;
        } else {
            uint8_t tag = QoiReadU8();
            if (tag == QOI_OP_RGB_TAG) {
                r = QoiReadU8();
                g = QoiReadU8();
                b = QoiReadU8();
            } else if (tag == QOI_OP_RGBA_TAG) {
                r = QoiReadU8();
                g = QoiReadU8();
                b = QoiReadU8();
                a = QoiReadU8();
            } else if ((tag & QOI_MASK_2) == QOI_OP_INDEX_TAG) {
                int index = tag & 0x3f;
                r = history[index][0];
                g = history[index][1];
                b = history[index][2];
                a = history[index][3];
            } else if ((tag & QOI_MASK_2) == QOI_OP_DIFF_TAG) {
                r += ((tag >> 4) & 0x03) - 2;
                g += ((tag >> 2) & 0x03) - 2;
                b += (tag & 0x03) - 2;
            } else if ((tag & QOI_MASK_2) == QOI_OP_LUMA_TAG) {
                uint8_t rest = QoiReadU8();
                int dg = (tag & 0x3f) - 32;
                r += dg - 8 + ((rest >> 4) & 0x0f);
                g += dg;
                b += dg - 8 + (rest & 0x0f);
            } else {  // (tag & QOI_MASK_2) == QOI_OP_RUN_TAG
                run = tag & 0x3f;
            }

            int index = QoiColorHash(r, g, b, a);
            history[index][0] = r;
            history[index][1] = g;
            history[index][2] = b;
            history[index][3] = a;
        }

        QoiWriteU8(r);
        QoiWriteU8(g);
        QoiWriteU8(b);
        if (channels == 4) QoiWriteU8(a);
    }

    bool valid = true;
    for (int i = 0; i < sizeof(QOI_PADDING) / sizeof(QOI_PADDING[0]); ++i) {
        if (QoiReadU8() != QOI_PADDING[i]) valid = false;
    }
    // a truncated stream can never be a valid qoi image
    if (!std::cin) valid = false;

    return valid;
}

#endif // QOI_FORMAT_CODEC_QOI_H_
