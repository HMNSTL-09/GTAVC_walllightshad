// aml_min.h - minimal Android Mod Loader interface.
// The vtable order below was read directly from the libAML.so that you uploaded
// (vtable for AML), so it matches your loader exactly.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct ModVersion { unsigned short major, minor, revision, build; };

struct ModInfo {                       // 176 bytes, same as the SA wall-light plugin
    char szGUID[48];
    char szName[48];
    char szVersion[24];
    char szAuthor[48];
    ModVersion version;
};
static_assert(sizeof(ModInfo) == 176, "ModInfo size mismatch");

// DO NOT reorder / remove anything in this class: order == vtable slots in libAML.so
class IAML {
public:
    virtual int         GetCurrentGame() = 0;                                   //  0
    virtual const char* GetConfigPath() = 0;                                    //  1
    virtual bool        HasMod(const char* guid) = 0;                           //  2
    virtual bool        HasModOfVersion(const char* guid, const char* ver) = 0; //  3
    virtual uintptr_t   GetLib(const char* soname) = 0;                         //  4
    virtual void*       GetSym(void* handle, const char* sym) = 0;              //  5
    virtual void        Hook(void* func, void* repl, void** orig) = 0;          //  6
    virtual void        HookPLT(void* func, void* repl, void** orig) = 0;        //  7
    virtual void        Unprot(uintptr_t addr, size_t len) = 0;                 //  8
    virtual void        Write(uintptr_t dest, uintptr_t src, size_t len) = 0;   //  9
    virtual void        Read(uintptr_t src, uintptr_t dest, size_t len) = 0;    // 10
    virtual void        PlaceNOP(uintptr_t addr, size_t count) = 0;             // 11
    virtual void        PlaceJMP(uintptr_t addr, uintptr_t dest) = 0;           // 12
    virtual void        PlaceRET(uintptr_t addr) = 0;                           // 13
    virtual const char* GetDataPath() = 0;                                      // 14
    virtual const char* GetAndroidDataPath() = 0;                               // 15
    virtual void*       GetSymByAddr(uintptr_t libAddr, const char* sym) = 0;   // 16
    virtual size_t      GetLibLength(const char* soname) = 0;                   // 17
    virtual void        Redirect(uintptr_t addr, uintptr_t to) = 0;             // 18
    virtual void        PlaceBL(uintptr_t addr, uintptr_t dest) = 0;            // 19
    virtual void        PlaceBLX(uintptr_t addr, uintptr_t dest) = 0;           // 20
    virtual uintptr_t   PatternScan(const char* pattern, const char* soname) = 0;                 // 21
    virtual uintptr_t   PatternScanRange(const char* pattern, uintptr_t begin, uintptr_t len) = 0; // 22
    virtual void        PatchForThumb(bool enable) = 0;                         // 23
    virtual const char* GetFeatures() = 0;                                      // 24
    virtual void        HookVtableFunc(void* vtable, unsigned idx, void* repl, void** orig, bool thumb) = 0; // 25
    virtual bool        IsGameFaked() = 0;                                      // 26
    virtual int         GetRealCurrentGame() = 0;                               // 27
    virtual void*       GetLibHandle(const char* soname) = 0;                   // 28
    // (more slots exist after this one, we never call them)
};
