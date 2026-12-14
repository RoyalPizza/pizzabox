#pragma once

#include <stdint.h>

struct IXAudio2;
struct IXAudio2MasteringVoice;
struct IXAudio2SourceVoice;

constexpr uint32_t AUDIO_MAX_VOICES = 16;

struct AudioSound
{
    const uint8_t* sample_data;
    uint32_t sample_data_size;
    uint16_t channels;
    uint32_t samples_per_second;
    uint16_t bits_per_sample;
};

// One playback slot. A finished voice is kept and reused for the next sound with its format,
// because creating voices is slow.
struct AudioVoice
{
    IXAudio2SourceVoice* voice;
    uint16_t channels;
    uint32_t samples_per_second;
    uint16_t bits_per_sample;
    bool looping;
    uint64_t play_order;
};

struct AudioManager
{
    bool com_initialized;
    IXAudio2* engine;
    IXAudio2MasteringVoice* mastering_voice;
    AudioVoice voices[AUDIO_MAX_VOICES];
    uint64_t play_count;
};

// Starts the audio device. Returns false and logs an error if it can't be started.
// Call audio_shutdown afterward either way.
bool audio_init(AudioManager* audio);

// Stops every voice and releases the audio device.
void audio_shutdown(AudioManager* audio);

// Reads a PCM WAV file's format and points sound at its samples (the bytes are not copied).
// Returns false, leaves sound empty and logs an error if the data isn't a PCM WAV XAudio2 can
// play: 8, 16, 24 or 32 bits, 1 to 64 channels, 1000 to 200000 Hz, whole sample frames.
bool audio_load_wav(AudioSound* sound, const uint8_t* wav_data, uint64_t wav_data_size);

// Plays sound on a free voice. When every voice is busy, the oldest one-shot sound is cut off;
// looping sounds are never cut off. Returns false and logs on failure, or if every voice is
// looping.
bool audio_play_sound(AudioManager* audio, const AudioSound& sound, bool loop);
