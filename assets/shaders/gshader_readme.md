# GShader 编程指南

`gshader` 是 Goonya 引擎自定义的元着色器（UberShader）格式。一个 `.gshader` 文件会被引擎解析并编译为一对 OpenGL GLSL 着色器（顶点 + 片段），支持预处理指令、自动材质参数块生成、着色器变体等特性。

---

## 1. 基本结构

一个典型的 `gshader` 文件由**预处理指令**和**代码段**组成：

```gshader
#name my_shader                          // 着色器名称
#texture albedo: sampler2D = "buildin:white" // 声明材质纹理及默认纹理
#param tint: vec3 = {1, 1, 1}            // 声明材质参数
#setting cull_mode="back"                // 设置管线状态

#section common
#include "shaders/common.glsl"

VS_OUT_PS_IN VS_OUT
{
    vec2 uv;
} vs_out;

#section vertex

void vert()
{
    vs_out.uv = uv;
    gl_Position = vec4(position, 1.0) * model_matrix * view_perspective_matrix;
}

#section fragment

layout(location = 0) out vec4 out_color;

void frag()
{
    out_color = vec4(texture(albedo, vs_out.uv).rgb * tint, 1.0);
}
```

**关键约定：**
- 你需要在 `vertex` 段定义 `void vert()`，在 `fragment` 段定义 `void frag()`。
- 引擎会自动为你生成 `void main() { vert(); }` / `void main() { frag(); }`。
- 最终编译的目标版本为 **OpenGL 4.4 Core**。

---

## 2. 预处理指令

所有指令均以 `#` 开头，每行一条。

### 2.1 `#name <name>`

声明着色器的显示名称。

```gshader
#name pbr
```

### 2.2 `#texture <name>: <sampler-type> = "<resource>"`

声明**材质纹理**、它在 GLSL 中的采样器类型以及默认资源。引擎会按指令顺序自动生成
`layout(binding = N) uniform <sampler-type> <name>;`，**不需要也不允许**再手写采样器声明。

```gshader
#texture basecolor_texture: sampler2D = "buildin:missing_texture"
#texture normal_texture: sampler2D = "buildin:normal"
#texture basecolor_array: sampler2DArray = "buildin:missing_texture_2d_array"
```

- `<sampler-type>` 必填，必须是合法的 GLSL 采样器类型，例如 `sampler2D`、`samplerCube`、
  `sampler2DArray`，也支持 `isampler*` / `usampler*` / `*Shadow` 变体。
- 纹理单元按 `#texture` 在 `#include` 展开后的出现顺序自动分配，从 **8** 开始（`0..7`
  是引擎纹理的保留单元，见 2.2.1）。指令不接受手写 `binding`，因此不同变体之间不会出现单元不一致的问题。
- 默认资源是**必须**的：材质没有设置这张纹理时就会绑定它，加载失败会在加载时报错。
  默认资源的维度必须与 `<sampler-type>` 一致，否则加载时报错。2D 数组纹理可以使用内置的
  `buildin:missing_texture_2d_array`。
- GLSL 中直接使用这里声明的名字即可；使用未声明的材质纹理会在着色器编译时报错。
- 声明了却在 GLSL 中没有使用则无所谓，编译器会把它优化掉。
- 不支持数组（`sampler2D tex[4]`）：请拆成多个 `#texture` 声明。

#### 2.2.1 引擎纹理

引擎纹理由引擎在渲染每一趟时绑定，与材质无关，**不能也不需要用 `#texture` 声明**（用 `Material::set_texture` 设置引擎纹理会直接报错）。
它们已经声明在 `common.glsl` 里，着色器**直接用名字**即可，不要再声明一遍（重复声明是编译错误）。单元 `0..7` 为引擎保留，材质纹理从 8 开始自动分配。

| 单元 | 名称 | 类型 |
|---|---|---|
| 0 | `brdf_lut` | `sampler2D` |
| 1 | `prefiltered_envmap` | `samplerCube` |
| 2 | `skybox_specular_texture` | `samplerCube` |
| 3 | `camera_depth` | `sampler2D` |

