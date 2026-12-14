// Cuts the quad to the shape in shader texture 0: its alpha keeps (1) or cuts (0), softly in
// between. The demo uses it for the round minimap.
float4 ps_main(PsIn input) : SV_TARGET
{
    float4 color = sample_slot(input.texture_slot, input.uv) * input.color;
    color.a *= sample_shader_texture(0, input.uv).a;
    return color;
}
