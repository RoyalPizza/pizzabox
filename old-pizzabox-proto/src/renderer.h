// renderer.h
// Minimal 2D sprite renderer interface (pure struct + functions)
// No classes, no RAII, no STL, no third-party libs
// Exposes exactly the requested API + shutdown for cleanup

#pragma once
#include <windows.h>
#include <d3d11.h>

#define MAX_QUADS 1024
#define MAX_VERTICES (MAX_QUADS * 6)   // 6 verts per quad (triangle list)

struct Vertex
{
    float x, y;      // pixel position (top-left origin)
    float u, v;      // UV [0,1]
    float r, g, b, a; // tint color (float4 - simplest for HLSL interpolation)
};

struct Renderer
{
    // References from caller
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    ID3D11RenderTargetView* mainRTV;   // needed for clear()

    // Shader pipeline
    ID3D11VertexShader* vertexShader;
    ID3D11PixelShader* pixelShader;
    ID3D11InputLayout* inputLayout;

    // Buffers & states
    ID3D11Buffer* vertexBuffer;      // dynamic, CPU-writable
    ID3D11Buffer* constantBuffer;    // ortho matrix
    ID3D11SamplerState* samplerState;
    ID3D11BlendState* blendState;
    ID3D11RasterizerState* rasterState;

    // Batching (CPU-side)
    Vertex batchVertices[MAX_VERTICES];
    int numVertices;
    ID3D11ShaderResourceView* currentSRV;

    UINT width;
    UINT height;
};

// Public interface
bool initRenderer(Renderer* r, ID3D11Device* device, ID3D11DeviceContext* context,
                  ID3D11RenderTargetView* rtv, UINT clientWidth, UINT clientHeight);
void shutdownRenderer(Renderer* r);

void beginFrame(Renderer* r);
void clear(Renderer* r, float red, float green, float blue, float alpha);
void drawSprite(Renderer* r, ID3D11ShaderResourceView* srv,
                float x, float y, float w, float h,
                float u0 = 0.0f, float v0 = 0.0f,
                float u1 = 1.0f, float v1 = 1.0f,
                float cr = 1.0f, float cg = 1.0f, float cb = 1.0f, float ca = 1.0f);
void endFrame(Renderer* r);