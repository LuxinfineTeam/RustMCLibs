//========================================================================
// GLFW 3.4 - www.glfw.org
//------------------------------------------------------------------------
// Copyright (c) 2016 Google Inc.
// Copyright (c) 2016-2019 Camilla Löwy <elmindreda@glfw.org>
//
// This software is provided 'as-is', without any express or implied
// warranty. In no event will the authors be held liable for any damages
// arising from the use of this software.
//
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
//
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would
//    be appreciated but is not required.
//
// 2. Altered source versions must be plainly marked as such, and must not
//    be misrepresented as being the original software.
//
// 3. This notice may not be removed or altered from any source
//    distribution.
//
//========================================================================

#include "internal.h"
#include "android_egl_context_hook.h"
#include "android_input_queue.h"

#include <limits.h>
#include <stdatomic.h>
#include <stdlib.h>

#include <poll.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>

#include <jni.h>
#include <android/input.h>
#include <android/log.h>
#include <android/native_window.h>
#include <math.h>
#include <android/native_window_jni.h>
#include <mojoexec.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "android_window", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "android_window", __VA_ARGS__)

#define GLFW_ANDROID_WINDOW_MODE_UNDEFINED 0
#define GLFW_ANDROID_WINDOW_MODE_PBUFFER 1
#define GLFW_ANDROID_WINDOW_MODE_SURFACE 2


#define FLAG_MOUSE_POS (1u << 0)

// The GLFW window belongs to the event thread. ART publishes native surfaces
// under this process-lifetime mutex, including before GLFW initialization.
static _Atomic(_GLFWwindow*) surfaceOwner = NULL;
static _Atomic GLFWbool surfaceUpdated = false;
static _Atomic GLFWbool ownedByVulkan = false;
static ANativeWindow* nativeWindow = NULL;
static ANativeWindow* eglNativeWindow = NULL;
static uint64_t nativeGeneration;
static uint64_t eglGeneration;
static pthread_mutex_t nativeMutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t nativeChanged = PTHREAD_COND_INITIALIZER;
static _Atomic uint32_t update_flags = 0;
static _Atomic int pendingHovered;
static _Atomic int pendingVisible;

static char* clipboardString;

static bool native_deadline(struct timespec* deadline)
{
    if (clock_gettime(CLOCK_REALTIME, deadline) != 0)
        return false;
    deadline->tv_nsec += 500000000L;
    if (deadline->tv_nsec >= 1000000000L)
    {
        deadline->tv_sec++;
        deadline->tv_nsec -= 1000000000L;
    }
    return true;
}

static void release_egl_native_window(void)
{
    pthread_mutex_lock(&nativeMutex);
    ANativeWindow* old = eglNativeWindow;
    eglNativeWindow = NULL;
    pthread_cond_broadcast(&nativeChanged);
    pthread_mutex_unlock(&nativeMutex);
    if (old)
        ANativeWindow_release(old);
}

static struct {
    JavaVM *vm;
    jclass glfw_class;
    jmethodID method_receiveGrabState;
    jmethodID method_receiveCursorPos;
    jmethodID method_loadCursor;
    jmethodID method_useCursor;
    jmethodID method_getClipboardString;
    jmethodID method_setClipboardString;
    jmethodID method_enableDirectGamepad;
    jmethodID method_receiveInit;
} jni;

static _Thread_local struct {
    JNIEnv *env;
    bool attached;
} jni_tl = {
        .attached = false
};

static queue_top_t input_queue;
static pthread_mutex_t inputLifetimeMutex = PTHREAD_MUTEX_INITIALIZER;
static bool inputReady;
static double pendingMouseX, pendingMouseY;

static void wake_android_input(void)
{
    pthread_mutex_lock(&inputLifetimeMutex);
    if (inputReady)
        _input_queue_wait_unlock(&input_queue);
    pthread_mutex_unlock(&inputLifetimeMutex);
}

typedef void (*android_input_poll_callback_t)(void);
static _Atomic(android_input_poll_callback_t) android_input_poll_callback;
static _Thread_local bool running_android_input_poll;

GLFWAPI void rustmc_set_android_input_poll_callback(android_input_poll_callback_t callback)
{
    atomic_store_explicit(&android_input_poll_callback, callback, memory_order_release);
}

static bool android_input_poll_enabled(void)
{
    return !running_android_input_poll &&
           atomic_load_explicit(&android_input_poll_callback, memory_order_acquire) != NULL;
}

static void poll_android_mod_input(void)
{
    android_input_poll_callback_t callback =
        atomic_load_explicit(&android_input_poll_callback, memory_order_acquire);
    if (callback && !running_android_input_poll)
    {
        // Called from the game polling thread, before taking the input queue lock.
        running_android_input_poll = true;
        callback();
        running_android_input_poll = false;
    }
}

static void ensure_comm_connected() {
    if(jni_tl.attached) return;
    JNIEnv *env;
    jint error = (*jni.vm)->GetEnv(jni.vm, (void**)&env, JNI_VERSION_1_6);
    if(error == JNI_EDETACHED) {
        error = (*jni.vm)->AttachCurrentThreadAsDaemon(jni.vm, &env, NULL);
    }
    if(error != JNI_OK) {
        LOGE("JNI connection failed: %i", error);
        abort();
    }
    jni_tl.env = env;
    jni_tl.attached = true;
}

