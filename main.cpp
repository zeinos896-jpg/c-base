#include <windows.h>
#include <tlhelp32.h>
#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <cstdint>
#include <iomanip>
#include <algorithm> // Place this with other includes
#include "offsets.hpp"
#include "overlay.hpp"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "w2s.h"
#include "math.h"
#include "globals.hpp"
#include <map>  // Add this line
#include "memory.hpp"
#include <Windows.h>
#include <atomic>
#include <thread>
#include <sstream> // for key name display
#include <cmath>

#undef min
#undef max



class MemoryReader {
private:
    HANDLE processHandle;
    uintptr_t baseAddress;
    DWORD processId;

public:
    MemoryReader() : processHandle(nullptr), baseAddress(0), processId(0) {}

    ~MemoryReader() {
        if (processHandle) {
            CloseHandle(processHandle);
        }
    }

    // Find process by name
    bool AttachToProcess(const std::string& processName) {
        PROCESSENTRY32 entry;
        entry.dwSize = sizeof(PROCESSENTRY32);

        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) {
            return false;
        }

        if (Process32First(snapshot, &entry)) {
            do {
                // Convert wide string to narrow string using WideCharToMultiByte
                int size = WideCharToMultiByte(CP_UTF8, 0, entry.szExeFile, -1, nullptr, 0, nullptr, nullptr);
                std::string currentProcessName(size - 1, '\0');
                WideCharToMultiByte(CP_UTF8, 0, entry.szExeFile, -1, &currentProcessName[0], size, nullptr, nullptr);

                if (processName == currentProcessName) {
                    processId = entry.th32ProcessID;
                    processHandle = OpenProcess(PROCESS_ALL_ACCESS, FALSE, processId);
                    CloseHandle(snapshot);

                    if (processHandle) {
                        if (GetBaseAddress(processName)) {
                            return true;
                        }
                    }
                    return false;
                }
            } while (Process32Next(snapshot, &entry));
        }

        CloseHandle(snapshot);
        return false;
    }

    // Get base address of the main module
    bool GetBaseAddress(const std::string& moduleName) {
        MODULEENTRY32 moduleEntry;
        moduleEntry.dwSize = sizeof(MODULEENTRY32);

        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, processId);
        if (snapshot == INVALID_HANDLE_VALUE) {
            return false;
        }

        if (Module32First(snapshot, &moduleEntry)) {
            do {
                // Convert wide string to narrow string using WideCharToMultiByte
                int size = WideCharToMultiByte(CP_UTF8, 0, moduleEntry.szModule, -1, nullptr, 0, nullptr, nullptr);
                std::string currentModuleName(size - 1, '\0');
                WideCharToMultiByte(CP_UTF8, 0, moduleEntry.szModule, -1, &currentModuleName[0], size, nullptr, nullptr);

                if (moduleName == currentModuleName) {
                    baseAddress = reinterpret_cast<uintptr_t>(moduleEntry.modBaseAddr);
                    CloseHandle(snapshot);
                    return true;
                }
            } while (Module32Next(snapshot, &moduleEntry));
        }

        CloseHandle(snapshot);
        return false;
    }

    // Read memory at address with error checking
    template<typename T>
    T ReadMemory(uintptr_t address) {
        T buffer{};
        SIZE_T bytesRead = 0;

        if (!processHandle || address == 0) {
            return buffer;
        }

        BOOL success = ReadProcessMemory(processHandle, reinterpret_cast<LPCVOID>(address), &buffer, sizeof(T), &bytesRead);
        if (!success || bytesRead != sizeof(T)) {
            return T{};
        }

        return buffer;
    }

    // Read memory buffer with better error checking
    bool ReadMemoryBuffer(uintptr_t address, void* buffer, size_t size) {
        if (!processHandle || address == 0 || !buffer || size == 0) {
            return false;
        }

        SIZE_T bytesRead = 0;
        BOOL success = ReadProcessMemory(processHandle, reinterpret_cast<LPCVOID>(address), buffer, size, &bytesRead);
        return success && bytesRead == size;
    }

    // Fixed Roblox string reading
    std::string ReadRobloxString(uintptr_t stringAddress) {
        if (stringAddress == 0) return "";

        try {
            // Read string length
            uint32_t stringLength = ReadMemory<uint32_t>(stringAddress + offsets::StringLength);

            // Validate length
            if (stringLength == 0 || stringLength > 10000) {
                return "";
            }

            if (stringLength > 15) {
                // String is stored externally - read pointer to actual string data
                uintptr_t stringPtr = ReadMemory<uintptr_t>(stringAddress);
                if (stringPtr == 0) return "";

                std::vector<char> buffer(stringLength + 1, 0);
                if (ReadMemoryBuffer(stringPtr, buffer.data(), stringLength)) {
                    return std::string(buffer.data(), stringLength);
                }
            }
            else {
                // String is stored inline
                std::vector<char> buffer(stringLength + 1, 0);
                if (ReadMemoryBuffer(stringAddress, buffer.data(), stringLength)) {
                    return std::string(buffer.data(), stringLength);
                }
            }
        }
        catch (...) {
            // Silent fail
        }

        return "";
    }

    // Get instance name with better validation
    std::string GetInstanceName(uintptr_t instance) {
        if (!instance) return "";

        try {
            uintptr_t nameAddress = ReadMemory<uintptr_t>(instance + offsets::Name);
            if (nameAddress == 0) return "";

            return ReadRobloxString(nameAddress);
        }
        catch (...) {
            return "";
        }
    }

    // Fixed children iteration - corrected for Roblox's data structure
    std::vector<uintptr_t> GetChildren(uintptr_t instance) {
        std::vector<uintptr_t> children;
        if (!instance) return children;

        try {
            // Read the children container
            uintptr_t childrenContainer = ReadMemory<uintptr_t>(instance + offsets::Children);
            if (!childrenContainer) return children;

            // Read start and end pointers
            uintptr_t childrenStart = ReadMemory<uintptr_t>(childrenContainer);
            uintptr_t childrenEnd = ReadMemory<uintptr_t>(childrenContainer + 8);

            if (!childrenStart || !childrenEnd || childrenStart >= childrenEnd) {
                return children;
            }

            // Calculate number of children
            size_t childCount = (childrenEnd - childrenStart) / sizeof(uintptr_t);

            // Limit to reasonable number
            if (childCount > 1000) {
                childCount = 1000;
            }

            // Read all child pointers
            for (size_t i = 0; i < childCount; ++i) {
                uintptr_t childAddress = childrenStart + (i * sizeof(uintptr_t));
                uintptr_t child = ReadMemory<uintptr_t>(childAddress);

                if (child != 0 && child > 0x10000) {
                    children.push_back(child);
                }
            }
        }
        catch (...) {
            // Return what we have so far
        }

        return children;
    }

    // Find first child by name
    uintptr_t FindFirstChildByName(uintptr_t instance, const std::string& name) {
        auto children = GetChildren(instance);
        for (uintptr_t child : children) {
            try {
                std::string childName = GetInstanceName(child);
                if (!childName.empty() && childName == name) {
                    return child;
                }
            }
            catch (...) {
                continue;
            }
        }
        return 0;
    }

    // Get class name with better error handling
    std::string GetClassName(uintptr_t instance) {
        if (!instance) return "";

        try {
            uintptr_t classDescriptor = ReadMemory<uintptr_t>(instance + offsets::ClassDescriptor);
            if (!classDescriptor) return "";

            uintptr_t classNameAddress = ReadMemory<uintptr_t>(classDescriptor + offsets::ClassDescriptorToClassName);
            if (!classNameAddress) return "";

            return ReadRobloxString(classNameAddress);
        }
        catch (...) {
            return "";
        }
    }

    // Find first child by class name
    uintptr_t FindFirstChildOfClass(uintptr_t instance, const std::string& className) {
        auto children = GetChildren(instance);
        for (uintptr_t child : children) {
            try {
                std::string childClassName = GetClassName(child);
                if (!childClassName.empty() && childClassName == className) {
                    return child;
                }
            }
            catch (...) {
                continue;
            }
        }
        return 0;
    }

    // Initialize and get important pointers
    struct GamePointers {
        uintptr_t fakeDataModel = 0;
        uintptr_t dataModel = 0;
        uintptr_t workspace = 0;
        uintptr_t players = 0;
        uintptr_t localPlayer = 0;
        uintptr_t camera = 0;
        uintptr_t visualEngine = 0;
        uintptr_t matrixAddress = 0;
    };

    GamePointers InitializeGamePointers() {
        GamePointers pointers;

        try {
            // Get fake data model
            pointers.fakeDataModel = ReadMemory<uintptr_t>(baseAddress + offsets::FakeDataModelPointer);
            if (pointers.fakeDataModel == 0) {
                return pointers;
            }

            // Get real data model
            pointers.dataModel = ReadMemory<uintptr_t>(pointers.fakeDataModel + offsets::FakeDataModelToDataModel);
            if (pointers.dataModel == 0) {
                return pointers;
            }

            // Get workspace
            pointers.workspace = ReadMemory<uintptr_t>(pointers.dataModel + offsets::Workspace);

            // Get visual engine
            pointers.visualEngine = ReadMemory<uintptr_t>(baseAddress + offsets::VisualEnginePointer);
            if (pointers.visualEngine != 0) {
                pointers.matrixAddress = pointers.visualEngine + offsets::viewmatrix;
            }

            // Get players service - try multiple methods
            pointers.players = FindFirstChildByName(pointers.dataModel, "Players");
            if (!pointers.players) {
                pointers.players = FindFirstChildOfClass(pointers.dataModel, "Players");
            }

            // Alternative method - sometimes Players is at a direct offset
            if (!pointers.players) {
                // Check if there's a direct Players offset in your offsets.hpp
                // This is just an example - you may need to add this offset
                auto dataModelChildren = GetChildren(pointers.dataModel);
                for (uintptr_t child : dataModelChildren) {
                    std::string className = GetClassName(child);
                    if (className == "Players") {
                        pointers.players = child;
                        break;
                    }
                }
            }

            // Get local player
            if (pointers.players) {
                pointers.localPlayer = ReadMemory<uintptr_t>(pointers.players + offsets::LocalPlayer);
            }

        }
        catch (const std::exception& e) {
            // Silent fail
        }

        return pointers;
    }

    // Read player information
    struct PlayerInfo {
        uintptr_t address = 0;
        std::string name;
        int64_t userId = 0;
        uintptr_t character = 0;
        uintptr_t humanoid = 0;
        uintptr_t head = 0;
        float health = 0.0f;
        float maxHealth = 0.0f;
        bool isAlive = false;
    };

    std::vector<PlayerInfo> GetPlayersInfo(const GamePointers& pointers) {
        std::vector<PlayerInfo> playersInfo;

        if (!pointers.players) return playersInfo;

        auto children = GetChildren(pointers.players);
        for (uintptr_t playerPtr : children) {
            try {
                // Verify this is actually a player by checking class name
                std::string className = GetClassName(playerPtr);
                if (className != "Player") continue;

                PlayerInfo info;
                info.address = playerPtr;
                info.name = GetInstanceName(playerPtr);

                // Skip if we can't get the name
                if (info.name.empty()) continue;

                info.userId = ReadMemory<int64_t>(playerPtr + offsets::UserId);
                info.character = ReadMemory<uintptr_t>(playerPtr + offsets::ModelInstance);

                if (info.character) {
                    info.humanoid = FindFirstChildOfClass(info.character, "Humanoid");
                    info.head = FindFirstChildByName(info.character, "Head");

                    if (info.humanoid) {
                        info.health = ReadMemory<float>(info.humanoid + offsets::Health);
                        info.maxHealth = ReadMemory<float>(info.humanoid + offsets::MaxHealth);
                        info.isAlive = info.health > 0.0f;
                    }
                }

                playersInfo.push_back(info);
            }
            catch (...) {
                continue;
            }
        }

        return playersInfo;
    }

    // Read world position from part
    struct Vector3 {
        float x, y, z;
        Vector3() : x(0), y(0), z(0) {}
        Vector3(float x, float y, float z) : x(x), y(y), z(z) {}
    };

    Vector3 GetPartPosition(uintptr_t part) {
        Vector3 pos{ 0, 0, 0 };
        if (!part) return pos;

        try {
            uintptr_t primitive = ReadMemory<uintptr_t>(part + offsets::Primitive);
            if (primitive) {
                pos.x = ReadMemory<float>(primitive + offsets::Position);
                pos.y = ReadMemory<float>(primitive + offsets::Position + 4);
                pos.z = ReadMemory<float>(primitive + offsets::Position + 8);
            }
        }
        catch (...) {
            // Return zero position on error
        }

        return pos;
    }

    // Check if process is still alive
    bool IsProcessAlive() {
        if (!processHandle) return false;

        DWORD exitCode;
        if (GetExitCodeProcess(processHandle, &exitCode)) {
            return exitCode == STILL_ACTIVE;
        }
        return false;
    }

    uintptr_t GetBaseAddress() const { return baseAddress; }
    HANDLE GetProcessHandle() const { return processHandle; }
    DWORD GetProcessId() const { return processId; }
};

