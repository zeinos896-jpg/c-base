#pragma once
#include <d3d11.h>
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

class Overlay {
private:
    HWND hwnd;
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    IDXGISwapChain* swapChain;
    ID3D11RenderTargetView* renderTargetView;
    bool initialized;
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam); // Only once!
public:
    Overlay();
    ~Overlay();

    bool Initialize(const wchar_t* windowName, int width, int height);
    void BeginFrame();
    void EndFrame();
    void Shutdown();

    ID3D11Device* GetDevice() { return device; }
    ID3D11DeviceContext* GetContext() { return context; }
    bool IsInitialized() const { return initialized; }
    HWND GetWindowHandle() const { return hwnd; }
    void SetClickThrough(bool enabled);
};