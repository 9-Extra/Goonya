#include "ShaderVariant.h"

#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <format>
#include <sstream>
#include <utility>

namespace Goonya {

GlobalVariantKeyCollect GLOBAL_VARIANT_KEY;

void LocalVariantKeyCollect::add_variant_key_group(std::vector<std::string> &&group_keys) {
    if (group_keys.size() < 2) {
        throw RuntimeError("每个组至少有2个成员");
    }

    if (variants_key_map.size() > std::numeric_limits<uint8_t>::max()) {
        throw RuntimeError("变体组太多");
    }

    uint8_t group_index = (uint8_t)variants_key_map.size();
    uint8_t index = 0;
    for (const std::string &key : group_keys) {
        if (!key.empty()) { // 略过空定义
            auto [_, inserted] = variants_key_map.emplace(key, std::make_tuple(group_index, index));
            if (!inserted) {
                throw RuntimeError("局部着色器变体键重复定义");
            }
        }
        index++;
    }

    uint32_t group_key_count = (uint32_t)group_keys.size();
    uint32_t next_group_base = variant_count;
    variants_key_groups.emplace_back(next_group_base, std::move(group_keys));
    variant_count *= group_key_count;
    GN_ASSERT(variant_count >= group_key_count); // 越界检测
}

void LocalVariantKeyCollect::get_variant_key_names(VariantCode code,
                                                   std::vector<std::string> &out_result) const noexcept {
    for (const auto &[base, group] : variants_key_groups) {
        const std::string &key = group[code / base % static_cast<uint32_t>(group.size())];
        if (!key.empty()) { // 空字符串视为不进行定义
            out_result.emplace_back(key);
        }
    }
}

bool LocalVariantKeyCollect::set_variant_code(VariantCode &code, std::string_view variant_key) const noexcept {
    if (auto iter = variants_key_map.find(variant_key); iter != variants_key_map.end()) {
        auto [group_index, index] = iter->second;
        const auto &[base, group] = variants_key_groups[group_index];
        uint32_t current_index = code / base % static_cast<uint32_t>(group.size()); // 当前本组选择的变体下标
        if (current_index != index) {
            code += base * index - base * current_index;
            return true;
        }
        return false;
    } else {
        // 如果此键不存在，也返回false
        return false;
    }
}

bool LocalVariantKeyCollect::reset_variant_code(VariantCode &code, std::string_view variant_key) const noexcept {
    if (auto iter = variants_key_map.find(variant_key); iter != variants_key_map.end()) {
        auto [group_index, _] = iter->second;
        const auto &[base, group] = variants_key_groups[group_index];
        uint32_t current_index = code / base % static_cast<uint32_t>(group.size()); // 当前本组选择的变体下标
        if (current_index != 0) {
            code -= base * current_index;
            return true;
        }
        return false;
    } else {
        return false;
    }
}

bool LocalVariantKeyCollect::is_key_defined(VariantCode code, std::string_view key) const noexcept {
    if (auto iter = variants_key_map.find(key); iter != variants_key_map.end()) {
        auto [group_index, index] = iter->second;
        const auto &[base, group] = variants_key_groups[group_index];
        return code / base % static_cast<uint32_t>(group.size()) == index;
    }
    return false;
}

std::string shader_source_inject(const std::string &src, const std::vector<std::string> &variant_key) {
    const std::string PATTERN = "#pragma GYA_INJECT";

    std::stringstream ss;
    size_t injection_point = src.find(PATTERN);
    if (injection_point == std::string::npos) {
        LOG_WARN("着色器中未找到\"{}\"，无法正确进行变体生成", PATTERN);
        return src;
    }
    ss << src.substr(0, injection_point);

    ss << "//------Combined Definitions---------\n";

    for (const std::string &key : variant_key) {
        ss << std::format("#define {}\n", key);
    }

    ss << "//------Combined Definition End------\n";

    ss << src.substr(injection_point + PATTERN.size());

    return ss.str();
}

ShaderVariantSpace::ShaderVariantSpace(std::vector<std::string> global_keys,
                                       std::vector<std::vector<std::string>> local_groups)
    : local_variant_key_collect(std::move(local_groups)), global_variant_keys(std::move(global_keys)),
      effective_global_key_mask(GLOBAL_VARIANT_KEY.get_shader_global_key_mask(global_variant_keys)) {}

void ShaderVariantSpace::get_variant_key_names(VariantCode local_code,
                                               std::vector<std::string> &out_names) const noexcept {
    local_variant_key_collect.get_variant_key_names(local_code, out_names);
    // 只注入此着色器声明且全局启用的键，未声明的全局键不影响它
    for (const std::string &key : global_variant_keys) {
        if (GLOBAL_VARIANT_KEY.is_key_set(key)) {
            out_names.emplace_back(key);
        }
    }
}

} // namespace Goonya
