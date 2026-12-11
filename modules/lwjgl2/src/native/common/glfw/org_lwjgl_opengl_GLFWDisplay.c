//
// Created by maks on 23.04.2026.
//
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "common_tools.h"
#include "lwjgl_event.h"
#include "key_event_queue.h"

static jclass class_DisplayMode;
static jmethodID constructor_DisplayMode;
static jclass class_GLFWDisplay;

static jmethodID method_cUpdateWindowSize;
static jmethodID method_cUpdateWindowPos;
static jmethodID method_cUpdateWindowFocus;
static jmethodID method_cUpdateWindowVisible;
static jmethodID method_cUpdateWindowHovered;
static jmethodID method_cUpdateWindowCloseRequested;

static GLFWmonitor* primaryMonitor = NULL;

static GLFWwindow* attachedWindow = NULL;
static JNIEnv *callbackEnv;

static InputEventQueue mouse;
static bool mouseCreated;
static bool mouseAllocationFailed;
static KeyEventQueue keyboard;
static bool keyboardAllocationFailed;

static MouseBuffer mouseBuffer;
static jbyte mouseKeyBuffer[8];
static jbyte* keyboardKeyBuffer;
static bool mouseMoved = false;
static bool isInGrabMode = false;
static int windowHeight = 0;


static jobject createVideoMode(JNIEnv *env, const GLFWvidmode* mode) {
    if (mode == NULL) return NULL;
    int bpp = mode->redBits + mode->greenBits + mode->blueBits;
    return (*env)->NewObject(env, class_DisplayMode, constructor_DisplayMode, mode->width, mode->height, bpp, mode->refreshRate);
}

#define EXCEPTION_DISMISS { \
    if ((*callbackEnv)->ExceptionCheck(callbackEnv)) { \
        (*callbackEnv)->ExceptionDescribe(callbackEnv); \
        (*callbackEnv)->ExceptionClear(callbackEnv); \
    } \
} \

#define ARGS(...) __VA_ARGS__
#define GLFW_CALLBACK(NAME, FUNCARGS, CALLARGS, EXTRA) \
static void callback##NAME(GLFWwindow* window FUNCARGS) { \
    if (window != attachedWindow) return; \
    (*callbackEnv)->CallStaticVoidMethod(callbackEnv, class_GLFWDisplay, method_cUpdate##NAME, CALLARGS); \
    EXCEPTION_DISMISS \
    EXTRA \
} \

GLFW_CALLBACK(WindowSize, ARGS(,int width, int height), ARGS(width, height),{
    windowHeight = height;
})
GLFW_CALLBACK(WindowPos, ARGS(,int xpos, int ypos), ARGS(xpos, ypos),)
GLFW_CALLBACK(WindowFocus, ARGS(,int focus), ARGS(focus == GLFW_TRUE),)
GLFW_CALLBACK(WindowVisible, ARGS(,int iconified), ARGS(iconified == GLFW_FALSE),)
GLFW_CALLBACK(WindowHovered, ARGS(,int entered), ARGS(entered == GLFW_TRUE),);
GLFW_CALLBACK(WindowCloseRequested,,ARGS(true),{
    glfwSetWindowShouldClose(attachedWindow, GLFW_FALSE);
})

static void enqueueMouseEvent(MouseEvent event) {
    if (!mouseCreated) return;
    if (!inputQueueReserve(&mouse, 1, sizeof(MouseEvent))) {
        mouseAllocationFailed = true;
        return;
    }
    inputQueuePush(&mouse, &event, sizeof(MouseEvent));
}

static void resetMouseEvents(void) {
    inputQueueReset(&mouse);
    mouseAllocationFailed = false;
    mouseMoved = false;
    mouseBuffer = (MouseBuffer){0};
}

static void callbackKey(GLFWwindow* window, int key, int scancode, int action, int mods) {
    if (window != attachedWindow) return;
    if (action == GLFW_REPEAT) return;
    jint jkey = getLwjgl2Keycode(key);
    if (jkey == -1) return;
    jbyte state = (action == GLFW_PRESS) ? 1 : 0;
    keyboardKeyBuffer[jkey] = state;
    if (!keyQueueReserve(&keyboard, 1)) {
        keyboardAllocationFailed = true;
        return;
    }
    keyQueuePush(&keyboard, (KeyEvent){
        .key = jkey, .state = state, .nanos = (jlong)(glfwGetTime() * 1E9)
    });
}

