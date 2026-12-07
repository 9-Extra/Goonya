#include "MaterialParameterParser.h"

#include "runtime/GoonyaException.h"

#include <array>
#include <charconv>
#include <format>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <variant>
#include <vector>

namespace Goonya {

namespace {

constexpr bool is_ascii_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && is_ascii_space(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && is_ascii_space(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

float parse_float_token(std::string_view token) {
    const std::string_view original = token;
    // from_chars不识别前导+号
    if (!token.empty() && token.front() == '+') {
        token.remove_prefix(1);
    }
    if (token.empty()) {
        throw RuntimeError(std::format("无法解析浮点数\"{}\"", original));
    }

    float value = 0.0f;
    const char *end = token.data() + token.size();
    const auto [ptr, ec] = std::from_chars(token.data(), end, value, std::chars_format::general);
    if (ec == std::errc{} && (ptr == end || (ptr + 1 == end && (*ptr == 'f' || *ptr == 'F')))) {
        return value;
    }
    throw RuntimeError(std::format("无法解析浮点数\"{}\"", original));
}

int parse_int_token(std::string_view token) {
    const std::string_view original = token;
    // from_chars不识别前导+号
    if (!token.empty() && token.front() == '+') {
        token.remove_prefix(1);
    }
    if (token.empty()) {
        throw RuntimeError(std::format("无法解析整数\"{}\"", original));
    }

    int value = 0;
    const char *end = token.data() + token.size();
    const auto [ptr, ec] = std::from_chars(token.data(), end, value);
    if (ec == std::errc{} && ptr == end) {
        return value;
    }
    throw RuntimeError(std::format("无法解析整数\"{}\"", original));
}

std::vector<std::string_view> split_braced_values(std::string_view value_string) {
    std::string_view s = trim(value_string);

    std::vector<std::string_view> values;
    if (s.empty()) {
        return values; // 为空就都是 0
    }
    if (s.front() != '{' && s.back() != '}') {
        // 单个数可以直接写出来，例如 1 / 0.5f / -2
        if (s.find(',') != std::string_view::npos) {
            throw RuntimeError(std::format("多个值必须用大括号包裹：\"{}\"", value_string));
        }
        values.push_back(s);
        return values;
    }

    // 多个数写成 {0, 1, 2}
    if (s.size() < 2 || s.front() != '{' || s.back() != '}') {
        throw RuntimeError(std::format("材质参数值必须形如 1 或 {{0, 1, 2}}：\"{}\"", value_string));
    }
    s = s.substr(1, s.size() - 2);

    if (trim(s).empty()) {
        return values;
    }

    size_t start = 0;
    while (true) {
        const size_t comma = s.find(',', start);
        const std::string_view token =
            trim(s.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
        if (token.empty()) {
            throw RuntimeError(std::format("材质参数值中存在空项：\"{}\"", value_string));
        }
        values.push_back(token);
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return values;
}

template <size_t N>
std::array<float, N> parse_float_array(std::string_view type_name, const std::vector<std::string_view> &values) {
    if (values.size() > N) {
        throw RuntimeError(std::format("类型\"{}\"最多接受{}个值，实际提供了{}个", type_name, N, values.size()));
    }
    std::array<float, N> result{}; // 初始化为0，当 values.size() < N 时剩下的都是0
    for (size_t i = 0; i < values.size(); ++i) {
        result[i] = parse_float_token(values[i]);
    }
    return result;
}

} // namespace

MaterialParameter parse_material_parameter_values(const MaterialParameter &prototype, std::string_view value_string) {
    const std::vector<std::string_view> values = split_braced_values(value_string);
    const std::string_view type_name = get_type_name_glsl(prototype);

    return std::visit(
        [&](const auto &typed) -> MaterialParameter {
            using T = std::decay_t<decltype(typed)>;
            if constexpr (std::is_same_v<T, int>) {
                if (values.size() > 1) {
                    throw RuntimeError(std::format("类型\"int\"最多接受1个值，实际提供了{}个", values.size()));
                }
                return values.empty() ? 0 : parse_int_token(values[0]);
            } else if constexpr (std::is_same_v<T, float>) {
                if (values.size() > 1) {
                    throw RuntimeError(std::format("类型\"float\"最多接受1个值，实际提供了{}个", values.size()));
                }
                return values.empty() ? 0.0f : parse_float_token(values[0]);
            } else if constexpr (std::is_same_v<T, Vector2f>) {
                const auto v = parse_float_array<2>(type_name, values);
                return Vector2f{v[0], v[1]};
            } else if constexpr (std::is_same_v<T, Vector3f>) {
                const auto v = parse_float_array<3>(type_name, values);
                return Vector3f{v[0], v[1], v[2]};
            } else if constexpr (std::is_same_v<T, Vector4f>) {
                const auto v = parse_float_array<4>(type_name, values);
                return Vector4f{v[0], v[1], v[2], v[3]};
            } else if constexpr (std::is_same_v<T, Matrix4f>) {
                const auto v = parse_float_array<16>(type_name, values);
                return Matrix4f{v[0], v[1], v[2],  v[3],  v[4],  v[5],  v[6],  v[7],
                                v[8], v[9], v[10], v[11], v[12], v[13], v[14], v[15]};
            } else {
                throw RuntimeError("材质参数类型不能为空");
            }
        },
        prototype);
}

} // namespace Goonya
