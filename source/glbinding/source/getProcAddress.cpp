
#include <glbinding/getProcAddress.h>

#include <cassert>
#include <mutex>

#include <glbinding/Binding.h>

#ifdef SYSTEM_WINDOWS
    #include <string>
    #include <tchar.h>
    #include <windows.h>
#else
    #include <dlfcn.h>
#endif


namespace glbinding
{


namespace
{


#ifdef SYSTEM_WINDOWS

using ModuleHandle = HMODULE;

#else

using ModuleHandle = void *;

#endif


ModuleHandle & glLibrary()
{
    static ModuleHandle library = nullptr;

    return library;
}


std::mutex & glLibraryMutex()
{
    static std::mutex mutex;

    return mutex;
}


#ifdef SYSTEM_WINDOWS

using WglGetProcAddressFn = void * (__stdcall *)(const char *);

WglGetProcAddressFn & wglGetProcAddressFn()
{
    static WglGetProcAddressFn function = nullptr;

    return function;
}

#endif


bool loadGLLibrary()
{
    if (glLibrary() != nullptr)
    {
        return true;
    }

#ifdef SYSTEM_WINDOWS

    const auto library = LoadLibrary(_T("OPENGL32.DLL"));

    if (library == nullptr)
    {
        return false;
    }

    // Prevent static linking of opengl32
    const auto wglGetProcAddress_ = reinterpret_cast<WglGetProcAddressFn>(reinterpret_cast<uintptr_t>(::GetProcAddress(library, "wglGetProcAddress")));

    if (wglGetProcAddress_ == nullptr)
    {
        FreeLibrary(library);

        return false;
    }

    glLibrary() = library;
    wglGetProcAddressFn() = wglGetProcAddress_;

#else

#ifdef SYSTEM_DARWIN
    const auto library = dlopen("/System/Library/Frameworks/OpenGL.framework/Versions/Current/OpenGL", RTLD_LAZY);
#else
    const auto library = dlopen("libGL.so", RTLD_LAZY);
#endif

    if (library == nullptr)
    {
        return false;
    }

    glLibrary() = library;

#endif

    return true;
}


void unloadGLLibraryUnlocked()
{
    if (glLibrary() == nullptr)
    {
        return;
    }

#ifdef SYSTEM_WINDOWS
    FreeLibrary(glLibrary());
    wglGetProcAddressFn() = nullptr;
#else
    dlclose(glLibrary());
#endif

    glLibrary() = nullptr;
}


void invalidateFunctionAddresses()
{
    // Previously resolved function pointers may point into the formerly
    // loaded module and must no longer be called. Invalidating them
    // enforces re-resolution on next access. Functions resolved through
    // application-provided callbacks re-resolve through the same callback,
    // yielding the same addresses as before.
    for (auto * function : Binding::functions())
    {
        function->invalidateAddress();
    }

    for (auto * function : Binding::additionalFunctions())
    {
        function->invalidateAddress();
    }
}


} // namespace


#ifdef SYSTEM_WINDOWS

ProcAddress getProcAddress(const char * name)
{
    std::lock_guard<std::mutex> lock(glLibraryMutex());

    if (!loadGLLibrary())
    {
        return nullptr;
    }

    assert(wglGetProcAddressFn() != nullptr);

    auto procAddress = wglGetProcAddressFn()(name);
    if (procAddress != nullptr)
    {
        return reinterpret_cast<ProcAddress>(procAddress);
    }

    procAddress = (void *) ::GetProcAddress(glLibrary(), name);
    return reinterpret_cast<ProcAddress>(procAddress);
}

#else

ProcAddress getProcAddress(const char * name)
{
    std::lock_guard<std::mutex> lock(glLibraryMutex());

    if (!loadGLLibrary())
    {
        return nullptr;
    }

    const auto symbol = dlsym(glLibrary(), name);

    return reinterpret_cast<ProcAddress>(symbol);
}

#endif

bool unloadGLLibrary()
{
    std::lock_guard<std::mutex> lock(glLibraryMutex());

    unloadGLLibraryUnlocked();

    invalidateFunctionAddresses();

    return glLibrary() == nullptr;
}

bool reloadGLLibrary()
{
    std::lock_guard<std::mutex> lock(glLibraryMutex());

    unloadGLLibraryUnlocked();

    const auto loaded = loadGLLibrary();

    invalidateFunctionAddresses();

    // On failure, glLibrary() is left as nullptr, so a subsequent
    // reloadGLLibrary() or getProcAddress() call retries loading.
    return loaded;
}


} // namespace glbinding
