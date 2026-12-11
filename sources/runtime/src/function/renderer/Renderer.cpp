#include "Renderer.h"

#include "core/ThreadPool.h"
#include "function/renderer/pipeline/Pipeline.h"
#include "function/renderer/pipeline/RenderContext.h"
#include "imgui.h"

namespace Goonya {
Renderer renderer; // global renderer

void Renderer::init() { render_pipeline = std::make_unique<Pipeline>(); }

void Renderer::render() {
    renderer_thread_process();

    for (auto scene : scenes) {
        GN_ASSERT(scene);
        scene->commit(); // 只需要在渲染前更新，必须发生在render_thread_process之后
    }

    const RenderConfig config{
        .draw_bloom = draw_bloom,
        .skinning_on_gpu = skinning_on_gpu,
    };
    render_pipeline->render(scenes, config);

    if (ImGui::Begin("Rendering")) {
        ImGui::SeparatorText("Config");
        // 切换必须发生在帧边界上
        ImGui::Checkbox("计算着色器蒙皮", &skinning_on_gpu);
        ImGui::Checkbox("辉光后处理", &draw_bloom);
    }
    ImGui::End();
}

RScene *Renderer::create_scene() noexcept { return scenes.emplace_back(new RScene()); }
void Renderer::drop_scene(RScene *scene) noexcept {
    scenes.erase(std::remove(scenes.begin(), scenes.end(), scene), scenes.end());
    delete scene;
}

void Renderer::clear() {
    renderer_thread_process();
    // todo: 我们无法确认在清空这些资源时，是否会有其他的对象还持有引用
    for (auto scene : scenes) {
        delete scene;
    }
}

} // namespace Goonya