引擎纹理已经声明在 `common.glsl` 里——`include` 了它的着色器（图形着色器和计算着色器都是）直接用名字即可，不要再声明一遍（重复声明是编译错误）。后处理着色器 `include` 的是 `post_process.glsl`（它自带全屏三角形的 `position`/`uv`，与 `common.glsl` 里的顶点属性重名，不能同时包含），它们用不到引擎纹理。

#### 2.2.2 `#image <name>: <image-type> access="<r\|w\|rw>" format="<format>"`

声明直接图像访问。引擎会按指令顺序自动生成
`layout(<format>, binding = N) restrict <access> uniform <image-type> <name>;`。

```gshader
#image output_image: imageCube access="w" format="rgba16f"
#image depth_image: image2D access="rw" format="r32f"
```

- `<image-type>` 必填，例如 `image2D`、`imageCube`、`image2DArray`，也支持 `iimage*` / `uimage*`。
- `access` 映射为 GLSL 访问限定符：`r` → `readonly`，`w` → `writeonly`，`rw` → 不加访问限定符。
  `format` 使用 GLSL 图像格式限定符的名称。**不要再手写图像声明。**
- 图像单元按 `#image` 在 `#include` 展开后的出现顺序自动分配，从 **2** 开始
  （`0..1` 为引擎图像保留，目前没有固定的引擎图像）。
- 图像没有默认值，必须在 `bind()` 之前用 `set_image` 绑定，否则绑定时报错。
- 不支持图像数组（`image2D img[2]`）。

### 2.3 `#param <name>: <type> [= <values>]`

声明材质参数（Material Parameter）。引擎会按**声明顺序**把所有参数收集进同一个 `per_material` std140 Uniform Block，并在编译时插入到 `common` 段的开头。偏移由引擎手动计算，不依赖 OpenGL 反射。

```gshader
#param metallic_factor: float = 1
#param color_tint: vec3 = {1.0, 0.5, 0.2}
#param roughness_factor: float          // 不写默认值，默认为 0
```

- `<type>` 使用 GLSL 类型名。
- `= <values>` 可以省略，省略时参数默认全为 0。
- `<values>` 可以是单个不带大括号的值（如 `1`、`-0.5f`），也可以是大括号包裹的列表（如 `{1, 0, 0}`）。
- 列表按 GLSL 类型构造函数的参数顺序填入；**缺省的值自动补 0**。
- 矩阵按 GLSL 构造函数顺序（列优先）解释。
- 浮点数允许带 GLSL 风格的 `f` 后缀，例如 `0.5f`。
- 同一个着色器内的参数名不能重复，也不能和纹理/图像/引擎纹理重名。
- 材质 JSON 中覆盖参数时使用同样的值格式，类型由着色器中的声明决定。

**支持的类型：**

| gshader 类型 | GLSL 类型 | 示例 |
|---|---|---|
| `int` | `int` | `42` 或 `{42}` |
| `float` | `float` | `0.5` 或 `{0.5}` |
| `vec2` | `vec2` | `{1, 0}` |
| `vec3` | `vec3` | `{1, 1, 1}` |
| `vec4` | `vec4` | `{1, 0, 0, 1}` |
| `mat4` | `mat4` | `{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}` |

> **注意**：`{}` 或不写默认值表示该类型全零。值的数量不能超过该类型的分量数。

### 2.4 `#setting <key>="<value>"`

设置该着色器默认的渲染管线（Pipeline）状态。

| 键 | 可选值 | 说明 |
|---|---|---|
| `depth_test` | `off`, `less`, `less_equal`, `greater`, `greater_equal`, `equal`, `not_equal`, `never`, `always` | 深度测试模式 |
| `cull_mode` | `off`, `front`, `back` | 面剔除模式 |
| `write_mask` | `r`, `g`, `b`, `a`, `d`, `s`, `0` 的组合字符串 | 颜色/深度/模板写入掩码。例如 `d` 表示只写深度，`0` 表示全部不写，`rgba` 表示只写颜色 |
| `render_priority` | 整数 | 渲染优先级，数值小的先绘制。`OPAQUE` 默认为 `1000` |

