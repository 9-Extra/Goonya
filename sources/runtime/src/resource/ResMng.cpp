#include "ResMng.h"

#include <exception>
#include <filesystem>
#include <format>
#include <string>

#include "core/RefCount.h"
#include "core/as_u8string.h"
#include "core/log/Log.h"
#include "core/path_formatter.h"
#include "resource/Loader.h"
#include "resource/Resource.h"
#include "runtime/GoonyaException.h"

namespace Goonya {

RenderResource resources; // Global

Ref<Resource> RenderResource::load_resource(std::string_view key) {
    if (auto iter = storage.find(key); iter != storage.end()) {
        if (!iter->second) {
            throw RuntimeError(std::format("重复尝试加载出错的资源\"{}\"，请参考之前的异常信息", key));
        }
        GN_ASSERT(iter->second);
        return iter->second;
    }

    Ref<Resource> res = {};
    size_t split = key.find(':');
    bool pack_loading = split != std::string::npos;
    if (pack_loading) {
        // 读取包内资源
        std::string_view pack_key = key.substr(0, split);
        Ref<ResourcePack> pack = load_resource<ResourcePack>(pack_key);
        if (!pack) {
            storage.emplace(key, pack); // 无论加载是否成功，都记录资源。出错时记录空资源可以防止反复加载出错资源然后反复报错
            throw RuntimeError(std::format("加载资源包\"{}\"时出错", pack_key));
        }

        std::string_view inner_key = key.substr(split + 1);
        auto iter = pack->contents.find(inner_key);
        if (iter == pack->contents.end()) {
            throw RuntimeError(std::format("资源包\"{}\"内不存在资源\"{}\"", pack_key, inner_key));
        }
        res = iter->second;
        storage.emplace(key, res); // 添加直接使用key访问的捷径
    } else {
        // 普通资源：key 即入口文件相对 resource_dir 的路径（含扩展名）
        try {
            LOG_TRACE("加载资源\"{}\"", key);
            res = try_load(resource_dir / as_u8string_view(key));
            storage.emplace(key,
                            res); // 无论加载是否成功，都记录资源。出错时记录空资源可以防止反复加载出错资源然后反复报错
        } catch (...) {
            storage.emplace(key,
                            res); // 无论加载是否成功，都记录资源。出错时记录空资源可以防止反复加载出错资源然后反复报错
            std::throw_with_nested(RuntimeErrorNest(std::format("加载资源\"{}\"时出现异常", key)));
        }
    }

    GN_ASSERT(res); // 走到这里说明资源加载成功
    return res;
}

Ref<Resource> RenderResource::try_load(const std::filesystem::path &path) {
    const std::string extension{as_string_view(path.extension().u8string())};
    auto iter = loaders.find(extension);
    if (iter == loaders.end()) {
        throw RuntimeError(std::format("没有扩展名\"{}\"对应的资源加载器（文件\"{}\"）", extension, path));
    }

    Ref<Resource> res = iter->second->load(path);
    if (!res) {
        throw RuntimeError(std::format("加载器加载\"{}\"返回了空资源", path));
    }
    return res;
}
} // namespace Goonya
