#pragma once

#include "renderer/renderer.hpp"

// The HLSL every shader is built from. tools/compile_shaders.cpp compiles it at build time: the
// vertex shader from SHADER_HEADER alone, and each pixel shader as SHADER_HEADER + the shader's
// own source + SHADER_FOOTER. The engine only ever loads the compiled bytecode.
//
// A pixel shader's source defines
//     float4 ps_main(PsIn input) : SV_TARGET
// and can use what the header declares: PsIn (position, uv, color, texture_slot),
// sample_slot(slot, uv), parameters[4] and screen_size.

constexpr const char* SHADER_VERTEX_ENTRY_POINT = "vs_main";
constexpr const char* SHADER_VERTEX_TARGET = "vs_5_0";
constexpr const char* SHADER_PIXEL_TARGET = "ps_5_0";

// The header declares parameters as float4 parameters[4]: 64 bytes, a multiple of 16 as constant
// buffers require.
static_assert(sizeof(RendererShaderParameters) == 64, "shader parameters must match the header");

// Put in front of every shader. Pixel shaders only add ps_main.
constexpr const char* SHADER_HEADER =
    "cbuffer View : register(b0)\n"
    "{\n"
    "    float2 view_scale;\n"
    "    float2 view_offset;\n"
    "    float2 pixels_to_device;\n"
    "    float2 screen_size;\n"
    "    float multiply_blend;\n"
    "    float3 view_unused;\n"
    "};\n"
    "\n"
    "cbuffer ShaderParameters : register(b1)\n"
    "{\n"
    "    float4 parameters[4];\n"
    "};\n"
    "\n"
    "Texture2D textures[8] : register(t0);\n"
    "SamplerState point_sampler : register(s0);\n"
    "\n"
    "struct VsIn\n"
    "{\n"
    "    float2 position : POSITION;\n"
    "    float2 uv : TEXCOORD;\n"
    "    float4 color : COLOR;\n"
    "    uint texture_slot : TEXTURE_SLOT;\n"
    "};\n"
    "\n"
    "struct PsIn\n"
    "{\n"
    "    float4 position : SV_POSITION;\n"
    "    float2 uv : TEXCOORD;\n"
    "    float4 color : COLOR;\n"
    "    nointerpolation uint texture_slot : TEXTURE_SLOT;\n"
    "};\n"
    "\n"
    "PsIn vs_main(VsIn input)\n"
    "{\n"
    "    PsIn output;\n"
    "    float2 pixel = input.position * view_scale + view_offset;\n"
    "    output.position = float4(pixel.x * pixels_to_device.x - 1.0f,\n"
    "                             1.0f - pixel.y * pixels_to_device.y,\n"
    "                             0.0f,\n"
    "                             1.0f);\n"
    "    output.uv = input.uv;\n"
    "    output.color = input.color;\n"
    "    output.texture_slot = input.texture_slot;\n"
    "    return output;\n"
    "}\n"
    "\n"
    "// Shader model 5.0 can't index a texture array with a per-pixel value, so switch over\n"
    "// the slots. SampleLevel avoids derivatives inside the branch; textures have no mips.\n"
    "float4 sample_slot(uint slot, float2 uv)\n"
    "{\n"
    "    switch (slot)\n"
    "    {\n"
    "        case 0: return textures[0].SampleLevel(point_sampler, uv, 0);\n"
    "        case 1: return textures[1].SampleLevel(point_sampler, uv, 0);\n"
    "        case 2: return textures[2].SampleLevel(point_sampler, uv, 0);\n"
    "        case 3: return textures[3].SampleLevel(point_sampler, uv, 0);\n"
    "        case 4: return textures[4].SampleLevel(point_sampler, uv, 0);\n"
    "        case 5: return textures[5].SampleLevel(point_sampler, uv, 0);\n"
    "        case 6: return textures[6].SampleLevel(point_sampler, uv, 0);\n"
    "        default: return textures[7].SampleLevel(point_sampler, uv, 0);\n"
    "    }\n"
    "}\n";

// Put after every pixel shader. The real entry point calls the shader's ps_main, then adjusts the
// color for MULTIPLY blending: the GPU's multiply ignores alpha, so see-through pixels are turned
// into white (multiplying by white changes nothing).
constexpr const char* SHADER_FOOTER =
    "\n"
    "#line 1 \"pizzabox shader footer\"\n"
    "float4 pizzabox_pixel(PsIn input) : SV_TARGET\n"
    "{\n"
    "    float4 color = ps_main(input);\n"
    "    if (multiply_blend != 0.0f)\n"
    "    {\n"
    "        color.rgb = lerp(float3(1.0f, 1.0f, 1.0f), color.rgb, color.a);\n"
    "        color.a = 1.0f;\n"
    "    }\n"
    "    return color;\n"
    "}\n";

constexpr const char* SHADER_PIXEL_ENTRY_POINT = "pizzabox_pixel";

constexpr const char* SHADER_DEFAULT_PIXEL_SOURCE =
    "float4 ps_main(PsIn input) : SV_TARGET\n"
    "{\n"
    "    return sample_slot(input.texture_slot, input.uv) * input.color;\n"
    "}\n";
