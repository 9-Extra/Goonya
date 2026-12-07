# 在 Goonya 复刻《终末地》角色渲染：架构梳理与落地计划

> 目标：把 Blender 里的仿终末地角色渲染，搬进 Goonya（C++23 / OpenGL 4.5 / 前向管线 / UberShader）。
> 本文只做架构与路线梳理，不改代码。所有“引擎现状”均以当前仓库代码为准。

---

## 0. 结论先说

1. **这个方向可行，而且 Goonya 的底子比想象中合适**：`UberShader + .meta 材质 + 每材质独立变体` 正好对应“引擎 + 内容包”的分工，角色材质可以是一组固定 GLSL + 每角色参数/贴图。
2. **真正卡脖子的不是毛发，而是“太阳 + 阴影”和“顶点布局”**：
   - 现在只有 8 盏点光，没有方向光、没有阴影贴图；而终末地的脸/发/身体关系高度依赖一盏主太阳的投影。
   - 顶点布局固定为 `position/normal/tangent/color/uv` 两条流，蒙皮顶点固定 40 字节；描边需要的“平滑描边法线”没有地方放。
3. **建议顺序**：太阳/阴影 → toon 材质 → 描边 → 后处理 → 头发各向异性 → 毛发（尾巴先做）→ 面部 SDF/眉眼透发。
4. **毛发没有听起来那么恐怖**，前提是：只做尾巴/耳朵、壳层数 12–16、alpha test 不混合、用 instancing 一次画完。真正贵的是全身体毛和透明排序。
5. **不要试图把 Blender 节点图搬进引擎**。固定 5–7 套 `gshader` + 参数化，才是可持续的路线。

---

## 1. Goonya 现状 vs 终末地需求

| 能力 | Goonya 现状 | 终末地需要 | 结论 |
| :--- | :--- | :--- | :--- |
| 光照 | `per_frame` 只有 8 盏点光；`RLight.direction` 字段存在但管线没用 | 1 盏主 SUN + 低环境光 + 可选轮廓光 | **必须加方向光** |
| 阴影 | 只有相机深度预pass；无 shadow map | 主光投影（刘海投脸、手投身体） | **必须加 shadow map** |
| 材质 | `.gshader` UberShader + `.meta`；每材质独立参数/纹理/变体 | 皮肤/脸/发/布/眼/描边/毛发多套 | 很合适，加 shader 即可 |
| 顶点 | 固定 5 属性、2 条 stream；`SkinMeshVertex` 40B | 描边法线（可选）、毛发 mask（可用贴图） | 描边法线是主要扩展点 |
| 管线 | 深度预pass → 不透明 → 天空盒 → bloom+gamma | 阴影 → 不透明 → 描边 → 毛发/透明 → 后处理 | 加 pass，但不用上 render graph |
| 后处理 | 半分辨率 5-tap 高斯 + `pow(1/2.2)` | 曝光/tonemap、Bloom、LUT32、锐化、抖动 | 扩展现有后处理 |
| 透明 | 只有 `RenderPriority`，没有按距离排序 | 发卡/尾巴 alpha | 先 alpha test，必要时再加排序队列 |
| 资产 | glTF 加载器写死 `shaders/pbr/pbr`；无 extras/自定义属性 | 每角色材质映射、描边法线 | **必须改 glTF 加载器** |
| 实例化 | 只有 `draw_submesh`，无 instanced draw | 毛发壳层一次画 N 层 | 加一个 instanced draw |
| MRT | `GLFrameBuffer` 支持 8 个颜色附件，但 `RenderTargetDesc`/池只支持一个 | 屏幕空间描边需要 normal buffer（可选） | 要做屏幕空间描边才需要 |

**关键判断**：Goonya 不是“缺一个终末地 shader”，而是“缺方向光/阴影 + 资产入口 + 三个小渲染特性”。前两项是地基，后三项是增量。

---

## 2. 目标架构

### 2.1 Pass 图