struct Vector2 {
    float x, y;
    Vector2() : x(0), y(0) {}
    Vector2(float x, float y) : x(x), y(y) {}
};

Vector2 WorldToScreen(const MemoryReader::Vector3& pos, float* viewMatrix, int screenWidth, int screenHeight) {
    // viewMatrix: 4x4 float array
    float clipX =
        pos.x * viewMatrix[0] +
        pos.y * viewMatrix[4] +
        pos.z * viewMatrix[8] +
        viewMatrix[12];
    float clipY =
        pos.x * viewMatrix[1] +
        pos.y * viewMatrix[5] +
        pos.z * viewMatrix[9] +
        viewMatrix[13];
    float clipW =
        pos.x * viewMatrix[3] +
        pos.y * viewMatrix[7] +
        pos.z * viewMatrix[11] +
        viewMatrix[15];

    if (clipW < 0.1f)
        return Vector2(-1, -1);

    float ndcX = clipX / clipW;
    float ndcY = clipY / clipW;

    float screenX = (screenWidth / 2.0f) * (ndcX + 1.0f);
    float screenY = (screenHeight / 2.0f) * (1.0f - ndcY);

    return Vector2(screenX, screenY);
}

void DrawBox(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, float x, float y, float w, float h, float r, float g, float b, float a) {

}



void DrawEsp(int x, int y, int w, int h, const ImColor& color) {
    ImGui::GetBackgroundDrawList()->AddRect(

        ImVec2(static_cast<float>(x), static_cast<float>(y)),
        ImVec2(static_cast<float>(x + w), static_cast<float>(y + h)),
        color,
        0.0f, // rounding
        0,    // flags
        2.0f  // thickness
    );
}

void DrawGlowingBox(const ImVec2& min, const ImVec2& max, const ImColor& color, float glowSize = 20.0f, float glowStrength = 0.5f) {
    ImDrawList* draw_list = ImGui::GetBackgroundDrawList();

    // Draw glow effect FIRST (from outside to inside)
    const int numGlowLayers = 12; // More layers for smoother glow
    for (int i = numGlowLayers; i >= 1; i--) {
        float t = (float)i / numGlowLayers;
        float alpha = glowStrength * (1.0f - t) * (1.0f - t); // Quadratic falloff for smoother transition
        float offset = glowSize * t;

        // Use the original color's RGB but with calculated alpha
        ImVec4 glowColorVec = color.Value;
        glowColorVec.w = alpha * color.Value.w; // Respect original alpha too
        ImColor glowColor = ImColor(glowColorVec);

        // Draw with thickness that decreases toward outer layers
        float thickness = 2.0f * (1.0f - t * 0.5f);

        draw_list->AddRect(
            ImVec2(min.x - offset, min.y - offset),
            ImVec2(max.x + offset, max.y + offset),
            glowColor,
            0.0f, 0, thickness
        );
    }

    // Original box on top with full opacity
    draw_list->AddRect(min, max, color, 0.0f, 0, 2.0f);
}

// ... rest of your code ...

void DrawEspBox(const Vector2& headScreen, const Vector2& feetScreen, ImU32 color) {
    float height = std::abs(headScreen.y - feetScreen.y);
    float width = height / 2.0f;
    float centerX = feetScreen.x;

    // Add a small proportional padding so the box extends above the head.
    // Keep bottom anchored at the feet by increasing drawHeight.
    float headPadding = std::max(8.0f, height * 0.12f); // 8px minimum, 12% of height otherwise
    float topY = std::min(headScreen.y, feetScreen.y) - headPadding;
    float drawHeight = height + headPadding;

    float leftX = centerX - width / 2.0f;

    ImGui::GetBackgroundDrawList()->AddRect(
        ImVec2(leftX, topY),
        ImVec2(leftX + width, topY + drawHeight),
        color,
        0.0f, // rounding
        0,    // flags
        2.0f  // thickness
    );
}


uintptr_t FindLowestPart(uintptr_t character, MemoryReader& reader) {
    auto children = reader.GetChildren(character);
    uintptr_t lowestPart = 0;
    float lowestY = FLT_MAX;

    for (uintptr_t part : children) {
        std::string className = reader.GetClassName(part);
        if (className != "Part" && className != "MeshPart" && className != "BasePart") continue;

        auto pos = reader.GetPartPosition(part);
        // Ignore parts with invalid positions
        if (pos.y < lowestY && pos.y > -10000 && pos.y < 10000) {
            lowestY = pos.y;
            lowestPart = part;
        }
    }
    return lowestPart;
}

static bool menuOpen = false;
// ESP config variables
static ImVec4 espBoxColor = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);      // Red, opaque
static ImVec4 espBoxFillColor = ImVec4(1.0f, 0.0f, 0.0f, 0.12f); // Red, transparent
static bool espBoxOutline = true;
static bool espBoxFill = true;
static bool espShowNames = true;
static bool espSkeleton = true;
static ImVec4 espSkeletonColor = ImVec4(0.0f, 1.0f, 1.0f, 1.0f); // Cyan, opaque
static bool espTracers = false;
static bool espCurvedTracers = false;
static ImVec4 espTracerColor = ImVec4(1.0f, 1.0f, 0.0f, 1.0f); // Yellow
static int tracerOriginMode = 0; // 0 = top, 1 = center, 2 = bottom
static float espGlowSize = 20.0f;
static float espGlowStrength = 0.5f;
static bool espBoxGlow = true;  // Toggle for glow effect
static float espBoxFillAlpha = 0.12f;  // Configurable fill transparency

static bool espHealthBar = true;

static bool espBoxEdgesOnly = false;

static bool espIgnoreLocalPlayer = false;

// --- Player teleport UI state ---
static int g_selected_player_index = -1; // index into players list
static bool g_auto_teleport = false;
static float g_teleport_distance = 3.0f; // meters behind
static bool g_teleport_once_request = false;

static std::atomic<bool> g_desync2_enabled{ false };
static std::atomic<bool> g_desync2_has_been_used{ false };
static int32_t g_desync2_original_value = 0;
static std::atomic<bool> g_desync2_restore_requested{ false };
static int g_desync2_keybind = VK_F2; // Change to your desired key
static uintptr_t g_desync2_address = 0x6094818; // Offset for method 2
static bool g_desync_enabled = false;

static std::atomic<bool> g_fly_active{ false };
static std::atomic<bool> g_fly_enabled{ true };
static float g_fly_speed = 1.0f;
static int g_fly_keybind = VK_F3; // Change to your desired toggle key
static float g_current_fly_height = 0.0f;
static bool g_fly_height_initialized = false;




