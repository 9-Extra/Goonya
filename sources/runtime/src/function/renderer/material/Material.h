#pragma once

#include "core/RefCount.h"
#include "function/renderer/RenderPriority.h"
#include "function/renderer/material/MaterialResourceStore.h"
#include "function/renderer/shader/ShaderResourceBinding.h"
#include "function/renderer/shader/UberShader.h"
#include "resource/Resource.h"

#include <optional>
#include <string>
#include <unordered_map>

namespace Goonya {

class Material;

/**
 * @brief 材质级渲染设置，只表达资产语义
 *
 * 材质不直接持有管线状态，具体如何影响PipelineSetting由各渲染Pass决定。
 */
struct MaterialRenderSetting final {
    // 双面渲染，Pass据此禁用面剔除，光照使用翻转后的背面法线
    bool double_sided = false;
};

/**
 * @brief 一次材质Pass查询的完整结果，包含一次绘制所需的材质侧信息
 *
 * 包含该Pass的底层着色器、已解析的资源绑定，以及排序/合批所需的材质身份和渲染优先级。
 * 管线状态由调用方根据该Pass的默认值和材质渲染设置决定。
 */
struct MaterialPassVariant final {
    ResolvedShaderResources resources;
    const Material *material = nullptr;
    const ShaderPass *pass = nullptr;
    RenderPriority render_priority = RenderPriority::OPAQUE;
};

class Material final : public Resource, public MaterialResourceStore<UberShader> {
protected:
    // 每个Pass自己的局部变体码，缺省为0
    std::unordered_map<ShaderTagId, VariantCode> local_variant_codes;

    MaterialRenderSetting render_setting;
    std::optional<RenderPriority> render_priority;

public:
    explicit Material(UberShader *uber_shader);
    explicit Material(Ref<UberShader> uber_shader) : Material(uber_shader.get()) {}

    UberShader *get_uber_shader() const noexcept { return shader; }

    const MaterialRenderSetting &get_render_setting() const noexcept { return render_setting; }
    void set_render_setting(const MaterialRenderSetting &setting) noexcept { render_setting = setting; }

    // 按名称广播到所有Pass，忽略不声明该键的Pass；所有Pass都不认识时返回false
    bool set_local_variant_key(const std::string &key);
    bool remove_local_variant_key(const std::string &key);

    VariantCode get_local_variant_code(ShaderTagId tag) const noexcept {
        if (auto iter = local_variant_codes.find(tag); iter != local_variant_codes.end()) {
            return iter->second;
        }
        return 0;
    }

    Ref<Material> clone() const noexcept;

    /**
     * @brief 查询指定Pass的完整绘制状态
     * @return tag未注册或Pass不存在时返回nullopt；编译/链接/资源错误抛异常
     */
    std::optional<MaterialPassVariant> query_pass(ShaderTagId tag) const;
};

} // namespace Goonya
