#pragma once

#include "function/renderer/shader/ComputeShader.h"
#include "core/RefCount.h"
#include "function/renderer/material/MaterialResourceStore.h"
#include "function/renderer/shader/ShaderResourceBinding.h"
#include "function/renderer/shader/ShaderVariant.h"
#include "resource/Resource.h"
#include "runtime/GoonyaException.h"

#include <cstdint>
#include <string>

namespace Goonya {

class ComputeMaterial final : public Resource, public MaterialResourceStore<ComputeShader> {
private:
    VariantCode local_variant_code = 0;

    // 解析当前变体下的着色器和全部资源绑定
    ResolvedShaderResources query_resources() const;

public:
    explicit ComputeMaterial(ComputeShader *compute_shader);
    explicit ComputeMaterial(Ref<ComputeShader> compute_shader) : ComputeMaterial(compute_shader.get()) {}

    Ref<ComputeMaterial> clone() const noexcept;

    ComputeShader *get_compute_shader() const noexcept { return shader; }

    bool set_local_variant_key(const std::string &key) {
        return shader->set_local_variant_key(local_variant_code, key);
    }
    bool remove_local_variant_key(const std::string &key) {
        return shader->reset_local_variant_key(local_variant_code, key);
    }
    VariantCode get_local_variant_code() const noexcept { return local_variant_code; }

    /**
     * @brief 绑定资源并启动
     * @param num_groups_x/y/z 工作组数量，即glDispatchCompute的实参
     * @note 内部没有加屏障，需要外部负责
     */
    void dispatch_compute(uint32_t num_groups_x, uint32_t num_groups_y, uint32_t num_groups_z) const;

    /**
     * @brief 绑定资源并启动，按工作量计算工作组数量
     * @param work_x/y/z 需要覆盖的总工作量（如元素个数、图像尺寸），内部按着色器声明的local_size_*向上取整为工作组数量
     * @note 向上取整意味着总会有线程被启动却无事可做，着色器必须自行判断越界并提前返回
     * @note 着色器的local_size_*可能随变体变化，这里用的是当前变体的值
     * @note 内部没有加屏障，需要外部负责
     */
    void dispatch_extent(uint32_t work_x, uint32_t work_y, uint32_t work_z) const;
};

} // namespace Goonya
