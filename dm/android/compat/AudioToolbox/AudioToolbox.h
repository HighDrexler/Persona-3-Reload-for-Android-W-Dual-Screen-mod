// CoreAudio's names for hle_audio.c and hle_movie.c. The output unit is an AAudio stream (compat/aaudio_unit.c); the device list and the AAC converter have nothing behind them
#pragma once
#include "apple_compat.h"
typedef uint32_t AudioObjectID, AudioDeviceID, AudioObjectPropertySelector, AudioObjectPropertyScope, AudioObjectPropertyElement, AudioUnitPropertyID, AudioUnitScope, AudioUnitElement, AudioUnitRenderActionFlags, AudioChannelLayoutTag, AudioFormatPropertyID, AudioConverterPropertyID;
typedef struct compat_au *AudioUnit, *AudioComponentInstance, *AudioComponent, *AudioConverterRef;
typedef struct { uint32_t mSelector, mScope, mElement; } AudioObjectPropertyAddress;
typedef struct { Float64 mMinimum, mMaximum; } AudioValueRange;
typedef struct { Float64 mSampleRate; UInt32 mFormatID, mFormatFlags, mBytesPerPacket, mFramesPerPacket, mBytesPerFrame, mChannelsPerFrame, mBitsPerChannel, mReserved; } AudioStreamBasicDescription;
typedef struct { SInt64 mStartOffset; UInt32 mVariableFramesInPacket, mDataByteSize; } AudioStreamPacketDescription;
typedef struct { UInt32 mNumberChannels, mDataByteSize; void *mData; } AudioBuffer; typedef struct { UInt32 mNumberBuffers; AudioBuffer mBuffers[1]; } AudioBufferList;
typedef struct { Float64 mSampleTime; UInt64 mHostTime; Float64 mRateScalar; UInt32 mFlags; } AudioTimeStamp;
typedef struct { UInt32 mChannelLabel, mChannelFlags; Float32 mCoordinates[3]; } AudioChannelDescription; typedef struct { AudioChannelLayoutTag mChannelLayoutTag; UInt32 mChannelBitmap, mNumberChannelDescriptions; AudioChannelDescription mChannelDescriptions[1]; } AudioChannelLayout;
typedef struct { OSType componentType, componentSubType, componentManufacturer; UInt32 componentFlags, componentFlagsMask; } AudioComponentDescription;
typedef OSStatus (*AURenderCallback)(void *, AudioUnitRenderActionFlags *, const AudioTimeStamp *, UInt32, UInt32, AudioBufferList *); typedef struct { AURenderCallback inputProc; void *inputProcRefCon; } AURenderCallbackStruct;
typedef OSStatus (*AudioObjectPropertyListenerProc)(AudioObjectID, UInt32, const AudioObjectPropertyAddress *, void *); typedef void (*AudioUnitPropertyListenerProc)(void *, AudioUnit, AudioUnitPropertyID, AudioUnitScope, AudioUnitElement);
typedef OSStatus (*AudioConverterComplexInputDataProc)(AudioConverterRef, UInt32 *, AudioBufferList *, AudioStreamPacketDescription **, void *);
enum { kAudioObjectUnknown = 0, kAudioObjectSystemObject = 1, kAudioObjectPropertyElementMain = 0, kAudioObjectPropertyScopeGlobal = 1, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyName, kAudioHardwarePropertyDevices, kAudioHardwarePropertyDefaultOutputDevice, kAudioHardwareUnknownPropertyError, kAudioDevicePropertyBufferFrameSize, kAudioDevicePropertyBufferFrameSizeRange, kAudioDevicePropertyPreferredChannelLayout, kAudioDevicePropertyStreamFormat,
    kAudioOutputUnitProperty_CurrentDevice, kAudioUnitManufacturer_Apple, kAudioUnitProperty_AudioChannelLayout, kAudioUnitProperty_SetRenderCallback, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Global, kAudioUnitScope_Input, kAudioUnitScope_Output, kAudioUnitSubType_DefaultOutput, kAudioUnitSubType_RemoteIO, kAudioUnitType_Output,
    kAudioChannelLayoutTag_MPEG_5_1_A, kAudioChannelLayoutTag_UseChannelDescriptions, kAudioFormatProperty_ChannelMap, kAudioFormatLinearPCM, kAudioFormatMPEG4AAC, kAudioConverterDecompressionMagicCookie, kAudioConverterCurrentOutputStreamDescription, kAudioConverterCurrentInputStreamDescription,
    kAudioFormatFlagIsFloat = 1, kLinearPCMFormatFlagIsFloat = 1, kLinearPCMFormatFlagIsSignedInteger = 4, kAudioFormatFlagIsSignedInteger = 4, kLinearPCMFormatFlagIsPacked = 8, kAudioFormatFlagIsPacked = 8 };