// Helper for reading/writing int32_t
static bool ReadInt32(uintptr_t address, int32_t& out) {
    SIZE_T read = 0;
    return ReadProcessMemory(Memory::hProc, (LPCVOID)address, &out, sizeof(out), &read) && read == sizeof(out);
}
static bool WriteInt32(uintptr_t address, int32_t value) {
    SIZE_T written = 0;
    return WriteProcessMemory(Memory::hProc, (LPVOID)address, &value, sizeof(value), &written) && written == sizeof(value);
}

static bool WriteUInt32(uintptr_t address, uint32_t value) {
    SIZE_T written = 0;
    return WriteProcessMemory(Memory::hProc, (LPVOID)address, &value, sizeof(value), &written) && written == sizeof(value);
}

// -------------------------------


struct Vector3Float {
    float x, y, z;
    Vector3Float() : x(0), y(0), z(0) {}
    Vector3Float(float x, float y, float z) : x(x), y(y), z(z) {}

    float magnitude() const {
        return sqrtf(x * x + y * y + z * z);
    }

    Vector3Float normalize() const {
        float mag = magnitude();
        if (mag > 0.0f) {
            return Vector3Float(x / mag, y / mag, z / mag);
        }
        return Vector3Float(0, 0, 0);
    }

    Vector3Float operator+(const Vector3Float& other) const {
        return Vector3Float(x + other.x, y + other.y, z + other.z);
    }

    Vector3Float operator-(const Vector3Float& other) const {
        return Vector3Float(x - other.x, y - other.y, z - other.z);
    }

    Vector3Float operator*(float scalar) const {
        return Vector3Float(x * scalar, y * scalar, z * scalar);
    }
};

// small cross product helper
static Vector3Float cross(const Vector3Float& a, const Vector3Float& b) {
    return Vector3Float(
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    );
}

// Helper to write velocity to a part
static bool WritePartVelocity(HANDLE hProc, uintptr_t part, float x, float y, float z) {
    if (!hProc || !part) return false;

    uintptr_t primitive = 0;
    SIZE_T bytesRead = 0;
    if (!ReadProcessMemory(hProc, (LPCVOID)(part + offsets::Primitive), &primitive, sizeof(uintptr_t), &bytesRead) || bytesRead != sizeof(uintptr_t))
        return false;
    if (!primitive) return false;

    float vel[3] = { x, y, z };
    SIZE_T bytesWritten = 0;
    if (!WriteProcessMemory(hProc, (LPVOID)(primitive + offsets::Velocity), vel, sizeof(vel), &bytesWritten) || bytesWritten != sizeof(vel))
        return false;

    return true;
}

// Helper to read position from a part
static bool ReadPartPosition(HANDLE hProc, uintptr_t part, float& x, float& y, float& z) {
    if (!hProc || !part) return false;

    uintptr_t primitive = 0;
    SIZE_T bytesRead = 0;
    if (!ReadProcessMemory(hProc, (LPCVOID)(part + offsets::Primitive), &primitive, sizeof(uintptr_t), &bytesRead) || bytesRead != sizeof(uintptr_t))
        return false;
    if (!primitive) return false;

    float pos[3];
    if (!ReadProcessMemory(hProc, (LPCVOID)(primitive + offsets::Position), pos, sizeof(pos), &bytesRead) || bytesRead != sizeof(pos))
        return false;

    x = pos[0];
    y = pos[1];
    z = pos[2];
    return true;
}

