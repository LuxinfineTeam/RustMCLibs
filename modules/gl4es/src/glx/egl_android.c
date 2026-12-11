#include "../gl/attributes.h"
#include "../../include/gl4esinit.h"
#include "../gl/loader.h"

EXPORT __eglMustCastToProperFunctionPointerType EGLAPIENTRY
eglGetProcAddress(const char *name) {
    if (!name)
        return NULL;

    // GLFW opens this library as its EGL provider. Looking up desktop GL
    // through the Android driver would bypass GL4ES (and miss legacy APIs).
    if (name[0] == 'g' && name[1] == 'l')
        return (__eglMustCastToProperFunctionPointerType)gl4es_GetProcAddress(name);

    eglGetProcAddress_PTR get_proc = egl ? (eglGetProcAddress_PTR)proc_address(egl, "eglGetProcAddress") : NULL;
    return get_proc && get_proc != eglGetProcAddress ? get_proc(name) : NULL;
}