```gshader
#setting depth_test="less_equal"
#setting cull_mode="off"
#setting write_mask="d"
#setting render_priority="1001"
```

### 2.5 `#global_variant <key>`

声明**全局着色器变体**（Global Variant）。全局变体一旦启用，会影响**所有**使用该着色器的材质。

```gshader
#global_variant GYA_IBL_ENVIRONMENT_LIGHT
#global_variant GYA_FOG_EXP
```

在代码中配合 `#ifdef` 使用：

```glsl
#ifdef GYA_IBL_ENVIRONMENT_LIGHT
    result_color += SpecularIBL(...);
#else
    result_color += ambient_light * albedo;
#endif
```

全局变体由引擎全局状态管理，单个着色器仅声明自己关心哪些全局关键字。

### 2.6 `#local_variant <key1> <key2> ...`

声明**局部着色器变体**（Local Variant）。局部变体按**组**定义，**同一组内同一时刻只能启用一个**。

```gshader
#local_variant _ USE_NORMAL_MAP
#local_variant _ USE_ORM_TEXTURE
```

- `_`（下划线）表示该组的默认状态：**不定义任何宏**。
- 上例中，第一组可选 `无` 或 `USE_NORMAL_MAP`，第二组可选 `无` 或 `USE_ORM_TEXTURE`。

也可以在多选一的场景下省略 `_`：

```gshader
#local_variant HORIZONTAL VERTICAL
```

局部变体针对**单个材质**设置，不会影响其他材质。

> **注意**：同一着色器中，全局变体关键字与局部变体关键字**不可重复**。

### 2.7 `#section <name>`

标记后续代码所属的段。

| 段名 | 说明 |
|---|---|
| `common` | 公共代码，会被同时插入到顶点着色器和片段着色器中 |
| `vertex` | 顶点着色器代码，需包含 `void vert()` |
| `fragment` | 片段着色器代码，需包含 `void frag()` |
| `end` | （可选）显式结束当前段，回到无段状态 |

```gshader
#section common
// 这里放 VS 和 PS 共用的代码

#section vertex
void vert() { ... }

#section fragment
void frag() { ... }
```

### 2.8 `#include "<path>"` / `#include <path>`

包含外部 GLSL 文件，段内或段外都可以使用。`#include` 会先被单独匹配并替换，只替换指令本身：不要求独占一行，也不会吃掉同一行的后续内容。

```gshader
#section common
#include "shaders/common.glsl"

// 行内包含：文件内容直接替换到指令位置
const vec3 colors[2] = {#include "shaders/colors.glsl"};
```

- 搜索路径：
  - `"path"`：先**当前被解析文件所在目录**，再**主 `.gshader` 所在目录**，最后**项目根目录**。
  - `<path>`：只搜索**主 `.gshader` 所在目录**和**项目根目录**，不搜索包含者目录。
- 被包含文件内部可以继续 `#include`（递归包含），同一个文件可以在不同位置被多次包含；被包含文件里的 `#xxx` 指令也会被解析。
- 在段外包含时，插入的裸代码和段外代码一样会被丢弃；被包含文件可以用 `#section` 自行组织内容。
- 出现循环依赖（如 A 包含 B、B 又包含 A）或文件不存在时会直接报错并中止加载。

---

## 3. 代码编写规范

### 3.1 顶点与片段间的数据传递

使用 `VS_OUT_PS_IN` 宏 + `VS_OUT` 接口块（Interface Block）来传递数据：

```glsl
VS_OUT_PS_IN VS_OUT
{
    vec3 world_position;
    vec2 tex_coords;
    flat uint object_id;  // 可以使用 flat, noperspective 等修饰符
} vs_out;
```

