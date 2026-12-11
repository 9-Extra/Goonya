#pragma once

#include <memory>
#include <vector>

namespace Goonya {

class Pipeline;
class RScene;

// 渲染模块的入口：引擎每帧通过render()进入渲染，内部持有Pipeline和所有场景。
// world tick时各种组件会将渲染数据写到场景里。
class Renderer final {
public:
    bool draw_bloom = true;
    bool skinning_on_gpu = true;

private:
    std::unique_ptr<Pipeline> render_pipeline;
    std::vector<RScene *> scenes;

public:
    RScene *create_scene() noexcept;
    void drop_scene(RScene *scene) noexcept;

    void init();
    void render();
    void clear();
};

extern Renderer renderer;
} // namespace Goonya
