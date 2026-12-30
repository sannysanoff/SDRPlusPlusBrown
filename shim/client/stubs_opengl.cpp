// OpenGL client: all GL calls are recorded into a batch stream and replayed
// on the shim server in one RPC per flush; calls that return values are
// synchronous RPCs after flushing the pending batch.
#include "../shlibs_proto.h"
#include "../shlibs_ids.h"
#include "shlibs_client_internal.h"
#include <OpenGL/gl.h>
#include <dlfcn.h>
#include <string.h>
#include <string>
#include <vector>

namespace shlibs { void gl_flush(); }

namespace {

std::vector<uint8_t> g_batch;

template <typename T> void putb(T v) {
    const uint8_t* p = (const uint8_t*)&v;
    g_batch.insert(g_batch.end(), p, p + sizeof(T));
}
void putbytes(const void* p, size_t n) {
    if (!n) return;
    const uint8_t* q = (const uint8_t*)p;
    g_batch.insert(g_batch.end(), q, q + n);
}
void cmd(uint16_t id) { putb<uint16_t>(id); }

size_t pix_bytes(GLenum format, GLenum type, int w, int h) {
    size_t comp = 4;
    switch (format) {
    case 0x1908: comp = 4; break; // RGBA
    case 0x1907: comp = 3; break; // RGB
    case 0x1903: comp = 1; break; // RED
    case 0x1906: comp = 1; break; // ALPHA
    case 0x8227: comp = 2; break; // RG
    default: comp = 4; break;
    }
    size_t ts = 1;
    switch (type) {
    case 0x1401: ts = 1; break; // UNSIGNED_BYTE
    case 0x1406: ts = 4; break; // FLOAT
    case 0x1403: ts = 2; break; // UNSIGNED_SHORT
    case 0x1405: ts = 4; break; // UNSIGNED_INT
    default: ts = 1; break;
    }
    return (size_t)w * (size_t)h * comp * ts;
}

int pname_count(GLenum p) {
    switch (p) {
    case 0x0B40: return 2; // GL_POLYGON_MODE
    case 0x0BA2: return 4; // GL_VIEWPORT
    case 0x0C10: return 4; // GL_SCISSOR_BOX
    default: return 1;
    }
}

void sync_begin(uint32_t fn, Buf& a, Buf& r) {
    shlibs::gl_flush();
    shlibs::call(fn, a, r);
}

std::string g_str1, g_str2;

} // namespace

namespace shlibs {
void gl_flush() {
    if (g_batch.empty()) return;
    Buf a, r;
    a.put_bytes(g_batch.data(), g_batch.size());
    g_batch.clear();
    call(FN_GL_BATCH, a, r);
}
}