static int translate_android_key(int32_t androidKeyCode) {
    switch (androidKeyCode) {
        case AKEYCODE_SPACE: return GLFW_KEY_SPACE;
        case AKEYCODE_APOSTROPHE: return GLFW_KEY_APOSTROPHE;
        case AKEYCODE_COMMA: return GLFW_KEY_COMMA;
        case AKEYCODE_MINUS: return GLFW_KEY_MINUS;
        case AKEYCODE_PERIOD: return GLFW_KEY_PERIOD;
        case AKEYCODE_SLASH: return GLFW_KEY_SLASH;
        case AKEYCODE_0: return GLFW_KEY_0;
        case AKEYCODE_1: return GLFW_KEY_1;
        case AKEYCODE_2: return GLFW_KEY_2;
        case AKEYCODE_3: return GLFW_KEY_3;
        case AKEYCODE_4: return GLFW_KEY_4;
        case AKEYCODE_5: return GLFW_KEY_5;
        case AKEYCODE_6: return GLFW_KEY_6;
        case AKEYCODE_7: return GLFW_KEY_7;
        case AKEYCODE_8: return GLFW_KEY_8;
        case AKEYCODE_9: return GLFW_KEY_9;
        case AKEYCODE_SEMICOLON: return GLFW_KEY_SEMICOLON;
        case AKEYCODE_EQUALS: return GLFW_KEY_EQUAL;
        case AKEYCODE_A: return GLFW_KEY_A;
        case AKEYCODE_B: return GLFW_KEY_B;
        case AKEYCODE_C: return GLFW_KEY_C;
        case AKEYCODE_D: return GLFW_KEY_D;
        case AKEYCODE_E: return GLFW_KEY_E;
        case AKEYCODE_F: return GLFW_KEY_F;
        case AKEYCODE_G: return GLFW_KEY_G;
        case AKEYCODE_H: return GLFW_KEY_H;
        case AKEYCODE_I: return GLFW_KEY_I;
        case AKEYCODE_J: return GLFW_KEY_J;
        case AKEYCODE_K: return GLFW_KEY_K;
        case AKEYCODE_L: return GLFW_KEY_L;
        case AKEYCODE_M: return GLFW_KEY_M;
        case AKEYCODE_N: return GLFW_KEY_N;
        case AKEYCODE_O: return GLFW_KEY_O;
        case AKEYCODE_P: return GLFW_KEY_P;
        case AKEYCODE_Q: return GLFW_KEY_Q;
        case AKEYCODE_R: return GLFW_KEY_R;
        case AKEYCODE_S: return GLFW_KEY_S;
        case AKEYCODE_T: return GLFW_KEY_T;
        case AKEYCODE_U: return GLFW_KEY_U;
        case AKEYCODE_V: return GLFW_KEY_V;
        case AKEYCODE_W: return GLFW_KEY_W;
        case AKEYCODE_X: return GLFW_KEY_X;
        case AKEYCODE_Y: return GLFW_KEY_Y;
        case AKEYCODE_Z: return GLFW_KEY_Z;
        case AKEYCODE_LEFT_BRACKET: return GLFW_KEY_LEFT_BRACKET;
        case AKEYCODE_BACKSLASH: return GLFW_KEY_BACKSLASH;
        case AKEYCODE_RIGHT_BRACKET: return GLFW_KEY_RIGHT_BRACKET;
        case AKEYCODE_GRAVE: return GLFW_KEY_GRAVE_ACCENT;
        case AKEYCODE_ESCAPE: return GLFW_KEY_ESCAPE;
        case AKEYCODE_ENTER: return GLFW_KEY_ENTER;
        case AKEYCODE_TAB: return GLFW_KEY_TAB;
        case AKEYCODE_DEL: return GLFW_KEY_BACKSPACE;
        case AKEYCODE_INSERT: return GLFW_KEY_INSERT;
        case AKEYCODE_FORWARD_DEL: return GLFW_KEY_DELETE;
        case AKEYCODE_DPAD_RIGHT: return GLFW_KEY_RIGHT;
        case AKEYCODE_DPAD_LEFT: return GLFW_KEY_LEFT;
        case AKEYCODE_DPAD_UP: return GLFW_KEY_UP;
        case AKEYCODE_DPAD_DOWN: return GLFW_KEY_DOWN;
        case AKEYCODE_PAGE_UP: return GLFW_KEY_PAGE_UP;
        case AKEYCODE_PAGE_DOWN: return GLFW_KEY_PAGE_DOWN;
        case AKEYCODE_MOVE_HOME: return GLFW_KEY_HOME;
        case AKEYCODE_MOVE_END: return GLFW_KEY_END;
        case AKEYCODE_CAPS_LOCK: return GLFW_KEY_CAPS_LOCK;
        case AKEYCODE_SCROLL_LOCK: return GLFW_KEY_SCROLL_LOCK;
        case AKEYCODE_NUM_LOCK: return GLFW_KEY_NUM_LOCK;
        case AKEYCODE_SYSRQ: return GLFW_KEY_PRINT_SCREEN;
        case AKEYCODE_BREAK: return GLFW_KEY_PAUSE;
        case AKEYCODE_F1: return GLFW_KEY_F1;
        case AKEYCODE_F2: return GLFW_KEY_F2;
        case AKEYCODE_F3: return GLFW_KEY_F3;
        case AKEYCODE_F4: return GLFW_KEY_F4;
        case AKEYCODE_F5: return GLFW_KEY_F5;
        case AKEYCODE_F6: return GLFW_KEY_F6;
        case AKEYCODE_F7: return GLFW_KEY_F7;
        case AKEYCODE_F8: return GLFW_KEY_F8;
        case AKEYCODE_F9: return GLFW_KEY_F9;
        case AKEYCODE_F10: return GLFW_KEY_F10;
        case AKEYCODE_F11: return GLFW_KEY_F11;
        case AKEYCODE_F12: return GLFW_KEY_F12;
        case AKEYCODE_NUMPAD_0: return GLFW_KEY_KP_0;
        case AKEYCODE_NUMPAD_1: return GLFW_KEY_KP_1;
        case AKEYCODE_NUMPAD_2: return GLFW_KEY_KP_2;
        case AKEYCODE_NUMPAD_3: return GLFW_KEY_KP_3;
        case AKEYCODE_NUMPAD_4: return GLFW_KEY_KP_4;
        case AKEYCODE_NUMPAD_5: return GLFW_KEY_KP_5;
        case AKEYCODE_NUMPAD_6: return GLFW_KEY_KP_6;
        case AKEYCODE_NUMPAD_7: return GLFW_KEY_KP_7;
        case AKEYCODE_NUMPAD_8: return GLFW_KEY_KP_8;
        case AKEYCODE_NUMPAD_9: return GLFW_KEY_KP_9;
        case AKEYCODE_NUMPAD_DOT: return GLFW_KEY_KP_DECIMAL;
        case AKEYCODE_NUMPAD_DIVIDE: return GLFW_KEY_KP_DIVIDE;
        case AKEYCODE_NUMPAD_SUBTRACT: return GLFW_KEY_KP_SUBTRACT;
        case AKEYCODE_NUMPAD_ADD: return GLFW_KEY_KP_ADD;
        case AKEYCODE_NUMPAD_ENTER: return GLFW_KEY_KP_ENTER;
        case AKEYCODE_NUMPAD_EQUALS: return GLFW_KEY_KP_EQUAL;
        case AKEYCODE_SHIFT_LEFT: return GLFW_KEY_LEFT_SHIFT;
        case AKEYCODE_CTRL_LEFT: return GLFW_KEY_LEFT_CONTROL;
        case AKEYCODE_ALT_LEFT: return GLFW_KEY_LEFT_ALT;
        case AKEYCODE_SHIFT_RIGHT: return GLFW_KEY_RIGHT_SHIFT;
        case AKEYCODE_CTRL_RIGHT: return GLFW_KEY_RIGHT_CONTROL;
        case AKEYCODE_ALT_RIGHT: return GLFW_KEY_RIGHT_ALT;
        default:
            return -1;
    }
}

static int translate_android_action_button(int32_t actionButton) {
    switch (actionButton) {
        case AMOTION_EVENT_BUTTON_PRIMARY: return GLFW_MOUSE_BUTTON_LEFT;
        case AMOTION_EVENT_BUTTON_SECONDARY: return GLFW_MOUSE_BUTTON_RIGHT;
        case AMOTION_EVENT_BUTTON_TERTIARY: return GLFW_MOUSE_BUTTON_MIDDLE;
        default:
            return -1;
    }
}

extern void _glfwUpdateJoystickConnectSate(void);

static void android_dequeue_event(input_event_t* evp) {
    input_event_t event = *evp;
    if(surfaceOwner == NULL) {
        if(event.type == GLFW_ANDROID_EVENT_TYPE_UNICODE_CHARS) free(event.u.codepoints);
        return;
    }
    switch (event.type) {
        case GLFW_ANDROID_EVENT_TYPE_EMPTY:
            break;
        case GLFW_ANDROID_EVENT_TYPE_KEYBOARD_KEY:
            if(event.k.glfw_code != 0) _glfwInputKey(surfaceOwner, event.k.glfw_code, event.k.code, event.k.state, event.k.mods);
            if(event.k.codepoint != 0) _glfwInputChar(surfaceOwner, event.k.codepoint, event.k.mods, true);
            break;
        case GLFW_ANDROID_EVENT_TYPE_MOUSE_BUTTONS:
            _glfwInputMouseClick(surfaceOwner, event.m.button, event.m.state, event.m.mods);
            break;
        case GLFW_ANDROID_EVENT_TYPE_UNICODE_CHARS:
            for(int32_t i = 0; i < event.u.length; i++) {
                _glfwInputChar(surfaceOwner, event.u.codepoints[i], event.u.mods, true);
            }
            free(event.u.codepoints);
            break;
        case GLFW_ANDROID_EVENT_TYPE_MOUSE_SCROLL:
            _glfwInputScroll(surfaceOwner, event.s.xscroll, event.s.yscroll);
            break;
        case GLFW_ANDROID_EVENT_TYPE_JOYSTICK_STATE:
            _glfwUpdateJoystickConnectSate();
            break;
    }
}

static inline bool android_send_event(const input_event_t *ev) {
    pthread_mutex_lock(&inputLifetimeMutex);
    const bool ready = inputReady;
    const bool pushed = ready && _input_queue_push(&input_queue, ev);
    pthread_mutex_unlock(&inputLifetimeMutex);
    if (ready && !pushed)
        LOGE("Cannot grow Android input queue");
    return pushed;
}

static void push_flag_events(void)
{
    pthread_mutex_lock(&inputLifetimeMutex);
    const double x = pendingMouseX;
    const double y = pendingMouseY;
    const uint32_t flags = atomic_exchange(&update_flags, 0);
    pthread_mutex_unlock(&inputLifetimeMutex);
    const int hovered = atomic_exchange(&pendingHovered, 0);
    const int visible = atomic_exchange(&pendingVisible, 0);
    if (!surfaceOwner)
        return;

    if (hovered)
        surfaceOwner->android.hovered = hovered > 0;
    if (visible)
    {
        if (visible > 0)
            _glfwShowWindowAndroid(surfaceOwner);
        else
            _glfwHideWindowAndroid(surfaceOwner);
    }
    if (surfaceOwner && (flags & FLAG_MOUSE_POS))
    {
        _glfw.android.xcursor = x;
        _glfw.android.ycursor = y;
        _glfwInputCursorPos(surfaceOwner, x, y);
    }
}

static void applySizeLimits(_GLFWwindow* window, int* width, int* height)
{
    if (window->numer != GLFW_DONT_CARE && window->denom != GLFW_DONT_CARE)
    {
        const float ratio = (float) window->numer / (float) window->denom;
        *height = (int) (*width / ratio);
    }

    if (window->minwidth != GLFW_DONT_CARE)
        *width = _glfw_max(*width, window->minwidth);
    else if (window->maxwidth != GLFW_DONT_CARE)
        *width = _glfw_min(*width, window->maxwidth);

    if (window->minheight != GLFW_DONT_CARE)
        *height = _glfw_min(*height, window->minheight);
    else if (window->maxheight != GLFW_DONT_CARE)
        *height = _glfw_max(*height, window->maxheight);
}

static void fitToMonitor(_GLFWwindow* window)
{
    GLFWvidmode mode;
    _glfwGetVideoModeAndroid(window->monitor, &mode);
    _glfwGetMonitorPosAndroid(window->monitor,
                           &window->android.xpos,
                           &window->android.ypos);
    window->android.width = mode.width;
    window->android.height = mode.height;
}