```
[Shadow Pass]            太阳正交深度图（角色范围），可选 alpha-test 头发
      ↓
[Camera Depth Prepass]   现有 depth.gshader（可复用）
      ↓
[Opaque Pass]            skin / face / cloth / hair / eye（toon shader）
      ↓
[Outline Pass]           反向外壳，cull front，depth test less_equal，不写深度
      ↓
[Fur Pass]               尾巴/耳朵壳层，instanced，alpha test，写深度
      ↓
[Transparent Pass]       必须混合的发卡/饰片，按距离从远到近（可选）
      ↓
[Skybox]                 现有
      ↓
[Post]                   Bloom → 曝光/Tonemap → LUT → 锐化 → 抖动 → sRGB
```

不引入通用 render graph；在 `Pipeline::render_camera` 里显式加 `draw_shadow`、`draw_outline`、`draw_fur` 即可。Goonya 的“传统”是优点，别把它做成半成品 FrameGraph。

### 2.2 资产流

```
Blender 工程
  ├─ glTF：网格 + 蒙皮 + 动画 + 切线 + extras(材质键) + 自定义属性(描边法线)
  ├─ textures：basecolor / normal / mask / spec / fur density（PNG，后期可换 KTX2）
  └─ .meta：每个材质槽一个 Material，uber_shader + 参数 + 纹理
        ↓
Goonya：UberShader 编译变体 → Material 实例 → RRenderable
```

### 2.3 Shader 家族（固定，不随角色增加）

| gshader | 用途 | 关键特性 |
| :--- | :--- | :--- |
| `toon_skin.gshader` | 身体皮肤 | 双色阶、暖冷阴影、轻微 spec、Fresnel rim |
| `toon_face.gshader` | 脸 | 平法线/渐变、可选 SDF、无几何脏影 |
| `toon_cloth.gshader` | 衣服/装备 | 双色阶 + 硬 spec + P 遮罩 |
| `toon_hair.gshader` | 头发/尾巴 | 各向异性高光、ST 遮罩、HN 法线 |
| `toon_eye.gshader` | 虹膜/眼白/高光 | unlit + 高光，可加 xray |
| `outline.gshader` | 描边 | 反向外壳、屏幕空间宽度 |
| `fur_shell.gshader` | 毛绒 | 壳层位移 + alpha test |
| `post_*.gshader` | 后处理 | bloom / combine / LUT / sharpen |

每套 shader 共用 `toon_common.glsl`（注意：引擎的 `#include` 只支持单层，所以 `toon_common.glsl` 内部不能再 include 别的文件）。

---

## 3. 资产导出契约（Blender → Goonya）

### 3.1 glTF 导出设置

```python
bpy.ops.export_scene.gltf(
    filepath=out_gltf,
    export_format='GLTF_SEPARATE',   # .gltf + .bin + 贴图，便于引擎按资源键加载
    export_tangents=True,            # 引擎强制要求 TANGENT
    export_extras=True,              # 材质自定义属性 → glTF extras
    export_attributes=True,          # 自定义顶点属性（_OUTLINE_NORMAL 等）
    export_apply=False,              # 保留 armature / shape keys
    export_skins=True,
    export_animations=True,
    export_yup=True,
)
```

### 3.2 材质映射：用 extras 带一个资源键

Blender 里给每个材质写自定义属性：

```python
mat["goonya_material"] = "materials/xiaoke/face"
```

导出后 glTF 里会出现：

```json
"materials": [{
  "name": "面",
  "extras": { "goonya_material": "materials/xiaoke/face" },
  ...
}]
```

引擎侧改 `glTFLoader::load_gltf_material`：

- 若 `material["extras"]["goonya_material"]` 存在，`resources.load_resource<Material>(key)`；
- 否则回退到现在的 `shaders/pbr/pbr` 自动生成 PBR 材质。

这是**改动最小、收益最大**的资产入口。

### 3.3 `.meta` 材质示例

```json
{
  "type": "Material",
  "name": "xiaoke_face",
  "content": {
    "uber_shader": "shaders/endfield/toon_face",
    "parameters": {
      "shadow_tint": "vec3(0.84, 0.72, 0.70)",
      "lit_tint": "vec3(1.00, 0.94, 0.90)",
      "ramp_lo": "f32(0.10)",
      "ramp_hi": "f32(0.50)",
      "spec_intensity": "f32(0.06)"
    },
    "samplers": {
      "basecolor_texture": "textures/xiaoke/face_d",
      "normal_texture": "textures/xiaoke/face_n"
    },
    "variant_keys": ["USE_NORMAL_MAP"]
  }
}
```

