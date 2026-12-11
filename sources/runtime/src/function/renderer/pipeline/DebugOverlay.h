#pragma once

#include "function/renderer/material/Material.h"
#include "function/renderer/shader/ShaderTag.h"
#include "resource/Resource.h"

namespace Goonya {

class Mesh;

/**
 * @brief 调试用：在ImGui窗口里预览任意纹理，与渲染流程解耦
 */
class DebugOverlay final {
public:
    DebugOverlay();

    void draw(const Mesh &empty_mesh);

private:
    ShaderTagId pass_tag;
    Ref<Material> texture_display_material;

    bool window_open = true;
    bool show_texture = true;
    float show_texture_mipmap_level = 0;
    Vector2f show_texture_position{0.75, 0.75};
    Vector2f show_texture_size{0.25, 0.25};
    AssetKey show_texture_key = "buildin:white";

    void draw_texture_preview(const Mesh &empty_mesh);
};

} // namespace Goonya