static void acquireMonitor(_GLFWwindow* window)
{
    _glfwInputMonitorWindow(window->monitor, window);
}

static void releaseMonitor(_GLFWwindow* window)
{
    if (window->monitor->window != window)
        return;

    _glfwInputMonitorWindow(window->monitor, NULL);
}

static int createNativeWindow(_GLFWwindow* window,
                              const _GLFWwndconfig* wndconfig,
                              const _GLFWfbconfig* fbconfig)
{
    if(surfaceOwner == NULL) {
        _glfw.android.focusedWindow = surfaceOwner = window;
    }
    if (window->monitor)
        fitToMonitor(window);
    else
    {
        if (wndconfig->xpos == GLFW_ANY_POSITION && wndconfig->ypos == GLFW_ANY_POSITION)
        {
            window->android.xpos = 0;
            window->android.ypos = 0;
        }
        else
        {
            window->android.xpos = wndconfig->xpos;
            window->android.ypos = wndconfig->ypos;
        }

        window->android.width = wndconfig->width;
        window->android.height = wndconfig->height;
    }

    window->android.visible = wndconfig->visible;
    window->android.decorated = wndconfig->decorated;
    window->android.maximized = wndconfig->maximized;
    window->android.floating = wndconfig->floating;
    window->android.transparent = fbconfig->transparent;
    window->android.hovered = GLFW_TRUE;
    window->android.opacity = 1.f;

    return GLFW_TRUE;
}


GLFWbool android_init_window(void)
{
    pthread_mutex_lock(&inputLifetimeMutex);
    const bool ready = _input_queue_init(&input_queue);
    inputReady = ready;
    pthread_mutex_unlock(&inputLifetimeMutex);
    return ready;
}

void android_destroy_window(void)
{
    _glfw_free(clipboardString);
    clipboardString = NULL;
    release_egl_native_window();
    pthread_mutex_lock(&inputLifetimeMutex);
    if (inputReady)
    {
        inputReady = false;
        _input_queue_destroy(&input_queue);
    }
    pthread_mutex_unlock(&inputLifetimeMutex);
}


static void android_reconfigure_context(const _GLFWctxconfig *ctxconfig, _GLFWctxconfig *target) {
    memcpy(target, ctxconfig, sizeof (_GLFWctxconfig));
    if(target->client == GLFW_NO_API) return;

    if(mojoexec_renderspec.force_gles_context) {
        target->client = GLFW_OPENGL_ES_API;
        target->major = mojoexec_renderspec.override_major_version;
        target->minor = 0;
    }
}

//////////////////////////////////////////////////////////////////////////
//////                       GLFW platform API                      //////
//////////////////////////////////////////////////////////////////////////

GLFWbool _glfwCreateWindowAndroid(_GLFWwindow* window,
                               const _GLFWwndconfig* wndconfig,
                               const _GLFWctxconfig* old_config,
                               const _GLFWfbconfig* fbconfig)
{
    if (!createNativeWindow(window, wndconfig, fbconfig))
        return GLFW_FALSE;

    _GLFWctxconfig new_config;
    android_reconfigure_context(old_config, &new_config);
    const _GLFWctxconfig *ctxconfig = &new_config;

    if (ctxconfig->client != GLFW_NO_API)
    {
        if (ctxconfig->source == GLFW_OSMESA_CONTEXT_API)
        {
            if (!_glfwInitOSMesa())
                return GLFW_FALSE;
            if (!_glfwCreateContextOSMesa(window, ctxconfig, fbconfig))
                return GLFW_FALSE;
        }
        else if (ctxconfig->source == GLFW_EGL_CONTEXT_API ||
                ctxconfig->source == GLFW_NATIVE_CONTEXT_API)
        {
            if (!_glfwInitEGL())
                return GLFW_FALSE;
            if (!_glfwCreateContextEGL(window, ctxconfig, fbconfig))
                return GLFW_FALSE;

            EGLDisplay  display = _glfw.egl.display;
            EGLConfig  config = window->context.egl.config;
            EGLBoolean res = eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &window->android.visualId);
            if(!res) _glfwInputError(GLFW_PLATFORM_ERROR, "Failed to query the default visual ID: %x", eglGetError());
        }

        if (!_glfwRefreshContextAttribs(window, ctxconfig))
            return GLFW_FALSE;
    }

    if (wndconfig->mousePassthrough)
        _glfwSetWindowMousePassthroughAndroid(window, GLFW_TRUE);

    if (window->monitor)
    {
        _glfwShowWindowAndroid(window);
        _glfwFocusWindowAndroid(window);
        acquireMonitor(window);

        if (wndconfig->centerCursor)
            _glfwCenterCursorInContentArea(window);
    }
    else
    {
        if (wndconfig->visible)
        {
            _glfwShowWindowAndroid(window);
            if (wndconfig->focused)
                _glfwFocusWindowAndroid(window);
        }
    }

    return GLFW_TRUE;
}

void _glfwDestroyWindowAndroid(_GLFWwindow* window)
{
    if (window->monitor)
        releaseMonitor(window);

    if (_glfw.android.focusedWindow == window)
        _glfw.android.focusedWindow = NULL;

    const bool wasOwner = window == surfaceOwner;
    if (wasOwner)
    {
        surfaceOwner = NULL;
        ownedByVulkan = false;
        atomic_store(&pendingHovered, 0);
        atomic_store(&pendingVisible, 0);
        atomic_store(&update_flags, 0);
    }

    if (window->context.destroy)
        window->context.destroy(window);
    if (wasOwner)
        release_egl_native_window();
}

void _glfwSetWindowTitleAndroid(_GLFWwindow* window, const char* title)
{
}

void _glfwSetWindowIconAndroid(_GLFWwindow* window, int count, const GLFWimage* images)
{
}

void _glfwSetWindowMonitorAndroid(_GLFWwindow* window,
                               _GLFWmonitor* monitor,
                               int xpos, int ypos,
                               int width, int height,
                               int refreshRate)
{
    if (window->monitor == monitor)
    {
        if (!monitor)
        {
            _glfwSetWindowPosAndroid(window, xpos, ypos);
            _glfwSetWindowSizeAndroid(window, width, height);
        }

        return;
    }

    if (window->monitor)
        releaseMonitor(window);

    _glfwInputWindowMonitor(window, monitor);

    if (window->monitor)
    {
        window->android.visible = GLFW_TRUE;
        acquireMonitor(window);
        fitToMonitor(window);
    }
    else
    {
        _glfwSetWindowPosAndroid(window, xpos, ypos);
        _glfwSetWindowSizeAndroid(window, width, height);
    }
}

void _glfwGetWindowPosAndroid(_GLFWwindow* window, int* xpos, int* ypos)
{
    if (xpos)
        *xpos = window->android.xpos;
    if (ypos)
        *ypos = window->android.ypos;
}

void _glfwSetWindowPosAndroid(_GLFWwindow* window, int xpos, int ypos)
{
    if (window->monitor)
        return;

    if (window->android.xpos != xpos || window->android.ypos != ypos)
    {
        window->android.xpos = xpos;
        window->android.ypos = ypos;
        _glfwInputWindowPos(window, xpos, ypos);
    }
}

void _glfwGetWindowSizeAndroid(_GLFWwindow* window, int* width, int* height)
{
    if (width)
        *width = window->android.width;
    if (height)
        *height = window->android.height;
}

void _glfwSetWindowSizeAndroid(_GLFWwindow* window, int width, int height)
{
    if (window->monitor)
        return;

    if (window->android.width != width || window->android.height != height)
    {
        // Actually, we don't let the window resize itself, so we just put the old size back in
        // The only potentially scary thing here is that this may cause a resize tug-of-war,
        // but hopefully that won't happen...
        width = window->android.width;
        height = window->android.height;
        _glfwInputFramebufferSize(window, width, height);
        _glfwInputWindowDamage(window);
        _glfwInputWindowSize(window, width, height);
    }
}

void _glfwSetWindowSizeLimitsAndroid(_GLFWwindow* window,
                                  int minwidth, int minheight,
                                  int maxwidth, int maxheight)
{
    int width = window->android.width;
    int height = window->android.height;
    applySizeLimits(window, &width, &height);
    //_glfwSetWindowSizeAndroid(window, width, height);
}

void _glfwSetWindowAspectRatioAndroid(_GLFWwindow* window, int n, int d)
{
    int width = window->android.width;
    int height = window->android.height;
    applySizeLimits(window, &width, &height);
    //_glfwSetWindowSizeAndroid(window, width, height);
}

void _glfwGetFramebufferSizeAndroid(_GLFWwindow* window, int* width, int* height)
{
    if (width)
        *width = window->android.width;
    if (height)
        *height = window->android.height;
}

