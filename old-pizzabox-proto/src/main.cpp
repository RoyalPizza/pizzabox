#define UNICODE
#define _UNICODE

#define WIN32_LEAN_AND_MEAN

#include <stdio.h>
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>

#define WIDTH 800
#define HEIGHT 600

struct Vertex {
	float x, y, z;
	float r, g, b, a;
};

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;

		case WM_PAINT:
			ValidateRect(hwnd, nullptr);
			return 0;
	}

	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nShowCmd)
{
	HRESULT hr;

	// register win32 window class
	WNDCLASSW wc = {};
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInstance;
	wc.lpszClassName = L"DX11TestWindowClass";
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	if (!RegisterClassW(&wc)) return -1;

	// calculate size and position
	RECT wr = { 0, 0, WIDTH, HEIGHT };
	AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
	wr.left = (GetSystemMetrics(SM_CXSCREEN) - wr.right) / 2;
	wr.top = (GetSystemMetrics(SM_CYSCREEN) - wr.bottom) / 2;

	// create window and hold handle to it
	HWND hwnd = CreateWindowW(
		wc.lpszClassName,
		L"DX11 Test",
		WS_OVERLAPPEDWINDOW,
		wr.left, wr.top, wr.right, wr.bottom,
		nullptr, nullptr, hInstance, nullptr
	);
	if (!hwnd) return -1;

	// show window
	ShowWindow(hwnd, nShowCmd);
	UpdateWindow(hwnd);

	// DX11 setup swap chain
	DXGI_SWAP_CHAIN_DESC scd = {};
	scd.BufferCount = 1;
	scd.BufferDesc.Width = WIDTH;
	scd.BufferDesc.Height = HEIGHT;
	scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	scd.OutputWindow = hwnd;
	scd.SampleDesc.Count = 1;
	scd.Windowed = TRUE;

	// DX11 init
	ID3D11Device* device = nullptr;
	ID3D11DeviceContext* context = nullptr;
	IDXGISwapChain* swapChain = nullptr;
	hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
									   nullptr, 0, D3D11_SDK_VERSION,
									   &scd, &swapChain, &device, nullptr, &context);
	if (FAILED(hr)) return -1;

	// DX11 RTV
	ID3D11Texture2D* backBuffer = nullptr;
	swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&backBuffer);
	ID3D11RenderTargetView* rtv = nullptr;
	device->CreateRenderTargetView(backBuffer, nullptr, &rtv);
	backBuffer->Release();
	context->OMSetRenderTargets(1, &rtv, nullptr);

	// viewport
	D3D11_VIEWPORT viewport = {};
	viewport.TopLeftX = 0;
	viewport.TopLeftY = 0;
	viewport.Width = WIDTH;
	viewport.Height = HEIGHT;
	context->RSSetViewports(1, &viewport);

	// shader compilation
	ID3DBlob *vertexShaderBlob = nullptr;
	ID3DBlob *pixelShaderBlob = nullptr;
	ID3DBlob* errorBlob = nullptr;

	hr = D3DCompileFromFile(L"default_vs.hlsl", nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
							"VSMain", "vs_5_0", D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION, 0, &vertexShaderBlob, &errorBlob);
	if (FAILED(hr)) return -1;
	errorBlob = nullptr;

	hr = D3DCompileFromFile(L"default_ps.hlsl", nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
							"PSMain", "ps_5_0", D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION, 0, &pixelShaderBlob, &errorBlob);
	if (FAILED(hr)) return -1;
	errorBlob = nullptr;

	// shader objects
	ID3D11VertexShader* vertexShader = nullptr;
	hr = device->CreateVertexShader(vertexShaderBlob->GetBufferPointer(), vertexShaderBlob->GetBufferSize(), nullptr, &vertexShader);
	if (FAILED(hr)) return -1;

	ID3D11PixelShader* pixelShader = nullptr;
	hr = device->CreatePixelShader(pixelShaderBlob->GetBufferPointer(), pixelShaderBlob->GetBufferSize(), nullptr, &pixelShader);
	if (FAILED(hr)) return -1;

	// input layout
	D3D11_INPUT_ELEMENT_DESC layout[] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 }
	};

	ID3D11InputLayout* inputLayout = nullptr;
	device->CreateInputLayout(layout, 2, vertexShaderBlob->GetBufferPointer(),vertexShaderBlob->GetBufferSize(), &inputLayout);
	context->IASetInputLayout(inputLayout);

	// shader blob cleanup
	if (vertexShaderBlob) vertexShaderBlob->Release();
	if (pixelShaderBlob) pixelShaderBlob->Release();
	if (errorBlob) errorBlob->Release();

	// test triangle
	Vertex vertices[] =
	{
		{  0.0f,  0.5f, 0.0f, 1, 0, 0, 1 },
		{  0.5f, -0.5f, 0.0f, 0, 1, 0, 1 },
		{ -0.5f, -0.5f, 0.0f, 0, 0, 1, 1 },
	};

	// vertex buffer
	ID3D11Buffer* vertexBuffer = nullptr;

	D3D11_BUFFER_DESC bd = {};
	bd.Usage = D3D11_USAGE_DEFAULT;
	bd.ByteWidth = sizeof(vertices);
	bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;

	D3D11_SUBRESOURCE_DATA initData = {};
	initData.pSysMem = vertices;

	device->CreateBuffer(&bd, &initData, &vertexBuffer);

	UINT stride = sizeof(Vertex);
	UINT offset = 0;
	context->IASetVertexBuffers(0, 1, &vertexBuffer, &stride, &offset);

	// bind shaders
	context->VSSetShader(vertexShader, nullptr, 0);
	context->PSSetShader(pixelShader, nullptr, 0);

	// Main loop
	bool running = true;
	MSG msg = {};
	while (running)
	{
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			//return (int)msg.wParam;
			if (msg.message == WM_QUIT)
				running = false;

			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}

		float clearColor[4] = { 0.0f, 0.2f, 0.4f, 1.0f };
		context->ClearRenderTargetView(rtv, clearColor);
		context->Draw(3, 0);
		swapChain->Present(0, 0);

		Sleep(1);
	}
	
	// TODO: change how cleanup is handled when I have propper window lifecycle implemented. This should also remove the (running) bool.
	if (vertexBuffer) vertexBuffer->Release();
	if (inputLayout) inputLayout->Release();
	if (vertexShader) vertexShader->Release();
	if (pixelShader)  pixelShader->Release();
	if (swapChain) swapChain->Release();
	if (rtv) rtv->Release();
	if (device) device->Release();
	if (context) context->Release();

	return 0;
}