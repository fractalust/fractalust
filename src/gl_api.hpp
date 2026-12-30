// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>

#ifdef FRACTALUST_GLES
#include <GLES3/gl3.h>
#define FRACTALUST_GL_PROCS_DIRECT 1
#else
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#endif
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>
#if defined(_WIN32)
#undef near
#undef far
#undef NEAR
#undef FAR
#undef TRANSPARENT
#endif
#endif

// On GLES (R36S), functions are also loaded through SDL_GL_GetProcAddress so
// nothing links directly against libGLESv2.so instead of the device driver.
#if defined(FRACTALUST_GLES) && !defined(EMSCRIPTEN)
#define FRACTALUST_GL_DYNAMIC_GLES 1
#endif

#if defined(FRACTALUST_GLES) && defined(EMSCRIPTEN)

namespace gl_api {

inline void load() {}
void check_version();
std::string glsl_source(char const* source);

} // namespace gl_api

#else

#ifdef FRACTALUST_GL_DYNAMIC_GLES
#define FRACTALUST_GL_TYPE(proc, name) decltype(&::gl##name)
#else
#define FRACTALUST_GL_TYPE(proc, name) proc
#endif

#define FRACTALUST_GL_EXT_FUNCTIONS(X)                                                   \
  X(FRACTALUST_GL_TYPE(PFNGLACTIVETEXTUREPROC, ActiveTexture), ActiveTexture)            \
  X(FRACTALUST_GL_TYPE(PFNGLATTACHSHADERPROC, AttachShader), AttachShader)               \
  X(FRACTALUST_GL_TYPE(PFNGLBINDBUFFERPROC, BindBuffer), BindBuffer)                     \
  X(FRACTALUST_GL_TYPE(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer), BindFramebuffer)      \
  X(FRACTALUST_GL_TYPE(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer), BindRenderbuffer)   \
  X(FRACTALUST_GL_TYPE(PFNGLBINDVERTEXARRAYPROC, BindVertexArray), BindVertexArray)      \
  X(FRACTALUST_GL_TYPE(PFNGLBLENDFUNCSEPARATEPROC, BlendFuncSeparate), BlendFuncSeparate) \
  X(FRACTALUST_GL_TYPE(PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer), BlitFramebuffer)      \
  X(FRACTALUST_GL_TYPE(PFNGLBUFFERDATAPROC, BufferData), BufferData)                     \
  X(FRACTALUST_GL_TYPE(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus), CheckFramebufferStatus) \
  X(FRACTALUST_GL_TYPE(PFNGLCOMPILESHADERPROC, CompileShader), CompileShader)            \
  X(FRACTALUST_GL_TYPE(PFNGLCREATEPROGRAMPROC, CreateProgram), CreateProgram)            \
  X(FRACTALUST_GL_TYPE(PFNGLCREATESHADERPROC, CreateShader), CreateShader)               \
  X(FRACTALUST_GL_TYPE(PFNGLDELETEBUFFERSPROC, DeleteBuffers), DeleteBuffers)            \
  X(FRACTALUST_GL_TYPE(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers), DeleteFramebuffers)\
  X(FRACTALUST_GL_TYPE(PFNGLDELETEPROGRAMPROC, DeleteProgram), DeleteProgram)            \
  X(FRACTALUST_GL_TYPE(PFNGLDELETERENDERBUFFERSPROC, DeleteRenderbuffers), DeleteRenderbuffers) \
  X(FRACTALUST_GL_TYPE(PFNGLDELETESHADERPROC, DeleteShader), DeleteShader)               \
  X(FRACTALUST_GL_TYPE(PFNGLDELETEVERTEXARRAYSPROC, DeleteVertexArrays), DeleteVertexArrays)\
  X(FRACTALUST_GL_TYPE(PFNGLDRAWELEMENTSINSTANCEDPROC, DrawElementsInstanced), DrawElementsInstanced) \
  X(FRACTALUST_GL_TYPE(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray), EnableVertexAttribArray) \
  X(FRACTALUST_GL_TYPE(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer), FramebufferRenderbuffer) \
  X(FRACTALUST_GL_TYPE(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D), FramebufferTexture2D) \
  X(FRACTALUST_GL_TYPE(PFNGLFRAMEBUFFERTEXTURELAYERPROC, FramebufferTextureLayer), FramebufferTextureLayer) \
  X(FRACTALUST_GL_TYPE(PFNGLGENBUFFERSPROC, GenBuffers), GenBuffers)                     \
  X(FRACTALUST_GL_TYPE(PFNGLGENERATEMIPMAPPROC, GenerateMipmap), GenerateMipmap)         \
  X(FRACTALUST_GL_TYPE(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers), GenFramebuffers)      \
  X(FRACTALUST_GL_TYPE(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers), GenRenderbuffers)   \
  X(FRACTALUST_GL_TYPE(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays), GenVertexArrays)      \
  X(FRACTALUST_GL_TYPE(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog), GetProgramInfoLog) \
  X(FRACTALUST_GL_TYPE(PFNGLGETPROGRAMIVPROC, GetProgramiv), GetProgramiv)               \
  X(FRACTALUST_GL_TYPE(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog), GetShaderInfoLog)   \
  X(FRACTALUST_GL_TYPE(PFNGLGETSHADERIVPROC, GetShaderiv), GetShaderiv)                  \
  X(FRACTALUST_GL_TYPE(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation), GetUniformLocation)\
  X(FRACTALUST_GL_TYPE(PFNGLLINKPROGRAMPROC, LinkProgram), LinkProgram)                  \
  X(FRACTALUST_GL_TYPE(PFNGLRENDERBUFFERSTORAGEPROC, RenderbufferStorage), RenderbufferStorage) \
  X(FRACTALUST_GL_TYPE(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, RenderbufferStorageMultisample), RenderbufferStorageMultisample) \
  X(FRACTALUST_GL_TYPE(PFNGLSHADERSOURCEPROC, ShaderSource), ShaderSource)               \
  X(FRACTALUST_GL_TYPE(PFNGLTEXIMAGE3DPROC, TexImage3D), TexImage3D)                     \
  X(FRACTALUST_GL_TYPE(PFNGLTEXSUBIMAGE3DPROC, TexSubImage3D), TexSubImage3D)            \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM1FPROC, Uniform1f), Uniform1f)                        \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM1FVPROC, Uniform1fv), Uniform1fv)                     \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM1IPROC, Uniform1i), Uniform1i)                        \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM2FPROC, Uniform2f), Uniform2f)                        \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM2IPROC, Uniform2i), Uniform2i)                        \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM3FPROC, Uniform3f), Uniform3f)                        \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM3FVPROC, Uniform3fv), Uniform3fv)                     \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM3IPROC, Uniform3i), Uniform3i)                        \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM3UIPROC, Uniform3ui), Uniform3ui)                     \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM4FPROC, Uniform4f), Uniform4f)                        \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORM4FVPROC, Uniform4fv), Uniform4fv)                     \
  X(FRACTALUST_GL_TYPE(PFNGLUNIFORMMATRIX4FVPROC, UniformMatrix4fv), UniformMatrix4fv)   \
  X(FRACTALUST_GL_TYPE(PFNGLUSEPROGRAMPROC, UseProgram), UseProgram)                     \
  X(FRACTALUST_GL_TYPE(PFNGLVERTEXATTRIBDIVISORPROC, VertexAttribDivisor), VertexAttribDivisor) \
  X(FRACTALUST_GL_TYPE(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer), VertexAttribPointer)

