// VideoToolbox's names for hle_movie_vt.h. No hardware decoder is behind them yet (MediaCodec goes in here): a session is never made.
#pragma once
#include "AudioToolbox/AudioToolbox.h"
typedef struct compat_cm *CMSampleBufferRef; typedef const struct compat_cm *CMVideoFormatDescriptionRef, *CMFormatDescriptionRef; typedef struct compat_vt *VTDecompressionSessionRef; typedef struct compat_cv *CVImageBufferRef, *CVPixelBufferRef; typedef uint32_t VTDecodeInfoFlags; typedef struct { int64_t value; int32_t timescale; uint32_t flags; int64_t epoch; } CMTime;
typedef void (*VTDecompressionOutputCallback)(void *, void *, OSStatus, VTDecodeInfoFlags, CVImageBufferRef, CMTime, CMTime); typedef struct { VTDecompressionOutputCallback decompressionOutputCallback; void *decompressionOutputRefCon; } VTDecompressionOutputCallbackRecord;
enum { kVTDecodeFrame_DoNotOutputFrame = 2, kVTVideoDecoderNotAvailableNowErr = -12913 };
static inline OSStatus VTDecompressionSessionDecodeFrame(VTDecompressionSessionRef s, CMSampleBufferRef b, uint32_t f, void *src, VTDecodeInfoFlags *i) { (void)s; (void)b; (void)f; (void)src; (void)i; return -1; }
static inline OSStatus VTDecompressionSessionCreate(CFAllocatorRef a, CMVideoFormatDescriptionRef f, CFDictionaryRef s, CFDictionaryRef d, const VTDecompressionOutputCallbackRecord *c, VTDecompressionSessionRef *o) { (void)a; (void)f; (void)s; (void)d; (void)c; *o = 0; return -1; }