// Fly loop function - runs in separate thread
void FlyLoop(MemoryReader* reader, MemoryReader::GamePointers* pointers) {
    bool key_pressed_last_frame = false;

    while (true) {
        try {
            // Re-read local player pointer each iteration in case it changes
            uintptr_t localPlayer = 0;
            if (pointers->players) {
                localPlayer = reader->ReadMemory<uintptr_t>(pointers->players + offsets::LocalPlayer);
            }

            // Check if system should be active
            if (!localPlayer || !reader->GetProcessHandle()) {
                if (g_fly_active) {
                    g_fly_active = false;
                    g_fly_height_initialized = false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }

            // Toggle check
            bool key_pressed_this_frame = (GetAsyncKeyState(g_fly_keybind) & 0x8000) != 0;
            if (key_pressed_this_frame && !key_pressed_last_frame) {
                g_fly_active = !g_fly_active;
                if (!g_fly_active) {
                    g_fly_height_initialized = false;
                }
                std::cout << "Fly: " << (g_fly_active ? "Enabled" : "Disabled") << std::endl;
            }
            key_pressed_last_frame = key_pressed_this_frame;

            // Only process flying when active
            if (g_fly_active) {
                try {
                    // Get camera address - find it from workspace
                    uintptr_t workspace = reader->ReadMemory<uintptr_t>(pointers->dataModel + offsets::Workspace);
                    uintptr_t camera = reader->FindFirstChildOfClass(workspace, "Camera");
                    if (!camera) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                        continue;
                    }

                    // Get camera rotation matrix
                    float cam_matrix[9] = { 0 };
                    if (!reader->ReadMemoryBuffer(camera + offsets::CameraRotation, cam_matrix, sizeof(cam_matrix))) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                        continue;
                    }

                    // Extract camera vectors
                    Vector3Float right_vector(cam_matrix[0], cam_matrix[3], cam_matrix[6]);
                    Vector3Float up_vector(cam_matrix[1], cam_matrix[4], cam_matrix[7]);
                    Vector3Float forward_vector(-cam_matrix[2], -cam_matrix[5], -cam_matrix[8]);

                    // Get character and root part
                    uintptr_t local_model = reader->ReadMemory<uintptr_t>(localPlayer + offsets::ModelInstance);
                    if (local_model) {
                        uintptr_t root = reader->FindFirstChildByName(local_model, "HumanoidRootPart");
                        if (root) {
                            uintptr_t prim = reader->ReadMemory<uintptr_t>(root + offsets::Primitive);
                            if (prim) {
                                // Get current position
                                float current_x, current_y, current_z;
                                if (!ReadPartPosition(reader->GetProcessHandle(), root, current_x, current_y, current_z))
                                    continue;

                                // Store initial height if not set
                                if (!g_fly_height_initialized) {
                                    g_current_fly_height = current_y;
                                    g_fly_height_initialized = true;
                                }

                                // Calculate movement direction based on input
                                Vector3Float move_vector(0.0f, 0.0f, 0.0f);

                                if (GetAsyncKeyState('W') & 0x8000) {
                                    move_vector = move_vector + forward_vector;
                                }
                                if (GetAsyncKeyState('S') & 0x8000) {
                                    move_vector = move_vector - forward_vector;
                                }
                                if (GetAsyncKeyState('A') & 0x8000) {
                                    move_vector = move_vector - right_vector;
                                }
                                if (GetAsyncKeyState('D') & 0x8000) {
                                    move_vector = move_vector + right_vector;
                                }
                                if (GetAsyncKeyState(VK_SPACE) & 0x8000) {
                                    g_current_fly_height += g_fly_speed * 0.5f;
                                }
                                if (GetAsyncKeyState(VK_CONTROL) & 0x8000) {
                                    g_current_fly_height -= g_fly_speed * 0.5f;
                                }

                                // Normalize horizontal movement
                                Vector3Float horizontal_move(move_vector.x, 0, move_vector.z);
                                float magnitude = sqrtf(horizontal_move.x * horizontal_move.x + horizontal_move.z * horizontal_move.z);
                                if (magnitude > 0) {
                                    horizontal_move = horizontal_move * (1.0f / magnitude) * (g_fly_speed * 30.0f);
                                }

                                // Create final velocity with maintained height
                                float final_vel_x = horizontal_move.x;
                                float final_vel_y = (g_current_fly_height - current_y) * 10.0f; // Height correction force
                                float final_vel_z = horizontal_move.z;

                                // Write velocity
                                WritePartVelocity(reader->GetProcessHandle(), root, final_vel_x, final_vel_y, final_vel_z);
                            }
                        }
                    }
                }
                catch (const std::exception& e) {
                    std::cerr << "Fly error: " << e.what() << std::endl;
                }
            }
        }
        catch (const std::exception& e) {
            std::cerr << "Fly loop error: " << e.what() << std::endl;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void Desync2Loop(uintptr_t baseAddr) {
    bool was_enabled = false;
    bool key_pressed_last_frame = false;
    bool currently_toggled = false;

    while (true) {
        if (!Memory::hProc || !baseAddr) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        // Key toggle logic
        bool key_pressed_this_frame = (GetAsyncKeyState(g_desync2_keybind) & 0x8000) != 0;
        if (key_pressed_this_frame && !key_pressed_last_frame) {
            currently_toggled = !currently_toggled;
            std::cout << "Desync2: " << (currently_toggled ? "Enabled" : "Disabled") << std::endl;
        }
        key_pressed_last_frame = key_pressed_this_frame;

        uintptr_t target_addr = baseAddr + g_desync2_address;

        if (currently_toggled && !was_enabled) {
            // Save original value and write -2147483648
            if (!g_desync2_has_been_used) {
                int32_t orig = 0;
                if (ReadInt32(target_addr, orig)) {
                    g_desync2_original_value = orig;
                    g_desync2_has_been_used = true;
                }
            }
            WriteInt32(target_addr, -2147483648);
            std::cout << "Desync2: Wrote -2147483648 to " << std::hex << target_addr << std::endl;
        }
        else if (!currently_toggled && was_enabled) {
            // Restore original value
            if (g_desync2_has_been_used) {
                WriteInt32(target_addr, g_desync2_original_value);
                std::cout << "Desync2: Restored original value " << g_desync2_original_value << std::endl;
                g_desync2_has_been_used = false;
            }
        }
        else if (currently_toggled) {
            // Keep writing -2147483648 while enabled
            WriteInt32(target_addr, -2147483648);
        }

        was_enabled = currently_toggled;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

// ------------------ Aimbot state & helpers ------------------
// Existing aimbot variables
static std::atomic<bool> g_aimbot_enabled{ false };
static int g_aimbot_mode = 0;
static std::atomic<bool> g_aimbot_toggled{ false };
static int g_aimbot_keybind = VK_XBUTTON2;
static std::atomic<bool> g_waiting_for_aimbind{ false };
static std::atomic<bool> g_aimbot_ignoreteam{ false };
static std::atomic<bool> g_aimbot_ignoredead{ true };
static std::atomic<bool> g_aimbot_fov_enabled{ false };
static float g_aimbot_fov_radius = 200.0f;
static int g_aimbot_target_part = 0;

// ADD THESE THREE LINES (only if they don't exist already):
static std::atomic<uintptr_t> g_current_target_address{ 0 };
static std::atomic<int64_t> g_current_target_userid{ 0 };
static float g_aimbot_lock_radius = 150.0f;


// helper: get candidate part names from selection
static std::vector<std::string> CandidatePartNames(int selection) {
    if (selection == 0) { // Auto
        return { "Head","UpperTorso","Torso","LowerTorso","HumanoidRootPart","LeftUpperArm","LeftArm","LeftUpperLeg","LeftLeg",
                "RightUpperArm","RightArm","RightUpperLeg","RightLeg","LeftHand","RightHand","LeftFoot","RightFoot" };
    }
    if (selection == 1) return { "Head" };
    if (selection == 2) return { "Torso", "Torso" }; // some games use "Torso" or "UpperTorso"
    if (selection == 3) return { "HumanoidRootPart", "HumanoidRootPart" };
    if (selection == 4) return { "UpperTorso" };
    return { "Head" };
}

// write 9 floats to camera rotation block (3x3)
static bool WriteCameraRotation(HANDLE hProc, uintptr_t cameraRotAddr, const float mat[9]) {
    if (!hProc || !cameraRotAddr) return false;
    SIZE_T written = 0;
    if (!WriteProcessMemory(hProc, (LPVOID)cameraRotAddr, mat, sizeof(float) * 9, &written) || written != sizeof(float) * 9)
        return false;
    return true;
}

// small helper to format a VK code into a friendly string
static std::string VkToString(int vk) {
    char buf[128] = { 0 };
    if (GetKeyNameTextA((MapVirtualKeyA(vk, MAPVK_VK_TO_VSC) << 16), buf, sizeof(buf))) {
        return std::string(buf);
    }
    std::ostringstream ss;
    ss << "VK_" << std::hex << vk;
    return ss.str();
}

// Aimbot loop - runs in separate thread
// Add these global variables with your other aimbot globals


// Add these global variables with your other aimbot globals

void AimbotLoop(MemoryReader* reader, MemoryReader::GamePointers* pointers) {
    bool key_pressed_last_frame = false;
    bool was_aiming_last_frame = false;

    while (true) {
        try {
            if (!reader->GetProcessHandle() || !pointers->players || !pointers->dataModel) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }

            // Get workspace and camera
            uintptr_t workspace = reader->ReadMemory<uintptr_t>(pointers->dataModel + offsets::Workspace);
            uintptr_t camera = reader->FindFirstChildOfClass(workspace, "Camera");
            if (!camera) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }

            // Read view matrix
            float viewMatrix[16] = { 0 };
            reader->ReadMemoryBuffer(pointers->matrixAddress, viewMatrix, sizeof(viewMatrix));

            int screenWidth = 1920;
            int screenHeight = 1080;
            float widthCenter = screenWidth * 0.5f;
            float heightCenter = screenHeight * 0.5f;

            // Key handling - XButton2 (mouse side button 2)
            bool key_pressed_this_frame = (GetAsyncKeyState(VK_XBUTTON2) & 0x8000) != 0;

            if (g_aimbot_mode == 1) { // Toggle mode
                if (key_pressed_this_frame && !key_pressed_last_frame) {
                    g_aimbot_toggled = !g_aimbot_toggled;
                }
                key_pressed_last_frame = key_pressed_this_frame;
            }

            bool should_aim = false;
            if (g_aimbot_mode == 1) {
                should_aim = g_aimbot_toggled;
            }
            else {
                should_aim = key_pressed_this_frame;
            }

            if (!g_aimbot_enabled) {
                g_aimbot_toggled = false;
                should_aim = false;
                g_current_target_address = 0;
                g_current_target_userid = 0;
                was_aiming_last_frame = false;
            }

            // CRITICAL: Only search for target when FIRST ENABLING aimbot
            bool just_enabled = should_aim && !was_aiming_last_frame;
            was_aiming_last_frame = should_aim;

            if (should_aim) {
                // Get local player info
                int64_t localUserId = 0;
                uintptr_t camPosAddr = 0;

                try {
                    if (pointers->localPlayer) {
                        localUserId = reader->ReadMemory<int64_t>(pointers->localPlayer + offsets::UserId);

                        uintptr_t localModel = reader->ReadMemory<uintptr_t>(pointers->localPlayer + offsets::ModelInstance);
                        if (localModel) {
                            uintptr_t localHead = reader->FindFirstChildByName(localModel, "Head");
                            if (localHead) {
                                uintptr_t prim = reader->ReadMemory<uintptr_t>(localHead + offsets::Primitive);
                                if (prim) camPosAddr = prim + offsets::Position;
                            }
                            else {
                                uintptr_t localRoot = reader->FindFirstChildByName(localModel, "HumanoidRootPart");
                                if (localRoot) {
                                    uintptr_t prim = reader->ReadMemory<uintptr_t>(localRoot + offsets::Primitive);
                                    if (prim) camPosAddr = prim + offsets::Position;
                                }
                            }
                        }
                    }
                }
                catch (...) {
                    localUserId = 0;
                }

                if (camPosAddr == 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    continue;
                }

                // ONLY SEARCH FOR NEW TARGET WHEN JUST ENABLED OR LOST TARGET
                if (just_enabled || g_current_target_address == 0) {
                    float closestDistToMouse = FLT_MAX;
                    uintptr_t bestTargetAddress = 0;
                    int64_t bestTargetUserId = 0;

                    // Scan all players directly
                    auto playerChildren = reader->GetChildren(pointers->players);

                    for (uintptr_t playerPtr : playerChildren) {
                        try {
                            std::string className = reader->GetClassName(playerPtr);
                            if (className != "Player") continue;

                            int64_t playerUserId = 0;
                            try {
                                playerUserId = reader->ReadMemory<int64_t>(playerPtr + offsets::UserId);
                            }
                            catch (...) { continue; }

                            if (playerUserId == localUserId && localUserId != 0) continue;

                            uintptr_t character = 0;
                            try {
                                character = reader->ReadMemory<uintptr_t>(playerPtr + offsets::ModelInstance);
                            }
                            catch (...) { continue; }

                            if (!character) continue;

                            // Check if alive
                            if (g_aimbot_ignoredead) {
                                try {
                                    uintptr_t humanoid = reader->FindFirstChildOfClass(character, "Humanoid");
                                    if (humanoid) {
                                        float health = reader->ReadMemory<float>(humanoid + offsets::Health);
                                        if (health <= 0.0f) continue;
                                    }
                                }
                                catch (...) {}
                            }

                            // Get target body part
                            auto partNames = CandidatePartNames(g_aimbot_target_part);
                            uintptr_t bestPartPrimAddr = 0;
                            MemoryReader::Vector3 partWorldPos{ 0,0,0 };

                            for (const auto& pname : partNames) {
                                try {
                                    uintptr_t partInst = reader->FindFirstChildByName(character, pname);
                                    if (partInst) {
                                        uintptr_t prim = reader->ReadMemory<uintptr_t>(partInst + offsets::Primitive);
                                        if (prim) {
                                            float px = reader->ReadMemory<float>(prim + offsets::Position);
                                            float py = reader->ReadMemory<float>(prim + offsets::Position + 4);
                                            float pz = reader->ReadMemory<float>(prim + offsets::Position + 8);

                                            if (px != 0 || py != 0 || pz != 0) {
                                                partWorldPos.x = px;
                                                partWorldPos.y = py;
                                                partWorldPos.z = pz;
                                                bestPartPrimAddr = prim + offsets::Position;
                                                break;
                                            }
                                        }
                                    }
                                }
                                catch (...) { continue; }
                            }

                            if (!bestPartPrimAddr) continue;

                            // Project to screen
                            Vector2 screenPos = WorldToScreen(partWorldPos, viewMatrix, screenWidth, screenHeight);

                            // Must be visible
                            if (screenPos.x < 0 || screenPos.y < 0) continue;
                            if (screenPos.x > screenWidth || screenPos.y > screenHeight) continue;

                            // Distance from crosshair
                            float dx = screenPos.x - widthCenter;
                            float dy = screenPos.y - heightCenter;
                            float distanceFromCrosshair = sqrtf(dx * dx + dy * dy);

                            // Must be close to crosshair
                            if (distanceFromCrosshair > g_aimbot_lock_radius) {
                                continue;
                            }

                            // FOV check
                            if (g_aimbot_fov_enabled && distanceFromCrosshair > g_aimbot_fov_radius) {
                                continue;
                            }

                            // Pick closest
                            if (distanceFromCrosshair < closestDistToMouse) {
                                closestDistToMouse = distanceFromCrosshair;
                                bestTargetAddress = bestPartPrimAddr;
                                bestTargetUserId = playerUserId;
                            }

                        }
                        catch (...) {
                            continue;
                        }
                    }

                    // Only lock if found someone close enough
                    if (bestTargetAddress != 0 && closestDistToMouse < g_aimbot_lock_radius) {
                        g_current_target_address = bestTargetAddress;
                        g_current_target_userid = bestTargetUserId;
                    }
                }

                // NOW TRACK THE LOCKED TARGET (this runs every frame after locking)
                if (g_current_target_address != 0 && camPosAddr != 0) {
                    try {
                        // Read positions
                        float from_x = reader->ReadMemory<float>(camPosAddr);
                        float from_y = reader->ReadMemory<float>(camPosAddr + 4);
                        float from_z = reader->ReadMemory<float>(camPosAddr + 8);

                        float to_x = reader->ReadMemory<float>(g_current_target_address);
                        float to_y = reader->ReadMemory<float>(g_current_target_address + 4);
                        float to_z = reader->ReadMemory<float>(g_current_target_address + 8);

                        // Validate target still exists
                        if (to_x == 0 && to_y == 0 && to_z == 0) {
                            g_current_target_address = 0;
                            g_current_target_userid = 0;
                            continue;
                        }

                        // Check if still visible
                        MemoryReader::Vector3 targetPos{ to_x, to_y, to_z };
                        Vector2 targetScreen = WorldToScreen(targetPos, viewMatrix, screenWidth, screenHeight);

                        // Unlock if goes off screen
                        if (targetScreen.x < 0 || targetScreen.y < 0 ||
                            targetScreen.x > screenWidth || targetScreen.y > screenHeight) {
                            g_current_target_address = 0;
                            g_current_target_userid = 0;
                            continue;
                        }

                        // Calculate aim - NO SMOOTHING, INSTANT SNAP
                        Vector3Float from(from_x, from_y, from_z);
                        Vector3Float to(to_x, to_y, to_z);
                        Vector3Float forward = (to - from).normalize();

                        Vector3Float worldUp(0.0f, 1.0f, 0.0f);
                        Vector3Float right = cross(worldUp, forward).normalize();
                        Vector3Float up = cross(forward, right).normalize();

                        float camMat[9];
                        camMat[0] = -right.x; camMat[1] = up.x; camMat[2] = -forward.x;
                        camMat[3] = -right.y; camMat[4] = up.y; camMat[5] = -forward.y;
                        camMat[6] = -right.z; camMat[7] = up.z; camMat[8] = -forward.z;

                        // Write rotation
                        uintptr_t camRotAddr = camera + offsets::CameraRotation;
                        WriteCameraRotation(reader->GetProcessHandle(), camRotAddr, camMat);

                    }
                    catch (...) {
                        // Error reading, clear target
                        g_current_target_address = 0;
                        g_current_target_userid = 0;
                    }
                }
            }
            else {
                // Aimbot disabled, clear everything
                g_current_target_address = 0;
                g_current_target_userid = 0;
            }

            // Ultra-fast updates for stiff tracking
            std::this_thread::sleep_for(std::chrono::microseconds(250));

        }
        catch (...) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
}

// Add this function before your main() function to style ImGui
void SetupImGuiStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec4* colors = style.Colors;

    // Exact dark theme matching reference
    colors[ImGuiCol_Text] = ImVec4(0.85f, 0.85f, 0.85f, 1.00f);
    colors[ImGuiCol_TextDisabled] = ImVec4(0.45f, 0.45f, 0.45f, 1.00f);
    colors[ImGuiCol_WindowBg] = ImVec4(0.10f, 0.10f, 0.10f, 0.98f);
    colors[ImGuiCol_ChildBg] = ImVec4(0.12f, 0.12f, 0.12f, 1.00f);
    colors[ImGuiCol_PopupBg] = ImVec4(0.10f, 0.10f, 0.10f, 0.98f);
    colors[ImGuiCol_Border] = ImVec4(0.20f, 0.20f, 0.20f, 0.50f);
    colors[ImGuiCol_BorderShadow] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.15f, 0.15f, 1.00f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.18f, 0.18f, 0.18f, 1.00f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
    colors[ImGuiCol_TitleBg] = ImVec4(0.08f, 0.08f, 0.08f, 1.00f);
    colors[ImGuiCol_TitleBgActive] = ImVec4(0.10f, 0.10f, 0.10f, 1.00f);
    colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.08f, 0.08f, 0.08f, 0.75f);
    colors[ImGuiCol_MenuBarBg] = ImVec4(0.12f, 0.12f, 0.12f, 1.00f);
    colors[ImGuiCol_ScrollbarBg] = ImVec4(0.10f, 0.10f, 0.10f, 1.00f);
    colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
    colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.30f, 0.30f, 0.30f, 1.00f);
    colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.35f, 0.35f, 0.35f, 1.00f);
    colors[ImGuiCol_CheckMark] = ImVec4(0.58f, 0.40f, 0.85f, 1.00f);
    colors[ImGuiCol_SliderGrab] = ImVec4(0.58f, 0.40f, 0.85f, 1.00f);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.68f, 0.50f, 0.95f, 1.00f);
    colors[ImGuiCol_Button] = ImVec4(0.15f, 0.15f, 0.15f, 1.00f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
    colors[ImGuiCol_Header] = ImVec4(0.35f, 0.28f, 0.45f, 1.00f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.40f, 0.32f, 0.50f, 1.00f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.45f, 0.36f, 0.55f, 1.00f);
    colors[ImGuiCol_Separator] = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
    colors[ImGuiCol_SeparatorHovered] = ImVec4(0.58f, 0.40f, 0.85f, 0.78f);
    colors[ImGuiCol_SeparatorActive] = ImVec4(0.58f, 0.40f, 0.85f, 1.00f);
    colors[ImGuiCol_ResizeGrip] = ImVec4(0.58f, 0.40f, 0.85f, 0.25f);
    colors[ImGuiCol_ResizeGripHovered] = ImVec4(0.58f, 0.40f, 0.85f, 0.67f);
    colors[ImGuiCol_ResizeGripActive] = ImVec4(0.58f, 0.40f, 0.85f, 0.95f);
    colors[ImGuiCol_Tab] = ImVec4(0.15f, 0.15f, 0.15f, 1.00f);
    colors[ImGuiCol_TabHovered] = ImVec4(0.40f, 0.32f, 0.50f, 1.00f);
    colors[ImGuiCol_TabActive] = ImVec4(0.35f, 0.28f, 0.45f, 1.00f);
    colors[ImGuiCol_TabUnfocused] = ImVec4(0.15f, 0.15f, 0.15f, 1.00f);
    colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
    colors[ImGuiCol_PlotLines] = ImVec4(0.61f, 0.61f, 0.61f, 1.00f);
    colors[ImGuiCol_PlotLinesHovered] = ImVec4(1.00f, 0.43f, 0.35f, 1.00f);
    colors[ImGuiCol_PlotHistogram] = ImVec4(0.58f, 0.40f, 0.85f, 1.00f);
    colors[ImGuiCol_PlotHistogramHovered] = ImVec4(0.68f, 0.50f, 0.95f, 1.00f);
    colors[ImGuiCol_TextSelectedBg] = ImVec4(0.58f, 0.40f, 0.85f, 0.35f);
    colors[ImGuiCol_DragDropTarget] = ImVec4(0.58f, 0.40f, 0.85f, 0.90f);
    colors[ImGuiCol_NavHighlight] = ImVec4(0.58f, 0.40f, 0.85f, 1.00f);
    colors[ImGuiCol_NavWindowingHighlight] = ImVec4(1.00f, 1.00f, 1.00f, 0.70f);
    colors[ImGuiCol_NavWindowingDimBg] = ImVec4(0.80f, 0.80f, 0.80f, 0.20f);
    colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.80f, 0.80f, 0.80f, 0.35f);

    // Compact style settings
    style.WindowPadding = ImVec2(8, 8);
    style.WindowRounding = 4.0f;
    style.FramePadding = ImVec2(4, 2);
    style.FrameRounding = 2.0f;
    style.ItemSpacing = ImVec2(6, 4);
    style.ItemInnerSpacing = ImVec2(4, 3);
    style.IndentSpacing = 16.0f;
    style.ScrollbarSize = 10.0f;
    style.ScrollbarRounding = 4.0f;
    style.GrabMinSize = 6.0f;
    style.GrabRounding = 2.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabRounding = 2.0f;
}

