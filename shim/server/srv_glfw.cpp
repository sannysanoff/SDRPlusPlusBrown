// glfw server handler: calls the real libglfw on the server's main thread.
#include "../shim_ids.h"
#include "server.h"
#include <GLFW/glfw3.h>
#include <stdint.h>
#include <string.h>
#include <string>

namespace {

void* g_init; void* g_terminate; void* g_setErrorCallback; void* g_windowHint;
void* g_getPrimaryMonitor; void* g_createWindow; void* g_makeContextCurrent; void* g_maximizeWindow;
void* g_setWindowMaximizeCallback; void* g_getWindowSize; void* g_getWindowPos; void* g_getVideoMode;
void* g_setWindowMonitor; void* g_getFramebufferSize; void* g_swapInterval; void* g_swapBuffers;
void* g_getCursorPos; void* g_setCursorPos; void* g_windowShouldClose; void* g_pollEvents;
void* g_setWindowSize; void* g_destroyWindow; void* g_getWindowAttrib; void* g_getInputMode;
void* g_setInputMode; void* g_createStandardCursor; void* g_destroyCursor; void* g_setCursor;
void* g_getClipboardString; void* g_setClipboardString; void* g_getTime; void* g_getKeyName;
void* g_getGamepadState; void* g_getJoystickAxes; void* g_getJoystickButtons;
void* g_setKeyCallback; void* g_setCharCallback; void* g_setMouseButtonCallback;
void* g_setCursorPosCallback; void* g_setCursorEnterCallback; void* g_setScrollCallback;
void* g_setWindowFocusCallback; void* g_setMonitorCallback;

uint32_t g_cb[19] = {0};

void cb_error(int code, const char* desc) {
    if (!g_cb[CB_GLFW_ERROR]) return;
    Buf a; a.put<int32_t>(code); a.put_str(desc ? desc : "");
    Buf r; srv::send_cb(g_cb[CB_GLFW_ERROR], a, r);
}
void cb_key(GLFWwindow* w, int key, int scancode, int action, int mods) {
    if (!g_cb[CB_GLFW_KEY]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)w); a.put<int32_t>(key); a.put<int32_t>(scancode);
    a.put<int32_t>(action); a.put<int32_t>(mods);
    Buf r; srv::send_cb(g_cb[CB_GLFW_KEY], a, r);
}
void cb_char(GLFWwindow* w, unsigned int cp) {
    if (!g_cb[CB_GLFW_CHAR]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)w); a.put<uint32_t>(cp);
    Buf r; srv::send_cb(g_cb[CB_GLFW_CHAR], a, r);
}
void cb_mouse(GLFWwindow* w, int button, int action, int mods) {
    if (!g_cb[CB_GLFW_MOUSE_BUTTON]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)w); a.put<int32_t>(button); a.put<int32_t>(action); a.put<int32_t>(mods);
    Buf r; srv::send_cb(g_cb[CB_GLFW_MOUSE_BUTTON], a, r);
}
void cb_cursorpos(GLFWwindow* w, double x, double y) {
    if (!g_cb[CB_GLFW_CURSOR_POS]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)w); a.put<double>(x); a.put<double>(y);
    Buf r; srv::send_cb(g_cb[CB_GLFW_CURSOR_POS], a, r);
}
void cb_cursorenter(GLFWwindow* w, int entered) {
    if (!g_cb[CB_GLFW_CURSOR_ENTER]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)w); a.put<int32_t>(entered);
    Buf r; srv::send_cb(g_cb[CB_GLFW_CURSOR_ENTER], a, r);
}
void cb_scroll(GLFWwindow* w, double x, double y) {
    if (!g_cb[CB_GLFW_SCROLL]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)w); a.put<double>(x); a.put<double>(y);
    Buf r; srv::send_cb(g_cb[CB_GLFW_SCROLL], a, r);
}
void cb_focus(GLFWwindow* w, int focused) {
    if (!g_cb[CB_GLFW_WINDOW_FOCUS]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)w); a.put<int32_t>(focused);
    Buf r; srv::send_cb(g_cb[CB_GLFW_WINDOW_FOCUS], a, r);
}
void cb_maximize(GLFWwindow* w, int maximized) {
    if (!g_cb[CB_GLFW_WINDOW_MAXIMIZE]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)w); a.put<int32_t>(maximized);
    Buf r; srv::send_cb(g_cb[CB_GLFW_WINDOW_MAXIMIZE], a, r);
}
void cb_monitor(GLFWmonitor* m, int event) {
    if (!g_cb[CB_GLFW_MONITOR]) return;
    Buf a; a.put<uint64_t>((uint64_t)(uintptr_t)m); a.put<int32_t>(event);
    Buf r; srv::send_cb(g_cb[CB_GLFW_MONITOR], a, r);
}

} // namespace