贴图 `.meta` 注意 `is_color`：

- basecolor / face / hair / iris：`"is_color": true`（引擎会做 sRGB→linear）；
- normal / mask / P / ST / fur density：`false`。

### 3.4 自定义顶点属性（可选，第二阶段）

描边想做得干净，需要“平滑描边法线”。有两条路：

- **先不做属性**：直接用现有 `normal` 做反向外壳。MMD 同一个材质内部法线是连续的，接缝处可能开缝，但第一版可接受。
- **做属性**：在 Blender 里按“平滑组/邻接面平均”计算 `_OUTLINE_NORMAL`，导出为 `FLOAT_VECTOR` 点域属性；引擎加 `VertexAttribute::OUTLINE_NORMAL = 5`，并让蒙皮也处理它。

如果做属性，注意 `SkinMeshVertex` 现在固定 40 字节：

```cpp
struct SkinMeshVertex {
    Vector3f position;
    Vector3f normal;
    Vector4f tangent;
};
static_assert(sizeof(SkinMeshVertex) == 40);
```

加描边法线后变成 52/56 字节，`skinning.gshader`、CPU 蒙皮、`write_skinned_vertices`、`Mesh::init` 都要同步。这是 Goonya 当前**最硬的一个扩展点**。

### 3.5 索引类型

`glTFLoader` 现在断言 `componentType == 5123`（uint16），但 `SubMesh`/`Mesh` 实际用 uint32 索引。73k 顶点的小刻按材质拆分后大概率每个 primitive < 65536，但换模型就可能踩雷。建议顺手支持 `5125`（uint32），或在导出时强制拆分 primitive。

---

## 4. 材质/Shader 设计

### 4.1 公共 toon 响应

不要用 PBR 的 Cook-Torrance 做角色。角色用固定骨架：

```glsl
// toon_common.glsl
float ramp(float x, float lo, float hi) {
    return smoothstep(lo, hi, x);
}

vec3 toon_diffuse(vec3 base, vec3 N, vec3 L, float shadow,
                  vec3 shadow_tint, vec3 lit_tint, float lo, float hi) {
    float ndl = max(dot(N, L), 0.0);
    float lit = ramp(ndl * shadow, lo, hi);
    return base * mix(shadow_tint, lit_tint, lit);
}
```

- `shadow_tint` / `lit_tint`：逐角色、逐部位参数；
- `lo/hi`：明暗交界线位置，直接对应 Blender 里 ColorRamp 的两个滑块；
- `shadow`：来自 shadow map，没阴影时传 1.0；
- 环境光：用现有 `sky_sh_coeff` 的 `reconstruct_semisphere_irradiance`，乘一个冷色 `ambient_tint` 和 `ambient_strength`，不要直接用 PBR 的 IBL 高光。

### 4.2 头发各向异性

GLSL 里不需要完整 Kajiya-Kay，先用“切线半角高光”就能出味：

```glsl
vec3 T = normalize(vs_out.tangent.xyz);
vec3 H = normalize(L + V);
float TH = dot(T, H);
float sinTH = sqrt(max(1.0 - TH * TH, 0.0));
float spec = pow(sinTH, spec_power) * spec_mask;
```

- `spec_mask` 来自 `_ST`（发丝遮罩）；
- 法线用 `_HN` 接 Normal Map；
- 双高光：把 `T` 沿法线偏移一点再算一次，或用 `_RS` 做渐变；
- 头发阴影色比皮肤更冷、更暗。

### 4.3 脸

- 第一版：**平法线 + 贴图 + 纵向/横向渐变**，不要用几何法线做色阶，否则鼻翼/人中会出现灰斑（Blender 里已经踩过）。
- 第二版：SDF 面部阴影。需要 `face_sdf` 贴图 + 头部局部坐标系（前向/右向）。风险最高，建议最后做。
- 眼睛：虹膜/眼白/高光用 unlit（Emission 等价），这样刘海阴影不会把眼睛压黑；这就是“眉眼透发”的手工替代。