void _glfwGetWindowFrameSizeAndroid(_GLFWwindow* window,
                                 int* left, int* top,
                                 int* right, int* bottom)
{
    if (window->android.decorated && !window->monitor)
    {
        if (left)
            *left = 1;
        if (top)
            *top = 10;
        if (right)
            *right = 1;
        if (bottom)
            *bottom = 1;
    }
    else
    {
        if (left)
            *left = 0;
        if (top)
            *top = 0;
        if (right)
            *right = 0;
        if (bottom)
            *bottom = 0;
    }
}

void _glfwGetWindowContentScaleAndroid(_GLFWwindow* window, float* xscale, float* yscale)
{
    if (xscale)
        *xscale = 1.f;
    if (yscale)
        *yscale = 1.f;
}

void _glfwIconifyWindowAndroid(_GLFWwindow* window)
{
    if (_glfw.android.focusedWindow == window)
    {
        _glfw.android.focusedWindow = NULL;
        _glfwInputWindowFocus(window, GLFW_FALSE);
    }

    if (!window->android.iconified)
    {
        window->android.iconified = GLFW_TRUE;
        _glfwInputWindowIconify(window, GLFW_TRUE);

        if (window->monitor)
            releaseMonitor(window);
    }
}

void _glfwRestoreWindowAndroid(_GLFWwindow* window)
{
    if (window->android.iconified)
    {
        window->android.iconified = GLFW_FALSE;
        _glfwInputWindowIconify(window, GLFW_FALSE);

        if (window->monitor)
            acquireMonitor(window);
    }
    else if (window->android.maximized)
    {
        window->android.maximized = GLFW_FALSE;
        _glfwInputWindowMaximize(window, GLFW_FALSE);
    }
}

void _glfwMaximizeWindowAndroid(_GLFWwindow* window)
{
    if (!window->android.maximized)
    {
        window->android.maximized = GLFW_TRUE;
        _glfwInputWindowMaximize(window, GLFW_TRUE);
    }
}

GLFWbool _glfwWindowMaximizedAndroid(_GLFWwindow* window)
{
    return GLFW_TRUE;
}

GLFWbool _glfwWindowHoveredAndroid(_GLFWwindow* window)
{
    return window->android.hovered;
}

GLFWbool _glfwFramebufferTransparentAndroid(_GLFWwindow* window)
{
    return window->android.transparent;
}

void _glfwSetWindowResizableAndroid(_GLFWwindow* window, GLFWbool enabled)
{
    window->android.resizable = enabled;
}

void _glfwSetWindowDecoratedAndroid(_GLFWwindow* window, GLFWbool enabled)
{
    window->android.decorated = enabled;
}

void _glfwSetWindowFloatingAndroid(_GLFWwindow* window, GLFWbool enabled)
{
    window->android.floating = enabled;
}

void _glfwSetWindowMousePassthroughAndroid(_GLFWwindow* window, GLFWbool enabled)
{
}

float _glfwGetWindowOpacityAndroid(_GLFWwindow* window)
{
    return window->android.opacity;
}

void _glfwSetWindowOpacityAndroid(_GLFWwindow* window, float opacity)
{
    window->android.opacity = opacity;
}

void _glfwSetRawMouseMotionAndroid(_GLFWwindow *window, GLFWbool enabled)
{
}

GLFWbool _glfwRawMouseMotionSupportedAndroid(void)
{
    return GLFW_TRUE;
}

void _glfwShowWindowAndroid(_GLFWwindow* window)
{
    if(_glfw.android.focusedWindow == NULL)
    {
        _glfw.android.focusedWindow = window;
        _glfwInputWindowFocus(window, GLFW_TRUE);
    }

    window->android.visible = GLFW_TRUE;
}

void _glfwRequestWindowAttentionAndroid(_GLFWwindow* window)
{
}

void _glfwHideWindowAndroid(_GLFWwindow* window)
{
    if (_glfw.android.focusedWindow == window)
    {
        _glfw.android.focusedWindow = NULL;
        _glfwInputWindowFocus(window, GLFW_FALSE);
    }

    window->android.visible = GLFW_FALSE;
}

void _glfwFocusWindowAndroid(_GLFWwindow* window)
{
    _GLFWwindow* previous;

    if (_glfw.android.focusedWindow == window)
        return;

    if (!window->android.visible)
        return;

    previous = _glfw.android.focusedWindow;
    _glfw.android.focusedWindow = window;

    if (previous)
    {
        _glfwInputWindowFocus(previous, GLFW_FALSE);
        if (previous->monitor && previous->autoIconify)
            _glfwIconifyWindowAndroid(previous);
    }

    _glfwInputWindowFocus(window, GLFW_TRUE);
}

GLFWbool _glfwWindowFocusedAndroid(_GLFWwindow* window)
{
    return _glfw.android.focusedWindow == window;
}

GLFWbool _glfwWindowIconifiedAndroid(_GLFWwindow* window)
{
    return window->android.iconified;
}

GLFWbool _glfwWindowVisibleAndroid(_GLFWwindow* window)
{
    return window->android.visible;
}

static void updateNativeWindowDimensions(_GLFWwindow* window, ANativeWindow* native)
{
    const int width = ANativeWindow_getWidth(native);
    const int height = ANativeWindow_getHeight(native);
    if (width <= 0 || height <= 0)
        return;
    window->android.width = width;
    window->android.height = height;
    _glfwInputWindowSize(window, width, height);
    _glfwInputFramebufferSize(window, width, height);
}

static void dispatch_surface_size(void)
{
    _GLFWwindow* window = surfaceOwner;
    if (!window || (!ownedByVulkan && window->android.mode != GLFW_ANDROID_WINDOW_MODE_SURFACE))
        return;

    pthread_mutex_lock(&nativeMutex);
    ANativeWindow* native = NULL;
    if (atomic_exchange(&surfaceUpdated, false) && nativeWindow &&
        (ownedByVulkan || nativeGeneration == eglGeneration))
    {
        native = nativeWindow;
        ANativeWindow_acquire(native);
    }
    pthread_mutex_unlock(&nativeMutex);

    if (native)
    {
        updateNativeWindowDimensions(window, native);
        ANativeWindow_release(native);
    }
}

void _glfwPollEventsAndroid(void)
{
    poll_android_mod_input();
    push_flag_events();
    _input_queue_dequeue(&input_queue, android_dequeue_event);
    dispatch_surface_size();
}

static inline void poll_with_flags() {
    push_flag_events();
    _input_queue_dequeue(&input_queue, android_dequeue_event);
}

static bool android_deadline(double timeout, struct timespec* deadline)
{
    double seconds;
    const double fraction = modf(timeout, &seconds);
    if (clock_gettime(CLOCK_MONOTONIC, deadline) != 0)
        return false;

    const long nanoseconds = deadline->tv_nsec + (long) (fraction * 1000000000.0);
    deadline->tv_nsec = nanoseconds % 1000000000L;
    deadline->tv_sec += nanoseconds / 1000000000L + (long) seconds;
    return true;
}

static bool android_deadline_reached(const struct timespec* now, const struct timespec* deadline)
{
    return now->tv_sec > deadline->tv_sec ||
           (now->tv_sec == deadline->tv_sec && now->tv_nsec >= deadline->tv_nsec);
}

static void wait_android_events(struct timespec* deadline)
{
    for (;;)
    {
        poll_android_mod_input();
        _GLFWwindow* window = surfaceOwner;
        const bool canDispatchResize = window &&
            (ownedByVulkan || window->android.mode == GLFW_ANDROID_WINDOW_MODE_SURFACE);
        if (update_flags || pendingHovered || pendingVisible || (canDispatchResize && surfaceUpdated))
        {
            poll_with_flags();
            dispatch_surface_size();
            return;
        }

        if (!android_input_poll_enabled())
        {
            if (deadline)
                _input_queue_timedwait(&input_queue, android_dequeue_event, deadline);
            else
                _input_queue_wait(&input_queue, android_dequeue_event);
            break;
        }

        // Raw mod events are not placed in GLFW's queue until the game has
        // handled them. Revisit the hook while waiting without exposing these
        // internal wakeups as a return from glfwWaitEvents.
        struct timespec next_poll;
        if (!android_deadline(0.016, &next_poll))
        {
            _input_queue_dequeue(&input_queue, android_dequeue_event);
            break;
        }

        const bool last_wait = deadline && android_deadline_reached(&next_poll, deadline);
        if (_input_queue_timedwait(&input_queue, android_dequeue_event,
                                  last_wait ? deadline : &next_poll) ||
            last_wait)
            break;
    }
    push_flag_events();
    dispatch_surface_size();
}

void _glfwWaitEventsAndroid(void)
{
    wait_android_events(NULL);
}

void _glfwWaitEventsTimeoutAndroid(double timeout)
{
    struct timespec deadline;
    if (android_deadline(timeout, &deadline))
        wait_android_events(&deadline);
    else
        _glfwPollEventsAndroid();
}

void _glfwPostEmptyEventAndroid(void)
{
    input_event_t event;
    event.type = GLFW_ANDROID_EVENT_TYPE_EMPTY;
    android_send_event(&event);
}

