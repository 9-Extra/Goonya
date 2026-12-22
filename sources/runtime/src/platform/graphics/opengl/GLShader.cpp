#include "GLShader.h"
#include "core/RefCount.h"
#include "platform/graphics/ShaderContract.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <cstdint>
#include <tuple>
#include <type_traits>
#include <unordered_set>

namespace Goonya {

// -------------------------编译-------------------------------

unsigned int compile_shader(const std::string &source, unsigned int shader_type) {
    unsigned int id = glCreateShader(shader_type);

    const GLchar *data = source.c_str();
    GLint length = static_cast<GLint>(source.length());
    glShaderSource(id, 1, &data, &length);
    glCompileShader(id);

    int success;
    char infoLog[512];
    glGetShaderiv(id, GL_COMPILE_STATUS, &success);

    if (!success) {
        glGetShaderInfoLog(id, 512, nullptr, infoLog);
        throw RuntimeError(
            std::format("着色器编译错误: {}\n---------------SOURCE--------------\n{}\n---------------END--------------",
                        infoLog, source));
    }

    return id;
}

Ref<GLShader> GLShader::compile_graphics(const std::string &vs_src, const std::string &ps_src) {
    Ref<GLShader> shader = Ref<GLShader>(new GLShader{});
    GN_ASSERT(shader->category == ShaderCategory::NONE);
    shader->category = ShaderCategory::GRAPHICS;
    GLuint id = shader->id;
    unsigned int vs = compile_shader(vs_src, GL_VERTEX_SHADER);
    unsigned int ps = compile_shader(ps_src, GL_FRAGMENT_SHADER);
    glAttachShader(id, vs);
    glAttachShader(id, ps);
    glLinkProgram(id);

    int success;
    char infoLog[512];

    glGetProgramiv(id, GL_LINK_STATUS, &success);
    if (!success) {
        glGetProgramInfoLog(id, 512, nullptr, infoLog);
        throw RuntimeError(std::format("着色器链接错误： {}", infoLog));
    }

    glDeleteShader(vs);
    glDeleteShader(ps);
    return shader;
};

Ref<GLShader> GLShader::compile_compute(const std::string &src) {
    Ref<GLShader> shader = Ref<GLShader>(new GLShader{});
    GN_ASSERT(shader->category == ShaderCategory::NONE);
    shader->category = ShaderCategory::COMPUTE;
    GLuint id = shader->id;
    unsigned int cs = compile_shader(src, GL_COMPUTE_SHADER);
    glAttachShader(id, cs);
    glLinkProgram(id);

    int success;
    char infoLog[512];

    glGetProgramiv(id, GL_LINK_STATUS, &success);
    if (!success) {
        glGetProgramInfoLog(id, 512, nullptr, infoLog);
        throw RuntimeError(std::format("着色器链接错误： {}", infoLog));
    }

    glDeleteShader(cs);
    // 工作组大小可能被预处理宏影响，所以按变体分别反射
    shader->work_group_size = GLShaderIntrospector{shader.get()}.get_compute_work_group_size();
    GN_ASSERT_MSG(shader->work_group_size[0] != 0 && shader->work_group_size[1] != 0 && shader->work_group_size[2] != 0,
                  "工作组大小为0，编译居然过了？");
    return shader;
};

// ------------------------反射-------------------------------

std::array<uint32_t, 3> GLShaderIntrospector::get_compute_work_group_size() const noexcept {
    // 一个工作组的大小，即计算着色器中的layout(local_size_x/y/z)
    GLint size[3] = {0, 0, 0};
    glGetProgramiv(id, GL_COMPUTE_WORK_GROUP_SIZE, size);
    return {(uint32_t)size[0], (uint32_t)size[1], (uint32_t)size[2]};
}

std::unordered_map<std::string, std::tuple<uint32_t, BufferBindingType>, StringHash, StringEqual>
GLShaderIntrospector::get_uniform_binding_info() const {
    // 获取所有uniform_block内部所有字段和偏移量
    GLint uniform_block_num, shader_storage_num;
    glGetProgramInterfaceiv(id, GL_UNIFORM_BLOCK, GL_ACTIVE_RESOURCES, &uniform_block_num);
    glGetProgramInterfaceiv(id, GL_SHADER_STORAGE_BLOCK, GL_ACTIVE_RESOURCES, &shader_storage_num);

    const GLenum QUREY_PROPERTIES[] = {GL_BUFFER_BINDING, GL_NAME_LENGTH, GL_BUFFER_DATA_SIZE};
    const size_t property_count = std::extent_v<decltype(QUREY_PROPERTIES)>;

    std::unordered_map<std::string, std::tuple<uint32_t, BufferBindingType>, StringHash, StringEqual> result;
    result.reserve(uniform_block_num + shader_storage_num);

    for (int index = 0; index < uniform_block_num + shader_storage_num; ++index) {
        GLenum interface = index < uniform_block_num ? GL_UNIFORM_BLOCK : GL_SHADER_STORAGE_BLOCK;
        BufferBindingType binding_type =
            index < uniform_block_num ? BufferBindingType::UNIFORM : BufferBindingType::SHADER_STORAGE;

        int i = index < uniform_block_num ? index : index - uniform_block_num;

        GLint values[property_count];
        // 获取名称长度，总大小，和字段数量
        glGetProgramResourceiv(id, interface, i, property_count, QUREY_PROPERTIES, property_count, nullptr, values);

        auto [binding, name_len, size] = values;
        // 获取块名称
        std::string name;
        // OpenGL返回的名称长度包括尾部的'\n'，但c++的不需要，同时后面的bufSize也是假定包括'\n'的。
        name.resize(name_len - 1);
        glGetProgramResourceName(id, interface, i, name_len, nullptr, name.data());

        const static std::unordered_set<std::string> buildin_uniform_blocks = {"per_frame", "per_material", "per_pass",
                                                                               "per_object", "per_view"};
        if (binding_type == BufferBindingType::UNIFORM && (uint32_t)binding < BUILDIN_UNIFORM_BINDING_MAX &&
            !buildin_uniform_blocks.contains(name)) {

            throw RuntimeError(std::format("\"{}\"块被绑定到了 {}：非引擎内建的Uniform Block必须绑定在 {} 或之后", name,
                                           binding, PER_MATERIAL_UNIFORM_BINDING));
        }

        result.emplace(name, std::make_tuple(static_cast<uint32_t>(binding), binding_type));
    }

    return result;
}

} // namespace Goonya
