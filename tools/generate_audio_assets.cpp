#include <math.h>
#include <stdint.h>
#include <stdio.h>

typedef uint16_t u16;
typedef uint32_t u32;
typedef int16_t i16;

static bool WriteExact(FILE* file, const void* data, u32 size)
{
    return fwrite(data, 1, size, file) == size;
}

static bool WriteTone(const char* path, float frequency, float seconds)
{
    FILE* file = 0;
    fopen_s(&file, path, "wb");
    if (!file)
    {
        return false;
    }

    const u32 sample_rate = 44100;
    const u16 channels = 1;
    const u16 bits_per_sample = 16;
    const u16 block_align = (u16)((channels * bits_per_sample) / 8);
    const u32 sample_count = (u32)(seconds * (float)sample_rate);
    const u32 data_size = sample_count * block_align;
    const u32 riff_size = 36 + data_size;
    const u32 fmt_size = 16;
    const u16 audio_format = 1;
    const u32 byte_rate = sample_rate * block_align;

    WriteExact(file, "RIFF", 4);
    WriteExact(file, &riff_size, sizeof(riff_size));
    WriteExact(file, "WAVE", 4);
    WriteExact(file, "fmt ", 4);
    WriteExact(file, &fmt_size, sizeof(fmt_size));
    WriteExact(file, &audio_format, sizeof(audio_format));
    WriteExact(file, &channels, sizeof(channels));
    WriteExact(file, &sample_rate, sizeof(sample_rate));
    WriteExact(file, &byte_rate, sizeof(byte_rate));
    WriteExact(file, &block_align, sizeof(block_align));
    WriteExact(file, &bits_per_sample, sizeof(bits_per_sample));
    WriteExact(file, "data", 4);
    WriteExact(file, &data_size, sizeof(data_size));

    for (u32 sample_index = 0; sample_index < sample_count; ++sample_index)
    {
        float t = (float)sample_index / (float)sample_rate;
        float envelope = 1.0f;
        if (seconds < 1.0f)
        {
            envelope = 1.0f - (t / seconds);
        }

        float sample = sinf(t * frequency * 6.28318530718f) * 0.25f * envelope;
        i16 value = (i16)(sample * 32767.0f);
        WriteExact(file, &value, sizeof(value));
    }

    fclose(file);
    return true;
}

int main(int argc, char** argv)
{
    if (argc != 4)
    {
        printf("usage: generate_audio_assets <music.wav> <sfx_a.wav> <sfx_b.wav>\n");
        return 1;
    }

    if (!WriteTone(argv[1], 220.0f, 4.0f) ||
        !WriteTone(argv[2], 660.0f, 0.25f) ||
        !WriteTone(argv[3], 880.0f, 0.18f))
    {
        return 1;
    }

    return 0;
}