AudioComponent AudioComponentFindNext(AudioComponent a, const AudioComponentDescription *d);
OSStatus AudioComponentInstanceNew(AudioComponent c, AudioComponentInstance *o), AudioComponentInstanceDispose(AudioComponentInstance a), AudioOutputUnitStart(AudioUnit a), AudioOutputUnitStop(AudioUnit a), AudioUnitInitialize(AudioUnit a), AudioUnitUninitialize(AudioUnit a),
    AudioUnitAddPropertyListener(AudioUnit a, AudioUnitPropertyID p, AudioUnitPropertyListenerProc f, void *c), AudioUnitRemovePropertyListenerWithUserData(AudioUnit a, AudioUnitPropertyID p, AudioUnitPropertyListenerProc f, void *c),
    AudioUnitGetProperty(AudioUnit a, AudioUnitPropertyID p, AudioUnitScope s, AudioUnitElement e, void *d, UInt32 *z), AudioUnitSetProperty(AudioUnit a, AudioUnitPropertyID p, AudioUnitScope s, AudioUnitElement e, const void *d, UInt32 z);
#define COMPAT_NONE(name, ...) static inline OSStatus name(__VA_ARGS__) { return -1; }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"

COMPAT_NONE(AudioFormatGetProperty, UInt32 p, UInt32 n, const void *s, UInt32 *z, void *o) COMPAT_NONE(AudioFormatGetPropertyInfo, UInt32 p, UInt32 n, const void *s, UInt32 *z)
COMPAT_NONE(AudioObjectGetPropertyData, AudioObjectID o, const AudioObjectPropertyAddress *a, UInt32 n, const void *q, UInt32 *z, void *d) COMPAT_NONE(AudioObjectGetPropertyDataSize, AudioObjectID o, const AudioObjectPropertyAddress *a, UInt32 n, const void *q, UInt32 *z)
static inline OSStatus AudioObjectAddPropertyListener(AudioObjectID o, const AudioObjectPropertyAddress *a, AudioObjectPropertyListenerProc f, void *c) { return 0; } static inline OSStatus AudioObjectRemovePropertyListener(AudioObjectID o, const AudioObjectPropertyAddress *a, AudioObjectPropertyListenerProc f, void *c) { return 0; }



COMPAT_NONE(AudioConverterNew, const AudioStreamBasicDescription *i, const AudioStreamBasicDescription *o, AudioConverterRef *c) COMPAT_NONE(AudioConverterReset, AudioConverterRef c) COMPAT_NONE(AudioConverterDispose, AudioConverterRef c) COMPAT_NONE(AudioConverterSetProperty, AudioConverterRef c, AudioConverterPropertyID p, UInt32 z, const void *d) COMPAT_NONE(AudioConverterGetProperty, AudioConverterRef c, AudioConverterPropertyID p, UInt32 *z, void *d)
COMPAT_NONE(AudioConverterFillComplexBuffer, AudioConverterRef c, AudioConverterComplexInputDataProc f, void *u, UInt32 *n, AudioBufferList *b, AudioStreamPacketDescription *d)
#pragma clang diagnostic pop