/* ---- batched entry points ---- */
void glActiveTexture(GLenum texture) { cmd(1); putb<GLenum>(texture); }
void glAttachShader(GLuint program, GLuint shader) { cmd(2); putb<GLuint>(program); putb<GLuint>(shader); }
void glBindBuffer(GLenum target, GLuint buffer) { cmd(3); putb<GLenum>(target); putb<GLuint>(buffer); }
void glBindSampler(GLuint unit, GLuint sampler) { cmd(4); putb<GLuint>(unit); putb<GLuint>(sampler); }
void glBindTexture(GLenum target, GLuint texture) { cmd(5); putb<GLenum>(target); putb<GLuint>(texture); }
void glBindVertexArray(GLuint array) { cmd(6); putb<GLuint>(array); }
void glBlendEquation(GLenum mode) { cmd(7); putb<GLenum>(mode); }
void glBlendEquationSeparate(GLenum modeRGB, GLenum modeAlpha) { cmd(8); putb<GLenum>(modeRGB); putb<GLenum>(modeAlpha); }
void glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { cmd(9); putb<GLenum>(a); putb<GLenum>(b); putb<GLenum>(c); putb<GLenum>(d); }
void glBufferData(GLenum target, GLsizeiptr size, const void* data, GLenum usage) {
    cmd(10); putb<GLenum>(target); putb<GLsizeiptr>(size); putb<uint8_t>(data ? 1 : 0);
    if (data) putbytes(data, (size_t)size);
    putb<GLenum>(usage);
}
void glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void* data) {
    cmd(11); putb<GLenum>(target); putb<GLintptr>(offset); putb<GLsizeiptr>(size);
    putbytes(data, (size_t)size);
}
void glClear(GLbitfield mask) { cmd(12); putb<GLbitfield>(mask); }
void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { cmd(13); putb<GLfloat>(r); putb<GLfloat>(g); putb<GLfloat>(b); putb<GLfloat>(a); }
void glCompileShader(GLuint shader) { cmd(14); putb<GLuint>(shader); }
void glDeleteBuffers(GLsizei n, const GLuint* buffers) { cmd(15); putb<GLsizei>(n); putbytes(buffers, (size_t)n * sizeof(GLuint)); }
void glDeleteProgram(GLuint program) { cmd(16); putb<GLuint>(program); }
void glDeleteShader(GLuint shader) { cmd(17); putb<GLuint>(shader); }
void glDeleteTextures(GLsizei n, const GLuint* textures) { cmd(18); putb<GLsizei>(n); putbytes(textures, (size_t)n * sizeof(GLuint)); }
void glDeleteVertexArrays(GLsizei n, const GLuint* arrays) { cmd(19); putb<GLsizei>(n); putbytes(arrays, (size_t)n * sizeof(GLuint)); }
void glDetachShader(GLuint program, GLuint shader) { cmd(20); putb<GLuint>(program); putb<GLuint>(shader); }
void glDisable(GLenum cap) { cmd(21); putb<GLenum>(cap); }
void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices) {
    cmd(22); putb<GLenum>(mode); putb<GLsizei>(count); putb<GLenum>(type);
    putb<uint64_t>((uint64_t)(uintptr_t)indices);
}
void glDrawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLint basevertex) {
    cmd(23); putb<GLenum>(mode); putb<GLsizei>(count); putb<GLenum>(type);
    putb<uint64_t>((uint64_t)(uintptr_t)indices);
    putb<GLint>(basevertex);
}
void glEnable(GLenum cap) { cmd(24); putb<GLenum>(cap); }
void glEnableVertexAttribArray(GLuint index) { cmd(25); putb<GLuint>(index); }
void glLinkProgram(GLuint program) { cmd(26); putb<GLuint>(program); }
void glPixelStorei(GLenum pname, GLint param) { cmd(27); putb<GLenum>(pname); putb<GLint>(param); }
void glPolygonMode(GLenum face, GLenum mode) { cmd(28); putb<GLenum>(face); putb<GLenum>(mode); }
void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { cmd(29); putb<GLint>(x); putb<GLint>(y); putb<GLsizei>(w); putb<GLsizei>(h); }
void glShaderSource(GLuint shader, GLsizei count, const GLchar* const* strings, const GLint* lengths) {
    cmd(30); putb<GLuint>(shader); putb<GLsizei>(count);
    for (GLsizei i = 0; i < count; i++) {
        size_t n = (lengths && lengths[i] >= 0) ? (size_t)lengths[i] : strlen(strings[i]);
        putb<uint32_t>((uint32_t)n);
        putbytes(strings[i], n);
    }
}
void glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels) {
    cmd(31); putb<GLenum>(target); putb<GLint>(level); putb<GLint>(internalformat);
    putb<GLsizei>(width); putb<GLsizei>(height); putb<GLint>(border); putb<GLenum>(format); putb<GLenum>(type);
    putb<uint8_t>(pixels ? 1 : 0);
    if (pixels) putbytes(pixels, pix_bytes(format, type, width, height));
}
void glTexParameteri(GLenum target, GLenum pname, GLint param) { cmd(32); putb<GLenum>(target); putb<GLenum>(pname); putb<GLint>(param); }
void glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels) {
    cmd(33); putb<GLenum>(target); putb<GLint>(level); putb<GLint>(xoffset); putb<GLint>(yoffset);
    putb<GLsizei>(width); putb<GLsizei>(height); putb<GLenum>(format); putb<GLenum>(type);
    putbytes(pixels, pix_bytes(format, type, width, height));
}
void glUniform1i(GLint location, GLint v0) { cmd(34); putb<GLint>(location); putb<GLint>(v0); }
void glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    cmd(35); putb<GLint>(location); putb<GLsizei>(count); putb<GLboolean>(transpose);
    putbytes(value, (size_t)count * 16 * sizeof(GLfloat));
}
void glUseProgram(GLuint program) { cmd(36); putb<GLuint>(program); }
void glViewport(GLint x, GLint y, GLsizei width, GLsizei height) { cmd(37); putb<GLint>(x); putb<GLint>(y); putb<GLsizei>(width); putb<GLsizei>(height); }

