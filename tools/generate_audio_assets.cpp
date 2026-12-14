#include "core/file.hpp"
#include "core/log.hpp"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

constexpr int EXPECTED_ARGUMENT_COUNT = 4;
constexpr uint32_t SAMPLE_RATE = 44100;
constexpr uint16_t CHANNEL_COUNT = 1;
constexpr uint16_t BITS_PER_SAMPLE = 16;
constexpr uint32_t BITS_PER_BYTE = 8;
constexpr uint16_t WAV_FORMAT_PCM = 1;
constexpr uint32_t WAV_FMT_CHUNK_SIZE = 16;
constexpr uint32_t WAV_HEADER_SIZE_AFTER_RIFF = 36;
constexpr float TWO_PI = 6.28318530718f;
constexpr float TONE_VOLUME = 0.25f;
constexpr float SAMPLE_MAX = 32767.0f;

struct Tone
{
    float frequency;
    float seconds;
};

constexpr Tone MUSIC_TONE = { 220.0f, 4.0f };
constexpr Tone SOUND_EFFECT_A_TONE = { 660.0f, 0.25f };
constexpr Tone SOUND_EFFECT_B_TONE = { 880.0f, 0.18f };

static bool tone_write_exact(FILE* file, const void* data, uint32_t size);
static bool tone_write_header(FILE* file, uint32_t data_size);
static bool tone_write_samples(FILE* file, Tone tone, uint32_t sample_count);
static bool tone_write_file(const char* path, Tone tone);

int main(int argc, char** argv)
{
    if (argc != EXPECTED_ARGUMENT_COUNT)
    {
        log_error("usage: generate_audio_assets <music.wav> <sfx_a.wav> <sfx_b.wav>");
        return 1;
    }

    bool written = tone_write_file(argv[1], MUSIC_TONE) &&
                   tone_write_file(argv[2], SOUND_EFFECT_A_TONE) &&
                   tone_write_file(argv[3], SOUND_EFFECT_B_TONE);

    return written ? 0 : 1;
}

static bool tone_write_exact(FILE* file, const void* data, uint32_t size)
{
    return fwrite(data, 1, size, file) == size;
}

static bool tone_write_header(FILE* file, uint32_t data_size)
{
    const uint16_t block_align = (uint16_t)((CHANNEL_COUNT * BITS_PER_SAMPLE) / BITS_PER_BYTE);
    const uint32_t byte_rate = SAMPLE_RATE * block_align;
    const uint32_t riff_size = WAV_HEADER_SIZE_AFTER_RIFF + data_size;

    return tone_write_exact(file, "RIFF", 4) &&
           tone_write_exact(file, &riff_size, sizeof(riff_size)) &&
           tone_write_exact(file, "WAVE", 4) &&
           tone_write_exact(file, "fmt ", 4) &&
           tone_write_exact(file, &WAV_FMT_CHUNK_SIZE, sizeof(WAV_FMT_CHUNK_SIZE)) &&
           tone_write_exact(file, &WAV_FORMAT_PCM, sizeof(WAV_FORMAT_PCM)) &&
           tone_write_exact(file, &CHANNEL_COUNT, sizeof(CHANNEL_COUNT)) &&
           tone_write_exact(file, &SAMPLE_RATE, sizeof(SAMPLE_RATE)) &&
           tone_write_exact(file, &byte_rate, sizeof(byte_rate)) &&
           tone_write_exact(file, &block_align, sizeof(block_align)) &&
           tone_write_exact(file, &BITS_PER_SAMPLE, sizeof(BITS_PER_SAMPLE)) &&
           tone_write_exact(file, "data", 4) &&
           tone_write_exact(file, &data_size, sizeof(data_size));
}

static bool tone_write_samples(FILE* file, Tone tone, uint32_t sample_count)
{
    for (uint32_t sample_index = 0; sample_index < sample_count; ++sample_index)
    {
        float time = (float)sample_index / (float)SAMPLE_RATE;

        // Short tones fade out so they end without a click; long ones loop at full volume.
        float envelope = 1.0f;
        if (tone.seconds < 1.0f)
        {
            envelope = 1.0f - (time / tone.seconds);
        }

        float sample = sinf(time * tone.frequency * TWO_PI) * TONE_VOLUME * envelope;
        int16_t value = (int16_t)(sample * SAMPLE_MAX);

        if (!tone_write_exact(file, &value, sizeof(value)))
        {
            return false;
        }
    }

    return true;
}

static bool tone_write_file(const char* path, Tone tone)
{
    FILE* file = file_open(path, "wb");
    if (!file)
    {
        log_error("Failed to open %s", path);
        return false;
    }

    uint32_t sample_count = (uint32_t)(tone.seconds * (float)SAMPLE_RATE);
    uint32_t data_size = sample_count * (CHANNEL_COUNT * BITS_PER_SAMPLE / BITS_PER_BYTE);

    bool written = tone_write_header(file, data_size) &&
                   tone_write_samples(file, tone, sample_count);

    if (fclose(file) != 0 || !written)
    {
        log_error("Failed to write %s", path);
        return false;
    }

    log_output("wrote %s", path);
    return true;
}
