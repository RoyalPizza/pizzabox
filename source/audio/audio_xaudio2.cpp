#include "audio.h"

#include "../core/log.h"

#include <windows.h>
#include <xaudio2.h>
#include <string.h>

static u16 Audio_ReadU16(const u8* data)
{
    return (u16)(data[0] | (data[1] << 8));
}

static u32 Audio_ReadU32(const u8* data)
{
    return (u32)(data[0] | (data[1] << 8) | (data[2] << 16) | (data[3] << 24));
}

bool Audio_Init(Audio_Manager* audio)
{
    *audio = {};

    HRESULT hr = CoInitializeEx(0, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
    {
        LOG_ERROR("CoInitializeEx failed");
        return false;
    }

    hr = XAudio2Create(&audio->engine, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr))
    {
        LOG_ERROR("XAudio2Create failed");
        return false;
    }

    hr = audio->engine->CreateMasteringVoice(&audio->mastering_voice);
    if (FAILED(hr))
    {
        LOG_ERROR("CreateMasteringVoice failed");
        return false;
    }

    LOG_INFO("XAudio2 audio initialized");
    return true;
}

void Audio_Shutdown(Audio_Manager* audio)
{
    for (u32 index = 0; index < 16; ++index)
    {
        if (audio->voices[index])
        {
            audio->voices[index]->DestroyVoice();
            audio->voices[index] = 0;
        }
    }

    if (audio->mastering_voice)
    {
        audio->mastering_voice->DestroyVoice();
        audio->mastering_voice = 0;
    }

    if (audio->engine)
    {
        audio->engine->Release();
        audio->engine = 0;
    }

    CoUninitialize();
}

bool Audio_LoadWav(Audio_Sound* sound, const u8* wav_data, u64 wav_data_size)
{
    *sound = {};

    if (wav_data_size < 44 ||
        memcmp(wav_data + 0, "RIFF", 4) != 0 ||
        memcmp(wav_data + 8, "WAVE", 4) != 0)
    {
        LOG_ERROR("Invalid WAV data");
        return false;
    }

    u64 cursor = 12;
    bool found_format = false;
    bool found_data = false;
    u16 audio_format = 0;

    while (cursor + 8 <= wav_data_size)
    {
        const u8* chunk = wav_data + cursor;
        u32 chunk_size = Audio_ReadU32(chunk + 4);
        cursor += 8;

        if (cursor + chunk_size > wav_data_size)
        {
            return false;
        }

        if (memcmp(chunk, "fmt ", 4) == 0)
        {
            audio_format = Audio_ReadU16(wav_data + cursor + 0);
            sound->channels = Audio_ReadU16(wav_data + cursor + 2);
            sound->samples_per_second = Audio_ReadU32(wav_data + cursor + 4);
            sound->bits_per_sample = Audio_ReadU16(wav_data + cursor + 14);
            found_format = true;
        }
        else if (memcmp(chunk, "data", 4) == 0)
        {
            sound->sample_data = wav_data + cursor;
            sound->sample_data_size = chunk_size;
            found_data = true;
        }

        cursor += chunk_size + (chunk_size & 1);
    }

    if (!found_format || !found_data || audio_format != WAVE_FORMAT_PCM)
    {
        LOG_ERROR("Only PCM WAV audio is supported");
        return false;
    }

    return true;
}

void Audio_PlaySound(Audio_Manager* audio, Audio_Sound* sound, bool loop)
{
    if (!audio->engine || !sound->sample_data)
    {
        return;
    }

    u32 voice_index = audio->next_voice % 16;
    audio->next_voice += 1;

    if (audio->voices[voice_index])
    {
        audio->voices[voice_index]->DestroyVoice();
        audio->voices[voice_index] = 0;
    }

    WAVEFORMATEX format = {};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = sound->channels;
    format.nSamplesPerSec = sound->samples_per_second;
    format.wBitsPerSample = sound->bits_per_sample;
    format.nBlockAlign = (WORD)((format.nChannels * format.wBitsPerSample) / 8);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

    IXAudio2SourceVoice* voice = 0;
    HRESULT hr = audio->engine->CreateSourceVoice(&voice, &format);
    if (FAILED(hr))
    {
        return;
    }

    XAUDIO2_BUFFER buffer = {};
    buffer.AudioBytes = sound->sample_data_size;
    buffer.pAudioData = sound->sample_data;
    buffer.Flags = loop ? 0 : XAUDIO2_END_OF_STREAM;
    buffer.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;

    hr = voice->SubmitSourceBuffer(&buffer);
    if (FAILED(hr))
    {
        voice->DestroyVoice();
        return;
    }

    voice->Start(0);
    audio->voices[voice_index] = voice;
}