void _glfwGetCursorPosAndroid(_GLFWwindow* window, double* xpos, double* ypos)
{
    if (xpos)
        *xpos = _glfw.android.xcursor;
    if (ypos)
        *ypos = _glfw.android.ycursor;
}

void _glfwSetCursorPosAndroid(_GLFWwindow* window, double x, double y)
{
    ensure_comm_connected();
    (*jni_tl.env)->CallStaticVoidMethod(jni_tl.env, jni.glfw_class,
                                        jni.method_receiveCursorPos,
                                        x, y);
    _glfw.android.xcursor = x;
    _glfw.android.ycursor = y;
}

void _glfwSetCursorModeAndroid(_GLFWwindow* window, int mode)
{
    ensure_comm_connected();
    (*jni_tl.env)->CallStaticVoidMethod(jni_tl.env, jni.glfw_class,
                                        jni.method_receiveGrabState,
                                        mode == GLFW_CURSOR_DISABLED);
}

GLFWbool _glfwCreateCursorAndroid(_GLFWcursor* cursor,
                               const GLFWimage* image,
                               int xhot, int yhot)
{
    cursor->android.cursorRef = NULL;
    ensure_comm_connected();
    jobject imageBuffer = (*jni_tl.env)->NewDirectByteBuffer(jni_tl.env, image->pixels, image->width * image->height * 4);
    if((*jni_tl.env)->ExceptionCheck(jni_tl.env)) {
        (*jni_tl.env)->ExceptionClear(jni_tl.env);
        return GLFW_FALSE;
    }
    jobject cursorRef = (*jni_tl.env)->CallStaticObjectMethod(jni_tl.env, jni.glfw_class, jni.method_loadCursor,
                                                            imageBuffer, image->width, image->height, xhot, yhot);
    if(cursorRef == NULL) return GLFW_FALSE;
    jobject globalRef = (*jni_tl.env)->NewGlobalRef(jni_tl.env, cursorRef);
    if(globalRef == NULL) {
        (*jni_tl.env)->ExceptionClear(jni_tl.env);
        return GLFW_FALSE;
    }
    cursor->android.cursorRef = globalRef;
    return GLFW_TRUE;
}

GLFWbool _glfwCreateStandardCursorAndroid(_GLFWcursor* cursor, int shape)
{
    cursor->android.cursorRef = NULL;
    return GLFW_TRUE;
}

void _glfwDestroyCursorAndroid(_GLFWcursor* cursor)
{
    ensure_comm_connected();
    jobject cursorRef = cursor->android.cursorRef;
    if(cursorRef != NULL) {
        (*jni_tl.env)->DeleteGlobalRef(jni_tl.env, cursorRef);
    }
}

void _glfwSetCursorAndroid(_GLFWwindow* window, _GLFWcursor* cursor)
{
    ensure_comm_connected();
    jobject cursorRef = cursor ? cursor->android.cursorRef : NULL;
    (*jni_tl.env)->CallStaticVoidMethod(jni_tl.env, jni.glfw_class, jni.method_useCursor, cursorRef);
}

// GLFW takes standard UTF-8, not the modified UTF-8 used by JNI's *StringUTF*.
static bool finish_clipboard_call(JNIEnv* env)
{
    const bool success = !(*env)->ExceptionCheck(env);
    if (!success)
        (*env)->ExceptionClear(env);
    (*env)->PopLocalFrame(env, NULL);
    if (!success)
        _glfwInputError(GLFW_PLATFORM_ERROR, "Android: Clipboard service call failed");
    return success;
}

static JNIEnv* begin_clipboard_call(void)
{
    if (!jni.vm)
    {
        _glfwInputError(GLFW_PLATFORM_ERROR, "Android: Clipboard bridge is not initialized");
        return NULL;
    }

    ensure_comm_connected();
    JNIEnv* env = jni_tl.env;
    if ((*env)->PushLocalFrame(env, 8) < 0)
    {
        (*env)->ExceptionClear(env);
        _glfwInputError(GLFW_OUT_OF_MEMORY, "Android: Failed to allocate clipboard JNI frame");
        return NULL;
    }
    return env;
}

void _glfwSetClipboardStringAndroid(const char* string)
{
    const size_t size = strlen(string);
    if (size > INT_MAX)
    {
        _glfwInputError(GLFW_INVALID_VALUE, "Android: Clipboard text is too large");
        return;
    }

    JNIEnv* env = begin_clipboard_call();
    if (!env)
        return;

    jclass stringClass = (*env)->FindClass(env, "java/lang/String");
    jmethodID ctor = stringClass ?
        (*env)->GetMethodID(env, stringClass, "<init>", "([BLjava/lang/String;)V") : NULL;
    jstring utf8 = ctor ? (*env)->NewStringUTF(env, "UTF-8") : NULL;
    jbyteArray bytes = utf8 ? (*env)->NewByteArray(env, (jsize) size) : NULL;
    if (bytes)
    {
        (*env)->SetByteArrayRegion(env, bytes, 0, (jsize) size, (const jbyte*) string);
        if (!(*env)->ExceptionCheck(env))
        {
            jstring text = (*env)->NewObject(env, stringClass, ctor, bytes, utf8);
            if (text)
                (*env)->CallStaticVoidMethod(env, jni.glfw_class, jni.method_setClipboardString, text);
        }
    }

    _glfw_free(clipboardString);
    clipboardString = NULL;
    finish_clipboard_call(env);
}

const char* _glfwGetClipboardStringAndroid(void)
{
    _glfw_free(clipboardString);
    clipboardString = NULL;

    JNIEnv* env = begin_clipboard_call();
    if (!env)
        return NULL;

    jstring text = (*env)->CallStaticObjectMethod(env, jni.glfw_class, jni.method_getClipboardString);
    if (text && !(*env)->ExceptionCheck(env))
    {
        jclass stringClass = (*env)->GetObjectClass(env, text);
        jmethodID getBytes = stringClass ?
            (*env)->GetMethodID(env, stringClass, "getBytes", "(Ljava/lang/String;)[B") : NULL;
        jstring utf8 = getBytes ? (*env)->NewStringUTF(env, "UTF-8") : NULL;
        jbyteArray bytes = utf8 ? (*env)->CallObjectMethod(env, text, getBytes, utf8) : NULL;
        if (bytes && !(*env)->ExceptionCheck(env))
        {
            const jsize size = (*env)->GetArrayLength(env, bytes);
            clipboardString = _glfw_calloc((size_t) size + 1, 1);
            if (clipboardString)
                (*env)->GetByteArrayRegion(env, bytes, 0, size, (jbyte*) clipboardString);
        }
    }

    if (!finish_clipboard_call(env))
    {
        _glfw_free(clipboardString);
        clipboardString = NULL;
    }
    else if (!text)
        _glfwInputError(GLFW_FORMAT_UNAVAILABLE, "Android: No clipboard text available");

    return clipboardString;
}

void _glfwEnableGamepadAndroid(unsigned char* buttons, int buttonCount, float* axes, int axisCount) {
    ensure_comm_connected();
    jobject buttonBuffer = (*jni_tl.env)->NewDirectByteBuffer(jni_tl.env, buttons, sizeof(char) * buttonCount);
    jobject axisBuffer = (*jni_tl.env)->NewDirectByteBuffer(jni_tl.env, axes, sizeof(float) * axisCount);
    (*jni_tl.env)->CallStaticVoidMethod(jni_tl.env, jni.glfw_class, jni.method_enableDirectGamepad, buttonBuffer, axisBuffer);
}

EGLenum _glfwGetEGLPlatformAndroid(EGLint** attribs)
{
    return 0;
}

EGLNativeDisplayType _glfwGetEGLNativeDisplayAndroid(void)
{
    return EGL_DEFAULT_DISPLAY;
}

EGLNativeWindowType _glfwGetEGLNativeWindowAndroid(_GLFWwindow* window)
{
    if(window == surfaceOwner) return nativeWindow;
    return 0;
}

void _glfwUpdatePreeditCursorRectangleAndroid(_GLFWwindow* window)
{
}

void _glfwResetPreeditTextAndroid(_GLFWwindow* window)
{
}

void _glfwSetIMEStatusAndroid(_GLFWwindow* window, int active)
{
}

int _glfwGetIMEStatusAndroid(_GLFWwindow* window)
{
    return GLFW_FALSE;
}

