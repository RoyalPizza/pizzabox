// renderer.cpp
// Implementation of the minimal 2D render layer
// - Loads/compiles shaders from disk (default.vs / default.ps)
// - One dynamic vertex buffer (1024 quads max)
// - Simple batching by texture (flush on change or buffer full)
// - Ortho matrix built for pixel coords (top-left 0,0, y-down)
// - All render states created once
// - Dynamic VB + Map/Discard for performance (far better than Draw per sprite)

#include "renderer.h"
#include <d3dcompiler.h>

// Forward declaration of internal flush
static void flushBatch(Renderer* r);

bool initRenderer(Renderer* r, ID3D11Device* device, ID3D11DeviceContext* context,
                  ID3D11RenderTargetView* rtv, UINT clientWidth, UINT clientHeight)
{
    ZeroMemory(r, sizeof(Renderer));
    r->device = device;
    r->context = context;
    r->mainRTV = rtv;
    r->width = clientWidth;
    r->height = clientHeight;
    r->numVertices = 0;
    r->currentSRV = NULL;

    HRESULT hr;

    // === SHADER COMPILATION (exactly as requested: D3DCompileFromFile) ===
    ID3DBlob* vsBlob = NULL;
    ID3DBlob* psBlob = NULL;
    ID3DBlob* errorBlob = NULL;

    hr = D3DCompileFromFile(L"default.vs", NULL, NULL, "main", "vs_5_0",
                            D3DCOMPILE_ENABLE_STRICTNESS, 0, &vsBlob, &errorBlob);
    if (FAILED(hr)) { if (errorBlob) errorBlob->Release(); return false; }

    hr = D3DCompileFromFile(L"default.ps", NULL, NULL, "main", "ps_5_0",
                            D3DCOMPILE_ENABLE_STRICTNESS, 0, &psBlob, &errorBlob);
    if (FAILED(hr)) { vsBlob->Release(); if (errorBlob) errorBlob->Release(); return false; }

    device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), NULL, &r->vertexShader);
    device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), NULL, &r->pixelShader);

    // === INPUT LAYOUT (programmable pipeline requirement) ===
    D3D11_INPUT_ELEMENT_DESC layout[] =
    {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 }
    };
    device->CreateInputLayout(layout, 3, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &r->inputLayout);

    vsBlob->Release();
    psBlob->Release();

    // === DYNAMIC VERTEX BUFFER (batching quads) ===
    D3D11_BUFFER_DESC vbDesc = {};
    vbDesc.ByteWidth = sizeof(Vertex) * MAX_VERTICES;
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    device->CreateBuffer(&vbDesc, NULL, &r->vertexBuffer);

    // === CONSTANT BUFFER (ortho matrix) ===
    D3D11_BUFFER_DESC cbDesc = {};
    cbDesc.ByteWidth = 64; // 4x4 float
    cbDesc.Usage = D3D11_USAGE_DEFAULT;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    device->CreateBuffer(&cbDesc, NULL, &r->constantBuffer);

    // Build ortho matrix once (pixel -> NDC, top-left origin, y-down)
    float ortho[16] =
    {
        2.0f / clientWidth, 0.0f, 0.0f, 0.0f,
        0.0f, -2.0f / clientHeight, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        -1.0f, 1.0f, 0.0f, 1.0f
    };
    context->UpdateSubresource(r->constantBuffer, 0, NULL, ortho, 0, 0);

    // === SAMPLER (linear for smooth sprites) ===
    D3D11_SAMPLER_DESC sampDesc = {};
    sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    device->CreateSamplerState(&sampDesc, &r->samplerState);

    // === BLEND STATE (alpha blending for tint + texture alpha) ===
    D3D11_BLEND_DESC blendDesc = {};
    blendDesc.RenderTarget[0].BlendEnable = TRUE;
    blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device->CreateBlendState(&blendDesc, &r->blendState);

    // === RASTERIZER (no culling, solid fill) ===
    D3D11_RASTERIZER_DESC rastDesc = {};
    rastDesc.FillMode = D3D11_FILL_SOLID;
    rastDesc.CullMode = D3D11_CULL_NONE;
    rastDesc.FrontCounterClockwise = FALSE;
    device->CreateRasterizerState(&rastDesc, &r->rasterState);

    return true;
}

