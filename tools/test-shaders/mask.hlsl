// Engine test: the quad's color, cut by shader texture 0 (white keeps, black cuts).
float4 ps_main(PsIn input) : SV_TARGET
{
    float4 color = sample_slot(input.texture_slot, input.uv) * input.color;
    return color * sample_shader_texture(0, input.uv).r;
}
