
#pragma once


#include <glbinding/glbinding_api.h>

#include <glbinding/ProcAddress.h>


namespace glbinding
{


/**
*  @brief
*    Default getProcAddress implementation using libdl (Unix) and LoadLibrary (Windows).
*
*  @param[in] name
*    The name of the OpenGL function
*
*  @return
*    The resolved function pointer
*
*  @remark
*    Using glbinding::getProcAddress is provided for convenience only. Please don't use this in new code.
*    Instead, use an external function resolution callback, e.g.,
*     * wglGetProcAddress
*     * glxGetProcAddress
*     * glfwGetProcAddress
*     * QOpenGlContext::getProcAddress
*     * reinterpret_cast<glbinding::ProcAddress(*)(const char*)>(SDL_GL_GetProcAddress)
*/
GLBINDING_API ProcAddress getProcAddress(const char * name);

/**
*  @brief
*    Explicitly unloads the platform OpenGL library used by the default
*    getProcAddress implementation.
*
*  @return
*    `true` if no platform OpenGL library remains loaded, else `false`
*
*  @remark
*    All function pointers cached by the binding layer are invalidated, as
*    they may point into the unloaded module and must no longer be called.
*    Subsequent function invocations re-resolve their addresses lazily,
*    which implicitly reloads the platform library on demand.
*
*  @remark
*    This function only affects the platform library loaded by
*    glbinding::getProcAddress. Function resolution callbacks provided by
*    the application (e.g., wglGetProcAddress, glfwGetProcAddress) remain
*    owned and managed by the application and are not affected.
*
*  @remark
*    If this function is never called, the platform library stays loaded
*    for the lifetime of the process (default behavior).
*/
GLBINDING_API bool unloadGLLibrary();

/**
*  @brief
*    Explicitly unloads and reloads the platform OpenGL library used by the
*    default getProcAddress implementation.
*
*  @return
*    `true` if the platform OpenGL library was reloaded successfully,
*    `false` if the library could not be loaded
*
*  @remark
*    This function is intended to be called when no OpenGL rendering calls
*    are in flight. All function pointers cached by the binding layer are
*    invalidated, so subsequent rendering calls use the entry points of the
*    newly loaded module; previously cached addresses are no longer called.
*
*  @remark
*    If reloading fails, the binding layer remains in a reloadable state:
*    a subsequent call to this function (or lazy resolution via
*    glbinding::getProcAddress) retries loading the platform library.
*
*  @remark
*    This function only affects the platform library loaded by
*    glbinding::getProcAddress. Function resolution callbacks provided by
*    the application (e.g., wglGetProcAddress, glfwGetProcAddress) remain
*    owned and managed by the application and are not affected.
*
*  @remark
*    If this function is never called, the platform library stays loaded
*    for the lifetime of the process (default behavior).
*/
GLBINDING_API bool reloadGLLibrary();


} // namespace glbinding
