#pragma once
#include <cstddef>
#include <cstdint>

#if defined(_WIN32)
#define AKGL_APIENTRY __stdcall
#else
#define AKGL_APIENTRY
#endif

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef float GLfloat;
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;
typedef unsigned char GLubyte;

enum : GLenum {
    GL_TEXTURE_2D = 0x0DE1, GL_TEXTURE0 = 0x84C0, GL_RGBA = 0x1908, GL_RGBA8 = 0x8058, GL_BGRA = 0x80E1,
    GL_RED = 0x1903, GL_R8 = 0x8229, GL_UNSIGNED_BYTE = 0x1401, GL_UNSIGNED_INT_8_8_8_8_REV = 0x8367, GL_FLOAT = 0x1406,
    GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_WRAP_S = 0x2802,
    GL_TEXTURE_WRAP_T = 0x2803, GL_NEAREST = 0x2600, GL_LINEAR = 0x2601, GL_CLAMP_TO_EDGE = 0x812F,
    GL_FRAMEBUFFER = 0x8D40, GL_COLOR_ATTACHMENT0 = 0x8CE0, GL_FRAMEBUFFER_COMPLETE = 0x8CD5,
    GL_VERTEX_SHADER = 0x8B31, GL_FRAGMENT_SHADER = 0x8B30, GL_COMPILE_STATUS = 0x8B81, GL_LINK_STATUS = 0x8B82,
    GL_COMPLETION_STATUS_KHR = 0x91B1,
    GL_INFO_LOG_LENGTH = 0x8B84, GL_ARRAY_BUFFER = 0x8892, GL_STATIC_DRAW = 0x88E4, GL_DYNAMIC_DRAW = 0x88E8,
    GL_STREAM_DRAW = 0x88E0, GL_TRIANGLES = 0x0004, GL_TRIANGLE_STRIP = 0x0005, GL_COLOR_BUFFER_BIT = 0x4000,
    GL_BLEND = 0x0BE2, GL_SRC_ALPHA = 0x0302, GL_ONE_MINUS_SRC_ALPHA = 0x0303, GL_SCISSOR_TEST = 0x0C11,
    GL_UNPACK_ALIGNMENT = 0x0CF5, GL_PACK_ALIGNMENT = 0x0D05, GL_UNPACK_ROW_LENGTH = 0x0CF2,
    GL_VERSION = 0x1F02, GL_RENDERER = 0x1F01, GL_FRAMEBUFFER_SRGB = 0x8DB9, GL_DEPTH_TEST = 0x0B71,
    GL_CULL_FACE = 0x0B44, GL_NO_ERROR = 0, GL_RG = 0x8227, GL_RG8 = 0x822B, GL_DEPTH_COMPONENT = 0x1902,
    GL_DEPTH_COMPONENT24 = 0x81A6, GL_DEPTH_ATTACHMENT = 0x8D00, GL_UNSIGNED_INT = 0x1405, GL_LESS = 0x0201,
    GL_LEQUAL = 0x0203, GL_DEPTH_BUFFER_BIT = 0x0100, GL_NONE = 0,
    GL_UNPACK_SKIP_PIXELS = 0x0CF4, GL_UNPACK_SKIP_ROWS = 0x0CF3, GL_TEXTURE_COMPARE_MODE = 0x884C,
    GL_TEXTURE_COMPARE_FUNC = 0x884D, GL_COMPARE_REF_TO_TEXTURE = 0x884E,
    GL_UNIFORM_BUFFER = 0x8A11, GL_UNIFORM_BLOCK_DATA_SIZE = 0x8A40, GL_READ_FRAMEBUFFER = 0x8CA8, GL_DRAW_FRAMEBUFFER = 0x8CA9,
    GL_DEPTH_COMPONENT32F = 0x8CAC, GL_ONE = 1,
    GL_TIME_ELAPSED = 0x88BF, GL_QUERY_RESULT = 0x8866, GL_QUERY_RESULT_AVAILABLE = 0x8867, GL_EXTENSIONS = 0x1F03,
    GL_NUM_EXTENSIONS = 0x821D, GL_GPU_DISJOINT_EXT = 0x8FBB,
};
constexpr GLuint GL_INVALID_INDEX = 0xFFFFFFFFu;

