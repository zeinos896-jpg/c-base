#include "overlay.hpp"
#include <dwmapi.h> // Add this include at the top of the file
#include <windows.h>
Overlay::Overlay() : hwnd(nullptr), device(nullptr), context(nullptr),
swapChain(nullptr), renderTargetView(nullptr), initialized(false) {
}
Overlay::~Overlay() {
    Shutdown();
}
LRESULT CALLBACK Overlay::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam))
        return true;
    return DefWindowProc(hwnd, msg, wParam, lParam);
}
bool Overlay::Initialize(const wchar_t* windowName, int width, int height) {
    // Register window class
    WNDCLASSEX wc = {};
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = GetModuleHandle(NULL);
    wc.lpszClassName = L"OverlayClass";
    RegisterClassEx(&wc);
    // Create window with WS_EX_LAYERED and WS_EX_TRANSPARENT for click-through
    hwnd = CreateWindowEx(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST,
        L"OverlayClass", windowName,
        WS_POPUP,
        0, 0, width, height,
        nullptr, nullptr, GetModuleHandle(NULL), nullptr
    );
    if (!hwnd) return false;
    // Set window transparency
    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
    // Create DirectX 11 device and swapchain
    DXGI_SWAP_CHAIN_DESC scd = {};
    scd.BufferCount = 2;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferDesc.Width = width;
    scd.BufferDesc.Height = height;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hwnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;
    scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevels[] = { D3D_FEATURE_LEVEL_11_0 };
    UINT createDeviceFlags = 0;
#ifdef _DEBUG
    createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    // Create device and swapchain
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags,
        featureLevels, 1, D3D11_SDK_VERSION,
        &scd, &swapChain, &device, &featureLevel, &context
    );
    if (FAILED(hr)) return false;
    // Create render target view
    ID3D11Texture2D* backBuffer;
    if (SUCCEEDED(swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&backBuffer)) && backBuffer) {
        device->CreateRenderTargetView(backBuffer, nullptr, &renderTargetView);
        backBuffer->Release();
    }
    else {
        return false;
    }
    // Enable transparency
    MARGINS margins = { -1 };
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    // Show window
    ShowWindow(hwnd, SW_SHOW);
    initialized = true;

    // Initialize ImGui
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();

    // Initialize ImGui for DirectX 11
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(device, context);

    return true;
}
void Overlay::BeginFrame() {
    if (!initialized) return;
    // Clear render target
    float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    context->ClearRenderTargetView(renderTargetView, clearColor);
    context->OMSetRenderTargets(1, &renderTargetView, nullptr);
}
void Overlay::EndFrame() {
    if (!initialized) return;
    swapChain->Present(1, 0);
}
void Overlay::Shutdown() {
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    if (renderTargetView) { renderTargetView->Release(); renderTargetView = nullptr; }
    if (swapChain) { swapChain->Release(); swapChain = nullptr; }
    if (context) { context->Release(); context = nullptr; }
    if (device) { device->Release(); device = nullptr; }
    if (hwnd) { DestroyWindow(hwnd); hwnd = nullptr; }
    initialized = false;
}
void Overlay::SetClickThrough(bool enabled) {
    LONG style = GetWindowLong(hwnd, GWL_EXSTYLE);
    if (enabled) {
        // Enable click-through
        style |= WS_EX_TRANSPARENT | WS_EX_LAYERED;
    }
    else {
        // Disable click-through
        style &= ~WS_EX_TRANSPARENT;
        // Keep WS_EX_LAYERED flag for transparency
        style |= WS_EX_LAYERED;
    }
    SetWindowLong(hwnd, GWL_EXSTYLE, style);
}