static void callbackChar(GLFWwindow* window, unsigned int codepoint) {
    if (window != attachedWindow) return;
    if (!keyQueueReserve(&keyboard, 2)) {
        keyboardAllocationFailed = true;
        return;
    }
    KeyEvent event = {
        .character = (jint)codepoint, .key = -1,
        .state = 1, .nanos = (jlong)(glfwGetTime() * 1E9)
    };
    keyQueuePush(&keyboard, event);
    event.state = 0;
    keyQueuePush(&keyboard, event);
}

static void callbackMouseButton(GLFWwindow* window, int button, int action, int mods) {
    if (window != attachedWindow) return;
    double x = 0, y = 0;
    if (!isInGrabMode) glfwGetCursorPos(window, &x, &y);
    const jbyte button_on = (action == GLFW_PRESS) ? 1 : 0;
    enqueueMouseEvent((MouseEvent){
        .button = (jbyte)button, .state = button_on,
        .x = (jint)x, .y = isInGrabMode ? 0 : (jint)(windowHeight - y)
    });
    if (button >= 0 && button < (int) sizeof mouseKeyBuffer) mouseKeyBuffer[button] = button_on;
}

static void callbackMouseWheel(GLFWwindow* window, double xoffset, double yoffset) {
    if (window != attachedWindow) return;
    jint wheelOffset = (jint) yoffset;
    enqueueMouseEvent((MouseEvent){
        .button = -1, .x = isInGrabMode ? 0 : mouseBuffer.x,
        .y = isInGrabMode ? 0 : mouseBuffer.y, .dwheel = wheelOffset
    });
    mouseBuffer.dwheel += wheelOffset;
}

static void callbackMousePos(GLFWwindow* window, double xpos, double ypos) {
    if (window == attachedWindow) mouseMoved = true;
}

