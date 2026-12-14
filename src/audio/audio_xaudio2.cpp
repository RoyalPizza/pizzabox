#include "audio/audio.hpp"

#include "core/log.hpp"

#include <windows.h>
#include <xaudio2.h>

#include <stdint.h>
#include <string.h>

constexpr uint64_t WAV_RIFF_HEADER_SIZE = 12;
constexpr uint64_t WAV_CHUNK_HEADER_SIZE = 8;
constexpr uint64_t WAV_MIN_FILE_SIZE = 44;
constexpr uint64_t WAV_RIFF_TYPE_OFFSET = 8;
constexpr uint32_t WAV_FMT_MIN_SIZE = 16;
constexpr uint64_t WAV_CHUNK_SIZE_OFFSET = 4;
constexpr uint64_t WAV_FMT_FORMAT_OFFSET = 0;
constexpr uint64_t WAV_FMT_CHANNELS_OFFSET = 2;
constexpr uint64_t WAV_FMT_SAMPLE_RATE_OFFSET = 4;
constexpr uint64_t WAV_FMT_BITS_PER_SAMPLE_OFFSET = 14;
constexpr uint32_t BITS_PER_BYTE = 8;

static uint16_t audio_read_u16(const uint8_t* data);
static uint32_t audio_read_u32(const uint8_t* data);
static void audio_read_format(AudioSound* sound,
                              const uint8_t* format_chunk,
                              uint16_t* audio_format);

bool audio_init(AudioManager* audio)
{
    *audio = {};

    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (result == RPC_E_CHANGED_MODE)
    {
        log_info("COM already initialized in another mode; using it as is");
    }
    else if (FAILED(result))
    {
        log_error("CoInitializeEx failed (0x%08lx)", (unsigned long)result);
        return false;
    }
    else
    {
        audio->com_initialized = true;
    }

    result = XAudio2Create(&audio->engine, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(result))
    {
        log_error("XAudio2Create failed (0x%08lx)", (unsigned long)result);
        return false;
    }

    result = audio->engine->CreateMasteringVoice(&audio->mastering_voice);
    if (FAILED(result))
    {
        log_error("CreateMasteringVoice failed (0x%08lx)", (unsigned long)result);
        return false;
    }

    log_info("XAudio2 audio initialized");
    return true;
}

void audio_shutdown(AudioManager* audio)
{
    for (uint32_t index = 0; index < AUDIO_MAX_VOICES; ++index)
    {
        if (audio->voices[index])
        {
            audio->voices[index]->DestroyVoice();
            audio->voices[index] = nullptr;
        }
    }

    if (audio->mastering_voice)
    {
        audio->mastering_voice->DestroyVoice();
        audio->mastering_voice = nullptr;
    }

    if (audio->engine)
    {
        audio->engine->Release();
        audio->engine = nullptr;
    }

    if (audio->com_initialized)
    {
        CoUninitialize();
        audio->com_initialized = false;
    }
}

bool audio_load_wav(AudioSound* sound, const uint8_t* wav_data, uint64_t wav_data_size)
{
    *sound = {};

    bool is_wav = wav_data_size >= WAV_MIN_FILE_SIZE &&
                  memcmp(wav_data, "RIFF", 4) == 0 &&
                  memcmp(wav_data + WAV_RIFF_TYPE_OFFSET, "WAVE", 4) == 0;

    if (!is_wav)
    {
        log_error("Invalid WAV data");
        return false;
    }

    uint64_t cursor = WAV_RIFF_HEADER_SIZE;
    bool found_format = false;
    bool found_data = false;
    uint16_t audio_format = 0;

    while (cursor + WAV_CHUNK_HEADER_SIZE <= wav_data_size)
    {
        const uint8_t* chunk = wav_data + cursor;
        uint32_t chunk_size = audio_read_u32(chunk + WAV_CHUNK_SIZE_OFFSET);
        cursor += WAV_CHUNK_HEADER_SIZE;

        if (cursor + chunk_size > wav_data_size)
        {
            log_error("WAV chunk runs past the end of the file");
            return false;
        }

        if (memcmp(chunk, "fmt ", 4) == 0)
        {
            if (chunk_size < WAV_FMT_MIN_SIZE)
            {
                log_error("WAV format chunk is too small");
                return false;
            }

            audio_read_format(sound, wav_data + cursor, &audio_format);
            found_format = true;
        }
        else if (memcmp(chunk, "data", 4) == 0)
        {
            sound->sample_data = wav_data + cursor;
            sound->sample_data_size = chunk_size;
            found_data = true;
        }

        // Chunks are padded to an even size.
        cursor += chunk_size + (chunk_size & 1);
    }

    if (!found_format || !found_data || audio_format != WAVE_FORMAT_PCM)
    {
        log_error("Only PCM WAV audio is supported");
        return false;
    }

    return true;
}

bool audio_play_sound(AudioManager* audio, const AudioSound& sound, bool loop)
{
    if (!audio->engine || !sound.sample_data)
    {
        log_error("Can't play sound: audio isn't initialized or the sound is empty");
        return false;
    }

    uint32_t voice_index = audio->next_voice % AUDIO_MAX_VOICES;
    audio->next_voice += 1;

    if (audio->voices[voice_index])
    {
        audio->voices[voice_index]->DestroyVoice();
        audio->voices[voice_index] = nullptr;
    }

    WAVEFORMATEX format = {};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = sound.channels;
    format.nSamplesPerSec = sound.samples_per_second;
    format.wBitsPerSample = sound.bits_per_sample;
    format.nBlockAlign = (WORD)((format.nChannels * format.wBitsPerSample) / BITS_PER_BYTE);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

    IXAudio2SourceVoice* voice = nullptr;
    HRESULT result = audio->engine->CreateSourceVoice(&voice, &format);
    if (FAILED(result))
    {
        log_error("CreateSourceVoice failed (0x%08lx)", (unsigned long)result);
        return false;
    }

    XAUDIO2_BUFFER buffer = {};
    buffer.AudioBytes = sound.sample_data_size;
    buffer.pAudioData = sound.sample_data;
    buffer.Flags = loop ? 0 : XAUDIO2_END_OF_STREAM;
    buffer.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;

    result = voice->SubmitSourceBuffer(&buffer);
    if (SUCCEEDED(result))
    {
        result = voice->Start(0);
    }

    if (FAILED(result))
    {
        voice->DestroyVoice();
        log_error("Starting a voice failed (0x%08lx)", (unsigned long)result);
        return false;
    }

    audio->voices[voice_index] = voice;
    return true;
}

static uint16_t audio_read_u16(const uint8_t* data)
{
    return (uint16_t)(data[0] | (data[1] << 8));
}

static uint32_t audio_read_u32(const uint8_t* data)
{
    return (uint32_t)(data[0] | (data[1] << 8) | (data[2] << 16) | (data[3] << 24));
}

static void audio_read_format(AudioSound* sound,
                              const uint8_t* format_chunk,
                              uint16_t* audio_format)
{
    *audio_format = audio_read_u16(format_chunk + WAV_FMT_FORMAT_OFFSET);
    sound->channels = audio_read_u16(format_chunk + WAV_FMT_CHANNELS_OFFSET);
    sound->samples_per_second = audio_read_u32(format_chunk + WAV_FMT_SAMPLE_RATE_OFFSET);
    sound->bits_per_sample = audio_read_u16(format_chunk + WAV_FMT_BITS_PER_SAMPLE_OFFSET);
}
