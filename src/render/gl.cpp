#include "render/gl.h"

#include "core/log.h"

#include <cstring>

namespace spline {
namespace {

void APIENTRY on_message(GLenum, GLenum type, GLuint, GLenum severity, GLsizei, const GLchar* message, const void*) {
    if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;
    log::write(type == GL_DEBUG_TYPE_ERROR ? log::Level::error : log::Level::warning, "opengl", message);
}

} // namespace

Result<GpuInfo> load_gl(GlLookup lookup) {
    GpuInfo info;
#define X(name, upper) gl::name = reinterpret_cast<PFNGL##upper##PROC>(lookup("gl" #name));
    SPLINE_GL_FUNCTIONS(X)
#undef X
    const auto text = [](GLenum what) {
        const GLubyte* value = gl::GetString ? gl::GetString(what) : nullptr;
        return std::string(value ? reinterpret_cast<const char*>(value) : "unknown");
    };
    info.vendor = text(GL_VENDOR);
    info.renderer = text(GL_RENDERER);
    info.version = text(GL_VERSION);
    const char* missing = nullptr;
#define X(name, upper) \
    if (!gl::name) missing = "gl" #name;
    SPLINE_GL_FUNCTIONS(X)
#undef X
    if (missing) {
        return Error{ErrorCode::unsupported, "SplineEditor needs OpenGL 4.5, and this graphics driver does not have it (" + std::string(missing) + " is missing).",
                     info.renderer + ", driver " + info.version, "Install the newest driver from the maker of your graphics card, or start the editor on the faster card."};
    }
    gl::GetFloatv(0x84FF, &info.max_anisotropy); // GL_MAX_TEXTURE_MAX_ANISOTROPY. Core only since 4.6, but every driver has it.
#ifndef NDEBUG
    gl::Enable(GL_DEBUG_OUTPUT);
    gl::Enable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    gl::DebugMessageCallback(on_message, nullptr);
    // Performance hints about buffers say nothing we can act on.
    gl::DebugMessageControl(GL_DONT_CARE, GL_DEBUG_TYPE_OTHER, GL_DONT_CARE, 0, nullptr, GL_FALSE);
    gl::DebugMessageControl(GL_DONT_CARE, GL_DEBUG_TYPE_PERFORMANCE, GL_DONT_CARE, 0, nullptr, GL_FALSE);
#else
    static_cast<void>(&on_message);
#endif
    log::info("opengl", info.renderer + ", " + info.vendor + ", " + info.version);
    return info;
}

Result<GLuint> make_program(const char* name, const char* vertex, const char* fragment) {
    const GLuint program = gl::CreateProgram();
    char message[2048] = {};
    GLint good = 0;
    for (const auto& [type, source] : {std::pair(GL_VERTEX_SHADER, vertex), std::pair(GL_FRAGMENT_SHADER, fragment)}) {
        const GLuint shader = gl::CreateShader(static_cast<GLenum>(type));
        gl::ShaderSource(shader, 1, &source, nullptr);
        gl::CompileShader(shader);
        gl::GetShaderiv(shader, GL_COMPILE_STATUS, &good);
        if (!good) gl::GetShaderInfoLog(shader, sizeof message, nullptr, message);
        gl::AttachShader(program, shader);
        gl::DeleteShader(shader);
        if (!good) break;
    }
    if (good) {
        gl::LinkProgram(program);
        gl::GetProgramiv(program, GL_LINK_STATUS, &good);
        if (!good) gl::GetProgramInfoLog(program, sizeof message, nullptr, message);
    }
    if (good) return program;
    gl::DeleteProgram(program);
    return Error{ErrorCode::internal, std::string("the graphics driver rejects a shader program: ") + message, name, "Update the graphics driver, and report this if it stays."};
}

} // namespace spline
