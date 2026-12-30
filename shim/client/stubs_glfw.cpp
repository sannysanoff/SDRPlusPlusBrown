// glfw client stubs: all window/input calls are forwarded to the shim server.
#include "../shlibs_proto.h"
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <GLFW/glfw3.h>
#include <map>
#include <string>
#include <vector>
#include <string.h>

namespace shlibs { void drain_main_callbacks(); void gl_flush(); }

namespace {

uint64_t H(const void* p) { return (uint64_t)(uintptr_t)p; }
void* P(uint64_t v) { return (void*)(uintptr_t)v; }

void rpc(uint32_t fn, Buf& a, Buf& r) {
    shlibs::gl_flush();
    shlibs::call(fn, a, r);
    shlibs::drain_main_callbacks();
}

std::map<int, void*> g_prev_cb;

void* swap_cb(int kind, void* fn, uint32_t fn_id, Buf& a, Buf& r) {
    void* prev = nullptr;
    auto it = g_prev_cb.find(kind);
    if (it != g_prev_cb.end()) prev = it->second;
    uint32_t cid = fn ? shlibs::cb_alloc(kind, fn, nullptr) : 0;
    a.put<uint32_t>(cid);
    rpc(fn_id, a, r);
    g_prev_cb[kind] = fn;
    return prev;
}

} // namespace

