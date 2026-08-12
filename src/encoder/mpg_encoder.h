#pragma once
#include <stdint.h>
#include <stddef.h>
#include "mpg_bitwriter.h"
#include "mpg_headers_write.h"
#include "mpg_macroblock_encode.h"
#include "../common/mpg_tables.h"
#include "../mpg_config.h"

/*
 * Header-only. Top-level intra-only MPEG-1 encoder: sequence_header +
 * group_of_pictures_header + picture_header + one slice per macroblock
 * row, ISO/IEC 11172-2 clause 2.4.3. See docs/scope.md's Encoder section
 * for why this is intra-only at all (no motion estimation - a deliberate,
 * documented scope decision, not a missing feature).
 *
 * Unlike Decoder<Allocator> (decoder/mpg_decoder.h), this class holds *no*
 * picture buffer and needs no Allocator template parameter at all: MPEG-1
 * intra macroblocks have no spatial prediction (docs/scope.md's Phase A
 * section) and this encoder never reconstructs a picture to predict a
 * later one from (there is no later one to predict, and no rate-control
 * feedback loop yet either - see the same section's "open decisions").
 * Every macroblock is encoded directly from the caller's own source
 * planes into the output bitstream, with only a few bytes of per-slice
 * state (the three DC predictors) threaded through - no heap allocation
 * anywhere in this class, matching this library's decode-side hot-path
 * philosophy even more literally than the decoder itself needs to.
 *
 * Every encodePicture() call writes a complete, independently-decodable
 * unit (its own sequence_header/group_of_pictures_header/picture_header,
 * not just resent on the first call) - see mpg_headers_write.h's file
 * comment for why.
 */

namespace tinympg {

/// Outcome of one Encoder::encodePicture() call.
enum class EncodeStatus {
  kOk,            ///< dst now holds a complete encoded picture
  kInvalidSize,   ///< width/height weren't set, aren't multiples of 16, or exceed maxWidth()/maxHeight()
  kInvalidQp,     ///< quantizer_scale wasn't set (via setQp()) or is out of MPEG-1's 1..31 range
  kBufferTooSmall,  ///< dst didn't have room for the encoded picture
};

/**
 * Intra-only MPEG-1 (Phase 1 encoder, see docs/scope.md) encoder: call
 * setSize()/setQp() once, then encodePicture() once per picture (or once
 * total, for the "compress a single image" use case README.md mentions).
 * Not templated on Allocator - see this file's own comment for why there
 * is nothing here for one to allocate; a future phase adding RGB/YUV422
 * source convenience overloads (mirroring TinyH264Encoder's own) would be
 * the first thing that might need one, for conversion scratch buffers.
 */
class Encoder {
 public:
  /**
   * Sets the picture dimensions every subsequent encodePicture() call
   * uses. Must each be a multiple of 16 (no edge-padding/cropping support
   * yet, matching TinyH264Encoder's own first-cut restriction) and not
   * exceed maxWidth()/maxHeight(). Returns false (and leaves the previous
   * size, if any, in effect) if either check fails.
   */
  bool setSize(int width, int height) {
    if (width <= 0 || height <= 0) return false;
    if ((width % 16) != 0 || (height % 16) != 0) return false;
    if (width > maxWidth_ || height > maxHeight_) return false;
    width_ = width;
    height_ = height;
    mbWidth_ = width / 16;
    mbHeight_ = height / 16;
    return true;
  }
  int width() const { return width_; }
  int height() const { return height_; }

  /**
   * Overrides the MPG_MAX_WIDTH/MPG_MAX_HEIGHT compile-time defaults
   * (mpg_config.h) for this Encoder instance's own sanity bound on
   * setSize() - this class holds no picture buffer, so unlike
   * Decoder::setMaxDimension() there's no allocation-ceiling behind this,
   * just an upper limit on what setSize() will accept.
   */
  void setMaxDimension(int maxWidth, int maxHeight) {
    maxWidth_ = maxWidth;
    maxHeight_ = maxHeight;
  }
  int maxWidth() const { return maxWidth_; }
  int maxHeight() const { return maxHeight_; }