### 4.4 参数命名

统一用 `#param`：

```
shadow_tint, lit_tint, ramp_lo, ramp_hi,
spec_color, spec_power, spec_intensity,
rim_color, rim_power, rim_intensity,
ambient_tint, ambient_strength,
outline_px, outline_color
```

这样 `.meta` 可读、可调，也方便以后从 Blender 自动生成。

---

## 5. 描边

### 5.1 两个方案

| 方案 | 做法 | 优点 | 缺点 |
| :--- | :--- | :--- | :--- |
| A. 屏幕空间 | 深度/法线边缘检测，全屏 pass | 无顶点改动、无开缝、宽度均匀 | 不能按部位调宽、发卡边缘噪、需要 normal buffer |
| B. 反向外壳 | 同网格再画一遍，cull front，沿法线外扩 | 可按部位调宽/颜色，最接近终末地 | 需要描边法线，接缝可能开缝，overdraw |

**建议 B 为主**，因为终末地的描边是“按部位控制宽度”的；A 可以作为发卡/远景的兜底。

### 5.2 用 Goonya 现有机制实现 B

不需要新 pass：给角色再加一个 `RRenderable`，共享同一个 `Mesh`/`SkinningMesh`，但材质换成 outline 材质：

- `render_priority = 1100`（不透明之后）；
- `cull_mode = front`；
- `depth_test = less_equal`；
- `write_mask = "rgba"`（只写颜色，不写深度）。

`CpntMeshRender` / `CpntSkinMeshRender` 里加一个 `outline_materials` 和第二个 `RenderableRef` 即可。蒙皮网格共享 `SkinningMesh`，`compute_skinning` 的 `last_mesh_update_frame` 去重会保证只蒙皮一次。

### 5.3 顶点着色器

```glsl
// outline.gshader
#param outline_px: float = {1.5}
#param outline_color: vec3 = {0.02, 0.02, 0.025}

vec4 clip = vec4(position, 1.0) * model_matrix * view_perspective_matrix;
vec3 n_clip = normalize((vec4(normal, 0.0) * model_matrix * view_perspective_matrix).xyz);
clip.xy += n_clip.xy * outline_px * 2.0 / screen_size * clip.w;
gl_Position = clip;
```

- `normal` 是蒙皮后的法线（GPU 蒙皮结果）；
- 像素宽度与距离无关，天然屏幕空间恒定；
- 先别做“法线外扩 + 深度偏移”的复杂版本。

### 5.4 第一版的已知问题

- 接缝处可能开缝（材质边界顶点被拆开）；
- 发卡/薄片描边可能翻面；
- 脸和头发的描边宽度要分开调（脸细、发粗）。

如果开缝明显，再上 `_OUTLINE_NORMAL` 属性；不要一开始就改蒙皮结构。

---

## 6. 毛发（壳层）

### 6.1 范围

**先只做尾巴，耳朵可选。** 全身体毛是另一个量级的 overdraw 和维护成本。

### 6.2 数据

- 基础网格（尾巴）——已有；
- `fur_mask`：UV 空间的长度/密度遮罩（可用 `T_fx_xiaoke_tail_mask_901/902.png` 试）；
- `fur_length`：世界单位，按模型尺度（小刻 1.85m）设 0.02–0.05；
- `fur_shells`：12–16；
- `fur_gravity`：可选，壳层越高越下垂。

### 6.3 绘制

给 `OpenGLAPI` 加：

```cpp
void draw_submesh_instanced(const SubMesh &submesh, uint32_t instance_count) const {
    glDrawElementsInstancedBaseVertex(
        Topology2OpenGL(submesh.topology), submesh.index_count, GL_UNSIGNED_INT,
        (void*)(uintptr_t)(submesh.start_index * sizeof(uint32_t)),
        instance_count, submesh.base_vertex_offset);
}
```

`Pipeline::draw_geometry` 里：

```cpp
if (instance.material->get_instance_count() > 1)
    GL.draw_submesh_instanced(instance.submesh, instance.material->get_instance_count());
else
    GL.draw_submesh(instance.submesh);
```

