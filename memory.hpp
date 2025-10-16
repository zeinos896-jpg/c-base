#pragma once
#include <windows.h>
#include <cstdint>

namespace Memory {
    inline HANDLE hProc = nullptr; // Set this in main.cpp after OpenProcess

    template<typename T>
    T read(uintptr_t address) {
        T out{};
        SIZE_T read;
        if (!ReadProcessMemory(hProc, (LPCVOID)address, &out, sizeof(T), &read) || read != sizeof(T))
            return T{};
        return out;
    }
}