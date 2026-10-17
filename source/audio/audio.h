#ifndef PIZZABOX_AUDIO_H
#define PIZZABOX_AUDIO_H

#include "../core/common.h"

struct IXAudio2;
struct IXAudio2MasteringVoice;
struct IXAudio2SourceVoice;

struct Audio_Sound
{
    const u8* sample_data;
    u32 sample_data_size;
    u16 channels;
    u32 samples_per_second;
    u16 bits_per_sample;
};

struct Audio_Manager
{
    IXAudio2* engine;
    IXAudio2MasteringVoice* mastering_voice;
    IXAudio2SourceVoice* voices[16];
    u32 next_voice;
};

bool Audio_Init(Audio_Manager* audio);
void Audio_Shutdown(Audio_Manager* audio);
bool Audio_LoadWav(Audio_Sound* sound, const u8* wav_data, u64 wav_data_size);
void Audio_PlaySound(Audio_Manager* audio, Audio_Sound* sound, bool loop);

#endif