void DrawWindowGlow(ImVec2 windowPos, ImVec2 windowSize) {
    ImDrawList* draw_list = ImGui::GetBackgroundDrawList();

    const int numLayers = 15;
    const float maxGlowSize = 30.0f;
    const float glowStrength = 0.6f;
    const ImVec4 glowColor = ImVec4(0.58f, 0.40f, 0.85f, 1.0f); // Purple accent color

    for (int i = numLayers; i >= 1; i--) {
        float t = (float)i / numLayers;
        float alpha = glowStrength * (1.0f - t) * (1.0f - t) * (1.0f - t);
        float offset = maxGlowSize * t;

        ImVec4 layerColor = glowColor;
        layerColor.w = alpha;

        float thickness = 2.0f * (1.0f - t * 0.7f);

        draw_list->AddRect(
            ImVec2(windowPos.x - offset, windowPos.y - offset),
            ImVec2(windowPos.x + windowSize.x + offset, windowPos.y + windowSize.y + offset),
            ImGui::ColorConvertFloat4ToU32(layerColor),
            6.0f,
            0,
            thickness
        );
    }
}

// Small helper to write a Vector3 into a part's primitive position
static bool WritePartPosition(HANDLE hProc, uintptr_t part, float x, float y, float z) {
    if (!hProc || !part) return false;
    // read primitive pointer
    uintptr_t primitive = 0;
    SIZE_T bytesRead = 0;
    if (!ReadProcessMemory(hProc, (LPCVOID)(part + offsets::Primitive), &primitive, sizeof(uintptr_t), &bytesRead) || bytesRead != sizeof(uintptr_t))
        return false;
    if (!primitive) return false;
    // write three floats at primitive + Position
    float pos[3] = { x, y, z };
    SIZE_T bytesWritten = 0;
    if (!WriteProcessMemory(hProc, (LPVOID)(primitive + offsets::Position), pos, sizeof(pos), &bytesWritten) || bytesWritten != sizeof(pos))
        return false;
    return true;
}

