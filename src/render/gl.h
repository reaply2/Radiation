#pragma once
// OpenGL 4.5 core functions, loaded at start. Only the main thread calls them.
#include "core/result.h"

#include <GL/glcorearb.h>

#include <string>

namespace spline {

#define SPLINE_GL_FUNCTIONS(X)                                                                                                             \
    X(NamedBufferData, NAMEDBUFFERDATA) X(ActiveTexture, ACTIVETEXTURE) X(AttachShader, ATTACHSHADER) X(BindBuffer, BINDBUFFER) X(BindBufferBase, BINDBUFFERBASE)              \
    X(BindBufferRange, BINDBUFFERRANGE) X(BindFramebuffer, BINDFRAMEBUFFER) X(BindTextureUnit, BINDTEXTUREUNIT)                            \
    X(BindVertexArray, BINDVERTEXARRAY) X(BlendFunc, BLENDFUNC) X(BlitNamedFramebuffer, BLITNAMEDFRAMEBUFFER)                              \
    X(CheckNamedFramebufferStatus, CHECKNAMEDFRAMEBUFFERSTATUS) X(ClearNamedFramebufferfv, CLEARNAMEDFRAMEBUFFERFV)                        \
    X(ClientWaitSync, CLIENTWAITSYNC) X(ClipControl, CLIPCONTROL) X(CompileShader, COMPILESHADER)                                          \
    X(CopyNamedBufferSubData, COPYNAMEDBUFFERSUBDATA) X(CreateBuffers, CREATEBUFFERS) X(CreateFramebuffers, CREATEFRAMEBUFFERS)            \
    X(CreateProgram, CREATEPROGRAM) X(CreateRenderbuffers, CREATERENDERBUFFERS) X(CreateShader, CREATESHADER)                              \
    X(CreateTextures, CREATETEXTURES) X(CreateVertexArrays, CREATEVERTEXARRAYS) X(CullFace, CULLFACE)                                      \
    X(DebugMessageCallback, DEBUGMESSAGECALLBACK) X(DebugMessageControl, DEBUGMESSAGECONTROL) X(DeleteBuffers, DELETEBUFFERS)              \
    X(DeleteFramebuffers, DELETEFRAMEBUFFERS) X(DeleteProgram, DELETEPROGRAM) X(DeleteRenderbuffers, DELETERENDERBUFFERS)                  \
    X(DeleteShader, DELETESHADER) X(DeleteSync, DELETESYNC) X(DeleteTextures, DELETETEXTURES) X(DeleteVertexArrays, DELETEVERTEXARRAYS)    \
    X(DepthFunc, DEPTHFUNC) X(DepthMask, DEPTHMASK) X(Disable, DISABLE) X(DrawArrays, DRAWARRAYS) X(DrawElements, DRAWELEMENTS) X(Enable, ENABLE)                        \
    X(EnableVertexArrayAttrib, ENABLEVERTEXARRAYATTRIB) X(FenceSync, FENCESYNC) X(Finish, FINISH)                                          \
    X(GenerateTextureMipmap, GENERATETEXTUREMIPMAP) X(GetError, GETERROR) X(GetFloatv, GETFLOATV) X(GetIntegerv, GETINTEGERV)                                    \
    X(GetProgramInfoLog, GETPROGRAMINFOLOG) X(GetProgramiv, GETPROGRAMIV) X(GetShaderInfoLog, GETSHADERINFOLOG)                            \
    X(GetShaderiv, GETSHADERIV) X(GetString, GETSTRING) X(GetUniformLocation, GETUNIFORMLOCATION) X(LinkProgram, LINKPROGRAM)              \
    X(MapNamedBufferRange, MAPNAMEDBUFFERRANGE) X(MultiDrawArraysIndirect, MULTIDRAWARRAYSINDIRECT)                                        \
    X(MultiDrawElementsIndirect, MULTIDRAWELEMENTSINDIRECT) X(NamedBufferStorage, NAMEDBUFFERSTORAGE)                                      \
    X(NamedBufferSubData, NAMEDBUFFERSUBDATA) X(NamedFramebufferRenderbuffer, NAMEDFRAMEBUFFERRENDERBUFFER)                                \
    X(NamedFramebufferTexture, NAMEDFRAMEBUFFERTEXTURE) X(NamedRenderbufferStorageMultisample, NAMEDRENDERBUFFERSTORAGEMULTISAMPLE)        \
    X(PixelStorei, PIXELSTOREI) X(ProgramUniform1f, PROGRAMUNIFORM1F) X(ProgramUniform1i, PROGRAMUNIFORM1I)                                \
    X(ProgramUniform2f, PROGRAMUNIFORM2F) X(ProgramUniform3f, PROGRAMUNIFORM3F) X(ProgramUniform4f, PROGRAMUNIFORM4F)                      \
    X(ProgramUniformMatrix4fv, PROGRAMUNIFORMMATRIX4FV) X(ReadPixels, READPIXELS) X(ShaderSource, SHADERSOURCE)                            \
    X(TextureParameterf, TEXTUREPARAMETERF) X(TextureParameteri, TEXTUREPARAMETERI) X(TextureStorage2D, TEXTURESTORAGE2D)                  \
    X(TextureStorage3D, TEXTURESTORAGE3D) X(TextureSubImage2D, TEXTURESUBIMAGE2D) X(TextureSubImage3D, TEXTURESUBIMAGE3D)                  \
    X(UseProgram, USEPROGRAM) X(VertexArrayAttribBinding, VERTEXARRAYATTRIBBINDING) X(VertexArrayAttribFormat, VERTEXARRAYATTRIBFORMAT)    \
    X(VertexArrayAttribIFormat, VERTEXARRAYATTRIBIFORMAT) X(VertexArrayBindingDivisor, VERTEXARRAYBINDINGDIVISOR)                          \
    X(VertexArrayElementBuffer, VERTEXARRAYELEMENTBUFFER) X(VertexArrayVertexBuffer, VERTEXARRAYVERTEXBUFFER) X(Viewport, VIEWPORT)

namespace gl {
#define X(name, upper) inline PFNGL##upper##PROC name = nullptr;
SPLINE_GL_FUNCTIONS(X)
#undef X
} // namespace gl

struct GpuInfo {
    std::string vendor, renderer, version;
    float max_anisotropy = 1;
};

using GlLookup = void (*(*)(const char* name))();
// Call with a current context. Says what the driver offers when it is too old.
Result<GpuInfo> load_gl(GlLookup lookup);

// Compiles a program. Fails with the driver's message.
Result<GLuint> make_program(const char* name, const char* vertex, const char* fragment);

} // namespace spline
