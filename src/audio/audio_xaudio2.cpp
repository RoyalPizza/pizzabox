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
constexpr size_t WAV_CHUNK_ID_SIZE = 4;

// The PCM formats played: 8, 16, 24 or 32 bits, in the channel counts and rates XAudio2 takes.
constexpr uint16_t WAV_BITS_8 = 8;
constexpr uint16_t WAV_BITS_16 = 16;
constexpr uint16_t WAV_BITS_24 = 24;
constexpr uint16_t WAV_BITS_32 = 32;

static AudioVoice* audio_choose_voice(AudioManager* audio);
static bool audio_create_voice(AudioManager* audio, AudioVoice* slot, const AudioSound& sound);
static bool audio_is_voice_busy(const AudioVoice& slot);
static uint16_t audio_read_u16(const uint8_t* data);
static uint32_t audio_read_u32(const uint8_t* data);
static void audio_read_format(AudioSound* sound,
                              const uint8_t* format_chunk,
                              uint16_t* audio_format);
static bool audio_check_format(const AudioSound& sound);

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
        if (audio->voices[index].voice)
        {
            audio->voices[index].voice->DestroyVoice();
            audio->voices[index] = {};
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
                  memcmp(wav_data, "RIFF", WAV_CHUNK_ID_SIZE) == 0 &&
                  memcmp(wav_data + WAV_RIFF_TYPE_OFFSET, "WAVE", WAV_CHUNK_ID_SIZE) == 0;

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
            *sound = {};
            return false;
        }

        if (memcmp(chunk, "fmt ", WAV_CHUNK_ID_SIZE) == 0)
        {
            if (chunk_size < WAV_FMT_MIN_SIZE)
            {
                log_error("WAV format chunk is too small");
                *sound = {};
                return false;
            }

            audio_read_format(sound, wav_data + cursor, &audio_format);
            found_format = true;
        }
        else if (memcmp(chunk, "data", WAV_CHUNK_ID_SIZE) == 0)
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
        *sound = {};
        return false;
    }

    if (!audio_check_format(*sound))
    {
        *sound = {};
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

    AudioVoice* slot = audio_choose_voice(audio);
    if (!slot)
    {
        log_error("Can't play sound: every voice is playing a looping sound");
        return false;
    }

    // A voice can only play the format it was created with. A voice still playing (the oldest
    // sound, cut off) is destroyed too: DestroyVoice stops it at once, while Stop and
    // FlushSourceBuffers keep the buffer being played, so the old sound would play on and the
    // new one would wait behind it.
    bool same_format = slot->channels == sound.channels &&
                       slot->samples_per_second == sound.samples_per_second &&
                       slot->bits_per_sample == sound.bits_per_sample;
    if (slot->voice && (!same_format || audio_is_voice_busy(*slot)))
    {
        slot->voice->DestroyVoice();
        *slot = {};
    }

    if (!slot->voice && !audio_create_voice(audio, slot, sound))
    {
        return false;
    }

    XAUDIO2_BUFFER buffer = {};
    buffer.AudioBytes = sound.sample_data_size;
    buffer.pAudioData = sound.sample_data;
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    buffer.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;

    HRESULT result = slot->voice->SubmitSourceBuffer(&buffer);
    if (SUCCEEDED(result))
    {
        result = slot->voice->Start(0);
    }

    if (FAILED(result))
    {
        log_error("Starting a voice failed (0x%08lx)", (unsigned long)result);
        return false;
    }

    audio->play_count += 1;
    slot->looping = loop;
    slot->play_order = audio->play_count;
    return true;
}

// Picks the voice for a new sound: a finished one, then an unused slot, then the oldest one-shot
// sound still playing. Returns nullptr if every voice is looping.
static AudioVoice* audio_choose_voice(AudioManager* audio)
{
    AudioVoice* empty = nullptr;
    AudioVoice* oldest = nullptr;

    for (AudioVoice& slot : audio->voices)
    {
        if (!slot.voice)
        {
            if (!empty)
            {
                empty = &slot;
            }
            continue;
        }

        if (slot.looping)
        {
            continue;
        }

        if (!audio_is_voice_busy(slot))
        {
            return &slot;
        }

        if (!oldest || slot.play_order < oldest->play_order)
        {
            oldest = &slot;
        }
    }

    if (empty)
    {
        return empty;
    }

    return oldest;
}

// Whether the slot's voice still has a sound queued or playing.
static bool audio_is_voice_busy(const AudioVoice& slot)
{
    XAUDIO2_VOICE_STATE state = {};
    slot.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    return state.BuffersQueued > 0;
}

// Creates the voice in slot for sound's format. Returns false and logs on failure.
static bool audio_create_voice(AudioManager* audio, AudioVoice* slot, const AudioSound& sound)
{
    WAVEFORMATEX format = {};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = sound.channels;
    format.nSamplesPerSec = sound.samples_per_second;
    format.wBitsPerSample = sound.bits_per_sample;
    format.nBlockAlign = (WORD)((format.nChannels * format.wBitsPerSample) / BITS_PER_BYTE);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

    HRESULT result = audio->engine->CreateSourceVoice(&slot->voice, &format);
    if (FAILED(result))
    {
        log_error("CreateSourceVoice failed (0x%08lx)", (unsigned long)result);
        *slot = {};
        return false;
    }

    slot->channels = sound.channels;
    slot->samples_per_second = sound.samples_per_second;
    slot->bits_per_sample = sound.bits_per_sample;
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

// Returns whether XAudio2 can play sound's format and its data holds whole sample frames; logs why
// not.
static bool audio_check_format(const AudioSound& sound)
{
    bool bits_supported = sound.bits_per_sample == WAV_BITS_8 ||
                          sound.bits_per_sample == WAV_BITS_16 ||
                          sound.bits_per_sample == WAV_BITS_24 ||
                          sound.bits_per_sample == WAV_BITS_32;
    bool channels_supported = sound.channels >= 1 &&
                              sound.channels <= XAUDIO2_MAX_AUDIO_CHANNELS;
    bool rate_supported = sound.samples_per_second >= XAUDIO2_MIN_SAMPLE_RATE &&
                          sound.samples_per_second <= XAUDIO2_MAX_SAMPLE_RATE;
    if (!bits_supported || !channels_supported || !rate_supported)
    {
        log_error("WAV format not supported: %u channels, %u Hz, %u bits",
                  (uint32_t)sound.channels, sound.samples_per_second,
                  (uint32_t)sound.bits_per_sample);
        return false;
    }

    uint32_t frame_bytes = (uint32_t)sound.channels * sound.bits_per_sample / BITS_PER_BYTE;
    if (sound.sample_data_size == 0 || sound.sample_data_size % frame_bytes != 0)
    {
        log_error("WAV data is %u bytes, not a whole number of %u-byte frames",
                  sound.sample_data_size, frame_bytes);
        return false;
    }

    return true;
}