#define AKGL_FUNCS(X)                                                                                         \
    X(void, glGenTextures, (GLsizei n, GLuint * t))                                                           \
    X(void, glDeleteTextures, (GLsizei n, const GLuint* t))                                                   \
    X(void, glBindTexture, (GLenum target, GLuint t))                                                         \
    X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*))        \
    X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*))     \
    X(void, glTexParameteri, (GLenum, GLenum, GLint))                                                         \
    X(void, glActiveTexture, (GLenum))                                                                        \
    X(void, glPixelStorei, (GLenum, GLint))                                                                   \
    X(void, glGenFramebuffers, (GLsizei, GLuint*))                                                            \
    X(void, glDeleteFramebuffers, (GLsizei, const GLuint*))                                                   \
    X(void, glBindFramebuffer, (GLenum, GLuint))                                                              \
    X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint))                                  \
    X(GLenum, glCheckFramebufferStatus, (GLenum))                                                             \
    X(GLuint, glCreateShader, (GLenum))                                                                       \
    X(void, glShaderSource, (GLuint, GLsizei, const GLchar* const*, const GLint*))                            \
    X(void, glCompileShader, (GLuint))                                                                        \
    X(void, glGetShaderiv, (GLuint, GLenum, GLint*))                                                          \
    X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*))                                         \
    X(void, glDeleteShader, (GLuint))                                                                         \
    X(GLuint, glCreateProgram, ())                                                                            \
    X(void, glAttachShader, (GLuint, GLuint))                                                                 \
    X(void, glBindAttribLocation, (GLuint, GLuint, const GLchar*))                                            \
    X(void, glLinkProgram, (GLuint))                                                                          \
    X(void, glGetProgramiv, (GLuint, GLenum, GLint*))                                                         \
    X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*))                                        \
    X(void, glUseProgram, (GLuint))                                                                           \
    X(void, glDeleteProgram, (GLuint))                                                                        \
    X(GLint, glGetUniformLocation, (GLuint, const GLchar*))                                                   \
    X(GLint, glGetAttribLocation, (GLuint, const GLchar*))                                                    \
    X(void, glUniform1i, (GLint, GLint))                                                                      \
    X(void, glUniform1f, (GLint, GLfloat))                                                                    \
    X(void, glUniform2f, (GLint, GLfloat, GLfloat))                                                           \
    X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat))                                                  \
    X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat))                                         \
    X(void, glUniform1fv, (GLint, GLsizei, const GLfloat*))                                                   \
    X(void, glUniform2fv, (GLint, GLsizei, const GLfloat*))                                                   \
    X(void, glUniform3fv, (GLint, GLsizei, const GLfloat*))                                                   \
    X(void, glUniform4fv, (GLint, GLsizei, const GLfloat*))                                                   \
    X(void, glUniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat*))                                  \
    X(void, glGenVertexArrays, (GLsizei, GLuint*))                                                            \
    X(void, glDeleteVertexArrays, (GLsizei, const GLuint*))                                                   \
    X(void, glBindVertexArray, (GLuint))                                                                      \
    X(void, glGenBuffers, (GLsizei, GLuint*))                                                                 \
    X(void, glDeleteBuffers, (GLsizei, const GLuint*))                                                        \
    X(void, glBindBuffer, (GLenum, GLuint))                                                                   \
    X(void, glBufferData, (GLenum, GLsizeiptr, const void*, GLenum))                                          \
    X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void*))                  \
    X(void, glEnableVertexAttribArray, (GLuint))                                                              \
    X(void, glDisableVertexAttribArray, (GLuint))                                                             \
    X(void, glVertexAttrib4f, (GLuint, GLfloat, GLfloat, GLfloat, GLfloat))                                   \
    X(void, glVertexAttrib1f, (GLuint, GLfloat))                                                              \
    X(void, glVertexAttrib3f, (GLuint, GLfloat, GLfloat, GLfloat))                                            \
    X(void, glDrawArrays, (GLenum, GLint, GLsizei))                                                           \
    X(void, glViewport, (GLint, GLint, GLsizei, GLsizei))                                                     \
    X(void, glScissor, (GLint, GLint, GLsizei, GLsizei))                                                      \
    X(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat))                                               \
    X(void, glClear, (GLbitfield))                                                                            \
    X(void, glEnable, (GLenum))                                                                               \
    X(void, glDisable, (GLenum))                                                                              \
    X(void, glBlendFunc, (GLenum, GLenum))                                                                    \
    X(void, glReadPixels, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*))                            \
    X(void, glFinish, ())                                                                                     \
    X(void, glDepthFunc, (GLenum))                                                                            \
    X(void, glDepthMask, (GLboolean))                                                                         \
    X(void, glClearDepth, (double))                                                                           \
    X(void, glDrawBuffer, (GLenum))                                                                           \
    X(void, glReadBuffer, (GLenum))                                                                           \
    X(GLenum, glGetError, ())                                                                                 \
    X(GLuint, glGetUniformBlockIndex, (GLuint, const GLchar*))                                                \
    X(void, glGetActiveUniformBlockiv, (GLuint, GLuint, GLenum, GLint*))                                       \
    X(void, glUniformBlockBinding, (GLuint, GLuint, GLuint))                                                  \
    X(void, glBindBufferBase, (GLenum, GLuint, GLuint))                                                       \
    X(void, glBufferSubData, (GLenum, GLintptr, GLsizeiptr, const void*))                                     \
    X(void, glVertexAttribDivisor, (GLuint, GLuint))                                                          \
    X(void, glBlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum))  \
    X(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum))                                            \
    X(const GLubyte*, glGetString, (GLenum))

#define AKGL_OPT_FUNCS(X)                                 \
    X(void, glGenQueries, (GLsizei, GLuint*))             \
    X(void, glDeleteQueries, (GLsizei, const GLuint*))    \
    X(void, glBeginQuery, (GLenum, GLuint))               \
    X(void, glEndQuery, (GLenum))                         \
    X(void, glGetQueryObjectuiv, (GLuint, GLenum, GLuint*)) \
    X(const GLubyte*, glGetStringi, (GLenum, GLuint))     \
    X(void, glGetIntegerv, (GLenum, GLint*))

namespace gl {
#define AKGL_DECL(ret, name, args) extern ret(AKGL_APIENTRY* name) args;
AKGL_FUNCS(AKGL_DECL)
AKGL_OPT_FUNCS(AKGL_DECL)
#undef AKGL_DECL
using GetProc = void* (*)(const char* name);
bool load(GetProc get, const char** missing);
}

using namespace gl;