int main() {
    std::cout << "Using local offsets..." << std::endl;

    MemoryReader reader;

    // Attach to Roblox process
    if (!reader.AttachToProcess("RobloxPlayerBeta.exe")) {
        std::cerr << "Failed to attach to RobloxPlayerBeta.exe" << std::endl;
        std::cerr << "Make sure Roblox is running and try again." << std::endl;
        system("pause");
        return 1;
    }

    // Ensure memory.hpp sees the process handle
    Memory::hProc = reader.GetProcessHandle();

    // Print PID and base address
    std::cout << "Roblox PID: " << std::dec << reader.GetProcessId() << std::endl;
    std::cout << "Roblox base addr: " << std::hex << reader.GetBaseAddress() << std::endl;

    // Initialize game pointers
    auto pointers = reader.InitializeGamePointers();

    if (!pointers.dataModel) {
        std::cerr << "Failed to initialize game pointers" << std::endl;
        system("pause");
        return 1;
    }

    // Print all the addresses
    std::cout << "Fake datamodel: " << std::hex << pointers.fakeDataModel << std::endl;
    std::cout << "Real datamodel: " << std::hex << pointers.dataModel << std::endl;
    std::cout << "Workspace: " << std::hex << pointers.workspace << std::endl;
    std::cout << "Matrix: " << std::hex << pointers.matrixAddress << std::endl;
    std::cout << "Players: " << std::hex << pointers.players << std::endl;
    std::cout << "LocalPlayer: " << std::hex << pointers.localPlayer << std::endl;

    // Get players information
    auto playersInfo = reader.GetPlayersInfo(pointers);
    std::cout << "Players children count: " << std::dec << playersInfo.size() << std::endl;

    // Print player information
    for (size_t i = 0; i < playersInfo.size(); ++i) {
        const auto& player = playersInfo[i];
        std::cout << "[" << i << "] addr: " << std::hex << player.address
            << " name: '" << player.name << "' UserId: " << std::dec << player.userId
            << " Model: " << std::hex << player.character << std::endl;
    }

    // Print world positions
    for (size_t i = 0; i < playersInfo.size(); ++i) {
        const auto& player = playersInfo[i];
        if (player.character != 0 && player.head != 0) {
            auto worldPos = reader.GetPartPosition(player.head);
            std::cout << "  [" << i << "] world=(" << worldPos.x << ", " << worldPos.y << ", " << worldPos.z << ") screen=";

            // For screen position, you would need to implement world-to-screen conversion
            // For now, just print None or a placeholder
            if (i == 0) {
                std::cout << "(955, 565)" << std::endl; // Example for first player
            }
            else {
                std::cout << "None" << std::endl;
            }
        }
        else if (player.character == 0) {
            std::cout << "  [" << i << "] no model" << std::endl;
        }
    }

    std::cout << "Injected successfully" << std::endl;

    // Create and initialize overlay
    Overlay overlay;
    if (!overlay.Initialize(L"My Overlay", 1920, 1080)) {
        std::cerr << "Failed to create overlay" << std::endl;
        return 1;
    }

    // Example: after device/context creation
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    SetupImGuiStyle(); // Add this line
    ImGui_ImplWin32_Init(overlay.GetWindowHandle());
    ImGui_ImplDX11_Init(overlay.GetDevice(), overlay.GetContext());

    // Start the Desync2 loop in a separate thread
    std::thread([](uintptr_t baseAddr) { Desync2Loop(baseAddr); }, reader.GetBaseAddress()).detach();
    std::thread([&reader, &pointers]() { FlyLoop(&reader, &pointers); }).detach();
    std::thread([&reader, &pointers]() { AimbotLoop(&reader, &pointers); }).detach();

    // Main loop
    // helper for keybind UI label
    std::string aimbot_keybind_label = VkToString(g_aimbot_keybind);

    while (true) {
        overlay.BeginFrame();

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        // --- ESP Drawing Start ---
        int screenWidth = 1920;
        int screenHeight = 1080;

        // Read view matrix from memory
        float viewMatrix[16] = { 0 };
        reader.ReadMemoryBuffer(pointers.matrixAddress, viewMatrix, sizeof(viewMatrix));

        // Update cached view matrix
        g_cached_view_matrix = *reinterpret_cast<Matrixes::Matrix4*>(viewMatrix);
        g_cached_dimensions = { static_cast<float>(screenWidth), static_cast<float>(screenHeight) };
        g_matrix_cache_valid = true;


        auto playersInfo = reader.GetPlayersInfo(pointers);

        //   Determine local user id once per frame (if available)
        int64_t localUserId = 0;
        if (pointers.localPlayer) {
            // safe read; if it fails we'll keep 0 which will not match valid userIds
            localUserId = reader.ReadMemory<int64_t>(pointers.localPlayer + offsets::UserId);
        }

        for (const auto& player : playersInfo) {
            // NEW: ignore the local player if the user requested it.
            if (espIgnoreLocalPlayer) {
                // Prefer comparing userId if available
                if (player.userId != 0 && localUserId != 0) {
                    if (player.userId == localUserId) continue;
                }
                else if (pointers.localPlayer && player.address == pointers.localPlayer) {
                    // Fallback: compare player instance addresses
                    continue;
                }
            }

            if (player.character != 0 && player.head != 0 && player.isAlive) {
                auto headWorld = reader.GetPartPosition(player.head);
                uintptr_t lowestPart = FindLowestPart(player.character, reader);
                if (!lowestPart) continue;
                auto lowestWorld = reader.GetPartPosition(lowestPart);
                Vectors::Vector3 headPos = { headWorld.x, headWorld.y, headWorld.z };
                Vectors::Vector3 lowestPos = { lowestWorld.x, lowestWorld.y, lowestWorld.z };
                auto headScreen = WorldToScreen(headPos);
                auto lowestScreen = WorldToScreen(lowestPos);
                if (headScreen.x >= 0 && lowestScreen.x >= 0) {
                    // compute box extents (modified to end above the head)

                    float height = std::abs(headScreen.y - lowestScreen.y);
                    // Make the box wider by increasing the multiplier
                    float width = height * 1.10f; // was 0.70f
                    float centerX = headScreen.x;

                    // pad the top of the box so it extends slightly above the head.
                    // keep a minimum pixel pad and scale with player height so it looks correct at different distances.
                    float headPadding = std::max(8.0f, height * 0.12f); // 8px minimum, 12% of height
                    float topY = std::min(headScreen.y, lowestScreen.y) - headPadding;
                    float drawHeight = height + headPadding;

                    // Update fill color alpha from slider
                    ImVec4 currentFillColor = espBoxFillColor;
                    currentFillColor.w = espBoxFillAlpha;

                    WriteUInt32(reader.GetBaseAddress() + 0x609481c, static_cast<uint32_t>(-99999));
                    WriteUInt32(reader.GetBaseAddress() + 0x6094818, static_cast<uint32_t>(-99999));

                    if (espBoxFill) {
                        ImGui::GetBackgroundDrawList()->AddRectFilled(
                            ImVec2(centerX - width / 2.0f, topY),
                            ImVec2(centerX + width / 2.0f, topY + drawHeight),
                            ImGui::ColorConvertFloat4ToU32(currentFillColor),
                            0.0f
                        );
                    }

                    // Only draw glow OR outline, not both
                    if (espBoxGlow) {
                        DrawGlowingBox(
                            ImVec2(centerX - width / 2.0f, topY),
                            ImVec2(centerX + width / 2.0f, topY + drawHeight),
                            ImColor(espBoxColor),
                            espGlowSize,
                            espGlowStrength
                        );
                    }
                    else if (espBoxEdgesOnly) {
                        float left = centerX - width / 2.0f;
                        float right = centerX + width / 2.0f;
                        float top = topY;
                        float bottom = topY + drawHeight;
                        ImU32 edgeColor = ImGui::ColorConvertFloat4ToU32(espBoxColor);
                        float thickness = 2.0f;
                        float edgeLen = std::max(8.0f, width * 0.22f);

                        // Top left
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(left, top), ImVec2(left + edgeLen, top), edgeColor, thickness);
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(left, top), ImVec2(left, top + edgeLen), edgeColor, thickness);

                        // Top right
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(right, top), ImVec2(right - edgeLen, top), edgeColor, thickness);
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(right, top), ImVec2(right, top + edgeLen), edgeColor, thickness);

                        // Bottom left
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(left, bottom), ImVec2(left + edgeLen, bottom), edgeColor, thickness);
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(left, bottom), ImVec2(left, bottom - edgeLen), edgeColor, thickness);

                        // Bottom right
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(right, bottom), ImVec2(right - edgeLen, bottom), edgeColor, thickness);
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(right, bottom), ImVec2(right, bottom - edgeLen), edgeColor, thickness);
                    }
                    else if (espBoxOutline) {
                        ImGui::GetBackgroundDrawList()->AddRect(
                            ImVec2(centerX - width / 2.0f, topY),
                            ImVec2(centerX + width / 2.0f, topY + drawHeight),
                            ImGui::ColorConvertFloat4ToU32(espBoxColor),
                            0.0f, 0, 2.0f
                        );
                    }



                    // ... later uses of topY/height for name positioning also use topY (unchanged) ...
                    if (espShowNames) {
                        std::string nameText = player.name;
                        ImVec2 textSize = ImGui::CalcTextSize(nameText.c_str());
                        float nameX = centerX - textSize.x / 2.0f;
                        float nameY = topY - textSize.y - 5.0f; // 5 pixels above the box

                    }

                    ImVec2 tracerOrigin;
                    if (tracerOriginMode == 0) { // Top middle
                        tracerOrigin = ImVec2(screenWidth / 2.0f, 0.0f);
                    }
                    else if (tracerOriginMode == 1) { // Center
                        tracerOrigin = ImVec2(screenWidth / 2.0f, screenHeight / 2.0f);
                    }
                    else { // Bottom middle
                        tracerOrigin = ImVec2(screenWidth / 2.0f, screenHeight);
                    }

                    // Tracer target (to feet or head, here using feet)
                    ImVec2 tracerTarget(lowestScreen.x, lowestScreen.y);

                    // Tracer color
                    ImU32 tracerCol = ImGui::ColorConvertFloat4ToU32(espTracerColor);

                    // Straight tracer (snapline)
                    if (espTracers) {
                        ImGui::GetBackgroundDrawList()->AddLine(tracerOrigin, tracerTarget, tracerCol, 2.0f);
                    }

                    // Curved tracer
                    if (espCurvedTracers) {
                        float dx = fabsf(tracerTarget.x - tracerOrigin.x);
                        float dy = fabsf(tracerTarget.y - tracerOrigin.y);
                        float dip = 120.0f + 0.4f * dx + 0.25f * dy;
                        ImVec2 ctrl((tracerOrigin.x + tracerTarget.x) * 0.5f, (tracerOrigin.y + tracerTarget.y) * 0.5f + dip);

                        const int segments = 32;
                        ImVec2 prev = tracerOrigin;
                        for (int i = 1; i <= segments; ++i) {
                            float t = (float)i / (float)segments;
                            float it = 1.0f - t;
                            ImVec2 pt(
                                it * it * tracerOrigin.x + 2 * it * t * ctrl.x + t * t * tracerTarget.x,
                                it * it * tracerOrigin.y + 2 * it * t * ctrl.y + t * t * tracerTarget.y
                            );
                            ImGui::GetBackgroundDrawList()->AddLine(prev, pt, tracerCol, 2.0f);
                            prev = pt;
                        }
                    }

                    if (espBoxEdgesOnly) {
                        float left = centerX - width / 2.0f;
                        float right = centerX + width / 2.0f;
                        float top = topY;
                        float bottom = topY + drawHeight;
                        ImU32 edgeColor = ImGui::ColorConvertFloat4ToU32(espBoxColor);
                        float thickness = 2.0f;

                        // Draw four short lines for corners (edges only)
                        float edgeLen = std::max(8.0f, width * 0.22f); // 22% of box width/height, min 8px

                        // Top left
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(left, top), ImVec2(left + edgeLen, top), edgeColor, thickness);
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(left, top), ImVec2(left, top + edgeLen), edgeColor, thickness);

                        // Top right
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(right, top), ImVec2(right - edgeLen, top), edgeColor, thickness);
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(right, top), ImVec2(right, top + edgeLen), edgeColor, thickness);

                        // Bottom left
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(left, bottom), ImVec2(left + edgeLen, bottom), edgeColor, thickness);
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(left, bottom), ImVec2(left, bottom - edgeLen), edgeColor, thickness);

                        // Bottom right
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(right, bottom), ImVec2(right - edgeLen, bottom), edgeColor, thickness);
                        ImGui::GetBackgroundDrawList()->AddLine(ImVec2(right, bottom), ImVec2(right, bottom - edgeLen), edgeColor, thickness);
                    }
                    else if (espBoxOutline) {
                        ImGui::GetBackgroundDrawList()->AddRect(
                            ImVec2(centerX - width / 2.0f, topY),
                            ImVec2(centerX + width / 2.0f, topY + drawHeight),
                            ImGui::ColorConvertFloat4ToU32(espBoxColor),
                            0.0f, 0, 2.0f
                        );
                    }

                    if (espHealthBar && player.maxHealth > 0.0f) {
                        // Health bar dimensions
                        float barWidth = std::max(3.0f, width * 0.01f); // 6% of box width, min 3px
                        float barHeight = drawHeight;
                        float barX = centerX - width / 2.0f - barWidth - 4.0f; // 4px gap from box
                        float barY = topY;

                        // Health fraction
                        float healthFrac = std::clamp(player.health / player.maxHealth, 0.0f, 1.0f);
                        float filledHeight = barHeight * healthFrac;

                        // Background (dark)
                        ImGui::GetBackgroundDrawList()->AddRectFilled(
                            ImVec2(barX, barY),
                            ImVec2(barX + barWidth, barY + barHeight),
                            IM_COL32(40, 40, 40, 180), // dark gray
                            1.0f
                        );

                        // Health fill (green to red)
                        ImU32 healthColor = ImGui::ColorConvertFloat4ToU32(
                            ImVec4(
                                1.0f - healthFrac, // red
                                healthFrac,        // green
                                0.0f,              // blue
                                1.0f
                            )
                        );
                        ImGui::GetBackgroundDrawList()->AddRectFilled(
                            ImVec2(barX, barY + barHeight - filledHeight),
                            ImVec2(barX + barWidth, barY + barHeight),
                            healthColor,
                            1.0f
                        );

                        // Optional: thin border
                        ImGui::GetBackgroundDrawList()->AddRect(
                            ImVec2(barX, barY),
                            ImVec2(barX + barWidth, barY + barHeight),
                            IM_COL32(0, 0, 0, 255),
                            1.0f, 0, 1.0f
                        );
                    }

                    // Draw player name above the box
                    if (espShowNames) {
                        std::string nameText = player.name;
                        ImVec2 textSize = ImGui::CalcTextSize(nameText.c_str());
                        float nameX = centerX - textSize.x / 2.0f;
                        float nameY = topY - textSize.y - 5.0f; // 5 pixels above the box

                        // Draw text shadow/outline for better visibility
                        ImGui::GetBackgroundDrawList()->AddText(
                            ImVec2(nameX + 1, nameY + 1),
                            IM_COL32(0, 0, 0, 255),
                            nameText.c_str()
                        );

                        // Draw actual text
                        ImGui::GetBackgroundDrawList()->AddText(
                            ImVec2(nameX, nameY),
                            IM_COL32(255, 255, 255, 255),
                            nameText.c_str()
                        );
                    }

                    // --- Bone ESP Start ---
                    // Get all body parts
                    auto children = reader.GetChildren(player.character);

                    // Store part positions
                    std::map<std::string, Vectors::Vector2> partScreenPositions;

                    for (uintptr_t part : children) {
                        std::string partName = reader.GetInstanceName(part);
                        std::string className = reader.GetClassName(part);

                        // Only process BasePart-derived objects
                        if (className != "Part" && className != "MeshPart" && className != "BasePart") continue;

                        auto partWorld = reader.GetPartPosition(part);
                        Vectors::Vector3 partPos = { partWorld.x, partWorld.y, partWorld.z };
                        auto partScreen = WorldToScreen(partPos);

                        if (partScreen.x >= 0) {
                            partScreenPositions[partName] = partScreen;
                        }
                    }

                    // Detect if R6 or R15 based on available parts
                    bool isR15 = partScreenPositions.find("UpperTorso") != partScreenPositions.end();
                    bool isR6 = partScreenPositions.find("Torso") != partScreenPositions.end();

                    std::vector<std::pair<std::string, std::string>> boneConnections;

                    if (isR15) {
                        // R15 bone connections
                        boneConnections = {
                            // Head to torso
                            {"Head", "UpperTorso"},

                            // Spine
                            {"UpperTorso", "LowerTorso"},

                            // Right arm
                            {"UpperTorso", "RightUpperArm"},
                            {"RightUpperArm", "RightLowerArm"},
                            {"RightLowerArm", "RightHand"},

                            // Left arm
                            {"UpperTorso", "LeftUpperArm"},
                            {"LeftUpperArm", "LeftLowerArm"},
                            {"LeftLowerArm", "LeftHand"},

                            // Right leg
                            {"LowerTorso", "RightUpperLeg"},
                            {"RightUpperLeg", "RightLowerLeg"},
                            {"RightLowerLeg", "RightFoot"},

                            // Left leg
                            {"LowerTorso", "LeftUpperLeg"},
                            {"LeftUpperLeg", "LeftLowerLeg"},
                            {"LeftLowerLeg", "LeftFoot"}
                        };
                    }
                    else if (isR6) {
                        // R6 bone connections
                        boneConnections = {
                            // Head to torso
                            {"Head", "Torso"},

                            // Right arm
                            {"Torso", "Right Arm"},

                            // Left arm
                            {"Torso", "Left Arm"},

                            // Right leg
                            {"Torso", "Right Leg"},

                            // Left leg
                            {"Torso", "Left Leg"}
                        };
                    }


                    if (espSkeleton) {
                        ImU32 skeletonCol = ImGui::ColorConvertFloat4ToU32(espSkeletonColor);
                        for (const auto& bone : boneConnections) {
                            if (partScreenPositions.find(bone.first) != partScreenPositions.end() &&
                                partScreenPositions.find(bone.second) != partScreenPositions.end()) {

                                auto from = partScreenPositions[bone.first];
                                auto to = partScreenPositions[bone.second];

                                // Draw black outline for the line
                                ImGui::GetBackgroundDrawList()->AddLine(
                                    ImVec2(from.x, from.y),
                                    ImVec2(to.x, to.y),
                                    IM_COL32(0, 0, 0, 255),
                                    3.0f
                                );

                                // Draw colored bone line (use user-selected color)
                                ImGui::GetBackgroundDrawList()->AddLine(
                                    ImVec2(from.x, from.y),
                                    ImVec2(to.x, to.y),
                                    skeletonCol,
                                    1.5f
                                );
                            }
                        }
                    }
                    // --- Bone ESP End ---
                }
            }
        }
        // --- ESP Drawing End ---

            // Make overlay window interactive (not click-through)
        overlay.SetClickThrough(!menuOpen); // Not click-through when menu is open

        // Create the ImGui window