`Material` 加一个 `uint32_t instance_count = 1`，从 `.meta` 的 `"instances": 16` 读。

### 6.4 Shader

```glsl
int shell = gl_InstanceID;
float t = float(shell) / float(max(fur_shells - 1, 1));
float mask = texture(fur_mask_texture, uv).r;
vec3 p = position + normalize(normal) * (t * fur_length * mask);
```

- 片元里 `discard`：`if (texture(fur_density_texture, uv * tiling).a < threshold) discard;`
- 内层壳更暗：`ao = mix(0.45, 1.0, t);`
- 用 toon 色阶 + 轻微 rim，不要做完整 PBR；
- 写深度、不混合；壳层顺序用深度测试解决。

### 6.5 性能

- 尾巴 ~2.8k 顶点 × 16 层 = 45k 顶点，可忽略；
- 真正的问题是 overdraw：16 层在屏幕上叠加，尾巴占屏 10% 时约 1.6 倍全屏像素；桌面 GL 没问题；
- 如果掉帧，先降 shell 数（16→8），再考虑“只在外轮廓附近画壳层”的优化。

---

## 7. 后处理

### 7.1 现状

`draw_postprocess`：半分辨率亮度提取 → 5-tap 高斯 H/V → 合成 → `pow(1/2.2)`。没有 tonemap、LUT、锐化、抖动。

### 7.2 目标链

```
HDR color (RGB_f16)
  → Bloom threshold (soft knee) + 多级 downsample/upsample
  → 合成 + 曝光 EV
  → Tonemap (ACES / AgX / 自定义 filmic)
  → LUT32 (3D 纹理或 1024×32 strip)
  → 锐化 (unsharp / CAS)
  → 抖动 (±0.5/255)
  → sRGB
```

### 7.3 与官方后处理的关系

插件的 `终末地通用后处理 v6` 是 `曝光 → Bloom → LogC + LUT32 → 自适应锐化 → sRGB 抖动`。要完全一致，需要：

- 把 `LogC` 编码函数移植到 GLSL；
- 把官方 `RD2001 · 原始RGBA16F LUT32`（1024×32）转成 3D 纹理，或在 shader 里手动做 strip 的双线性切片插值；
- 锐化是“自适应”的（按亮度/边缘），不是固定 unsharp。

第一版可以先做 `ACES + 自制 LUT`，视觉上接近即可；等核心管线稳定后再对齐官方 LUT。

### 7.4 Goonya 侧改动

- `Renderer` 加 `exposure/tonemap/lut/sharpen/dither` 开关；
- `basic.gshader` 拆成 `post_combine.gshader`（合成/tonemap/LUT/锐化/抖动）；
- 保留现有 bloom 作为 M0，M3 再升级多级 bloom；
- `GLTexture` 已支持 `TextureType::TEXTURE_3D`，但 `TextureLoader` 目前只解析 2D/CubeMap；要么给加载器补 3D 分支，要么先用 `1024×32` strip + 手动切片插值，省掉这一步。

---

## 8. 引擎改造清单（按文件）

| 文件 | 改动 | 风险 |
| :--- | :--- | :--- |
| `PipelineLayout.h` + `common.glsl` | `PerFrameData` 加太阳方向/颜色/强度、光空间矩阵、阴影参数；`EngineTexture` 加 `SUN_SHADOW=4` | std140 对齐要同步 |
| `Pipeline.cpp` | `draw_shadow()`、阴影 FBO、光空间正交矩阵、`draw_fur()`/instanced draw | pass 顺序、资源池 |
| `RenderTargetPool.h/.cpp` | 阴影目标（2048² 深度纹理）；如需 normal buffer 再加 MRT desc | 池化 key 要包含附件 |
| `RScene.h` + 新 `CpntSunLight` | `RLight` 加 `Type {POINT, SUN}`；场景 JSON 支持 `sun_light` | 现有 point light 不受影响 |
| `OpenGLAPI.h/.cpp` | `draw_submesh_instanced`；阴影纹理绑定 | 低 |
| `Mesh.h/.cpp` + `SkinningMesh` + `skinning.gshader` | 可选：`OUTLINE_NORMAL` 属性，蒙皮同步 | **高**：40B 固定布局 |
| `glTFLoader.cpp` | `extras.goonya_material`；可选自定义属性；uint32 索引 | 中 |
| `MaterialLoader.cpp` | `.meta` 支持 blend/instance_count；或扩展 `config` | 低 |
| `CpntMeshRender` / `CpntSkinMeshRender` | 描边 companion renderable；毛发 instance_count | 低 |
| `assets/shaders/endfield/*` | 7–8 个 gshader + `toon_common.glsl` | 低 |
| `Renderer.h/.cpp` | 后处理参数、调试开关 | 低 |

