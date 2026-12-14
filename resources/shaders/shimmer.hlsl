// Demo effect: colours ripple across the sprite over time.
// parameters[0].x is the time in seconds.

static const float SPEED = 3.0f;
static const float RIPPLE_WIDTH = 0.04f;

float4 ps_main(PsIn input) : SV_TARGET
{
    float4 color = sample_slot(input.texture_slot, input.uv) * input.color;
    float phase = parameters[0].x * SPEED + input.position.x * RIPPLE_WIDTH;
    float amount = 0.5f + 0.5f * sin(phase);
    color.rgb = lerp(color.rgb, color.gbr, amount);
    return color;
}
