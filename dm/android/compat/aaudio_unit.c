// The output unit hle_audio.c plays through, as an AAudio stream. The stream is opened by Start and closed by Stop, so a headphone pulled out needs nothing here: the callbacks end, the host's watchdog sees
// that, and its next Start opens the new output.
#include <AudioToolbox/AudioToolbox.h>
#include <aaudio/AAudio.h>
#include "dm.h"
struct compat_au { AudioStreamBasicDescription f; AURenderCallbackStruct cb; AAudioStream *s; pthread_mutex_t mu; int32_t gaps; };
static struct compat_au g_component;
AudioComponent AudioComponentFindNext(AudioComponent a, const AudioComponentDescription *d) { (void)d; return a ? NULL : &g_component; }
OSStatus AudioComponentInstanceNew(AudioComponent c, AudioComponentInstance *o) { (void)c; struct compat_au *a = calloc(1, sizeof *a); if (!a) return -1; pthread_mutex_init(&a->mu, NULL); *o = a; return 0; }
OSStatus AudioComponentInstanceDispose(AudioComponentInstance a) { AudioOutputUnitStop(a); pthread_mutex_destroy(&a->mu); free(a); return 0; }
OSStatus AudioUnitInitialize(AudioUnit a) { return a->cb.inputProc && a->f.mSampleRate > 0 ? 0 : -1; }
OSStatus AudioUnitUninitialize(AudioUnit a) { (void)a; return 0; }
OSStatus AudioUnitAddPropertyListener(AudioUnit a, AudioUnitPropertyID p, AudioUnitPropertyListenerProc f, void *c) { (void)a; (void)p; (void)f; (void)c; return 0; }
OSStatus AudioUnitRemovePropertyListenerWithUserData(AudioUnit a, AudioUnitPropertyID p, AudioUnitPropertyListenerProc f, void *c) { (void)a; (void)p; (void)f; (void)c; return 0; }
OSStatus AudioUnitGetProperty(AudioUnit a, AudioUnitPropertyID p, AudioUnitScope s, AudioUnitElement e, void *d, UInt32 *z) { (void)a; (void)p; (void)s; (void)e; (void)d; (void)z; return -1; }
OSStatus AudioUnitSetProperty(AudioUnit a, AudioUnitPropertyID p, AudioUnitScope s, AudioUnitElement e, const void *d, UInt32 z) {
    (void)s; (void)e;
    if (p == kAudioUnitProperty_StreamFormat && z == sizeof a->f) memcpy(&a->f, d, z); else if (p == kAudioUnitProperty_SetRenderCallback && z == sizeof a->cb) memcpy(&a->cb, d, z); else if (p != kAudioUnitProperty_AudioChannelLayout) return -1;
    return 0;
}
static aaudio_data_callback_result_t pull(AAudioStream *st, void *ctx, void *out, int32_t frames) {
    struct compat_au *a = ctx; int32_t x = AAudioStream_getXRunCount(st);
    if (x > a->gaps) { a->gaps = x; AAudioStream_setBufferSizeInFrames(st, AAudioStream_getBufferSizeInFrames(st) + 2 * AAudioStream_getFramesPerBurst(st)); }   // a gap was heard: more waits from now on (the stream's capacity is the limit)
    AudioUnitRenderActionFlags f = 0; AudioTimeStamp ts = {0};
    AudioBufferList bl = {1, {{a->f.mChannelsPerFrame, (UInt32)frames * a->f.mBytesPerFrame, out}}}; a->cb.inputProc(a->cb.inputProcRefCon, &f, &ts, 0, (UInt32)frames, &bl); return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void lost(AAudioStream *st, void *ctx, aaudio_result_t e) { (void)st; (void)ctx; LOG("audio: the output went away (%s)", AAudio_convertResultToText(e)); }
static void au_close(AudioUnit a) { if (a->s) { AAudioStream_requestStop(a->s); AAudioStream_close(a->s); a->s = NULL; } }
OSStatus AudioOutputUnitStart(AudioUnit a) {
    pthread_mutex_lock(&a->mu); au_close(a); AAudioStreamBuilder *b = NULL; aaudio_result_t e = AAudio_createStreamBuilder(&b);
    if (!e) {
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16); AAudioStreamBuilder_setChannelCount(b, (int32_t)a->f.mChannelsPerFrame); AAudioStreamBuilder_setSampleRate(b, (int32_t)a->f.mSampleRate);
        AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY); AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME); AAudioStreamBuilder_setContentType(b, AAUDIO_CONTENT_TYPE_MUSIC);
        AAudioStreamBuilder_setDataCallback(b, pull, a); AAudioStreamBuilder_setErrorCallback(b, lost, a); e = AAudioStreamBuilder_openStream(b, &a->s); AAudioStreamBuilder_delete(b); if (e) a->s = NULL; }
    if (!e) {   a->gaps = 0;   // four bursts, at least 10 ms: the game's threads keep every core busy
        int32_t burst = AAudioStream_getFramesPerBurst(a->s), want = burst * 4, least = (int32_t)(a->f.mSampleRate / 100); int32_t got = AAudioStream_setBufferSizeInFrames(a->s, want > least ? want : least);
        e = AAudioStream_requestStart(a->s); LOG("audio: AAudio %d Hz, %d channels, bursts of %d frames, buffer %d", AAudioStream_getSampleRate(a->s), AAudioStream_getChannelCount(a->s), burst, got); if (e) au_close(a); }
    pthread_mutex_unlock(&a->mu); if (e) LOG("[RED] audio: AAudio: %s", AAudio_convertResultToText(e)); return e;
}
OSStatus AudioOutputUnitStop(AudioUnit a) { pthread_mutex_lock(&a->mu); au_close(a); pthread_mutex_unlock(&a->mu); return 0; }
