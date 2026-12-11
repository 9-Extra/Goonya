#pragma once

#include "core/hash_helper.h"
#include "core/log/Log.h"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Goonya {

using VariantCode = uint32_t;

union VariantCodeSet {
    struct {
        VariantCode global_code;
        VariantCode local_code;
    };
    uint64_t full_code;

    explicit VariantCodeSet(VariantCode global_code, VariantCode local_code)
        : global_code(global_code), local_code(local_code) {}
    explicit VariantCodeSet(uint64_t full_code) : full_code(full_code) {}

    bool operator==(VariantCodeSet other) const noexcept { return this->full_code == other.full_code; }
};
// 检测VariantCodeSet以希望的方式对齐
static_assert(offsetof(VariantCodeSet, global_code) == 0 && offsetof(VariantCodeSet, local_code) == 4);

} // namespace Goonya

template <>
struct std::hash<Goonya::VariantCodeSet> {
    size_t operator()(Goonya::VariantCodeSet code) const noexcept { return code.full_code; }
};

namespace Goonya {

class LocalVariantKeyCollect final {
private:
    // 着色器组及其组的基
    std::vector<std::tuple<uint32_t, std::vector<std::string>>> variants_key_groups;
    // 变体所在组号及其在组中的序号
    std::unordered_map<std::string, std::tuple<uint8_t, uint8_t>, StringHash, StringEqual> variants_key_map;
    uint32_t variant_count = 1;

public:
    LocalVariantKeyCollect() = default;
    explicit LocalVariantKeyCollect(std::vector<std::vector<std::string>> &&group_keys) {
        for (std::vector<std::string> &g : group_keys) {
            add_variant_key_group(std::move(g));
        }
    }

    uint32_t get_variant_count() const noexcept { return variant_count; }

    void add_variant_key_group(std::vector<std::string> &&group_keys);

    void get_variant_key_names(VariantCode code, std::vector<std::string> &out_result) const noexcept;

    bool has_key(std::string_view variant_key) const noexcept { return variants_key_map.contains(variant_key); }

    bool set_variant_code(VariantCode &code, std::string_view variant_key) const noexcept;
    /**
     * @brief 设置指定varient_key所在组为默认
     * 不存在“移除”一个变体键的方法，因为那样产生的变体可能是不合法的，最多重置成默认情况
     * @param code 码
     * @param variant_key 要“移除”的键，同组中任意一个键效果相同
     * @return 是否发生更新
     */
    bool reset_variant_code(VariantCode &code, std::string_view variant_key) const noexcept;
    bool is_key_defined(VariantCode code, std::string_view variant_key) const noexcept;
};

class GlobalVariantKeyCollect final {
public:
    const static uint32_t MAX_GLOVAL_KEY_COUNR = std::numeric_limits<VariantCode>::digits;
    static_assert(MAX_GLOVAL_KEY_COUNR < std::numeric_limits<uint16_t>::max());

protected:
    std::bitset<MAX_GLOVAL_KEY_COUNR> key_mask;
    std::array<std::string, MAX_GLOVAL_KEY_COUNR> id_to_key;
    std::unordered_map<std::string, uint16_t, StringHash, StringEqual> key_to_id; // 全局着色器变体定义
public:
    bool is_key_set(std::string_view key) const noexcept {
        if (auto iter = key_to_id.find(key); iter != key_to_id.end()) {
            return key_mask[iter->second];
        } else {
            return false;
        }
    }

    void get_variant_key_names(std::vector<std::string> &out_result) const noexcept {
        uint16_t size = (uint16_t)key_to_id.size();
        for (uint16_t i = 0; i < size; i++) {
            if (key_mask[i]) {
                out_result.emplace_back(id_to_key[i]);
            }
        }
    }

    void set_key(std::string_view key) noexcept {
        uint16_t id = register_key(key);
        if (id == MAX_GLOVAL_KEY_COUNR) {
            return;
        }
        if (!key_mask[id]) {
            key_mask[id] = true;
        }
    }

    void reset_key(std::string_view key) noexcept {
        uint16_t id = register_key(key);
        if (id == MAX_GLOVAL_KEY_COUNR) {
            return;
        }
        if (key_mask[id]) {
            key_mask[id] = false;
        }
    }

    VariantCode get_global_code() noexcept {
        // 不要直接使用此结果作为global_code，还需要与着色器中的有效掩码进行掩码操作
        return (VariantCode)key_mask.to_ullong();
    }

    VariantCode get_shader_global_key_mask(const std::vector<std::string> &global_keys) noexcept {
        std::bitset<MAX_GLOVAL_KEY_COUNR> mask;
        for (const std::string &key : global_keys) {
            uint16_t id = register_key(key);
            if (id == MAX_GLOVAL_KEY_COUNR) {
                continue;
            }
            mask[id] = true;
        }
        return (VariantCode)mask.to_ullong();
    }

private:
    uint16_t register_key(std::string_view key) noexcept {
        if (auto iter = key_to_id.find(key); iter != key_to_id.end()) {
            return iter->second;
        }

        if (key.empty()) {
            LOG_ERROR("全局着色器变体名不应该为空，因为其本身设计就是要么空值，要么有值的二元选择");
        }
        uint16_t id = (uint16_t)key_to_id.size();
        if (id >= MAX_GLOVAL_KEY_COUNR) {
            LOG_ERROR("全局着色器变体超过上限");
            return MAX_GLOVAL_KEY_COUNR;
        }

        key_to_id.emplace(key, id);
        id_to_key[id] = key;

        return id;
    }
};

extern GlobalVariantKeyCollect GLOBAL_VARIANT_KEY;

/**
 * @brief 将宏定义等代码插入到着色器中以生成对应变体
 * 插入的代码将替换着色器源码中的#pragma GYA_INJECT
 * @param src 着色器代码
 * @param variant_key 此变体启用的宏
 * @return 生成的代码
 */
std::string shader_source_inject(const std::string &src, const std::vector<std::string> &variant_key);

/**
 * @brief 一个图形Pass或计算着色器的变体空间
 *
 * 局部变体由着色器声明，只能通过材质切换；全局变体订阅全局状态，
 * 只有此着色器声明过的全局键才会影响它。变体缓存在各自的着色器类型中。
 */
class ShaderVariantSpace final {
private:
    LocalVariantKeyCollect local_variant_key_collect;
    std::vector<std::string> global_variant_keys;
    VariantCode effective_global_key_mask = 0;

public:
    ShaderVariantSpace() = default;
    ShaderVariantSpace(std::vector<std::string> global_keys, std::vector<std::vector<std::string>> local_groups);

    uint32_t get_variant_count() const noexcept { return local_variant_key_collect.get_variant_count(); }
    VariantCode get_effective_global_key_mask() const noexcept { return effective_global_key_mask; }

    VariantCodeSet make_code(VariantCode local_code) const noexcept {
        return VariantCodeSet{GLOBAL_VARIANT_KEY.get_global_code() & effective_global_key_mask, local_code};
    }

    // 返回此局部变体码启用的全部宏：局部变体 + 已启用的全局变体
    void get_variant_key_names(VariantCode local_code, std::vector<std::string> &out_names) const noexcept;

    bool has_local_variant_key(std::string_view key) const noexcept {
        return local_variant_key_collect.has_key(key);
    }
    bool set_local_variant_key(VariantCode &local_code, std::string_view key) const noexcept {
        return local_variant_key_collect.set_variant_code(local_code, key);
    }
    bool reset_local_variant_key(VariantCode &local_code, std::string_view key) const noexcept {
        return local_variant_key_collect.reset_variant_code(local_code, key);
    }
};

} // namespace Goonya