// Select a new EGLSurface
EGLSurface _glfwManageEglSurfaceAndroid(_GLFWwindow* window)
{
    const int currentMode = window->android.mode;
    const bool isOwner = window == surfaceOwner && !ownedByVulkan;
    pthread_mutex_lock(&nativeMutex);
    const bool current = currentMode == GLFW_ANDROID_WINDOW_MODE_SURFACE
        ? isOwner && nativeWindow && eglGeneration == nativeGeneration
        : currentMode == GLFW_ANDROID_WINDOW_MODE_PBUFFER && (!isOwner || !nativeWindow);
    pthread_mutex_unlock(&nativeMutex);
    if (current)
        return window->context.egl.surface;

    const EGLDisplay display = _glfw.egl.display;
    const EGLConfig config = window->context.egl.config;
    const EGLSurface oldSurface = window->context.egl.surface;
    if (oldSurface != EGL_NO_SURFACE)
    {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(display, oldSurface);
    }
    if (currentMode == GLFW_ANDROID_WINDOW_MODE_SURFACE)
        release_egl_native_window();

    pthread_mutex_lock(&nativeMutex);
    ANativeWindow* native = isOwner ? nativeWindow : NULL;
    if (native)
    {
        ANativeWindow_acquire(native);
        eglNativeWindow = native;
        eglGeneration = nativeGeneration;
        atomic_store(&surfaceUpdated, false);
    }
    pthread_mutex_unlock(&nativeMutex);

    EGLSurface target = EGL_NO_SURFACE;
    if (native)
    {
        // Use the display's default buffer dimensions and the EGL config's format.
        ANativeWindow_setBuffersGeometry(native, 0, 0, window->android.visualId);
        target = eglCreateWindowSurface(display, config, native, NULL);
        if (target != EGL_NO_SURFACE)
        {
            window->android.mode = GLFW_ANDROID_WINDOW_MODE_SURFACE;
            window->context.egl.surface = target;
            updateNativeWindowDimensions(window, native);
            return target;
        }
        release_egl_native_window();
    }

    const EGLint attribs[] = {
        EGL_WIDTH, window->android.width,
        EGL_HEIGHT, window->android.height,
        EGL_NONE
    };
    target = eglCreatePbufferSurface(display, config, attribs);
    window->android.mode = target == EGL_NO_SURFACE
        ? GLFW_ANDROID_WINDOW_MODE_UNDEFINED : GLFW_ANDROID_WINDOW_MODE_PBUFFER;
    window->context.egl.surface = target;
    return target;
}

GLFWbool _glfwSwapBuffersAttentionEglAndroid(_GLFWwindow* window)
{
    const bool isOwner = window == surfaceOwner && !ownedByVulkan;
    pthread_mutex_lock(&nativeMutex);
    const bool available = isOwner && nativeWindow;
    const bool recreate = window->android.mode == GLFW_ANDROID_WINDOW_MODE_UNDEFINED ||
        (window->android.mode == GLFW_ANDROID_WINDOW_MODE_SURFACE
            ? !available || eglGeneration != nativeGeneration : available);
    pthread_mutex_unlock(&nativeMutex);
    return recreate;
}

const char* _glfwGetScancodeNameAndroid(int scancode)
{
    switch (scancode) {
        case AKEYCODE_SPACE: return "Space";
        case AKEYCODE_APOSTROPHE: return "'";
        case AKEYCODE_COMMA: return ",";
        case AKEYCODE_MINUS: return "-";
        case AKEYCODE_PERIOD: return ".";
        case AKEYCODE_SLASH: return "/";
        case AKEYCODE_0: return "0";
        case AKEYCODE_1: return "1";
        case AKEYCODE_2: return "2";
        case AKEYCODE_3: return "3";
        case AKEYCODE_4: return "4";
        case AKEYCODE_5: return "5";
        case AKEYCODE_6: return "6";
        case AKEYCODE_7: return "7";
        case AKEYCODE_8: return "8";
        case AKEYCODE_9: return "9";
        case AKEYCODE_SEMICOLON: return ";";
        case AKEYCODE_EQUALS: return "=";
        case AKEYCODE_A: return "A";
        case AKEYCODE_B: return "B";
        case AKEYCODE_C: return "C";
        case AKEYCODE_D: return "D";
        case AKEYCODE_E: return "E";
        case AKEYCODE_F: return "F";
        case AKEYCODE_G: return "G";
        case AKEYCODE_H: return "H";
        case AKEYCODE_I: return "I";
        case AKEYCODE_J: return "J";
        case AKEYCODE_K: return "K";
        case AKEYCODE_L: return "L";
        case AKEYCODE_M: return "M";
        case AKEYCODE_N: return "N";
        case AKEYCODE_O: return "O";
        case AKEYCODE_P: return "P";
        case AKEYCODE_Q: return "Q";
        case AKEYCODE_R: return "R";
        case AKEYCODE_S: return "S";
        case AKEYCODE_T: return "T";
        case AKEYCODE_U: return "U";
        case AKEYCODE_V: return "V";
        case AKEYCODE_W: return "W";
        case AKEYCODE_X: return "X";
        case AKEYCODE_Y: return "Y";
        case AKEYCODE_Z: return "Z";
        case AKEYCODE_LEFT_BRACKET: return "[";
        case AKEYCODE_BACKSLASH: return "\\";
        case AKEYCODE_RIGHT_BRACKET: return "]";
        case AKEYCODE_GRAVE: return "`";
        case AKEYCODE_ESCAPE: return "ESC";
        case AKEYCODE_ENTER: return "Enter";
        case AKEYCODE_TAB: return "Tab";
        case AKEYCODE_DEL: return "Backspace";
        case AKEYCODE_INSERT: return "Insert";
        case AKEYCODE_FORWARD_DEL: return "Delete";
        case AKEYCODE_DPAD_RIGHT: return "Right";
        case AKEYCODE_DPAD_LEFT: return "Left";
        case AKEYCODE_DPAD_UP: return "Up";
        case AKEYCODE_DPAD_DOWN: return "Down";
        case AKEYCODE_PAGE_UP: return "PageUp";
        case AKEYCODE_PAGE_DOWN: return "PageDown";
        case AKEYCODE_MOVE_HOME: return "Home";
        case AKEYCODE_MOVE_END: return "End";
        case AKEYCODE_CAPS_LOCK: return "CapsLock";
        case AKEYCODE_SCROLL_LOCK: return "ScrollLock";
        case AKEYCODE_NUM_LOCK: return "NumLock";
        case AKEYCODE_SYSRQ: return "PrintScreen";
        case AKEYCODE_BREAK: return "Pause";
        case AKEYCODE_F1: return "F1";
        case AKEYCODE_F2: return "F2";
        case AKEYCODE_F3: return "F3";
        case AKEYCODE_F4: return "F4";
        case AKEYCODE_F5: return "F5";
        case AKEYCODE_F6: return "F6";
        case AKEYCODE_F7: return "F7";
        case AKEYCODE_F8: return "F8";
        case AKEYCODE_F9: return "F9";
        case AKEYCODE_F10: return "F10";
        case AKEYCODE_F11: return "F11";
        case AKEYCODE_F12: return "F12";
        case AKEYCODE_NUMPAD_0: return "0";
        case AKEYCODE_NUMPAD_1: return "1";
        case AKEYCODE_NUMPAD_2: return "2";
        case AKEYCODE_NUMPAD_3: return "3";
        case AKEYCODE_NUMPAD_4: return "4";
        case AKEYCODE_NUMPAD_5: return "5";
        case AKEYCODE_NUMPAD_6: return "6";
        case AKEYCODE_NUMPAD_7: return "7";
        case AKEYCODE_NUMPAD_8: return "8";
        case AKEYCODE_NUMPAD_9: return "9";
        case AKEYCODE_NUMPAD_DOT: return ".";
        case AKEYCODE_NUMPAD_DIVIDE: return "/";
        case AKEYCODE_NUMPAD_SUBTRACT: return "-";
        case AKEYCODE_NUMPAD_ADD: return "+";
        case AKEYCODE_NUMPAD_ENTER: return "Enter";
        case AKEYCODE_NUMPAD_EQUALS: return "=";
        case AKEYCODE_SHIFT_LEFT: return "Shift";
        case AKEYCODE_CTRL_LEFT: return "Control";
        case AKEYCODE_ALT_LEFT: return "Alt";
        case AKEYCODE_SHIFT_RIGHT: return "RShift";
        case AKEYCODE_CTRL_RIGHT: return "RControl";
        case AKEYCODE_ALT_RIGHT: return "Alt-R";
        default:
            return NULL;
    }
}