void shutdownRenderer(Renderer* r)
{
    if (r->vertexShader) r->vertexShader->Release();
    if (r->pixelShader) r->pixelShader->Release();
    if (r->inputLayout) r->inputLayout->Release();
    if (r->vertexBuffer) r->vertexBuffer->Release();
    if (r->constantBuffer) r->constantBuffer->Release();
    if (r->samplerState) r->samplerState->Release();
    if (r->blendState) r->blendState->Release();
    if (r->rasterState) r->rasterState->Release();
    ZeroMemory(r, sizeof(Renderer));
}

static void flushBatch(Renderer* r)
{
    if (r->numVertices == 0) return;

    // Upload batch to dynamic VB
    D3D11_MAPPED_SUBRESOURCE mapped;
    r->context->Map(r->vertexBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    memcpy(mapped.pData, r->batchVertices, sizeof(Vertex) * r->numVertices);
    r->context->Unmap(r->vertexBuffer, 0);

    // Bind VB
    UINT stride = sizeof(Vertex);
    UINT offset = 0;
    r->context->IASetVertexBuffers(0, 1, &r->vertexBuffer, &stride, &offset);

    // Bind current texture (only changes when we flush)
    r->context->PSSetShaderResources(0, 1, &r->currentSRV);

    // Draw the batch (one call per texture group)
    r->context->Draw(r->numVertices, 0);

    r->numVertices = 0;
}

void beginFrame(Renderer* r)
{
    r->numVertices = 0;
    r->currentSRV = NULL;

    // Set pipeline state (once per frame)
    r->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    r->context->IASetInputLayout(r->inputLayout);
    r->context->VSSetShader(r->vertexShader, NULL, 0);
    r->context->VSSetConstantBuffers(0, 1, &r->constantBuffer);
    r->context->PSSetShader(r->pixelShader, NULL, 0);
    r->context->PSSetSamplers(0, 1, &r->samplerState);

    float blendFactor[4] = { 0,0,0,0 };
    r->context->OMSetBlendState(r->blendState, blendFactor, 0xFFFFFFFF);
    r->context->RSSetState(r->rasterState);

    // Viewport (matches client size)
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)r->width, (float)r->height, 0.0f, 1.0f };
    r->context->RSSetViewports(1, &vp);
}

void clear(Renderer* r, float red, float green, float blue, float alpha)
{
    float color[4] = { red, green, blue, alpha };
    r->context->ClearRenderTargetView(r->mainRTV, color);
}

void drawSprite(Renderer* r, ID3D11ShaderResourceView* srv,
                float x, float y, float w, float h,
                float u0, float v0, float u1, float v1,
                float cr, float cg, float cb, float ca)
{
    // Flush on texture change or buffer full (core batching logic)
    if (srv != r->currentSRV || r->numVertices + 6 > MAX_VERTICES)
    {
        flushBatch(r);
        r->currentSRV = srv;
    }

    // Add 6 vertices (two triangles) for this quad
    Vertex* v = &r->batchVertices[r->numVertices];

    // Top-left
    v[0].x = x;     v[0].y = y;
    v[0].u = u0;    v[0].v = v0;
    v[0].r = cr;    v[0].g = cg; v[0].b = cb; v[0].a = ca;

    // Top-right
    v[1].x = x + w; v[1].y = y;
    v[1].u = u1;    v[1].v = v0;
    v[1].r = cr;    v[1].g = cg; v[1].b = cb; v[1].a = ca;

    // Bottom-left
    v[2].x = x;     v[2].y = y + h;
    v[2].u = u0;    v[2].v = v1;
    v[2].r = cr;    v[2].g = cg; v[2].b = cb; v[2].a = ca;

    // Top-right (again)
    v[3].x = x + w; v[3].y = y;
    v[3].u = u1;    v[3].v = v0;
    v[3].r = cr;    v[3].g = cg; v[3].b = cb; v[3].a = ca;

    // Bottom-right
    v[4].x = x + w; v[4].y = y + h;
    v[4].u = u1;    v[4].v = v1;
    v[4].r = cr;    v[4].g = cg; v[4].b = cb; v[4].a = ca;

    // Bottom-left (again)
    v[5].x = x;     v[5].y = y + h;
    v[5].u = u0;    v[5].v = v1;
    v[5].r = cr;    v[5].g = cg; v[5].b = cb; v[5].a = ca;

    r->numVertices += 6;
}

void endFrame(Renderer* r)
{
    flushBatch(r);   // final flush of any remaining quads
}