// Engine test: shows shader texture 1 as it is.
float4 ps_main(PsIn input) : SV_TARGET
{
    return sample_shader_texture(1, input.uv);
}