#define FRACTALUST_GL_CORE_FUNCTIONS(X) \
  X(BindTexture)                     \
  X(BlendFunc)                       \
  X(Clear)                           \
  X(ClearColor)                      \
  X(DeleteTextures)                  \
  X(DepthMask)                       \
  X(Disable)                         \
  X(DrawArrays)                      \
  X(Enable)                          \
  X(GenTextures)                     \
  X(GetIntegerv)                     \
  X(IsEnabled)                       \
  X(PixelStorei)                     \
  X(ReadPixels)                      \
  X(Scissor)                         \
  X(TexImage2D)                      \
  X(TexParameteri)                   \
  X(Viewport)                        \
  X(GetError)

namespace gl_api {

#define X(type, name) extern type name;
FRACTALUST_GL_EXT_FUNCTIONS(X)
#undef X
#define X(name) extern decltype(&::gl##name) name;
FRACTALUST_GL_CORE_FUNCTIONS(X)
#undef X

void load();
void check_version();
std::string glsl_source(char const* source);

} // namespace gl_api

#ifndef FRACTALUST_GL_API_IMPL
#define glActiveTexture gl_api::ActiveTexture
#define glAttachShader gl_api::AttachShader
#define glBindBuffer gl_api::BindBuffer
#define glBindFramebuffer gl_api::BindFramebuffer
#define glBindRenderbuffer gl_api::BindRenderbuffer
#define glBindTexture gl_api::BindTexture
#define glBindVertexArray gl_api::BindVertexArray
#define glBlendFunc gl_api::BlendFunc
#define glBlendFuncSeparate gl_api::BlendFuncSeparate
#define glBlitFramebuffer gl_api::BlitFramebuffer
#define glBufferData gl_api::BufferData
#define glCheckFramebufferStatus gl_api::CheckFramebufferStatus
#define glClear gl_api::Clear
#define glClearColor gl_api::ClearColor
#define glCompileShader gl_api::CompileShader
#define glCreateProgram gl_api::CreateProgram
#define glCreateShader gl_api::CreateShader
#define glDeleteBuffers gl_api::DeleteBuffers
#define glDeleteFramebuffers gl_api::DeleteFramebuffers
#define glDeleteProgram gl_api::DeleteProgram
#define glDeleteRenderbuffers gl_api::DeleteRenderbuffers
#define glDeleteShader gl_api::DeleteShader
#define glDeleteTextures gl_api::DeleteTextures
#define glDeleteVertexArrays gl_api::DeleteVertexArrays
#define glDepthMask gl_api::DepthMask
#define glDisable gl_api::Disable
#define glDrawArrays gl_api::DrawArrays
#define glDrawElementsInstanced gl_api::DrawElementsInstanced
#define glEnable gl_api::Enable
#define glEnableVertexAttribArray gl_api::EnableVertexAttribArray
#define glFramebufferRenderbuffer gl_api::FramebufferRenderbuffer
#define glFramebufferTexture2D gl_api::FramebufferTexture2D
#define glFramebufferTextureLayer gl_api::FramebufferTextureLayer
#define glGenBuffers gl_api::GenBuffers
#define glGenerateMipmap gl_api::GenerateMipmap
#define glGenFramebuffers gl_api::GenFramebuffers
#define glGenRenderbuffers gl_api::GenRenderbuffers
#define glGenTextures gl_api::GenTextures
#define glGenVertexArrays gl_api::GenVertexArrays
#define glGetIntegerv gl_api::GetIntegerv
#define glGetProgramInfoLog gl_api::GetProgramInfoLog
#define glGetProgramiv gl_api::GetProgramiv
#define glGetShaderInfoLog gl_api::GetShaderInfoLog
#define glGetShaderiv gl_api::GetShaderiv
#define glGetUniformLocation gl_api::GetUniformLocation
#define glIsEnabled gl_api::IsEnabled
#define glLinkProgram gl_api::LinkProgram
#define glPixelStorei gl_api::PixelStorei
#define glReadPixels gl_api::ReadPixels
#define glRenderbufferStorage gl_api::RenderbufferStorage
#define glRenderbufferStorageMultisample gl_api::RenderbufferStorageMultisample
#define glScissor gl_api::Scissor
#define glShaderSource gl_api::ShaderSource
#define glTexImage2D gl_api::TexImage2D
#define glTexImage3D gl_api::TexImage3D
#define glTexParameteri gl_api::TexParameteri
#define glTexSubImage3D gl_api::TexSubImage3D
#define glUniform1f gl_api::Uniform1f
#define glUniform1fv gl_api::Uniform1fv
#define glUniform1i gl_api::Uniform1i
#define glUniform2f gl_api::Uniform2f
#define glUniform2i gl_api::Uniform2i
#define glUniform3f gl_api::Uniform3f
#define glUniform3fv gl_api::Uniform3fv
#define glUniform3i gl_api::Uniform3i
#define glUniform3ui gl_api::Uniform3ui
#define glUniform4f gl_api::Uniform4f
#define glUniform4fv gl_api::Uniform4fv
#define glUniformMatrix4fv gl_api::UniformMatrix4fv
#define glUseProgram gl_api::UseProgram
#define glVertexAttribDivisor gl_api::VertexAttribDivisor
#define glVertexAttribPointer gl_api::VertexAttribPointer
#define glViewport gl_api::Viewport
#define glGetError gl_api::GetError
#endif

#endif // defined(FRACTALUST_GLES) && defined(EMSCRIPTEN)