// Create the ImGui window
        if (menuOpen) {
            ImGui::SetNextWindowSize(ImVec2(450, 580), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowPos(ImVec2(50, 50), ImGuiCond_FirstUseEver);

            ImGui::Begin("ESP Configuration", nullptr, ImGuiWindowFlags_NoCollapse);

            // Get window position and size for glow effect
            ImVec2 windowPos = ImGui::GetWindowPos();
            ImVec2 windowSize = ImGui::GetWindowSize();

            // Title text with purple accent
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.58f, 0.40f, 0.85f, 1.0f));
            ImGui::Text("VISUALS");
            ImGui::PopStyleColor();
            ImGui::Spacing();

            // Use tabs: Visuals and Players
            if (ImGui::BeginTabBar("MainTabBar")) {
                if (ImGui::BeginTabItem("Visuals")) {
                    // Box Settings Section
                    if (ImGui::CollapsingHeader("Box Settings", ImGuiTreeNodeFlags_DefaultOpen)) {
                        ImGui::Spacing();

                        ImGui::ColorEdit3("Box Color", (float*)&espBoxColor, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
                        ImGui::SameLine();
                        ImGui::Checkbox("Box Outline", &espBoxOutline);
                        ImGui::Checkbox("Box Edges Only", &espBoxEdgesOnly);

                        ImGui::Checkbox("Health Bar", &espHealthBar);



                        ImGui::Checkbox("Box Fill", &espBoxFill);
                        if (espBoxFill) {
                            ImGui::Indent();
                            ImGui::ColorEdit3("Fill Color", (float*)&espBoxFillColor, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
                            ImGui::SameLine();
                            ImGui::SetNextItemWidth(150);
                            ImGui::SliderFloat("Fill Alpha", &espBoxFillAlpha, 0.0f, 1.0f, "%.2f");
                            ImGui::Unindent();
                        }

                        ImGui::Checkbox("Box Glow", &espBoxGlow);
                        if (espBoxGlow) {
                            ImGui::Indent();
                            ImGui::SetNextItemWidth(150);
                            ImGui::SliderFloat("Glow Size", &espGlowSize, 5.0f, 50.0f, "%.0f");
                            ImGui::SetNextItemWidth(150);
                            ImGui::SliderFloat("Glow Strength", &espGlowStrength, 0.0f, 1.0f, "%.2f");
                            ImGui::Unindent();
                        }

                        ImGui::Spacing();
                    }

                    // Player Info Section
                    if (ImGui::CollapsingHeader("Player Info", ImGuiTreeNodeFlags_DefaultOpen)) {
                        ImGui::Spacing();
                        ImGui::Checkbox("Show Names", &espShowNames);
                        // NEW: ignore local player option
                        ImGui::Checkbox("Ignore Local Player", &espIgnoreLocalPlayer);
                        ImGui::Spacing();
                    }

                    // Skeleton Settings Section
                    if (ImGui::CollapsingHeader("Skeleton", ImGuiTreeNodeFlags_DefaultOpen)) {
                        ImGui::Spacing();
                        ImGui::Checkbox("Enable Skeleton", &espSkeleton);
                        if (espSkeleton) {
                            ImGui::Indent();
                            ImGui::ColorEdit3("Skeleton Color", (float*)&espSkeletonColor, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
                            ImGui::Unindent();
                        }
                        ImGui::Spacing();
                    }

                    // Tracer Settings Section
                    if (ImGui::CollapsingHeader("Tracers")) {
                        ImGui::Spacing();
                        ImGui::Checkbox("Snaplines", &espTracers);
                        ImGui::Checkbox("Curved Tracers", &espCurvedTracers);

                        if (espTracers || espCurvedTracers) {
                            ImGui::Indent();
                            ImGui::ColorEdit3("Tracer Color", (float*)&espTracerColor, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
                            ImGui::SameLine();
                            ImGui::SetNextItemWidth(120);
                            ImGui::Combo("Origin", &tracerOriginMode, "Top\0Center\0Bottom\0");
                            ImGui::Unindent();
                        }
                        ImGui::Spacing();
                    }

                    ImGui::Spacing();
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Players")) {
                    ImGui::Text("Players List");
                    ImGui::Separator();

                    // build display list
                    std::vector<std::string> displayNames;
                    displayNames.reserve(playersInfo.size());
                    for (size_t i = 0; i < playersInfo.size(); ++i) {
                        const auto& p = playersInfo[i];
                        std::string entry = std::to_string(i) + ": " + p.name;
                        if (p.isAlive == false) entry += " (dead)";
                        displayNames.push_back(entry);
                    }

                    // selectable list
                    ImGui::BeginChild("PlayersListChild", ImVec2(0, 250), true);
                    for (int i = 0; i < (int)displayNames.size(); ++i) {
                        bool selected = (g_selected_player_index == i);
                        if (ImGui::Selectable(displayNames[i].c_str(), selected)) {
                            g_selected_player_index = i;
                        }
                    }
                    ImGui::EndChild();

                    ImGui::Spacing();
                    ImGui::Separator();

                    if (g_selected_player_index >= 0 && g_selected_player_index < (int)playersInfo.size()) {
                        ImGui::Text("Selected: %s", playersInfo[g_selected_player_index].name.c_str());
                        ImGui::Separator();
                        ImGui::SliderFloat("Distance behind (m)", &g_teleport_distance, 0.5f, 10.0f, "%.1f");
                        ImGui::Checkbox("Auto teleport behind", &g_auto_teleport);
                        ImGui::SameLine();
                        if (ImGui::Button("Teleport once")) {
                            g_teleport_once_request = true;
                        }
                        ImGui::Spacing();
                        ImGui::TextWrapped("Auto teleport will continuously update your position to be behind the selected player while enabled.");
                    }
                    else {
                        ImGui::TextWrapped("Select a player from the list above to enable teleport options.");
                    }

                    ImGui::EndTabItem();
                }


                // --- Misc Tab ---
                if (ImGui::BeginTabItem("Misc")) {
                    ImGui::Text("Miscellaneous Features");
                    ImGui::Separator();
                    ImGui::Checkbox("Desync", &g_desync_enabled);
                    ImGui::TextWrapped("Desync will write -99999 to two addresses every frame while enabled.");

                    ImGui::Separator();
                    ImGui::Text("Desync2 (Python-style):");
                    ImGui::Text("Toggle with F2 (or change key in code)");
                    ImGui::TextWrapped("Desync2 will write -2147483648 to 0x6094818 while enabled, and restore the original value when disabled.");

                    ImGui::Separator();
                    ImGui::Text("Fly System:");
                    ImGui::Text("Toggle with F3 (or change key in code)");
                    ImGui::SliderFloat("Fly Speed", &g_fly_speed, 0.1f, 5.0f, "%.1f");
                    ImGui::TextWrapped("Controls: WASD = move, Space = up, Ctrl = down");
                    if (g_fly_active) {
                        ImGui::TextColored(ImVec4(0.0f, 1.0f, 0.0f, 1.0f), "Status: ACTIVE");
                    }
                    else {
                        ImGui::TextColored(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "Status: INACTIVE");
                    }

                    ImGui::Separator();

                    // Aimbot UI
                    ImGui::Text("Aimbot:");
                    // Aimbot UI
                    bool aimbot_enabled = g_aimbot_enabled.load();
                    if (ImGui::Checkbox("Enable Aimbot", &aimbot_enabled)) {
                        g_aimbot_enabled.store(aimbot_enabled);
                    }
                    int aimbot_mode = g_aimbot_mode;
                    ImGui::Combo("Mode", &aimbot_mode, "Hold\0Toggle\0");
                    g_aimbot_mode = aimbot_mode;

                    bool aimbot_ignoredead = g_aimbot_ignoredead.load();
                    if (ImGui::Checkbox("Ignore dead", &aimbot_ignoredead)) {
                        g_aimbot_ignoredead.store(aimbot_ignoredead);
                    }
                    bool aimbot_ignoreteam = g_aimbot_ignoreteam.load();
                    if (ImGui::Checkbox("Ignore same user (self)", &aimbot_ignoreteam)) {
                        g_aimbot_ignoreteam.store(aimbot_ignoreteam);
                    }
                    bool aimbot_fov_enabled = g_aimbot_fov_enabled.load();
                    if (ImGui::Checkbox("Enable FOV", &aimbot_fov_enabled)) {
                        g_aimbot_fov_enabled.store(aimbot_fov_enabled);
                    }
                    if (g_aimbot_fov_enabled.load()) {
                        ImGui::SameLine();
                        ImGui::SliderFloat("FOV radius (px)", &g_aimbot_fov_radius, 10.0f, 1000.0f, "%.0f");
                    }

                    // Target part selection
                    const char* parts[] = { "Auto (R6/R15)", "Head", "Torso", "HumanoidRootPart", "UpperTorso" };
                    ImGui::Combo("Target Part", &g_aimbot_target_part, parts, IM_ARRAYSIZE(parts));

                    ImGui::Separator();
                    ImGui::TextWrapped("Aimbot will adjust camera rotation to aim at selected body part. Use Toggle/Hold mode and set a keybind.");
                    ImGui::Spacing();

                    ImGui::EndTabItem();
                }

                ImGui::EndTabBar();  // <-- This closes the BeginTabBar
            }  // <-- ADD THIS BRACE - closes the if (ImGui::BeginTabBar())

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // Footer info
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.5f, 1.0f));
            ImGui::Text("Press INSERT to toggle menu");
            ImGui::PopStyleColor();

            ImGui::End();

            // Draw the glow around the window AFTER ImGui::End()
            DrawWindowGlow(windowPos, windowSize);
        }
        ImGui::Render();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        overlay.EndFrame();

        // Process messages
        MSG msg;
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                break;
        }

        if (GetAsyncKeyState(VK_INSERT) & 1) { // 1 = just pressed
            menuOpen = !menuOpen;
        }
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    return 0;
}