bool srv_glfw_load(void* handle) {
    struct Ent { const char* name; void** out; };
    const Ent ents[] = {
        {"glfwInit", &g_init}, {"glfwTerminate", &g_terminate},
        {"glfwSetErrorCallback", &g_setErrorCallback}, {"glfwWindowHint", &g_windowHint},
        {"glfwGetPrimaryMonitor", &g_getPrimaryMonitor}, {"glfwCreateWindow", &g_createWindow},
        {"glfwMakeContextCurrent", &g_makeContextCurrent}, {"glfwMaximizeWindow", &g_maximizeWindow},
        {"glfwSetWindowMaximizeCallback", &g_setWindowMaximizeCallback}, {"glfwGetWindowSize", &g_getWindowSize},
        {"glfwGetWindowPos", &g_getWindowPos}, {"glfwGetVideoMode", &g_getVideoMode},
        {"glfwSetWindowMonitor", &g_setWindowMonitor}, {"glfwGetFramebufferSize", &g_getFramebufferSize},
        {"glfwSwapInterval", &g_swapInterval}, {"glfwSwapBuffers", &g_swapBuffers},
        {"glfwGetCursorPos", &g_getCursorPos}, {"glfwSetCursorPos", &g_setCursorPos},
        {"glfwWindowShouldClose", &g_windowShouldClose}, {"glfwPollEvents", &g_pollEvents},
        {"glfwSetWindowSize", &g_setWindowSize}, {"glfwDestroyWindow", &g_destroyWindow},
        {"glfwGetWindowAttrib", &g_getWindowAttrib}, {"glfwGetInputMode", &g_getInputMode},
        {"glfwSetInputMode", &g_setInputMode}, {"glfwCreateStandardCursor", &g_createStandardCursor},
        {"glfwDestroyCursor", &g_destroyCursor}, {"glfwSetCursor", &g_setCursor},
        {"glfwGetClipboardString", &g_getClipboardString}, {"glfwSetClipboardString", &g_setClipboardString},
        {"glfwGetTime", &g_getTime}, {"glfwGetKeyName", &g_getKeyName},
        {"glfwGetGamepadState", &g_getGamepadState}, {"glfwGetJoystickAxes", &g_getJoystickAxes},
        {"glfwGetJoystickButtons", &g_getJoystickButtons},
        {"glfwSetKeyCallback", &g_setKeyCallback}, {"glfwSetCharCallback", &g_setCharCallback},
        {"glfwSetMouseButtonCallback", &g_setMouseButtonCallback}, {"glfwSetCursorPosCallback", &g_setCursorPosCallback},
        {"glfwSetCursorEnterCallback", &g_setCursorEnterCallback}, {"glfwSetScrollCallback", &g_setScrollCallback},
        {"glfwSetWindowFocusCallback", &g_setWindowFocusCallback}, {"glfwSetMonitorCallback", &g_setMonitorCallback},
    };
    for (const Ent& e : ents) {
        if (!srv::sym(handle, e.name, e.out)) return false;
    }
    return true;
}