int _glfwGetKeyScancodeAndroid(int key)
{
    switch (key) {
        case GLFW_KEY_SPACE: return AKEYCODE_SPACE;
        case GLFW_KEY_APOSTROPHE: return AKEYCODE_APOSTROPHE;
        case GLFW_KEY_COMMA: return AKEYCODE_COMMA;
        case GLFW_KEY_MINUS: return AKEYCODE_MINUS;
        case GLFW_KEY_PERIOD: return AKEYCODE_PERIOD;
        case GLFW_KEY_SLASH: return AKEYCODE_SLASH;
        case GLFW_KEY_0: return AKEYCODE_0;
        case GLFW_KEY_1: return AKEYCODE_1;
        case GLFW_KEY_2: return AKEYCODE_2;
        case GLFW_KEY_3: return AKEYCODE_3;
        case GLFW_KEY_4: return AKEYCODE_4;
        case GLFW_KEY_5: return AKEYCODE_5;
        case GLFW_KEY_6: return AKEYCODE_6;
        case GLFW_KEY_7: return AKEYCODE_7;
        case GLFW_KEY_8: return AKEYCODE_8;
        case GLFW_KEY_9: return AKEYCODE_9;
        case GLFW_KEY_SEMICOLON: return AKEYCODE_SEMICOLON;
        case GLFW_KEY_EQUAL: return AKEYCODE_EQUALS;
        case GLFW_KEY_A: return AKEYCODE_A;
        case GLFW_KEY_B: return AKEYCODE_B;
        case GLFW_KEY_C: return AKEYCODE_C;
        case GLFW_KEY_D: return AKEYCODE_D;
        case GLFW_KEY_E: return AKEYCODE_E;
        case GLFW_KEY_F: return AKEYCODE_F;
        case GLFW_KEY_G: return AKEYCODE_G;
        case GLFW_KEY_H: return AKEYCODE_H;
        case GLFW_KEY_I: return AKEYCODE_I;
        case GLFW_KEY_J: return AKEYCODE_J;
        case GLFW_KEY_K: return AKEYCODE_K;
        case GLFW_KEY_L: return AKEYCODE_L;
        case GLFW_KEY_M: return AKEYCODE_M;
        case GLFW_KEY_N: return AKEYCODE_N;
        case GLFW_KEY_O: return AKEYCODE_O;
        case GLFW_KEY_P: return AKEYCODE_P;
        case GLFW_KEY_Q: return AKEYCODE_Q;
        case GLFW_KEY_R: return AKEYCODE_R;
        case GLFW_KEY_S: return AKEYCODE_S;
        case GLFW_KEY_T: return AKEYCODE_T;
        case GLFW_KEY_U: return AKEYCODE_U;
        case GLFW_KEY_V: return AKEYCODE_V;
        case GLFW_KEY_W: return AKEYCODE_W;
        case GLFW_KEY_X: return AKEYCODE_X;
        case GLFW_KEY_Y: return AKEYCODE_Y;
        case GLFW_KEY_Z: return AKEYCODE_Z;
        case GLFW_KEY_LEFT_BRACKET: return AKEYCODE_LEFT_BRACKET;
        case GLFW_KEY_BACKSLASH: return AKEYCODE_BACKSLASH;
        case GLFW_KEY_RIGHT_BRACKET: return AKEYCODE_RIGHT_BRACKET;
        case GLFW_KEY_GRAVE_ACCENT: return AKEYCODE_GRAVE;
        case GLFW_KEY_ESCAPE: return AKEYCODE_ESCAPE;
        case GLFW_KEY_ENTER: return AKEYCODE_ENTER;
        case GLFW_KEY_TAB: return AKEYCODE_TAB;
        case GLFW_KEY_BACKSPACE: return AKEYCODE_DEL;
        case GLFW_KEY_INSERT: return AKEYCODE_INSERT;
        case GLFW_KEY_DELETE: return AKEYCODE_FORWARD_DEL;
        case GLFW_KEY_RIGHT: return AKEYCODE_DPAD_RIGHT;
        case GLFW_KEY_LEFT: return AKEYCODE_DPAD_LEFT;
        case GLFW_KEY_UP: return AKEYCODE_DPAD_UP;
        case GLFW_KEY_DOWN: return AKEYCODE_DPAD_DOWN;
        case GLFW_KEY_PAGE_UP: return AKEYCODE_PAGE_UP;
        case GLFW_KEY_PAGE_DOWN: return AKEYCODE_PAGE_DOWN;
        case GLFW_KEY_HOME: return AKEYCODE_MOVE_HOME;
        case GLFW_KEY_END: return AKEYCODE_MOVE_END;
        case GLFW_KEY_CAPS_LOCK: return AKEYCODE_CAPS_LOCK;
        case GLFW_KEY_SCROLL_LOCK: return AKEYCODE_SCROLL_LOCK;
        case GLFW_KEY_NUM_LOCK: return AKEYCODE_NUM_LOCK;
        case GLFW_KEY_PRINT_SCREEN: return AKEYCODE_SYSRQ;
        case GLFW_KEY_PAUSE: return AKEYCODE_BREAK;
        case GLFW_KEY_F1: return AKEYCODE_F1;
        case GLFW_KEY_F2: return AKEYCODE_F2;
        case GLFW_KEY_F3: return AKEYCODE_F3;
        case GLFW_KEY_F4: return AKEYCODE_F4;
        case GLFW_KEY_F5: return AKEYCODE_F5;
        case GLFW_KEY_F6: return AKEYCODE_F6;
        case GLFW_KEY_F7: return AKEYCODE_F7;
        case GLFW_KEY_F8: return AKEYCODE_F8;
        case GLFW_KEY_F9: return AKEYCODE_F9;
        case GLFW_KEY_F10: return AKEYCODE_F10;
        case GLFW_KEY_F11: return AKEYCODE_F11;
        case GLFW_KEY_F12: return AKEYCODE_F12;
        case GLFW_KEY_KP_0: return AKEYCODE_NUMPAD_0;
        case GLFW_KEY_KP_1: return AKEYCODE_NUMPAD_1;
        case GLFW_KEY_KP_2: return AKEYCODE_NUMPAD_2;
        case GLFW_KEY_KP_3: return AKEYCODE_NUMPAD_3;
        case GLFW_KEY_KP_4: return AKEYCODE_NUMPAD_4;
        case GLFW_KEY_KP_5: return AKEYCODE_NUMPAD_5;
        case GLFW_KEY_KP_6: return AKEYCODE_NUMPAD_6;
        case GLFW_KEY_KP_7: return AKEYCODE_NUMPAD_7;
        case GLFW_KEY_KP_8: return AKEYCODE_NUMPAD_8;
        case GLFW_KEY_KP_9: return AKEYCODE_NUMPAD_9;
        case GLFW_KEY_KP_DECIMAL: return AKEYCODE_NUMPAD_DOT;
        case GLFW_KEY_KP_DIVIDE: return AKEYCODE_NUMPAD_DIVIDE;
        case GLFW_KEY_KP_SUBTRACT: return AKEYCODE_NUMPAD_SUBTRACT;
        case GLFW_KEY_KP_ADD: return AKEYCODE_NUMPAD_ADD;
        case GLFW_KEY_KP_ENTER: return AKEYCODE_NUMPAD_ENTER;
        case GLFW_KEY_KP_EQUAL: return AKEYCODE_NUMPAD_EQUALS;
        case GLFW_KEY_LEFT_SHIFT: return AKEYCODE_SHIFT_LEFT;
        case GLFW_KEY_LEFT_CONTROL: return AKEYCODE_CTRL_LEFT;
        case GLFW_KEY_LEFT_ALT: return AKEYCODE_ALT_LEFT;
        case GLFW_KEY_RIGHT_SHIFT: return AKEYCODE_SHIFT_RIGHT;
        case GLFW_KEY_RIGHT_CONTROL: return AKEYCODE_CTRL_RIGHT;
        case GLFW_KEY_RIGHT_ALT: return AKEYCODE_ALT_RIGHT;
        default:
            //_glfwInputError(GLFW_INVALID_VALUE, "Invalid or unknown keycode %i", key);
            return -1;
    }
}

void _glfwGetRequiredInstanceExtensionsAndroid(char** extensions)
{
    if (!_glfw.vk.KHR_surface || !_glfw.vk.KHR_android_surface)
        return;
    extensions[0] = "VK_KHR_surface";
    extensions[1] = "VK_KHR_android_surface";
}

GLFWbool _glfwGetPhysicalDevicePresentationSupportAndroid(VkInstance instance,
                                                       VkPhysicalDevice device,
                                                       uint32_t queuefamily)
{
    if(!_glfw.vk.KHR_surface || !_glfw.vk.KHR_android_surface) return false;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties getPhysicalDeviceQueueFamilyProperties =
            (PFN_vkGetPhysicalDeviceQueueFamilyProperties) vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceQueueFamilyProperties");

    if(getPhysicalDeviceQueueFamilyProperties == NULL) {
        _glfwInputError(GLFW_API_UNAVAILABLE,
                        "Android: Vulkan instance missing vkGetPhysicalDeviceQueueFamilyProperties");
        return false;
    }
    uint32_t maxfamilies = queuefamily + 1;
    VkQueueFamilyProperties properties[maxfamilies];
    properties[queuefamily].queueFlags = 0; // reset the flag in case the function below doesn't write to it
    getPhysicalDeviceQueueFamilyProperties(device, &maxfamilies, properties);

    return (properties[queuefamily].queueFlags & VK_QUEUE_GRAPHICS_BIT) == VK_QUEUE_GRAPHICS_BIT;
}