  /**
   * Sets quantizer_scale (1..31, lower = higher quality/larger output),
   * applied uniformly across the whole picture - no per-macroblock
   * adaptation and no rate control (target-bitrate mode) in this phase,
   * see docs/scope.md's Encoder section. Returns false (and leaves the
   * previous value, if any, in effect) if out of range.
   */
  bool setQp(int qscale) {
    if (qscale < 1 || qscale > 31) return false;
    qscale_ = qscale;
    return true;
  }
  int qp() const { return qscale_; }

  /**
   * Sets frame_rate_code (Table 6-4) from a whole-number fps value -
   * only the common integer rates (24/25/30/50/60) map to their own
   * code; anything else falls back to 25 (code 3), the same "pick a
   * reasonable default rather than reject" spirit as this file's header-
   * writing placeholders (see mpg_headers_write.h). Purely cosmetic for
   * this encoder's own output (nothing here paces encodePicture() calls
   * to match it) - real-time pacing is the caller's responsibility, same
   * as TinyH264Encoder.
   */
  void setFrameRate(int fps) {
    switch (fps) {
      case 24: frameRateCode_ = 2; break;
      case 25: frameRateCode_ = 3; break;
      case 30: frameRateCode_ = 5; break;
      case 50: frameRateCode_ = 6; break;
      case 60: frameRateCode_ = 8; break;
      default: frameRateCode_ = 3; break;
    }
  }

  /**
   * Encodes one I-picture from raw YUV 4:2:0 planar source data (three
   * separate planes/strides, matching TinyMPGDecoder's own y()/u()/v()
   * convention) into `dst`. Requires a prior successful setSize()/setQp()
   * call. Returns kOk (with the encoded byte count in `*bytesWritten`) or
   * a specific failure reason (see EncodeStatus) - `dst` should not be
   * treated as valid/usable on anything but kOk, the same "nothing usable
   * on failure" convention TinyH264Encoder's 0-return uses, just spelled
   * out as an enum instead of overloading a size_t.
   */
  EncodeStatus encodePicture(const uint8_t* srcY, int srcStrideY, const uint8_t* srcU,
                              const uint8_t* srcV, int srcStrideC, uint8_t* dst,
                              size_t dstCapacity, size_t* bytesWritten) {
    *bytesWritten = 0;
    if (width_ <= 0 || height_ <= 0) return EncodeStatus::kInvalidSize;
    if (qscale_ <= 0) return EncodeStatus::kInvalidQp;

    BitWriter bw(dst, dstCapacity);
    writeSequenceHeader(bw, width_, height_, aspectRatioCode_, frameRateCode_);
    writeGroupOfPicturesHeader(bw);
    writePictureHeader(bw);

    for (int mbY = 0; mbY < mbHeight_; mbY++) {
      bw.startCode((uint8_t)(1 + mbY));  // slice_start_code: one slice per macroblock row
      bw.u((uint32_t)qscale_, 5);        // quantizer_scale
      bw.flag(false);                    // extra_bit_slice: none

      int32_t lastDc[3] = {128, 128, 128};  // reset per slice, clause 2.4.3.7
      for (int mbX = 0; mbX < mbWidth_; mbX++) {
        bw.writeVlc(kMbAddrIncCode[0], kMbAddrIncBits[0]);  // macroblock_address_increment = 1 (no gap)
        bw.flag(true);  // macroblock_type: intra, no quant change (fixed qscale for the whole picture)
        encodeIntraMacroblock(bw, srcY, srcStrideY, srcU, srcV, srcStrideC, mbX, mbY,
                               lastDc, kDefaultIntraMatrix, qscale_);
      }
    }
    bw.byteAlign();

    if (bw.error()) return EncodeStatus::kBufferTooSmall;
    *bytesWritten = bw.bytesWritten();
    return EncodeStatus::kOk;
  }

 private:
  int width_ = 0, height_ = 0;
  int mbWidth_ = 0, mbHeight_ = 0;
  int maxWidth_ = MPG_MAX_WIDTH;
  int maxHeight_ = MPG_MAX_HEIGHT;
  int qscale_ = 0;
  uint8_t aspectRatioCode_ = 1;  // square pixels, no aspect correction
  uint8_t frameRateCode_ = 3;    // 25fps default, see setFrameRate()
};

}  // namespace tinympg
