#pragma once

namespace Goonya {

class GLTexture;

/**
 * @brief 用计算着色器把环境贴图的mipmap链逐级卷积为对应粗糙度的预滤波结果
 *
 * 会加载预滤波着色器，加载或编译失败时抛出异常。
 */
void prefilter_environment_map(GLTexture &env_map);

} // namespace Goonya