VkResult _glfwCreateWindowSurfaceAndroid(VkInstance instance,
                                      _GLFWwindow* window,
                                      const VkAllocationCallbacks* allocator,
                                      VkSurfaceKHR* surface)
{
    VkResult err;
    VkAndroidSurfaceCreateInfoKHR sci;
    PFN_vkCreateAndroidSurfaceKHR vkCreateAndroidSurfaceKHR;

    vkCreateAndroidSurfaceKHR = (PFN_vkCreateAndroidSurfaceKHR)
            vkGetInstanceProcAddr(instance, "vkCreateAndroidSurfaceKHR");
    if (!vkCreateAndroidSurfaceKHR)
    {
        _glfwInputError(GLFW_API_UNAVAILABLE,
                        "Android: Vulkan instance missing VK_KHR_android_surface extension");
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    }

    if (window != surfaceOwner)
        return VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;

    struct timespec deadline;
    const bool canWait = native_deadline(&deadline);
    pthread_mutex_lock(&nativeMutex);
    while (!nativeWindow && canWait)
    {
        if (pthread_cond_timedwait(&nativeChanged, &nativeMutex, &deadline) != 0)
            break;
    }
    ANativeWindow* native = nativeWindow;
    if (native)
        ANativeWindow_acquire(native);
    pthread_mutex_unlock(&nativeMutex);
    if (!native)
        return VK_ERROR_SURFACE_LOST_KHR;

    _glfwDisablePrerotationAndroid(native);
    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    sci.window = native;

    err = vkCreateAndroidSurfaceKHR(instance, &sci, allocator, surface);
    ANativeWindow_release(native);
    if (err == VK_SUCCESS)
        ownedByVulkan = true;
    if (err)
    {
        _glfwInputError(GLFW_PLATFORM_ERROR,
                        "Android: Failed to create Vulkan surface: %s",
                        _glfwGetVulkanResultString(err));
    }

    return err;
}

void android_notify_init(){
    ensure_comm_connected();
    (*jni_tl.env)->CallStaticVoidMethod(jni_tl.env, jni.glfw_class, jni.method_receiveInit);
}


JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_nativeSurfaceCreated(JNIEnv *env, jclass clazz,
                                                                         jobject surface) {
    ANativeWindow* window = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    if (!window)
    {
        LOGE("Could not acquire the new Android surface");
        return;
    }

    pthread_mutex_lock(&nativeMutex);
    ANativeWindow* old = nativeWindow;
    nativeWindow = window;
    nativeGeneration++;
    atomic_store(&surfaceUpdated, true);
    pthread_cond_broadcast(&nativeChanged);
    pthread_mutex_unlock(&nativeMutex);
    if (old)
        ANativeWindow_release(old);
    wake_android_input();
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_nativeSurfaceUpdated(JNIEnv *env, jclass clazz) {
    pthread_mutex_lock(&nativeMutex);
    if (nativeWindow)
        atomic_store(&surfaceUpdated, true);
    pthread_mutex_unlock(&nativeMutex);
    wake_android_input();
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_nativeSurfaceDestroyed(JNIEnv *env, jclass clazz) {
    struct timespec deadline;
    const bool canWait = native_deadline(&deadline);
    pthread_mutex_lock(&nativeMutex);
    ANativeWindow* old = nativeWindow;
    const uint64_t generation = nativeGeneration;
    nativeWindow = NULL;
    nativeGeneration++;
    atomic_store(&surfaceUpdated, false);

    // EGL still holds its own reference until the render thread detaches.
    // Do not block ART forever when the game isn't swapping buffers.
    while (old && eglNativeWindow && eglGeneration == generation && canWait)
    {
        if (pthread_cond_timedwait(&nativeChanged, &nativeMutex, &deadline) != 0)
            break;
    }
    pthread_mutex_unlock(&nativeMutex);
    if (old)
        ANativeWindow_release(old);
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_sendMousePosition0__DD(JNIEnv *env, jclass clazz,
                                                          jdouble v1, jdouble v2) {
    pthread_mutex_lock(&inputLifetimeMutex);
    if (inputReady)
    {
        pendingMouseX = v1;
        pendingMouseY = v2;
        atomic_fetch_or(&update_flags, FLAG_MOUSE_POS);
        _input_queue_wait_unlock(&input_queue);
    }
    pthread_mutex_unlock(&inputLifetimeMutex);
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_initialize(JNIEnv *env, jclass clazz) {
    (*env)->GetJavaVM(env, &jni.vm);
    jni.glfw_class = (*env)->NewGlobalRef(env, clazz);
    jni.method_receiveGrabState = (*env)->GetStaticMethodID(env, clazz, "receiveGrabState", "(Z)V");
    jni.method_receiveCursorPos = (*env)->GetStaticMethodID(env, clazz, "receiveCursorPos", "(DD)V");
    jni.method_loadCursor = (*env)->GetStaticMethodID(env, clazz, "loadCursor","(Ljava/nio/ByteBuffer;IIII)Lgit/artdeell/dnbootstrap/glfw/GLFWCursor;");
    jni.method_useCursor = (*env)->GetStaticMethodID(env, clazz, "useCursor","(Lgit/artdeell/dnbootstrap/glfw/GLFWCursor;)V");
    jni.method_getClipboardString = (*env)->GetStaticMethodID(env, clazz, "getClipboardString", "()Ljava/lang/String;");
    jni.method_setClipboardString = (*env)->GetStaticMethodID(env, clazz, "setClipboardString", "(Ljava/lang/String;)V");
    jni.method_enableDirectGamepad = (*env)->GetStaticMethodID(env, clazz, "enableDirectGamepad", "(Ljava/nio/ByteBuffer;Ljava/nio/ByteBuffer;)V");
    jni.method_receiveInit = (*env)->GetStaticMethodID(env, clazz, "receiveInit", "()V");
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_sendKeyEvent(JNIEnv *env, jclass clazz, jint glfw_code,
                                                     jint state, jint mods) {
    input_event_t event = {
            .type = GLFW_ANDROID_EVENT_TYPE_KEYBOARD_KEY,
            .k.glfw_code = glfw_code,
            .k.code = _glfwGetKeyScancodeAndroid(glfw_code),
            .k.state = state,
            .k.mods = mods,
            .k.codepoint = 0
    };
    android_send_event(&event);
}

JNIEXPORT jboolean JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_sendRawKeyEvent(JNIEnv *env, jclass clazz,
                                                        jint android_code, jint state, jint mods, jchar codepoint) {
    int glfw_key = translate_android_key(android_code);
    if(glfw_key == -1) return false;
    input_event_t event = {
            .type = GLFW_ANDROID_EVENT_TYPE_KEYBOARD_KEY,
            .k.glfw_code = glfw_key,
            .k.code = android_code,
            .k.state = state,
            .k.mods = mods,
            .k.codepoint = codepoint
    };
    return android_send_event(&event);
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_sendMouseEvent(JNIEnv *env, jclass clazz,
                                                       jint glfw_mouse_key, jint state, jint mods) {
    input_event_t event = {
            .type = GLFW_ANDROID_EVENT_TYPE_MOUSE_BUTTONS,
            .m.button = glfw_mouse_key,
            .m.state = state,
            .m.mods = mods
    };
    android_send_event(&event);
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_sendBulkUnicodeEvent(JNIEnv *env, jclass clazz,
                                                             jstring input, jint mods) {
    jsize length = (*env)->GetStringLength(env, input);
    if (!length) return;
    jchar* codepoints = malloc((size_t)length * sizeof(*codepoints));
    if (!codepoints) {
        jclass oom = (*env)->FindClass(env, "java/lang/OutOfMemoryError");
        if (oom != NULL) (*env)->ThrowNew(env, oom, "Cannot allocate Android Unicode input");
        return;
    }
    (*env)->GetStringRegion(env, input, 0, length, codepoints);
    if ((*env)->ExceptionCheck(env)) {
        free(codepoints);
        return;
    }

    input_event_t event = {
            .type = GLFW_ANDROID_EVENT_TYPE_UNICODE_CHARS,
            .u.length = length,
            .u.mods = mods,
            .u.codepoints = codepoints
    };
    if (!android_send_event(&event)) free(codepoints);
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_sendScrollEvent(JNIEnv *env, jclass clazz, jdouble xoffset,
                                                        jdouble yoffset) {
    input_event_t event = {
            .type = GLFW_ANDROID_EVENT_TYPE_MOUSE_SCROLL,
            .s.xscroll = xoffset,
            .s.yscroll = yoffset
    };
    android_send_event(&event);
}

void _glfwSendJoystickConnectEvent(void) {
    input_event_t event = {
            .type = GLFW_ANDROID_EVENT_TYPE_JOYSTICK_STATE
    };
    android_send_event(&event);
}

JNIEXPORT void JNICALL
Java_git_artdeell_dnbootstrap_glfw_GLFW_nativeSetWindowAttribs(JNIEnv *env, jclass clazz,
                                                               jint attrib, jboolean value) {
    switch (attrib)
    {
        case GLFW_HOVERED: atomic_store(&pendingHovered, value ? 1 : -1); break;
        case GLFW_VISIBLE: atomic_store(&pendingVisible, value ? 1 : -1); break;
        default: LOGE("Unsupported window attribute: %d", attrib); return;
    }
    wake_android_input();
}