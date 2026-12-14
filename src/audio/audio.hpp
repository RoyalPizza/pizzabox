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

struct AudioManager
{
    bool com_initialized;
    IXAudio2* engine;
    IXAudio2MasteringVoice* mastering_voice;
    IXAudio2SourceVoice* voices[AUDIO_MAX_VOICES];
    uint32_t next_voice;
};

// Starts the audio device. Returns false and logs an error if it can't be started.
// Call audio_shutdown afterward either way.
bool audio_init(AudioManager* audio);

// Stops every voice and releases the audio device.
void audio_shutdown(AudioManager* audio);

// Reads a PCM WAV file's format and points sound at its samples (the bytes are not copied).
// Returns false and logs an error if the data isn't a PCM WAV.
bool audio_load_wav(AudioSound* sound, const uint8_t* wav_data, uint64_t wav_data_size);

// Plays sound on the next voice, replacing the oldest one. Returns false and logs on failure.
bool audio_play_sound(AudioManager* audio, const AudioSound& sound, bool loop);
