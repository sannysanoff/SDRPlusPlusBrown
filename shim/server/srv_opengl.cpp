// OpenGL server handler: replays the client's batch stream and synchronous
// queries on the real OpenGL framework (context owned by the server thread).
#include "../shim_ids.h"
#include "server.h"
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

namespace {

void* g[128] = {nullptr};

#define LOAD(nm) do { if (!srv::sym(handle, #nm, &p)) return false; }
void* ld(void* handle, const char* name) {
    void* p = nullptr;
    if (!srv::sym(handle, name, &p)) return nullptr;
    return p;
}

size_t pix_bytes(GLenum format, GLenum type, int w, int h) {
    size_t comp = 4;
    switch (format) {
    case GL_RGBA: comp = 4; break;
    case GL_RGB: comp = 3; break;
    case GL_RED: comp = 1; break;
    case GL_ALPHA: comp = 1; break;
    case GL_RG: comp = 2; break;
    default: comp = 4; break;
    }
    size_t ts = 1;
    switch (type) {
    case GL_UNSIGNED_BYTE: ts = 1; break;
    case GL_FLOAT: ts = 4; break;
    case GL_UNSIGNED_SHORT: ts = 2; break;
    case GL_UNSIGNED_INT: ts = 4; break;
    default: ts = 1; break;
    }
    return (size_t)w * (size_t)h * comp * ts;
}

int pname_count(GLenum p) {
    switch (p) {
    case GL_POLYGON_MODE: return 2;
    case GL_VIEWPORT: return 4;
    case GL_SCISSOR_BOX: return 4;
    default: return 1;
    }
}

} // namespace

bool srv_opengl_load(void* handle) {
    struct N { const char* n; int i; };
    static const N names[] = {
        {"glActiveTexture", 1}, {"glAttachShader", 2}, {"glBindBuffer", 3}, {"glBindSampler", 4},
        {"glBindTexture", 5}, {"glBindVertexArray", 6}, {"glBlendEquation", 7}, {"glBlendEquationSeparate", 8},
        {"glBlendFuncSeparate", 9}, {"glBufferData", 10}, {"glBufferSubData", 11}, {"glClear", 12},
        {"glClearColor", 13}, {"glCompileShader", 14}, {"glDeleteBuffers", 15}, {"glDeleteProgram", 16},
        {"glDeleteShader", 17}, {"glDeleteTextures", 18}, {"glDeleteVertexArrays", 19}, {"glDetachShader", 20},
        {"glDisable", 21}, {"glDrawElements", 22}, {"glDrawElementsBaseVertex", 23}, {"glEnable", 24},
        {"glEnableVertexAttribArray", 25}, {"glLinkProgram", 26}, {"glPixelStorei", 27}, {"glPolygonMode", 28},
        {"glScissor", 29}, {"glShaderSource", 30}, {"glTexImage2D", 31}, {"glTexParameteri", 32},
        {"glTexSubImage2D", 33}, {"glUniform1i", 34}, {"glUniformMatrix4fv", 35}, {"glUseProgram", 36},
        {"glViewport", 37}, {"glVertexAttribPointer", 38},
        {"glCreateShader", 101}, {"glCreateProgram", 102}, {"glGenBuffers", 103}, {"glGenTextures", 104},
        {"glGenVertexArrays", 105}, {"glGetAttribLocation", 106}, {"glGetUniformLocation", 107},
        {"glGetError", 108}, {"glIsEnabled", 109}, {"glGetIntegerv", 110}, {"glGetShaderiv", 111},
        {"glGetProgramiv", 112}, {"glGetShaderInfoLog", 113}, {"glGetProgramInfoLog", 114},
        {"glGetString", 115}, {"glGetStringi", 116}, {"glReadPixels", 117},
    };
    for (const N& e : names) {
        void* p = ld(handle, e.n);
        if (!p) return false;
        g[e.i] = p;
    }
    return true;
}

#define F(idx) ((void*)g[idx])
#define CALL(t, args) ((void(*)(void))g[0])  // unused

