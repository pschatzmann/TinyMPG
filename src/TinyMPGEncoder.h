#pragma once
#include "encoder/mpg_encoder.h"

/*
 * TinyMPGEncoder: a minimal, header-only intra-only MPEG-1 (ISO/IEC
 * 11172-2) video encoder for microcontrollers, Phase 1 (I-picture only,
 * see docs/scope.md's Encoder section - no motion estimation, a
 * deliberate scope decision). This is the public-facing API, in the same
 * `tinympg` namespace as everything under encoder/mpg_*.h.
 *
 * Usage:
 *   using namespace tinympg;
 *
 *   TinyMPGEncoder encoder;
 *   encoder.setSize(176, 144);  // must be a multiple of 16
 *   encoder.setQp(8);           // 1-31, lower = higher quality/larger output
 *   uint8_t bitstream[65536];
 *   size_t n = encoder.encodeFrame(y, u, v, bitstream, sizeof(bitstream));
 *   if (n == 0) { ... }  // see encoder.lastStatus() for why
 *   // bitstream[0..n) is a complete, independently-decodable MPEG-1
 *   // elementary stream picture (sequence_header + group_of_pictures_
 *   // header + picture_header + slices) - decodable by TinyMPGDecoder,
 *   // ffmpeg, or any conformant MPEG-1 decoder.
 *
 * No Allocator template parameter - see encoder/mpg_encoder.h's file
 * comment for why an intra-only encoder needs no picture buffer at all.
 */

namespace tinympg {

/**
 * Public-facing encoder API: wraps the internal Encoder (see
 * encoder/mpg_encoder.h) behind a size_t-return, TinyH264Encoder-shaped
 * interface (encodeFrame() returning 0 on failure, nothing usable in
 * `dst` in that case) rather than exposing EncodeStatus directly on the
 * hot path - lastStatus() is there for callers that want the specific
 * reason.
 * @note: the Allocator template parameter is unused in this intra-only encoder,
 * but is kept for API symmetry with TinyMPGDecoder and future expansion
 */
template <typename Allocator = StdAllocator<uint8_t>>
class TinyMPGEncoder {
 public:
  /// See Encoder::setSize() - must be called (successfully) before
  /// encodeFrame().
  bool setSize(int width, int height) {
    return encoder_.setSize(width, height);
  }
  int width() const { return encoder_.width(); }
  int height() const { return encoder_.height(); }

  /// See Encoder::setMaxDimension().
  void setMaxDimension(int maxWidth, int maxHeight) {
    encoder_.setMaxDimension(maxWidth, maxHeight);
  }
  int maxWidth() const { return encoder_.maxWidth(); }
  int maxHeight() const { return encoder_.maxHeight(); }

  /// See Encoder::setQp() - must be called (successfully) before encodeFrame().
  bool setQp(int qscale) { return encoder_.setQp(qscale); }
  int qp() const { return encoder_.qp(); }

  /// See Encoder::setFrameRate().
  void setFrameRate(int fps) { encoder_.setFrameRate(fps); }

  /**
   * Encodes one picture from raw YUV 4:2:0 planar source data into `dst`.
   * Returns the number of bytes written, or 0 on failure (setSize()/
   * setQp() never called or rejected, or `dst` too small) - check
   * lastStatus() for which. Nothing usable is written to `dst` on
   * failure, same convention as TinyH264Encoder::encodeFrame().
   */
  size_t encodeFrame(const uint8_t* srcY, const uint8_t* srcU,
                     const uint8_t* srcV, uint8_t* dst, size_t dstCapacity) {
    int strideY = encoder_.width();
    int strideC = encoder_.width() / 2;
    return encodeFrameExplicit(srcY, strideY, srcU, srcV, strideC, dst,
                               dstCapacity);
  }

  /**
   * Explicit-stride counterpart of encodeFrame(), for source planes with
   * row padding (e.g. a camera driver's own buffer layout) instead of
   * tightly-packed rows.
   */
  size_t encodeFrameExplicit(const uint8_t* srcY, int srcStrideY,
                             const uint8_t* srcU, const uint8_t* srcV,
                             int srcStrideC, uint8_t* dst, size_t dstCapacity) {
    size_t n = 0;
    lastStatus_ = encoder_.encodePicture(srcY, srcStrideY, srcU, srcV,
                                         srcStrideC, dst, dstCapacity, &n);
    return lastStatus_ == EncodeStatus::kOk ? n : 0;
  }

  /// The EncodeStatus of the most recent encodeFrame()/encodeFrameExplicit()
  /// call.
  EncodeStatus lastStatus() const { return lastStatus_; }

 private:
  Encoder encoder_;
  EncodeStatus lastStatus_ = EncodeStatus::kInvalidSize;
};

}  // namespace tinympg
