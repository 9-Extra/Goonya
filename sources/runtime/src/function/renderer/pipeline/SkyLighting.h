#pragma once

namespace Goonya {

struct REnvironment;
class ComputeMaterial;

/**
 * @brief 惰性计算环境贴图的球谐系数，结果写回env.sky_sh_coeff
 *
 * 没有环境贴图时写一组固定的均匀环境光。
 */
void update_environment_sh(REnvironment &env, ComputeMaterial &material);

} // namespace Goonya