void srv_opengl_handle(uint32_t fn, BufRd& in, Buf& out) {
    uint32_t id = fn & 0xFFFF;
    if (id == 1) {
        while (in.off < in.len) {
            uint16_t c = in.get<uint16_t>();
            switch (c) {
            case 1: ((void(*)(GLenum))F(1))(in.get<GLenum>()); break;
            case 2: { GLuint a = in.get<GLuint>(), b = in.get<GLuint>(); ((void(*)(GLuint, GLuint))F(2))(a, b); break; }
            case 3: { GLenum t = in.get<GLenum>(); GLuint b = in.get<GLuint>(); ((void(*)(GLenum, GLuint))F(3))(t, b); break; }
            case 4: { GLuint a = in.get<GLuint>(), b = in.get<GLuint>(); ((void(*)(GLuint, GLuint))F(4))(a, b); break; }
            case 5: { GLenum t = in.get<GLenum>(); GLuint b = in.get<GLuint>(); ((void(*)(GLenum, GLuint))F(5))(t, b); break; }
            case 6: ((void(*)(GLuint))F(6))(in.get<GLuint>()); break;
            case 7: ((void(*)(GLenum))F(7))(in.get<GLenum>()); break;
            case 8: { GLenum a = in.get<GLenum>(), b = in.get<GLenum>(); ((void(*)(GLenum, GLenum))F(8))(a, b); break; }
            case 9: { GLenum a = in.get<GLenum>(), b = in.get<GLenum>(), c2 = in.get<GLenum>(), d = in.get<GLenum>(); ((void(*)(GLenum, GLenum, GLenum, GLenum))F(9))(a, b, c2, d); break; }
            case 10: {
                GLenum target = in.get<GLenum>(); GLsizeiptr size = in.get<GLsizeiptr>();
                uint8_t has = in.get<uint8_t>();
                void* data = nullptr;
                if (has) { data = malloc((size_t)size ? (size_t)size : 1); in.get_bytes(data, (size_t)size); }
                GLenum usage = in.get<GLenum>();
                ((void(*)(GLenum, GLsizeiptr, const void*, GLenum))F(10))(target, size, data, usage);
                free(data);
                break;
            }
            case 11: {
                GLenum target = in.get<GLenum>(); GLintptr off = in.get<GLintptr>(); GLsizeiptr size = in.get<GLsizeiptr>();
                void* data = malloc((size_t)size ? (size_t)size : 1);
                in.get_bytes(data, (size_t)size);
                ((void(*)(GLenum, GLintptr, GLsizeiptr, const void*))F(11))(target, off, size, data);
                free(data);
                break;
            }
            case 12: ((void(*)(GLbitfield))F(12))(in.get<GLbitfield>()); break;
            case 13: { GLfloat a = in.get<GLfloat>(), b = in.get<GLfloat>(), c2 = in.get<GLfloat>(), d = in.get<GLfloat>(); ((void(*)(GLfloat, GLfloat, GLfloat, GLfloat))F(13))(a, b, c2, d); break; }
            case 14: ((void(*)(GLuint))F(14))(in.get<GLuint>()); break;
            case 15: { GLsizei n = in.get<GLsizei>(); std::vector<GLuint> v((size_t)n); in.get_bytes(v.data(), (size_t)n * 4); ((void(*)(GLsizei, const GLuint*))F(15))(n, v.data()); break; }
            case 16: ((void(*)(GLuint))F(16))(in.get<GLuint>()); break;
            case 17: ((void(*)(GLuint))F(17))(in.get<GLuint>()); break;
            case 18: { GLsizei n = in.get<GLsizei>(); std::vector<GLuint> v((size_t)n); in.get_bytes(v.data(), (size_t)n * 4); ((void(*)(GLsizei, const GLuint*))F(18))(n, v.data()); break; }
            case 19: { GLsizei n = in.get<GLsizei>(); std::vector<GLuint> v((size_t)n); in.get_bytes(v.data(), (size_t)n * 4); ((void(*)(GLsizei, const GLuint*))F(19))(n, v.data()); break; }
            case 20: { GLuint a = in.get<GLuint>(), b = in.get<GLuint>(); ((void(*)(GLuint, GLuint))F(20))(a, b); break; }
            case 21: ((void(*)(GLenum))F(21))(in.get<GLenum>()); break;
            case 22: {
                GLenum mode = in.get<GLenum>(); GLsizei count = in.get<GLsizei>(); GLenum type = in.get<GLenum>();
                uint64_t idx = in.get<uint64_t>();
                ((void(*)(GLenum, GLsizei, GLenum, const void*))F(22))(mode, count, type, (const void*)(uintptr_t)idx);
                break;
            }
            case 23: {
                GLenum mode = in.get<GLenum>(); GLsizei count = in.get<GLsizei>(); GLenum type = in.get<GLenum>();
                uint64_t idx = in.get<uint64_t>();
                GLint bv = in.get<GLint>();
                ((void(*)(GLenum, GLsizei, GLenum, const void*, GLint))F(23))(mode, count, type, (const void*)(uintptr_t)idx, bv);
                break;
            }
            case 24: ((void(*)(GLenum))F(24))(in.get<GLenum>()); break;
            case 25: ((void(*)(GLuint))F(25))(in.get<GLuint>()); break;
            case 26: ((void(*)(GLuint))F(26))(in.get<GLuint>()); break;
            case 27: { GLenum pn = in.get<GLenum>(); GLint pv = in.get<GLint>(); ((void(*)(GLenum, GLint))F(27))(pn, pv); break; }
            case 28: { GLenum a = in.get<GLenum>(), b = in.get<GLenum>(); ((void(*)(GLenum, GLenum))F(28))(a, b); break; }
            case 29: { GLint x = in.get<GLint>(), y = in.get<GLint>(); GLsizei w = in.get<GLsizei>(), h = in.get<GLsizei>(); ((void(*)(GLint, GLint, GLsizei, GLsizei))F(29))(x, y, w, h); break; }
            case 30: {
                GLuint sh = in.get<GLuint>(); GLsizei cnt = in.get<GLsizei>();
                std::vector<std::string> strs;
                std::vector<const GLchar*> ptrs;
                for (GLsizei i = 0; i < cnt; i++) {
                    uint32_t n = in.get<uint32_t>();
                    std::string s(n, 0);
                    if (n) in.get_bytes(&s[0], n);
                    strs.push_back(s);
                }
                for (GLsizei i = 0; i < cnt; i++) ptrs.push_back(strs[i].c_str());
                ((void(*)(GLuint, GLsizei, const GLchar* const*, const GLint*))F(30))(sh, cnt, ptrs.data(), nullptr);
                break;
            }
            case 31: {
                GLenum target = in.get<GLenum>(); GLint level = in.get<GLint>(); GLint ifmt = in.get<GLint>();
                GLsizei w = in.get<GLsizei>(), h = in.get<GLsizei>(); GLint border = in.get<GLint>();
                GLenum format = in.get<GLenum>(), type = in.get<GLenum>();
                uint8_t has = in.get<uint8_t>();
                void* px = nullptr;
                if (has) {
                    size_t n = pix_bytes(format, type, w, h);
                    px = malloc(n ? n : 1);
                    in.get_bytes(px, n);
                }
                ((void(*)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*))F(31))(
                    target, level, ifmt, w, h, border, format, type, px);
                free(px);
                break;
            }
            case 32: { GLenum t = in.get<GLenum>(), pn = in.get<GLenum>(); GLint pv = in.get<GLint>(); ((void(*)(GLenum, GLenum, GLint))F(32))(t, pn, pv); break; }
            case 33: {
                GLenum target = in.get<GLenum>(); GLint level = in.get<GLint>(); GLint xo = in.get<GLint>(), yo = in.get<GLint>();
                GLsizei w = in.get<GLsizei>(), h = in.get<GLsizei>(); GLenum format = in.get<GLenum>(), type = in.get<GLenum>();
                size_t n = pix_bytes(format, type, w, h);
                void* px = malloc(n ? n : 1);
                in.get_bytes(px, n);
                ((void(*)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*))F(33))(
                    target, level, xo, yo, w, h, format, type, px);
                free(px);
                break;
            }
            case 34: { GLint a = in.get<GLint>(), b = in.get<GLint>(); ((void(*)(GLint, GLint))F(34))(a, b); break; }
            case 35: {
                GLint loc = in.get<GLint>(); GLsizei cnt = in.get<GLsizei>(); GLboolean tr = in.get<GLboolean>();
                std::vector<GLfloat> v((size_t)cnt * 16);
                in.get_bytes(v.data(), (size_t)cnt * 16 * sizeof(GLfloat));
                ((void(*)(GLint, GLsizei, GLboolean, const GLfloat*))F(35))(loc, cnt, tr, v.data());
                break;
            }
            case 36: ((void(*)(GLuint))F(36))(in.get<GLuint>()); break;
            case 37: { GLint x = in.get<GLint>(), y = in.get<GLint>(); GLsizei w = in.get<GLsizei>(), h = in.get<GLsizei>(); ((void(*)(GLint, GLint, GLsizei, GLsizei))F(37))(x, y, w, h); break; }
            case 38: {
                GLuint idx = in.get<GLuint>(); GLint size = in.get<GLint>(); GLenum type = in.get<GLenum>();
                GLboolean norm = in.get<GLboolean>(); GLsizei stride = in.get<GLsizei>(); uint64_t ptr = in.get<uint64_t>();
                ((void(*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*))F(38))(idx, size, type, norm, stride, (const void*)(uintptr_t)ptr);
                break;
            }
            default:
                srv::die("gl batch bad cmd %u", (unsigned)c);
            }
        }
        return;
    }
    switch (id) {
    case 101: out.put<uint32_t>(((GLuint(*)(GLenum))F(101))(in.get<GLenum>())); break;
    case 102: out.put<uint32_t>(((GLuint(*)(void))F(102))()); break;
    case 103: { GLsizei n = in.get<GLsizei>(); std::vector<GLuint> v((size_t)n); ((void(*)(GLsizei, GLuint*))F(103))(n, v.data()); out.put_bytes(v.data(), (size_t)n * 4); break; }
    case 104: { GLsizei n = in.get<GLsizei>(); std::vector<GLuint> v((size_t)n); ((void(*)(GLsizei, GLuint*))F(104))(n, v.data()); out.put_bytes(v.data(), (size_t)n * 4); break; }
    case 105: { GLsizei n = in.get<GLsizei>(); std::vector<GLuint> v((size_t)n); ((void(*)(GLsizei, GLuint*))F(105))(n, v.data()); out.put_bytes(v.data(), (size_t)n * 4); break; }
    case 106: { GLuint prog = in.get<GLuint>(); std::string nm = in.get_str(); out.put<int32_t>(((GLint(*)(GLuint, const GLchar*))F(106))(prog, nm.c_str())); break; }
    case 107: { GLuint prog = in.get<GLuint>(); std::string nm = in.get_str(); out.put<int32_t>(((GLint(*)(GLuint, const GLchar*))F(107))(prog, nm.c_str())); break; }
    case 108: out.put<uint32_t>(((GLenum(*)(void))F(108))()); break;
    case 109: out.put<uint8_t>((uint8_t)((GLboolean(*)(GLenum))F(109))(in.get<GLenum>())); break;
    case 110: {
        GLenum pn = in.get<GLenum>();
        GLint vals[16] = {0};
        int cnt = pname_count(pn);
        ((void(*)(GLenum, GLint*))F(110))(pn, vals);
        out.put_bytes(vals, (size_t)cnt * sizeof(GLint));
        break;
    }
    case 111: { GLuint sh = in.get<GLuint>(); GLenum pn = in.get<GLenum>(); GLint v = 0; ((void(*)(GLuint, GLenum, GLint*))F(111))(sh, pn, &v); out.put<int32_t>(v); break; }
    case 112: { GLuint pr = in.get<GLuint>(); GLenum pn = in.get<GLenum>(); GLint v = 0; ((void(*)(GLuint, GLenum, GLint*))F(112))(pr, pn, &v); out.put<int32_t>(v); break; }
    case 113: {
        GLuint sh = in.get<GLuint>(); GLsizei bufSize = in.get<GLsizei>();
        std::vector<GLchar> buf((size_t)(bufSize > 0 ? bufSize : 1), 0);
        GLsizei len = 0;
        ((void(*)(GLuint, GLsizei, GLsizei*, GLchar*))F(113))(sh, bufSize, &len, buf.data());
        if (len < 0) len = 0;
        out.put_str(std::string(buf.data(), (size_t)len).c_str());
        break;
    }
    case 114: {
        GLuint pr = in.get<GLuint>(); GLsizei bufSize = in.get<GLsizei>();
        std::vector<GLchar> buf((size_t)(bufSize > 0 ? bufSize : 1), 0);
        GLsizei len = 0;
        ((void(*)(GLuint, GLsizei, GLsizei*, GLchar*))F(114))(pr, bufSize, &len, buf.data());
        if (len < 0) len = 0;
        out.put_str(std::string(buf.data(), (size_t)len).c_str());
        break;
    }
    case 115: {
        const GLubyte* s = ((const GLubyte*(*)(GLenum))F(115))(in.get<GLenum>());
        out.put<uint8_t>(s ? 1 : 0);
        if (s) out.put_str((const char*)s);
        break;
    }
    case 116: {
        GLenum nm = in.get<GLenum>(); GLuint idx = in.get<GLuint>();
        const GLubyte* s = ((const GLubyte*(*)(GLenum, GLuint))F(116))(nm, idx);
        out.put<uint8_t>(s ? 1 : 0);
        if (s) out.put_str((const char*)s);
        break;
    }
    case 117: {
        GLint x = in.get<GLint>(), y = in.get<GLint>(); GLsizei w = in.get<GLsizei>(), h = in.get<GLsizei>();
        GLenum format = in.get<GLenum>(), type = in.get<GLenum>();
        size_t n = pix_bytes(format, type, w, h);
        void* px = malloc(n ? n : 1);
        ((void(*)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*))F(117))(x, y, w, h, format, type, px);
        out.put_bytes(px, n);
        free(px);
        break;
    }
    default:
        srv::die("gl bad fn %u", id);
    }
}

static bool _load_wrap(void* h) { return srv_opengl_load(h); }
static void _handle_wrap(uint32_t fn, BufRd& in, Buf& out) { srv_opengl_handle(fn, in, out); }
const SvrLib srv_lib_opengl = { SHIM_LIB_OPENGL, _load_wrap, _handle_wrap };