- `VS_OUT_PS_IN` 在顶点着色器中被定义为 `out`，在片段着色器中被定义为 `in`。
- 访问时在 VS 中写入 `vs_out.tex_coords = uv;`，在 PS 中读取 `vs_out.tex_coords`。

### 3.2 顶点输入属性

引擎固定了以下顶点属性布局（在 `common.glsl` 或引擎内部已声明）：

| Location | 名称 | 类型 |
|---|---|---|
| 0 | `position` | `vec3` |
| 1 | `normal` | `vec3` |
| 2 | `tangent` | `vec4` |
| 3 | `color` | `vec3` |
| 4 | `uv` | `vec2` |

通常不需要自己再写 `layout(location = N) in ...`，直接 `#include "shaders/common.glsl"` 即可。

### 3.3 内置 Uniform Block

同样由 `common.glsl` 提供：

**`per_frame`（binding = 0）**
**`per_object`（binding = 1）**
```

**`per_material`**
由引擎根据 `#param` 指令**自动生成**，绑定到一个固定 binding 点。开发者**无需手动书写**，只需在代码中直接使用参数名。

材质 sampler 和 image 同样由引擎根据 `#texture` / `#image` 指令自动生成声明并分配单元，
开发者只需在 GLSL 中直接使用声明的名字，不要手写 `uniform sampler*` / `uniform image*`。

### 3.4 变体与条件编译

变体通过宏注入实现。引擎会在编译时把对应的关键字以 `#define KEY` 的形式插入到 `#pragma GYA_INJECT` 的位置。

因此你只需在 GLSL 中使用标准预处理：

```glsl
#ifdef USE_NORMAL_MAP
    // ...
#elif defined(USE_PARALLAX_MAP)
    // ...
#else
    // ...
#endif
```

### 3.5 入口函数

- 顶点着色器入口：**`void vert()`**
- 片段着色器入口：**`void frag()`**

不要自己写 `void main()`，引擎会自动包装。

### 3.6 输出

- 顶点着色器：至少写入 `gl_Position`。
- 片段着色器：使用 `layout(location = 0) out vec4 out_color;` 输出颜色。若需多目标渲染，自行添加更多 `layout(location = N) out ...`。

---

## 4. 编译流程简述

1. **解析**：读取 `.gshader`，按指令提取名称、纹理、图像、参数、变体、管线状态、各段代码。
2. **生成声明**：根据 `#param` 按声明顺序生成 `layout(std140, binding = 3) uniform per_material { ... }`，
   每个成员带显式的 `layout(offset = N)`；根据 `#texture` / `#image`
   生成带 `layout(binding = N)` 的 sampler/image 声明。这些声明一起追加到 `common` 段开头。
3. **组装 VS / PS**：
   - VS = `#version 440 core` + `#define VERTEX_SHADER` + `#pragma GYA_INJECT` + `common` + `vertex` + `void main() { vert(); }`
   - PS = `#version 440 core` + `#define FRAGMENT_SHADER` + `#pragma GYA_INJECT` + `common` + `fragment` + `void main() { frag(); }`
4. **变体编译**：当材质请求某个变体时，引擎把该变体对应的所有宏定义替换掉 `#pragma GYA_INJECT`，再编译成真正的 `GLShader`。

---

## 5. 完整示例

### 5.1 PBR 着色器（`assets/shaders/pbr/pbr.gshader`）