/* ---- synchronous entry points ---- */
GLuint glCreateShader(GLenum type) {
    Buf a, r; a.put<GLenum>(type);
    sync_begin(FN_GL_CREATE_SHADER, a, r);
    return BufRd(r.data(), r.size()).get<uint32_t>();
}
GLuint glCreateProgram(void) {
    Buf a, r;
    sync_begin(FN_GL_CREATE_PROGRAM, a, r);
    return BufRd(r.data(), r.size()).get<uint32_t>();
}
void glGenBuffers(GLsizei n, GLuint* buffers) {
    Buf a, r; a.put<GLsizei>(n);
    sync_begin(FN_GL_GEN_BUFFERS, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(buffers, (size_t)n * sizeof(GLuint));
}
void glGenTextures(GLsizei n, GLuint* textures) {
    Buf a, r; a.put<GLsizei>(n);
    sync_begin(FN_GL_GEN_TEXTURES, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(textures, (size_t)n * sizeof(GLuint));
}
void glGenVertexArrays(GLsizei n, GLuint* arrays) {
    Buf a, r; a.put<GLsizei>(n);
    sync_begin(FN_GL_GEN_VERTEX_ARRAYS, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(arrays, (size_t)n * sizeof(GLuint));
}
GLint glGetAttribLocation(GLuint program, const GLchar* name) {
    Buf a, r; a.put<GLuint>(program); a.put_str(name ? name : "");
    sync_begin(FN_GL_GET_ATTRIB_LOCATION, a, r);
    return BufRd(r.data(), r.size()).get<int32_t>();
}
GLint glGetUniformLocation(GLuint program, const GLchar* name) {
    Buf a, r; a.put<GLuint>(program); a.put_str(name ? name : "");
    sync_begin(FN_GL_GET_UNIFORM_LOCATION, a, r);
    return BufRd(r.data(), r.size()).get<int32_t>();
}
GLenum glGetError(void) {
    Buf a, r;
    sync_begin(FN_GL_GET_ERROR, a, r);
    return BufRd(r.data(), r.size()).get<uint32_t>();
}
GLboolean glIsEnabled(GLenum cap) {
    Buf a, r; a.put<GLenum>(cap);
    sync_begin(FN_GL_IS_ENABLED, a, r);
    return (GLboolean)BufRd(r.data(), r.size()).get<uint8_t>();
}
void glGetIntegerv(GLenum pname, GLint* data) {
    Buf a, r; a.put<GLenum>(pname);
    sync_begin(FN_GL_GET_INTEGERV, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(data, (size_t)pname_count(pname) * sizeof(GLint));
}
void glGetShaderiv(GLuint shader, GLenum pname, GLint* params) {
    Buf a, r; a.put<GLuint>(shader); a.put<GLenum>(pname);
    sync_begin(FN_GL_GET_SHADERIV, a, r);
    *params = BufRd(r.data(), r.size()).get<int32_t>();
}
void glGetProgramiv(GLuint program, GLenum pname, GLint* params) {
    Buf a, r; a.put<GLuint>(program); a.put<GLenum>(pname);
    sync_begin(FN_GL_GET_PROGRAMIV, a, r);
    *params = BufRd(r.data(), r.size()).get<int32_t>();
}
void glGetShaderInfoLog(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog) {
    Buf a, r; a.put<GLuint>(shader); a.put<GLsizei>(bufSize);
    sync_begin(FN_GL_GET_SHADER_INFO_LOG, a, r);
    BufRd rd(r.data(), r.size());
    std::string s = rd.get_str();
    if (length) *length = (GLsizei)s.size();
    size_t n = s.size() < (size_t)bufSize ? s.size() : (size_t)bufSize;
    if (n) memcpy(infoLog, s.data(), n);
}
void glGetProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog) {
    Buf a, r; a.put<GLuint>(program); a.put<GLsizei>(bufSize);
    sync_begin(FN_GL_GET_PROGRAM_INFO_LOG, a, r);
    BufRd rd(r.data(), r.size());
    std::string s = rd.get_str();
    if (length) *length = (GLsizei)s.size();
    size_t n = s.size() < (size_t)bufSize ? s.size() : (size_t)bufSize;
    if (n) memcpy(infoLog, s.data(), n);
}
const GLubyte* glGetString(GLenum name) {
    Buf a, r; a.put<GLenum>(name);
    sync_begin(FN_GL_GET_STRING, a, r);
    BufRd rd(r.data(), r.size());
    if (!rd.get<uint8_t>()) { g_str1.clear(); return nullptr; }
    g_str1 = rd.get_str();
    return (const GLubyte*)g_str1.c_str();
}
const GLubyte* glGetStringi(GLenum name, GLuint index) {
    Buf a, r; a.put<GLenum>(name); a.put<GLuint>(index);
    sync_begin(FN_GL_GET_STRINGI, a, r);
    BufRd rd(r.data(), r.size());
    if (!rd.get<uint8_t>()) { g_str2.clear(); return nullptr; }
    g_str2 = rd.get_str();
    return (const GLubyte*)g_str2.c_str();
}
void glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels) {
    Buf a, r;
    a.put<GLint>(x); a.put<GLint>(y); a.put<GLsizei>(width); a.put<GLsizei>(height); a.put<GLenum>(format); a.put<GLenum>(type);
    sync_begin(FN_GL_READ_PIXELS, a, r);
    BufRd rd(r.data(), r.size());
    rd.get_bytes(pixels, pix_bytes(format, type, width, height));
}

void glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer) {
    cmd(38); putb<GLuint>(index); putb<GLint>(size); putb<GLenum>(type); putb<GLboolean>(normalized);
    putb<GLsizei>(stride); putb<uint64_t>((uint64_t)(uintptr_t)pointer);
}

/* ---- dlopen/dlsym interception for the vendored ImGui loader ---- */
extern "C" void* dlopen(const char* path, int flags) {
    (void)path; (void)flags;
    return (void*)0x474c0000;
}
extern "C" int dlclose(void* handle) { (void)handle; return 0; }
extern "C" void* dlsym(void* handle, const char* name) {
    (void)handle;
    struct Ent { const char* n; void* p; };
    static const Ent ents[] = {
        {"glActiveTexture", (void*)glActiveTexture}, {"glAttachShader", (void*)glAttachShader},
        {"glBindBuffer", (void*)glBindBuffer}, {"glBindSampler", (void*)glBindSampler},
        {"glBindTexture", (void*)glBindTexture}, {"glBindVertexArray", (void*)glBindVertexArray},
        {"glBlendEquation", (void*)glBlendEquation}, {"glBlendEquationSeparate", (void*)glBlendEquationSeparate},
        {"glBlendFuncSeparate", (void*)glBlendFuncSeparate}, {"glBufferData", (void*)glBufferData},
        {"glBufferSubData", (void*)glBufferSubData}, {"glClear", (void*)glClear},
        {"glClearColor", (void*)glClearColor}, {"glCompileShader", (void*)glCompileShader},
        {"glCreateProgram", (void*)glCreateProgram}, {"glCreateShader", (void*)glCreateShader},
        {"glDeleteBuffers", (void*)glDeleteBuffers}, {"glDeleteProgram", (void*)glDeleteProgram},
        {"glDeleteShader", (void*)glDeleteShader}, {"glDeleteTextures", (void*)glDeleteTextures},
        {"glDeleteVertexArrays", (void*)glDeleteVertexArrays}, {"glDetachShader", (void*)glDetachShader},
        {"glDisable", (void*)glDisable}, {"glDrawElements", (void*)glDrawElements},
        {"glDrawElementsBaseVertex", (void*)glDrawElementsBaseVertex}, {"glEnable", (void*)glEnable},
        {"glEnableVertexAttribArray", (void*)glEnableVertexAttribArray}, {"glGenBuffers", (void*)glGenBuffers},
        {"glGenTextures", (void*)glGenTextures}, {"glGenVertexArrays", (void*)glGenVertexArrays},
        {"glGetAttribLocation", (void*)glGetAttribLocation}, {"glGetError", (void*)glGetError},
        {"glGetIntegerv", (void*)glGetIntegerv}, {"glGetProgramInfoLog", (void*)glGetProgramInfoLog},
        {"glGetProgramiv", (void*)glGetProgramiv}, {"glGetShaderInfoLog", (void*)glGetShaderInfoLog},
        {"glGetShaderiv", (void*)glGetShaderiv}, {"glGetString", (void*)glGetString},
        {"glGetStringi", (void*)glGetStringi}, {"glGetUniformLocation", (void*)glGetUniformLocation},
        {"glIsEnabled", (void*)glIsEnabled}, {"glLinkProgram", (void*)glLinkProgram},
        {"glPixelStorei", (void*)glPixelStorei}, {"glPolygonMode", (void*)glPolygonMode},
        {"glReadPixels", (void*)glReadPixels}, {"glScissor", (void*)glScissor},
        {"glShaderSource", (void*)glShaderSource}, {"glTexImage2D", (void*)glTexImage2D},
        {"glTexParameteri", (void*)glTexParameteri}, {"glUniform1i", (void*)glUniform1i},
        {"glUniformMatrix4fv", (void*)glUniformMatrix4fv}, {"glUseProgram", (void*)glUseProgram},
        {"glVertexAttribPointer", (void*)glVertexAttribPointer}, {"glViewport", (void*)glViewport},
    };
    for (const Ent& e : ents) {
        if (strcmp(e.n, name) == 0) return e.p;
    }
    return nullptr;
}