void srv_glfw_handle(uint32_t fn, BufRd& in, Buf& out) {
    GLFWwindow* w;
    switch (fn & 0xFFFF) {
    case 1: out.put<int32_t>(((int(*)(void))g_init)()); break;
    case 2: ((void(*)(void))g_terminate)(); break;
    case 3: {
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_ERROR] = cb;
        ((GLFWerrorfun(*)(GLFWerrorfun))g_setErrorCallback)(cb ? cb_error : nullptr);
        break;
    }
    case 4: {
        int32_t hint = in.get<int32_t>(); int32_t val = in.get<int32_t>();
        ((void(*)(int, int))g_windowHint)(hint, val);
        break;
    }
    case 5: out.put<uint64_t>((uint64_t)(uintptr_t)((GLFWmonitor*(*)(void))g_getPrimaryMonitor)()); break;
    case 6: {
        int32_t width = in.get<int32_t>(); int32_t height = in.get<int32_t>();
        std::string title = in.get_str();
        uint64_t mon = in.get<uint64_t>(); uint64_t share = in.get<uint64_t>();
        GLFWwindow* win = ((GLFWwindow*(*)(int, int, const char*, GLFWmonitor*, GLFWwindow*))g_createWindow)(
            width, height, title.c_str(), (GLFWmonitor*)(uintptr_t)mon, (GLFWwindow*)(uintptr_t)share);
        out.put<uint64_t>((uint64_t)(uintptr_t)win);
        break;
    }
    case 7: ((void(*)(GLFWwindow*))g_makeContextCurrent)((GLFWwindow*)(uintptr_t)in.get<uint64_t>()); break;
    case 8: ((void(*)(GLFWwindow*))g_maximizeWindow)((GLFWwindow*)(uintptr_t)in.get<uint64_t>()); break;
    case 9: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_WINDOW_MAXIMIZE] = cb;
        ((GLFWwindowmaximizefun(*)(GLFWwindow*, GLFWwindowmaximizefun))g_setWindowMaximizeCallback)(w, cb ? cb_maximize : nullptr);
        break;
    }
    case 10: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        int width = 0, height = 0;
        ((void(*)(GLFWwindow*, int*, int*))g_getWindowSize)(w, &width, &height);
        out.put<int32_t>(width); out.put<int32_t>(height);
        break;
    }
    case 11: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        int xpos = 0, ypos = 0;
        ((void(*)(GLFWwindow*, int*, int*))g_getWindowPos)(w, &xpos, &ypos);
        out.put<int32_t>(xpos); out.put<int32_t>(ypos);
        break;
    }
    case 12: {
        const GLFWvidmode* mode = ((const GLFWvidmode*(*)(GLFWmonitor*))g_getVideoMode)((GLFWmonitor*)(uintptr_t)in.get<uint64_t>());
        out.put<int32_t>(mode ? 1 : 0);
        if (mode) {
            out.put<int32_t>(mode->width); out.put<int32_t>(mode->height);
            out.put<int32_t>(mode->redBits); out.put<int32_t>(mode->greenBits);
            out.put<int32_t>(mode->blueBits); out.put<int32_t>(mode->refreshRate);
        }
        break;
    }
    case 13: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        GLFWmonitor* mon = (GLFWmonitor*)(uintptr_t)in.get<uint64_t>();
        int32_t x = in.get<int32_t>(), y = in.get<int32_t>(), ww = in.get<int32_t>(), hh = in.get<int32_t>(), rr = in.get<int32_t>();
        ((void(*)(GLFWwindow*, GLFWmonitor*, int, int, int, int, int))g_setWindowMonitor)(w, mon, x, y, ww, hh, rr);
        break;
    }
    case 14: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        int width = 0, height = 0;
        ((void(*)(GLFWwindow*, int*, int*))g_getFramebufferSize)(w, &width, &height);
        out.put<int32_t>(width); out.put<int32_t>(height);
        break;
    }
    case 15: ((void(*)(int))g_swapInterval)(in.get<int32_t>()); break;
    case 16: ((void(*)(GLFWwindow*))g_swapBuffers)((GLFWwindow*)(uintptr_t)in.get<uint64_t>()); break;
    case 17: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        double x = 0, y = 0;
        ((void(*)(GLFWwindow*, double*, double*))g_getCursorPos)(w, &x, &y);
        out.put<double>(x); out.put<double>(y);
        break;
    }
    case 18: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        double x = in.get<double>(), y = in.get<double>();
        ((void(*)(GLFWwindow*, double, double))g_setCursorPos)(w, x, y);
        break;
    }
    case 19: out.put<int32_t>(((int(*)(GLFWwindow*))g_windowShouldClose)((GLFWwindow*)(uintptr_t)in.get<uint64_t>())); break;
    case 20: ((void(*)(void))g_pollEvents)(); break;
    case 21: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        int32_t width = in.get<int32_t>(), height = in.get<int32_t>();
        ((void(*)(GLFWwindow*, int, int))g_setWindowSize)(w, width, height);
        break;
    }
    case 22: ((void(*)(GLFWwindow*))g_destroyWindow)((GLFWwindow*)(uintptr_t)in.get<uint64_t>()); break;
    case 23: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        int32_t attrib = in.get<int32_t>();
        out.put<int32_t>(((int(*)(GLFWwindow*, int))g_getWindowAttrib)(w, attrib));
        break;
    }
    case 24: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        int32_t mode = in.get<int32_t>();
        out.put<int32_t>(((int(*)(GLFWwindow*, int))g_getInputMode)(w, mode));
        break;
    }
    case 25: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        int32_t mode = in.get<int32_t>(), value = in.get<int32_t>();
        ((void(*)(GLFWwindow*, int, int))g_setInputMode)(w, mode, value);
        break;
    }
    case 26: {
        int32_t shape = in.get<int32_t>();
        out.put<uint64_t>((uint64_t)(uintptr_t)((GLFWcursor*(*)(int))g_createStandardCursor)(shape));
        break;
    }
    case 27: ((void(*)(GLFWcursor*))g_destroyCursor)((GLFWcursor*)(uintptr_t)in.get<uint64_t>()); break;
    case 28: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        GLFWcursor* c = (GLFWcursor*)(uintptr_t)in.get<uint64_t>();
        ((void(*)(GLFWwindow*, GLFWcursor*))g_setCursor)(w, c);
        break;
    }
    case 29: {
        const char* s = ((const char*(*)(GLFWwindow*))g_getClipboardString)((GLFWwindow*)(uintptr_t)in.get<uint64_t>());
        out.put<int32_t>(s ? 1 : 0);
        if (s) out.put_str(s);
        break;
    }
    case 30: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        std::string s = in.get_str();
        ((void(*)(GLFWwindow*, const char*))g_setClipboardString)(w, s.c_str());
        break;
    }
    case 31: out.put<double>(((double(*)(void))g_getTime)()); break;
    case 32: {
        int32_t key = in.get<int32_t>(), sc = in.get<int32_t>();
        const char* s = ((const char*(*)(int, int))g_getKeyName)(key, sc);
        out.put<int32_t>(s ? 1 : 0);
        if (s) out.put_str(s);
        break;
    }
    case 33: {
        int32_t jid = in.get<int32_t>();
        GLFWgamepadstate st;
        memset(&st, 0, sizeof(st));
        int ok = ((int(*)(int, GLFWgamepadstate*))g_getGamepadState)(jid, &st);
        out.put<int32_t>(ok);
        if (ok) out.put_bytes(&st, sizeof(st));
        break;
    }
    case 34: {
        int32_t jid = in.get<int32_t>();
        int count = 0;
        const float* axes = ((const float*(*)(int, int*))g_getJoystickAxes)(jid, &count);
        out.put<int32_t>(axes ? count : 0);
        if (axes && count > 0) out.put_bytes(axes, (size_t)count * sizeof(float));
        break;
    }
    case 35: {
        int32_t jid = in.get<int32_t>();
        int count = 0;
        const unsigned char* btns = ((const unsigned char*(*)(int, int*))g_getJoystickButtons)(jid, &count);
        out.put<int32_t>(btns ? count : 0);
        if (btns && count > 0) out.put_bytes(btns, (size_t)count);
        break;
    }
    case 36: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_KEY] = cb;
        ((GLFWkeyfun(*)(GLFWwindow*, GLFWkeyfun))g_setKeyCallback)(w, cb ? cb_key : nullptr);
        break;
    }
    case 37: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_CHAR] = cb;
        ((GLFWcharfun(*)(GLFWwindow*, GLFWcharfun))g_setCharCallback)(w, cb ? cb_char : nullptr);
        break;
    }
    case 38: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_MOUSE_BUTTON] = cb;
        ((GLFWmousebuttonfun(*)(GLFWwindow*, GLFWmousebuttonfun))g_setMouseButtonCallback)(w, cb ? cb_mouse : nullptr);
        break;
    }
    case 39: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_CURSOR_POS] = cb;
        ((GLFWcursorposfun(*)(GLFWwindow*, GLFWcursorposfun))g_setCursorPosCallback)(w, cb ? cb_cursorpos : nullptr);
        break;
    }
    case 40: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_CURSOR_ENTER] = cb;
        ((GLFWcursorenterfun(*)(GLFWwindow*, GLFWcursorenterfun))g_setCursorEnterCallback)(w, cb ? cb_cursorenter : nullptr);
        break;
    }
    case 41: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_SCROLL] = cb;
        ((GLFWscrollfun(*)(GLFWwindow*, GLFWscrollfun))g_setScrollCallback)(w, cb ? cb_scroll : nullptr);
        break;
    }
    case 42: {
        w = (GLFWwindow*)(uintptr_t)in.get<uint64_t>();
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_WINDOW_FOCUS] = cb;
        ((GLFWwindowfocusfun(*)(GLFWwindow*, GLFWwindowfocusfun))g_setWindowFocusCallback)(w, cb ? cb_focus : nullptr);
        break;
    }
    case 43: {
        uint32_t cb = in.get<uint32_t>();
        g_cb[CB_GLFW_MONITOR] = cb;
        ((GLFWmonitorfun(*)(GLFWmonitorfun))g_setMonitorCallback)(cb ? cb_monitor : nullptr);
        break;
    }
    default:
        srv::die("glfw bad fn %u", fn & 0xFFFF);
    }
}

static bool _load_wrap(void* h) { return srv_glfw_load(h); }
static void _handle_wrap(uint32_t fn, BufRd& in, Buf& out) { srv_glfw_handle(fn, in, out); }
const SvrLib srv_lib_glfw = { SHIM_LIB_GLFW, _load_wrap, _handle_wrap };