```gshader
#name pbr
#texture basecolor_texture: sampler2D = "buildin:missing_texture"
#texture normal_texture: sampler2D = "buildin:normal"
#texture orm_texture: sampler2D = "buildin:white"

#param metallic_factor: float = {1}
#param roughness_factor: float = {1}

#global_variant GYA_FOG_EXP

#local_variant _ USE_NORMAL_MAP
#local_variant _ USE_ORM_TEXTURE

#section common
#include "shaders/common.glsl"

VS_OUT_PS_IN VS_OUT
{
    vec3 normal;
    vec4 tangent;
    vec3 world_position;
    vec2 tex_coords;
} vs_out;

#section vertex

void vert()
{
    vec4 world_position = vec4(position.xyz, 1.0f) * model_matrix;
    vs_out.world_position = world_position.xyz / world_position.w;
    vs_out.normal = normal * normal_matrix;
    vs_out.tangent = vec4(tangent.xyz * mat3(model_matrix), tangent.w);
    vs_out.tex_coords = uv;

    gl_Position = world_position * view_perspective_matrix;
}

#section fragment

layout(location = 0) out vec4 out_color;

vec3 caculate_normal(){
    const vec3 normal = normalize(vs_out.normal);
#ifdef USE_NORMAL_MAP
    const vec3 tangent = normalize(vs_out.tangent.xyz - normal * dot(normal, vs_out.tangent.xyz));
    const vec3 bitangent = cross(normal, tangent) * vs_out.tangent.w;
    vec3 h = texture(normal_texture, vs_out.tex_coords).xyz * 2 - 1;
    vec3 world_normal = normalize(tangent * h.x + bitangent * h.y + normal * h.z);
#else
    vec3 world_normal = normal;
#endif
    return world_normal;
}

void frag()
{
    // ... PBR 计算 ...
    out_color = vec4(result_color, 1.0f);
}
```

### 5.2 后处理着色器（`assets/shaders/post_process/basic.gshader`）

```gshader
#name basic_post_process
#setting depth_test="off"
#setting cull_mode="off"

#texture source: sampler2D = "buildin:missing_texture"
#texture bloom: sampler2D = "buildin:missing_texture"

#local_variant _ BLOOM

#section common
#include "post_process.glsl"

VS_OUT_PS_IN VS_OUT
{
    vec2 uv;
} vs_out;

#section vertex

void vert()
{
    vs_out.uv = uv[index[gl_VertexID]];
    gl_Position = vec4(position[index[gl_VertexID]], 1.0f);
}

#section fragment

layout(location = 0) out vec4 out_color;

void frag()
{
    vec3 pixel = textureLod(source, vs_out.uv, 0).rgb;
#if defined(BLOOM)
    vec3 bloom_pixel = textureLod(bloom, vs_out.uv, 0).rgb;
    pixel = 1 - (1 - pixel) * (1 - bloom_pixel);
#endif
    out_color = vec4(pow(pixel, vec3(1 / 2.2)), 1.0f);
}
```

---

## 6. 常见问题

**Q1：为什么我不能在 `#section` 外面写 `#version`？**
> 引擎已经自动注入 `#version 440 core`。若写了自定义的 `#version`，解析器会将其视为未知指令并报错（除非它位于某段内部）。

**Q2：为什么纹理/图像声明了却编译失败或绑错？**
> 现在绑定由引擎按 `#texture` / `#image` 的顺序自动分配，不要再手写 `layout(binding = ...)`。
> 若编译失败，检查：
> 1. `#texture` 中的类型与 GLSL 中使用的名字一致，且没有在 GLSL 里重复声明。
> 2. `#texture` 的默认纹理维度与 sampler 类型一致（2D 数组请用 `buildin:missing_texture_2d_array`）。
> 3. 图像必须在 `bind()` 前用 `set_image` 设置。

**Q3：局部变体的 `_` 是什么意思？**
> 表示该组的默认分支：**不定义任何宏**。例如 `#local_variant _ USE_NORMAL_MAP` 表示这一组有两种可能：普通状态（无宏）或启用法线贴图（定义 `USE_NORMAL_MAP`）。

**Q4：如何调试生成的 GLSL？**
> 目前引擎没有直接输出生成后 GLSL 的接口。如果着色器编译失败，通常会在日志中输出错误信息和对应的源码片段。可以通过断点或临时日志在 `GLShader.cpp` / `UberShader.cpp` 中查看最终生成的字符串。

---

*本文档基于 Goonya 引擎当前实现编写，如有引擎更新导致行为变化，请以代码为准。*
