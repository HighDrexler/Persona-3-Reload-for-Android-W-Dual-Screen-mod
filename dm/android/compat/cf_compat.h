// CoreFoundation, as far as the portable sources use it: a CFStringRef here is a C string, there is no app bundle to read keys from, and the time zone is Android's.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef const void *CFTypeRef; typedef const char *CFStringRef; typedef const struct compat_cf *CFBundleRef, *CFDictionaryRef, *CFNumberRef, *CFURLRef, *CFAllocatorRef, *CFDataRef, *CFArrayRef, *CFBooleanRef, *CFErrorRef; typedef struct compat_cf *CFMutableDictionaryRef;
typedef const char *CFTimeZoneRef; typedef long CFIndex; typedef unsigned long CFTypeID, CFOptionFlags; typedef unsigned CFStringEncoding; typedef unsigned char Boolean; typedef double CFTimeInterval, CFAbsoluteTime;
typedef uint8_t UInt8; typedef uint16_t UInt16; typedef uint32_t UInt32; typedef int16_t SInt16; typedef int32_t SInt32, OSStatus; typedef float Float32; typedef double Float64; typedef int64_t SInt64; typedef uint64_t UInt64; typedef uint32_t OSType;
#define noErr 0
#define kCFStringEncodingUTF8 0x08000100
#define CFSTR(s) ((CFStringRef)(s))
static inline void CFRelease(CFTypeRef o) { (void)o; }
static inline CFTypeRef CFRetain(CFTypeRef o) { return o; }
static inline CFTypeID CFGetTypeID(CFTypeRef o) { (void)o; return 7; }
static inline CFTypeID CFStringGetTypeID(void) { return 7; }
static inline Boolean CFStringGetCString(CFStringRef s, char *b, CFIndex n, CFStringEncoding e) { (void)e; if (!s || (size_t)n <= strlen(s)) return 0; strcpy(b, s); return 1; }
CFStringRef CFStringCreateWithCString(CFAllocatorRef a, const char *s, CFStringEncoding e);   // kept for the process's life: the few callers are one-time
static inline CFBundleRef CFBundleGetMainBundle(void) { return 0; }
static inline CFTypeRef CFBundleGetValueForInfoDictionaryKey(CFBundleRef b, CFStringRef k) { (void)b; (void)k; return 0; }
CFTimeZoneRef CFTimeZoneCopySystem(void);
static inline CFTimeZoneRef CFTimeZoneCreateWithName(CFAllocatorRef a, CFStringRef n, Boolean abbr) { (void)a; (void)abbr; return n && *n ? n : 0; }
static inline CFStringRef CFTimeZoneGetName(CFTimeZoneRef z) { return z; }
static inline CFURLRef CFURLCreateFromFileSystemRepresentation(CFAllocatorRef a, const UInt8 *p, CFIndex n, Boolean dir) { (void)a; (void)p; (void)n; (void)dir; return 0; }
#define kCFURLVolumeAvailableCapacityForImportantUsageKey CFSTR("")
#define kCFNumberSInt64Type 4
static inline Boolean CFURLCopyResourcePropertyForKey(CFURLRef u, CFStringRef k, void *v, CFErrorRef *e) { (void)u; (void)k; (void)v; (void)e; return 0; }
static inline CFTypeID CFNumberGetTypeID(void) { return 22; }
static inline Boolean CFNumberGetValue(CFNumberRef n, int t, void *v) { (void)n; (void)t; (void)v; return 0; }
// A map from pointer to pointer, not locked (its users hold their own lock)
CFMutableDictionaryRef CFDictionaryCreateMutable(CFAllocatorRef a, CFIndex n, const void *k, const void *v); void CFDictionarySetValue(CFMutableDictionaryRef d, const void *k, const void *v); const void *CFDictionaryGetValue(const void *d, const void *k); void CFDictionaryRemoveValue(CFMutableDictionaryRef d, const void *k);
#ifdef __cplusplus
}
#endif