static void submitMouseMovedEvent(void) {
    enqueueMouseEvent((MouseEvent){.button = -1, .x = mouseBuffer.x, .y = mouseBuffer.y});
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_sInit(JNIEnv *env, jclass clazz, jobject keyDownBuffer) {
    class_DisplayMode = (*env)->NewGlobalRef(env, (*env)->FindClass(env, "org/lwjgl/opengl/DisplayMode"));
    constructor_DisplayMode = (*env)->GetMethodID(env, class_DisplayMode, "<init>", "(IIII)V");
    class_GLFWDisplay = (*env)->NewGlobalRef(env, clazz);
    method_cUpdateWindowSize = (*env)->GetStaticMethodID(env, class_GLFWDisplay, "cUpdateWindowSize", "(II)V");
    method_cUpdateWindowPos = (*env)->GetStaticMethodID(env, class_GLFWDisplay, "cUpdateWindowPos", "(II)V");
    method_cUpdateWindowFocus = (*env)->GetStaticMethodID(env, class_GLFWDisplay, "cUpdateWindowFocus", "(Z)V");
    method_cUpdateWindowVisible = (*env)->GetStaticMethodID(env, class_GLFWDisplay, "cUpdateWindowVisible", "(Z)V");
    method_cUpdateWindowHovered = (*env)->GetStaticMethodID(env, class_GLFWDisplay, "cUpdateWindowHovered", "(Z)V");
    method_cUpdateWindowCloseRequested = (*env)->GetStaticMethodID(env, class_GLFWDisplay, "cUpdateWindowCloseRequested", "(Z)V");
    keyboardKeyBuffer = (*env)->GetDirectBufferAddress(env, keyDownBuffer);
}

JNIEXPORT jobject JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nInit(JNIEnv *env, jclass clazz) {
    int major = 0, minor = 0, rev = 0;
    glfwGetVersion(&major, &minor, &rev);
    if (major < 3 || (major == 3 && minor < 2) || major > 3) throwFormattedException(env, "Unsupported GLFW version %i.%i.%i", major, minor, rev);
    if (glfwInit() == GLFW_FALSE) {
        const char* glfw_error = NULL;
        glfwGetError(&glfw_error);
        if (glfw_error != NULL) throwFormattedException(env, "Unable to initialize GLFW: %s", glfw_error);
        else throwException(env, "Unable to initialize GLFW (unknown)");
    }
    primaryMonitor = glfwGetPrimaryMonitor();
    callbackEnv = env;
    return createVideoMode(env, glfwGetVideoMode(primaryMonitor));
}

JNIEXPORT jobjectArray JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nGetVideoModes(JNIEnv *env, jclass clazz) {
    int numModes;
    const GLFWvidmode* modes = glfwGetVideoModes(primaryMonitor, &numModes);
    if (numModes == 0) return NULL;
    jobjectArray modesArray = (*env)->NewObjectArray(env, numModes, class_DisplayMode, NULL);
    (*env)->PushLocalFrame(env, numModes);
    for (int i = 0; i < numModes; i++) {
        jobject mode = createVideoMode(env, &modes[i]);
        (*env)->SetObjectArrayElement(env, modesArray, i, mode);
    }
    (*env)->PopLocalFrame(env, NULL);
    return modesArray;
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nGoFullscreen(JNIEnv *env, jclass clazz, jint width, jint height, jint refreshRate) {
    if (attachedWindow == NULL) return;
    glfwSetWindowMonitor(attachedWindow, primaryMonitor, 0, 0, width, height, refreshRate);
    windowHeight = height;
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nReshape(JNIEnv* env, jclass clazz, jint x, jint y, jint width, jint height) {
    if (attachedWindow == NULL) return;
    glfwSetWindowMonitor(attachedWindow, NULL, x, y, width, height, GLFW_DONT_CARE);
    windowHeight = height;
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nSetTitle(JNIEnv *env, jclass clazz, jstring title) {
    if (attachedWindow == NULL) return;
    const char* utf_title = (*env)->GetStringUTFChars(env, title, NULL);
    glfwSetWindowTitle(attachedWindow, utf_title);
    (*env)->ReleaseStringUTFChars(env, title, utf_title);
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nEnableGrab(JNIEnv *env, jclass clazz, jboolean enable) {
    if (attachedWindow == NULL) return;
    // Mouse.setGrabbed resets Java's queue; do not keep native deltas in the old coordinate space.
    if (isInGrabMode != enable) resetMouseEvents();
    isInGrabMode = enable;
    glfwSetInputMode(attachedWindow, GLFW_CURSOR, enable ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    if (enable) glfwSetCursorPos(attachedWindow, 0, 0);
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nAttachWindow(JNIEnv *env, jclass clazz, jlong handle, jboolean resizable) {
    GLFWwindow* window = (GLFWwindow*) handle;
    attachedWindow = window;
    glfwSetWindowAttrib(window, GLFW_RESIZABLE, resizable ? GLFW_TRUE : GLFW_FALSE);
    glfwSetWindowSizeCallback(window, callbackWindowSize);
    glfwSetWindowPosCallback(window, callbackWindowPos);
    glfwSetWindowFocusCallback(window, callbackWindowFocus);
    glfwSetWindowIconifyCallback(window, callbackWindowVisible);
    glfwSetCursorEnterCallback(window, callbackWindowHovered);
    glfwSetWindowCloseCallback(window, callbackWindowCloseRequested);
    glfwSetKeyCallback(window, callbackKey);
    glfwSetCharCallback(window, callbackChar);
    glfwSetMouseButtonCallback(window, callbackMouseButton);
    glfwSetCursorPosCallback(window, callbackMousePos);
    glfwSetScrollCallback(window, callbackMouseWheel);
    glfwShowWindow(window);
    callbackWindowFocus(window, glfwGetWindowAttrib(window, GLFW_FOCUSED));
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nDetachWindow(JNIEnv *env, jclass clazz) {
    isInGrabMode = false;
    glfwSetInputMode(attachedWindow, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    glfwSetWindowSizeCallback(attachedWindow, NULL);
    glfwSetWindowPosCallback(attachedWindow, NULL);
    glfwSetWindowFocusCallback(attachedWindow, NULL);
    glfwSetWindowIconifyCallback(attachedWindow, NULL);
    glfwSetCursorEnterCallback(attachedWindow, NULL);
    glfwSetWindowCloseCallback(attachedWindow, NULL);
    glfwSetKeyCallback(attachedWindow, NULL);
    glfwSetCharCallback(attachedWindow, NULL);
    glfwSetMouseButtonCallback(attachedWindow, NULL);
    glfwSetCursorPosCallback(attachedWindow, NULL);
    glfwSetScrollCallback(attachedWindow, NULL);
    glfwHideWindow(attachedWindow);
    attachedWindow = NULL;
    resetMouseEvents();
}

JNIEXPORT jobject JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nGetMouseBuffer(JNIEnv *env, jclass clazz) {
    return (*env)->NewDirectByteBuffer(env, &mouseBuffer, sizeof(mouseBuffer));
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nResetKeyboard(JNIEnv *env, jclass clazz) {
    keyQueueReset(&keyboard);
    keyboardAllocationFailed = false;
}

JNIEXPORT jint JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nDrainKeyboard(JNIEnv *env, jclass clazz, jobject buffer, jint limit) {
    if (keyboardAllocationFailed) {
        keyboardAllocationFailed = false;
        jclass oom = (*env)->FindClass(env, "java/lang/OutOfMemoryError");
        if (oom != NULL) (*env)->ThrowNew(env, oom, "Cannot grow GLFW keyboard event queue");
        return 0;
    }
    if (limit <= 0 || !keyboard.count) return 0;
    void *target = (*env)->GetDirectBufferAddress(env, buffer);
    const jlong bytes = (*env)->GetDirectBufferCapacity(env, buffer);
    if (!target || bytes < (jlong)limit * (jlong)sizeof(KeyEvent)) {
        jclass error = (*env)->FindClass(env, "java/lang/IllegalArgumentException");
        if (error != NULL) (*env)->ThrowNew(env, error, "Invalid GLFW keyboard transfer buffer");
        return 0;
    }
    return (jint)keyQueueRead(&keyboard, target, (size_t)limit);
}

JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nSetMouseCreated(JNIEnv *env, jclass clazz, jboolean created) {
    resetMouseEvents();
    mouseCreated = created;
}

JNIEXPORT jint JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nDrainMouse(JNIEnv *env, jclass clazz, jobject buffer, jint limit) {
    if (mouseAllocationFailed) {
        mouseAllocationFailed = false;
        jclass oom = (*env)->FindClass(env, "java/lang/OutOfMemoryError");
        if (oom != NULL) (*env)->ThrowNew(env, oom, "Cannot grow GLFW mouse event queue");
        return 0;
    }
    if (limit <= 0 || !mouse.count) return 0;
    void *target = (*env)->GetDirectBufferAddress(env, buffer);
    const jlong bytes = (*env)->GetDirectBufferCapacity(env, buffer);
    if (!target || bytes < (jlong)limit * (jlong)sizeof(MouseEvent)) {
        jclass error = (*env)->FindClass(env, "java/lang/IllegalArgumentException");
        if (error != NULL) (*env)->ThrowNew(env, error, "Invalid GLFW mouse transfer buffer");
        return 0;
    }
    return (jint)inputQueueRead(&mouse, target, (size_t)limit, sizeof(MouseEvent));
}

JNIEXPORT jobject JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nGetMouseKeyBuffer(JNIEnv *env, jclass clazz) {
    return (*env)->NewDirectByteBuffer(env, &mouseKeyBuffer, sizeof(mouseKeyBuffer));
}


JNIEXPORT void JNICALL Java_org_lwjgl_opengl_GLFWDisplay_nPollEvents(JNIEnv *env, jclass clazz) {
    glfwPollEvents();
    if (mouseMoved && attachedWindow != NULL) {
        double xpos, ypos;
        glfwGetCursorPos(attachedWindow, &xpos, &ypos);
        if (isInGrabMode) {
            ypos *= -1;
            glfwSetCursorPos(attachedWindow, 0, 0);
        } else {
            ypos = -ypos + windowHeight;
        }
        mouseBuffer.x = (jint) xpos;
        mouseBuffer.y = (jint) ypos;
        submitMouseMovedEvent();
        mouseMoved = false;
    }else if (isInGrabMode) {
        mouseBuffer.x = mouseBuffer.y = 0;
    }
}
