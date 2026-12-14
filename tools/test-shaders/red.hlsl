// Engine test: solid red, whatever is drawn.
float4 ps_main(PsIn input) : SV_TARGET
{
    return float4(1.0f, 0.0f, 0.0f, 1.0f);
}
