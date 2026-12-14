// Engine test: outputs parameters[0], to check parameters reach the shader.
float4 ps_main(PsIn input) : SV_TARGET
{
    return parameters[0];
}