---

## 9. 里程碑与验收

### M0 — 太阳 + 阴影（地基）

- 加 `CpntSunLight` / `RLight::Type`；
- `PerFrameData` 加太阳字段；
- `draw_shadow`：2048² 深度，正交框套住角色；
- `toon_common` 里 PCF 采样；
- 验收：刘海在脸上有投影；手在身体上有投影；无阴影痤疮。

### M1 — 角色 toon 材质

- `toon_skin/cloth/face/eye` + `.meta`；
- glTF extras 映射；
- 验收：小刻在引擎里出现双色阶皮肤/衣服/平脸眼睛，和 Blender 手工版同角度对比接近。

### M2 — 描边

- 第二个 renderable + `outline.gshader`；
- 验收：轮廓连续，脸/发宽度可调；发卡无翻面。

### M3 — 后处理

- 多级 bloom、曝光/tonemap、LUT、锐化、抖动；
- 验收：与 Blender 成片对比，肤色/高光/背景不偏。

### M4 — 头发

- 各向异性高光、ST 遮罩、HN 法线；
- 验收：发丝高光是一缕一缕的，不是塑料块。

### M5 — 毛发

- 尾巴 instanced shells、alpha test、内层 AO；
- 验收：尾巴轮廓毛茸茸，16 层下帧率可接受。

### M6 — 面部 SDF / 眉眼透发

- 最后做；先离线把 SDF 通道语义搞清楚；
- 验收：转头时面部阴影跟随，眼睛不被刘海压黑。

---

## 10. 性能预算（小刻这个量级）

| 项 | 估算 |
| :--- | :--- |
| 角色网格 | 73k 顶点 / 77k 三角形 / 15 材质 |
| 主 pass draw call | ~15 |
| 描边 | +15 |
| 毛发（尾巴） | +1 instanced（16 层） |
| 阴影 | +15 |
| 总 draw call | ~50，桌面 GL 无压力 |
| 阴影图 | 2048²，约 16 MB 深度 |
| Bloom | 5 级 mip，半分辨率起 |
| 毛发 overdraw | 尾巴局部 16×，可控 |

---

## 11. 风险与取舍

1. **描边开缝**：MMD 材质边界顶点被拆分；要么接受，要么加 `_OUTLINE_NORMAL`。先接受。
2. **透明排序**：发卡/尾巴如果必须混合，需要按距离排序；第一版全用 alpha test，避免排序。
3. **面部 SDF**：通道语义、头部局部轴、85° 淡出都要逆推；不要早做。
4. **官方 LUT**：LogC 编码 + 1024×32 strip；先自制 LUT，后对齐。
5. **毛发全身体**：overdraw 和维护成本高；只做尾巴/耳朵。
6. **顶点布局扩展**：会碰蒙皮 GPU/CPU 两条路径，务必单独一个里程碑，不要和 toon 材质混在一起。
7. **资产版权**：模型/贴图/官方 LUT 不要提交进仓库；放 `assets/禁止二次配布` 或本地目录。

---

## 12. 建议的第一步

先做 **M0 + M1**：

1. 在 Goonya 里加一盏方向光 + 一张 2048² 阴影图；
2. 用 `toon_skin/cloth/face/eye` 四套 shader 把小刻跑起来；
3. 固定相机/太阳/曝光，和 Blender 手工版做同角度对比图；
4. 确认“单主光 + 冷色阶 + 平脸 + 眼睛 unlit”这套关系在引擎里成立，再往下加描边/后处理/毛发。

这样即使后面毛发/ SDF 卡住，你也已经有一个可用的终末地风角色渲染器了。
