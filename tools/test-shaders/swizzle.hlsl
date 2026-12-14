// Engine test and benchmark: the default shader with red and blue swapped.
float4 ps_main(PsIn input) : SV_TARGET
{
    return (sample_slot(input.texture_slot, input.uv) * input.color).bgra;
}