int glfwInit(void) {
    Buf a, r; rpc(FN_GLFW_INIT, a, r);
    return BufRd(r.data(), r.size()).get<int32_t>();
}
void glfwTerminate(void) { Buf a, r; rpc(FN_GLFW_TERMINATE, a, r); }
GLFWerrorfun glfwSetErrorCallback(GLFWerrorfun cb) {
    Buf a, r;
    return (GLFWerrorfun)swap_cb(CB_GLFW_ERROR, (void*)cb, FN_GLFW_SET_ERROR_CALLBACK, a, r);
}
void glfwWindowHint(int hint, int value) {
    Buf a, r; a.put<int32_t>(hint); a.put<int32_t>(value); rpc(FN_GLFW_WINDOW_HINT, a, r);
}
GLFWmonitor* glfwGetPrimaryMonitor(void) {
    Buf a, r; rpc(FN_GLFW_GET_PRIMARY_MONITOR, a, r);
    return (GLFWmonitor*)P(BufRd(r.data(), r.size()).get<uint64_t>());
}
GLFWwindow* glfwCreateWindow(int width, int height, const char* title, GLFWmonitor* monitor, GLFWwindow* share) {
    Buf a, r;
    a.put<int32_t>(width); a.put<int32_t>(height); a.put_str(title ? title : "");
    a.put<uint64_t>(H(monitor)); a.put<uint64_t>(H(share));
    rpc(FN_GLFW_CREATE_WINDOW, a, r);
    return (GLFWwindow*)P(BufRd(r.data(), r.size()).get<uint64_t>());
}
void glfwMakeContextCurrent(GLFWwindow* window) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_MAKE_CONTEXT_CURRENT, a, r);
}
void glfwMaximizeWindow(GLFWwindow* window) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_MAXIMIZE_WINDOW, a, r);
}
GLFWwindowmaximizefun glfwSetWindowMaximizeCallback(GLFWwindow* window, GLFWwindowmaximizefun cb) {
    Buf a, r; a.put<uint64_t>(H(window));
    return (GLFWwindowmaximizefun)swap_cb(CB_GLFW_WINDOW_MAXIMIZE, (void*)cb, FN_GLFW_SET_WINDOW_MAXIMIZE_CALLBACK, a, r);
}
void glfwGetWindowSize(GLFWwindow* window, int* width, int* height) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_GET_WINDOW_SIZE, a, r);
    BufRd rd(r.data(), r.size());
    int w = rd.get<int32_t>(), h = rd.get<int32_t>();
    if (width) *width = w;
    if (height) *height = h;
}
void glfwGetWindowPos(GLFWwindow* window, int* xpos, int* ypos) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_GET_WINDOW_POS, a, r);
    BufRd rd(r.data(), r.size());
    int x = rd.get<int32_t>(), y = rd.get<int32_t>();
    if (xpos) *xpos = x;
    if (ypos) *ypos = y;
}
const GLFWvidmode* glfwGetVideoMode(GLFWmonitor* monitor) {
    Buf a, r; a.put<uint64_t>(H(monitor)); rpc(FN_GLFW_GET_VIDEO_MODE, a, r);
    BufRd rd(r.data(), r.size());
    if (!rd.get<int32_t>()) return nullptr;
    static GLFWvidmode mode;
    mode.width = rd.get<int32_t>(); mode.height = rd.get<int32_t>();
    mode.redBits = rd.get<int32_t>(); mode.greenBits = rd.get<int32_t>();
    mode.blueBits = rd.get<int32_t>(); mode.refreshRate = rd.get<int32_t>();
    return &mode;
}
void glfwSetWindowMonitor(GLFWwindow* window, GLFWmonitor* monitor, int xpos, int ypos, int width, int height, int refreshRate) {
    Buf a, r;
    a.put<uint64_t>(H(window)); a.put<uint64_t>(H(monitor));
    a.put<int32_t>(xpos); a.put<int32_t>(ypos); a.put<int32_t>(width); a.put<int32_t>(height); a.put<int32_t>(refreshRate);
    rpc(FN_GLFW_SET_WINDOW_MONITOR, a, r);
}
void glfwGetFramebufferSize(GLFWwindow* window, int* width, int* height) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_GET_FRAMEBUFFER_SIZE, a, r);
    BufRd rd(r.data(), r.size());
    int w = rd.get<int32_t>(), h = rd.get<int32_t>();
    if (width) *width = w;
    if (height) *height = h;
}
void glfwSwapInterval(int interval) {
    Buf a, r; a.put<int32_t>(interval); rpc(FN_GLFW_SWAP_INTERVAL, a, r);
}
void glfwSwapBuffers(GLFWwindow* window) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_SWAP_BUFFERS, a, r);
}
void glfwGetCursorPos(GLFWwindow* window, double* xpos, double* ypos) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_GET_CURSOR_POS, a, r);
    BufRd rd(r.data(), r.size());
    double x = rd.get<double>(), y = rd.get<double>();
    if (xpos) *xpos = x;
    if (ypos) *ypos = y;
}
void glfwSetCursorPos(GLFWwindow* window, double xpos, double ypos) {
    Buf a, r; a.put<uint64_t>(H(window)); a.put<double>(xpos); a.put<double>(ypos);
    rpc(FN_GLFW_SET_CURSOR_POS, a, r);
}
int glfwWindowShouldClose(GLFWwindow* window) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_WINDOW_SHOULD_CLOSE, a, r);
    return BufRd(r.data(), r.size()).get<int32_t>();
}
void glfwPollEvents(void) { Buf a, r; rpc(FN_GLFW_POLL_EVENTS, a, r); }
void glfwSetWindowSize(GLFWwindow* window, int width, int height) {
    Buf a, r; a.put<uint64_t>(H(window)); a.put<int32_t>(width); a.put<int32_t>(height);
    rpc(FN_GLFW_SET_WINDOW_SIZE, a, r);
}
void glfwDestroyWindow(GLFWwindow* window) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_DESTROY_WINDOW, a, r);
}
int glfwGetWindowAttrib(GLFWwindow* window, int attrib) {
    Buf a, r; a.put<uint64_t>(H(window)); a.put<int32_t>(attrib);
    rpc(FN_GLFW_GET_WINDOW_ATTRIB, a, r);
    return BufRd(r.data(), r.size()).get<int32_t>();
}
int glfwGetInputMode(GLFWwindow* window, int mode) {
    Buf a, r; a.put<uint64_t>(H(window)); a.put<int32_t>(mode);
    rpc(FN_GLFW_GET_INPUT_MODE, a, r);
    return BufRd(r.data(), r.size()).get<int32_t>();
}
void glfwSetInputMode(GLFWwindow* window, int mode, int value) {
    Buf a, r; a.put<uint64_t>(H(window)); a.put<int32_t>(mode); a.put<int32_t>(value);
    rpc(FN_GLFW_SET_INPUT_MODE, a, r);
}
GLFWcursor* glfwCreateStandardCursor(int shape) {
    Buf a, r; a.put<int32_t>(shape); rpc(FN_GLFW_CREATE_STANDARD_CURSOR, a, r);
    return (GLFWcursor*)P(BufRd(r.data(), r.size()).get<uint64_t>());
}
void glfwDestroyCursor(GLFWcursor* cursor) {
    Buf a, r; a.put<uint64_t>(H(cursor)); rpc(FN_GLFW_DESTROY_CURSOR, a, r);
}
void glfwSetCursor(GLFWwindow* window, GLFWcursor* cursor) {
    Buf a, r; a.put<uint64_t>(H(window)); a.put<uint64_t>(H(cursor)); rpc(FN_GLFW_SET_CURSOR, a, r);
}
const char* glfwGetClipboardString(GLFWwindow* window) {
    Buf a, r; a.put<uint64_t>(H(window)); rpc(FN_GLFW_GET_CLIPBOARD_STRING, a, r);
    BufRd rd(r.data(), r.size());
    static std::string s;
    if (!rd.get<int32_t>()) { s.clear(); return nullptr; }
    s = rd.get_str();
    return s.c_str();
}
void glfwSetClipboardString(GLFWwindow* window, const char* string) {
    Buf a, r; a.put<uint64_t>(H(window)); a.put_str(string ? string : "");
    rpc(FN_GLFW_SET_CLIPBOARD_STRING, a, r);
}
double glfwGetTime(void) {
    Buf a, r; rpc(FN_GLFW_GET_TIME, a, r);
    return BufRd(r.data(), r.size()).get<double>();
}
const char* glfwGetKeyName(int key, int scancode) {
    Buf a, r; a.put<int32_t>(key); a.put<int32_t>(scancode); rpc(FN_GLFW_GET_KEY_NAME, a, r);
    BufRd rd(r.data(), r.size());
    static std::string s;
    if (!rd.get<int32_t>()) { s.clear(); return nullptr; }
    s = rd.get_str();
    return s.c_str();
}
int glfwGetGamepadState(int jid, GLFWgamepadstate* state) {
    Buf a, r; a.put<int32_t>(jid); rpc(FN_GLFW_GET_GAMEPAD_STATE, a, r);
    BufRd rd(r.data(), r.size());
    int ok = rd.get<int32_t>();
    if (ok && state) rd.get_bytes(state, sizeof(GLFWgamepadstate));
    return ok;
}
const float* glfwGetJoystickAxes(int jid, int* count) {
    Buf a, r; a.put<int32_t>(jid); rpc(FN_GLFW_GET_JOYSTICK_AXES, a, r);
    BufRd rd(r.data(), r.size());
    static std::vector<float> axes;
    int n = rd.get<int32_t>();
    axes.resize((size_t)n);
    if (n > 0) rd.get_bytes(axes.data(), (size_t)n * sizeof(float));
    if (count) *count = n;
    return n > 0 ? axes.data() : nullptr;
}
const unsigned char* glfwGetJoystickButtons(int jid, int* count) {
    Buf a, r; a.put<int32_t>(jid); rpc(FN_GLFW_GET_JOYSTICK_BUTTONS, a, r);
    BufRd rd(r.data(), r.size());
    static std::vector<unsigned char> btns;
    int n = rd.get<int32_t>();
    btns.resize((size_t)n);
    if (n > 0) rd.get_bytes(btns.data(), (size_t)n);
    if (count) *count = n;
    return n > 0 ? btns.data() : nullptr;
}
GLFWkeyfun glfwSetKeyCallback(GLFWwindow* window, GLFWkeyfun cb) {
    Buf a, r; a.put<uint64_t>(H(window));
    return (GLFWkeyfun)swap_cb(CB_GLFW_KEY, (void*)cb, FN_GLFW_SET_KEY_CALLBACK, a, r);
}
GLFWcharfun glfwSetCharCallback(GLFWwindow* window, GLFWcharfun cb) {
    Buf a, r; a.put<uint64_t>(H(window));
    return (GLFWcharfun)swap_cb(CB_GLFW_CHAR, (void*)cb, FN_GLFW_SET_CHAR_CALLBACK, a, r);
}
GLFWmousebuttonfun glfwSetMouseButtonCallback(GLFWwindow* window, GLFWmousebuttonfun cb) {
    Buf a, r; a.put<uint64_t>(H(window));
    return (GLFWmousebuttonfun)swap_cb(CB_GLFW_MOUSE_BUTTON, (void*)cb, FN_GLFW_SET_MOUSE_BUTTON_CALLBACK, a, r);
}
GLFWcursorposfun glfwSetCursorPosCallback(GLFWwindow* window, GLFWcursorposfun cb) {
    Buf a, r; a.put<uint64_t>(H(window));
    return (GLFWcursorposfun)swap_cb(CB_GLFW_CURSOR_POS, (void*)cb, FN_GLFW_SET_CURSOR_POS_CALLBACK, a, r);
}
GLFWcursorenterfun glfwSetCursorEnterCallback(GLFWwindow* window, GLFWcursorenterfun cb) {
    Buf a, r; a.put<uint64_t>(H(window));
    return (GLFWcursorenterfun)swap_cb(CB_GLFW_CURSOR_ENTER, (void*)cb, FN_GLFW_SET_CURSOR_ENTER_CALLBACK, a, r);
}
GLFWscrollfun glfwSetScrollCallback(GLFWwindow* window, GLFWscrollfun cb) {
    Buf a, r; a.put<uint64_t>(H(window));
    return (GLFWscrollfun)swap_cb(CB_GLFW_SCROLL, (void*)cb, FN_GLFW_SET_SCROLL_CALLBACK, a, r);
}
GLFWwindowfocusfun glfwSetWindowFocusCallback(GLFWwindow* window, GLFWwindowfocusfun cb) {
    Buf a, r; a.put<uint64_t>(H(window));
    return (GLFWwindowfocusfun)swap_cb(CB_GLFW_WINDOW_FOCUS, (void*)cb, FN_GLFW_SET_WINDOW_FOCUS_CALLBACK, a, r);
}
GLFWmonitorfun glfwSetMonitorCallback(GLFWmonitorfun cb) {
    Buf a, r;
    return (GLFWmonitorfun)swap_cb(CB_GLFW_MONITOR, (void*)cb, FN_GLFW_SET_MONITOR_CALLBACK, a, r);
}
