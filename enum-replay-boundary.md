# glbinding 枚举/位掩码文本记录与无损回放边界分析

- 分析对象：本仓库（glbinding，分支 `task/443`，HEAD `4b9c218`，生成代码对应 `GL_REVISION = 20260804`，见 `source/glbinding-aux/source/glrevision.h`）
- 分析链路：参数数值（`Value<T>` / 类型化枚举）→ 诊断文本（`operator<<` / `aux::logging` 日志行）→ 接入方解析（`Meta::getEnum` / `Meta::getBitfield` / `Meta::getBoolean`）
- 结论一句话：**现有文本格式能无损恢复大部分数值（numeric value），但在"符号身份、参数类别（category）、位掩码类型、未知值、空值、浮点与字符串内容"六个维度存在结构性信息损失；把库输出文本直接当作回放输入，数值回放大体可行，语义（原始渲染调用含义）回放不成立。**

---

## 1. 链路涉及的实际代码

| 环节 | 代码位置 | 作用 |
|---|---|---|
| 参数捕获 | `source/glbinding/include/glbinding/Function.inl:48-90`（`FunctionHelper::call`） | 仅当 `CallbackMask::Parameters` 启用时 `createValues(...)` 保存实参；`Logging` 单独启用时参数向量为空 |
| 值包装 | `source/glbinding/include/glbinding/Value.inl:57-69` | `Value<T>` 只保存一份按实参静态类型 `T` 的副本 |
| 日志行格式 | `source/glbinding-aux/source/logging.cpp:54-93`（`operator<<(FunctionCall*)`） | `时间戳 函数名(参数0, 参数1, ...) -> 返回值` |
| GLenum 文本化 | `source/glbinding-aux/source/types_to_string.cpp:18-33` | 调 `Meta::getStrings(value)`，**输出全部别名，以 ` | ` 连接** |
| 位掩码文本化 | `source/glbinding-aux/source/types_to_string_private.h:16-51`（`bitfieldString<T>`） | 逐位（bit 0→31）查该掩码类型的符号表；查不到的位输出 `1 << i`；值为 0 时输出**空串** |
| 单符号名查询 | `source/glbinding-aux/source/Meta.cpp:158-176`（`getString(GLenum)`） | 在 `multimap` 的 equal_range 中取**名字最短者**；等长时保留遍历到的第一个 |
| 全部别名查询 | `source/glbinding-aux/source/Meta.cpp:178-190`（`getStrings(GLenum)`） | 返回 equal_range 全部名字 |
| 反向解析 | `source/glbinding-aux/source/Meta.cpp:204-240` | `getBitfield` 失败返回 `(GLbitfield)-1 = 0xFFFFFFFF`；`getEnum` 失败返回 `(GLenum)0xFFFFFFFF`；`getBoolean` 失败返回 `(GLboolean)-1 = 0xFF` |
| 生成的映射数据 | `Meta_StringsByEnum.cpp`（4985 条枚举名，multimap）、`Meta_EnumsByString.cpp`（4990 条，27 个首字母分桶 unordered_map）、`Meta_StringsByBitfield.cpp` / `Meta_BitfieldsByString.cpp`、`Meta_StringsByBoolean.cpp` | gl.xml 生成，随库版本固定 |

日志行精确格式（`logging.cpp:73-90`）：

```
YYYY-mm-dd_HH-MM-SS:mmm:uuu glFuncName(arg0, arg1) -> ret\n
```

- 参数间分隔符是 `", "`；枚举别名与位掩码位之间的分隔符也是 `" | "`（同一字面量，见 `types_to_string.cpp:30` 与 `types_to_string_private.h:35`）。
- 时间戳与函数名之间是一个空格；无参数数量、无参数类型、无字段引号/转义约定（除 `char*` 外包一层 `"`）。

---

## 2. 数值 → 诊断文本：各类型的实际转换规则（源码已证实）

### 2.1 GLenum：输出"全部别名"，不是单名

`operator<<(GLenum)`（types_to_string.cpp:18-33）调用的是 **`getStrings`（复数）**：

```cpp
const auto strings = Meta::getStrings(value);
if (strings.size() == 0) return stream;        // 未知值：什么都不输出
stream << strings[0];
for (...) stream << " | " << strings[i];
```

而 `Meta::getString`（单数，最短名）只被 GLboolean、GLextension 和各 bitfield 的逐位查询使用，**不用于日志里的 GLenum 参数**。

仓库生成头文件 `source/glbinding/include/glbinding/gl/enum.h` 的实测统计（对 4985 条枚举名的静态解析，脚本见附录 A）：

- 不同数值仅 **3724** 个；**980 个数值对应多个符号名**，涉及 2241 个枚举名；
- 其中 **505 个数值的别名跨越两个以上参数类别**（enum.h 中 `// CategoryName` 注释分组，如 `PrimitiveType`、`ErrorCode`、`BlendingFactor`）。

典型实测（本机编译运行，见第 5 节）：

| 数值 | 日志实际文本 |
|---|---|
| `0x0000` | `GL_CLOSE_PATH_NV \| GL_LAYOUT_DEFAULT_INTEL \| GL_NO_ERROR \| GL_NONE \| GL_POINTS \| GL_TERMINATE_SEQUENCE_COMMAND_NV \| GL_ZERO`（7 个别名，7 个类别） |
| `0x140E` | `GL_INT64_ARB \| GL_INT64_NV` |
| `0x77777777`（未知） | 空串（`stream` 原样返回，零字符） |

### 2.2 类型化位掩码（21 个 `enum class ...Mask`）：逐位分解，且按掩码类型查表

`bitfieldString<T>`（types_to_string_private.h:16-51）的规则可逐字复算：

1. 把值转成 32 位 bitset，从 bit 0 扫到 bit 31；
2. 每个置位 bit 构造 `bit = 1 << i`，调用 **该类型 T 自己的** `Meta::getString(T(bit))`；
3. 查到符号 → 输出符号名；查不到 → 输出字面量 `1 << i`；
4. 位与位之间 ` | ` 连接；**没有任何置位 bit（值 0）→ 返回空字符串**。

实测：

| 输入 | 日志文本 |
|---|---|
| `ClearBufferMask(0x4100)` | `GL_DEPTH_BUFFER_BIT \| GL_COLOR_BUFFER_BIT`（低位在前） |
| `ClearBufferMask(0x80000000)` | `1 << 31` |
| `ClearBufferMask(0)` | `''`（空串） |
| `MemoryBarrierMask(0xFFFFFFFF)` | 16 个已知位名 + `1 << 16` … `1 << 31`（逐位展开，**不输出**聚合常量名 `GL_ALL_BARRIER_BITS`） |
| `AttribMask(0xFFFFFFFF)`（即 `GL_ALL_ATTRIB_BITS`） | 20 个已知位名 + 12 个 `1 << i`，同样不保留聚合名 |

关键结构性事实：**聚合位常量（`GL_ALL_ATTRIB_BITS`、`GL_ALL_BARRIER_BITS`、`GL_ALL_SHADER_BITS`、`GL_CLIENT_ALL_ATTRIB_BITS`，值均含 `0xFFFFFFFF`）在文本化时被拆成逐位列表，原始写法（是"一个全位常量"还是"逐位 OR 出来的表达式"）无法从文本区分。**

同值异名在单个掩码类型内也存在，`unordered_map` 重复键保留首个插入项（生成文件按符号名字母序排列），实测：

- `AttribMask(0x20000000)` → `GL_MULTISAMPLE_BIT`（`_ARB/_EXT/_3DFX` 三个别名被折叠，首插入者胜）；
- `PerformanceQueryCapsMaskINTEL(0)`：`bitfield.h:242-247` 中该枚举把 `GL_PERFQUERY_SINGLE_CONTEXT_INTEL` 列在 `GL_NONE_BIT` 之前，二者数值都是 0；生成的 `Meta_StringsByPerformanceQueryCapsMaskINTEL`（Meta_StringsByBitfield.cpp:227-229）先插入 `GL_NONE_BIT` 键，第二个同键写入对 unordered_map 无效，因此实测输出为**空串而非 `GL_PERFQUERY_SINGLE_CONTEXT_INTEL`**。即"0 在这个类别里表示 SINGLE_CONTEXT"的类别语义在文本中消失。

### 2.3 裸 `GLbitfield`（`unsigned int`）参数：按十进制整数输出

有 **19 个 Binding 的形参是裸 `GLbitfield`**（如 `Binding::FenceSync`、`Binding::WaitSync`、`Binding::MapTexture2DINTEL`，见 `Binding_objects_*.cpp`）。`GLbitfield = unsigned int`（types.h:34），没有对应的 bitfield `operator<<` 特化，走通用 `Value<T>`（types_to_string.inl:13-18）的 `stream << value`，实测：

- `0x4100` → 文本 `16640`（十进制，无前缀）；
- `0xFFFFFFFF` → `4294967295`。

这类参数的位语义在日志里完全不出现符号名，接入方必须自行知道它是 bitfield 并按十进制解析。

### 2.4 GLboolean：只认识 0/1，其余字节变空串

`Meta_StringsByBoolean` 只有 `GL_FALSE(0)`、`GL_TRUE(1)` 两项。`GLboolean` 是 8 位 `Boolean8`，实测：

- `GLboolean(2)` → `getString` 返回空串引用，`operator<<` 输出空串；
- 驱动返回非 0/1 字节（规范上 GLboolean 只有 0/1，但内存损坏/错误封装可能产生其它值）时，该信息**静默丢失且与"空参数"不可区分**。

### 2.5 数值、指针、字符串的附加损失（实测）

| 类型 | 规则 | 实测损失 |
|---|---|---|
| `float`/`double` | 默认 ostream 精度 6 位有效数字 | `1.0f/3` → `0.333333`，回读 `0x1.55553ep-2` ≠ 原 `0x1.555556p-2`（逐字节不等）；`1234567.0f` → `1.23457e+06` |
| 浮点特殊值 | 默认流 | `nan`、`inf`（文本可辨识，但回放侧需自行映射回 NaN/Inf） |
| 有符号/无符号整数 | 十进制 | `-1` 与 `4294967295` 按 C++ 静态类型分别输出；日志不含类型，跨宽度重解析有歧义 |
| 任意指针 `T*` | `std::hex << 地址 << std::dec`（types_to_string.inl:21-26），nullptr → `0` | 只记录地址，**指向的缓冲区内容（顶点数据、像素、uniform 数组等）全部不记录** |
| `const char*`/`GLchar*`/`GLubyte*` | `wrapString`：`"内容"`，nullptr → `"nullptr"`（types_to_string_private.cpp:11-18） | **无转义**：实测含 `"` 和换行的字符串输出为 `"a"b␊c"`，引号与换行直接破坏行格式，简单 CSV/行解析器会错列 |
| `GLenum*` 等类型化指针 | 走指针通用模板 | 同样只有地址，无数组元素 |

---

## 3. 诊断文本 → 解析结果：反向 API 的可复算返回值

### 3.1 `Meta::getEnum(const std::string&)`（Meta.cpp:223-240）

- 按首字母分桶（`alphabeticalGroupIndex`，跳过 `GL_` 三字符前缀；非 A–Z 落桶 0），在 `unordered_map<string, GLenum>` 中精确匹配整串；
- 命中 → 返回该数值；未命中 → `static_cast<GLenum>(0xFFFFFFFF)`；
- 分桶下标越界（字符串短于 4 字符等）→ 同样返回 `0xFFFFFFFF`。

可复算实测：

| 输入 | 返回值 |
|---|---|
| `"GL_ZERO"` | `0x00000000` |
| `"GL_NOT_A_SYMBOL"` | `0xFFFFFFFF` |
| `"GL_INT64_ARB \| GL_INT64_NV"`（即日志对 0x140E 的原样输出） | `0xFFFFFFFF`（**整串匹配，库不做 ` | ` 拆分**） |

`Meta_EnumsByString` 中 4990 个键无重复字符串键（静态解析确认），因此**单符号名 → 数值是函数式映射**；但它是多对一的：`GL_INT64_ARB` 与 `GL_INT64_NV` 都映射到 `0x140E`。

### 3.2 `Meta::getBitfield(const std::string&)`（Meta.cpp:204-221）

- 同一套分桶 + 全局（不分掩码类型）的 `unordered_map<string, GLbitfield>`；
- 未命中 → `0xFFFFFFFF`。

可复算实测：

| 输入 | 返回值 | 说明 |
|---|---|---|
| `"GL_MAP_READ_BIT"` | `0x1` | 全局表里同名只存一份数值；该名字同时属于 `BufferStorageMask` 与 `MapBufferAccessMask`，**类型信息无法恢复** |
| `"GL_DEPTH_BUFFER_BIT \| GL_COLOR_BUFFER_BIT"`（日志原样复合文本） | `0xFFFFFFFF` | 不支持复合表达式解析 |
| `"1 << 31"`（库自己生成的未知位文本） | `0xFFFFFFFF` | 库不解析自家的兜底语法 |
| `"GL_ALL_BARRIER_BITS"` | `0xFFFFFFFF` | 与失败哨兵同值，**调用方无法区分"解析失败"与"真实全位"** |

`0xFFFFFFFF` 同时是真实常量（`MemoryBarrierMask::GL_ALL_BARRIER_BITS`、`UseProgramStageMask::GL_ALL_SHADER_BITS`，bitfield.h:189,285）和失败返回值——这是反向 API 的哨兵冲突。

### 3.3 `Meta::getBoolean`（Meta.cpp:146-156）

- 命中 `GL_FALSE/GL_TRUE` → 0/1；否则返回 `(GLboolean)-1 = 0xFF`。

### 3.4 库不提供日志行解析器

全仓库搜索确认：`getEnum/getBitfield` 的库内唯一消费者是命令行工具 `source/tools/glisdeprecated/main.cpp:46-53`（单 token 查询）；**没有任何把 `logging.cpp` 产出的整行/参数列表/` | ` 复合文本还原成数值的代码**。接入方必须自建分词与 OR 求和逻辑，而分词首先要面对第 2.5 节的无转义字符串问题。

---

## 4. 端到端回放矩阵：可恢复信息 vs 已丢失信息

设回放输入为日志文本，接入方可用的库侧原语仅 `Meta::getEnum / getBitfield / getBoolean`（外加自建的整数/浮点/字符串解析）。

| # | 场景（原始调用含义） | 日志文本 | 接入方可恢复 | 不可恢复（已丢失） |
|---|---|---|---|---|
| 1 | 单类别、唯一符号的枚举，如 `glEnable(GL_DEPTH_TEST)` | `GL_DEPTH_TEST` | 数值 `0x0B71`，按函数签名可还原调用 | — |
| 2 | 同值多别名枚举，如参数实际传 `GL_INT64_ARB`(0x140E) | `GL_INT64_ARB \| GL_INT64_NV` | 数值 0x140E（取任一 token 解析即可） | **调用方到底传了哪个符号名（ARB 还是 NV）**；且整串直接喂 `getEnum` 会得到 0xFFFFFFFF，必须先拆 token |
| 3 | 同值跨类别，如 `glDrawArrays(GL_POINTS,0,4)` 中 `GL_POINTS=0` | 7 个别名的 ` | ` 长串 | 数值 0 | **参数类别**（PrimitiveType / ErrorCode / BlendingFactor…）；脱离函数名+形参位置无法知道 0 表示"点图元"而非 `GL_NO_ERROR` |
| 4 | 未知枚举值（驱动新扩展、损坏值），如 0x77777777 | **空串** | 无 | **数值本身丢失**；且空串与"位掩码 0"、"GLboolean 非 0/1"、空参数在文本上同形 |
| 5 | 类型化掩码复合值，如 `glClear(COLOR\|DEPTH)` = 0x4100 | `GL_DEPTH_BUFFER_BIT \| GL_COLOR_BUFFER_BIT` | 逐 token `getBitfield` 后按位 OR 可还原 0x4100（需自建解析） | 掩码 C++ 类型（ClearBufferMask vs AttribMask，二者共享位名）；聚合常量写法 |
| 6 | 掩码含本类型未知位，如 ClearBufferMask bit31 | `1 << 31` | 数值位（按文本计算 1<<31，需自建解析） | 该位的符号名（库本来就不知道） |
| 7 | 掩码值 0，如 `glClear(0)` | 空串 | 结合函数签名可推断为 0 | 与场景 4/8 的空串无法仅靠文本区分 |
| 8 | `GLboolean(2)` 等非规范字节 | 空串 | 无 | 字节值丢失 |
| 9 | 裸 `GLbitfield` 形参（19 个函数），如 `glFenceSync(...,0x1)` | `1`（十进制） | 数值（按 unsigned 解析） | 它是位掩码这一性质及位名；不看函数签名会当成普通整数 |
| 10 | 解析失败 | — | `getEnum/getBitfield` 返回 0xFFFFFFFF | 无法区分失败与真实 0xFFFFFFFF（哨兵冲突） |
| 11 | 任意指针/缓冲区参数（VBO 数据、`glShaderSource` 长度数组等） | 十六进制地址 / `0` | 地址数值（回放进程中无意义） | **全部缓冲区内容**——这是最大的一类损失，任何纯文本日志方案都无法回放含数据的调用 |
| 12 | float/double 参数 | 6 位有效数字十进制 | 近似值 | 精确位模式（实测 1/3f 回读逐字节不等） |
| 13 | 含 `"`、换行的字符串参数（shader 源码、debug message） | 无转义内嵌 | 仅在自建容错解析器下部分恢复 | 行/列边界被破坏，无库侧约定可循 |
| 14 | 返回值 | ` -> x` | 同参数的类型化规则 | 仅当 `CallbackMask::ReturnValue` 启用才存在；未启用时整段缺失 |
| 15 | 参数本身 | `(...)` 内列表 | — | 仅当 `CallbackMask::Parameters` 启用才捕获（Function.inl:52-55）；`aux::start()` 内部会加 `Timestamp|Logging`，参数掩码需调用方自行添加（cubescape-log/main.cpp:104 示范） |

### 4.1 数值可逆性的精确边界

- **数值层面可逆**（前提：接入方按函数签名知道每个形参的类别，并自建 ` | ` 拆分/OR、`1 << i` 求值、十进制/浮点解析）：
  - 所有"已知单符号枚举"；
  - 所有"已知位组成的类型化掩码"（逐 token OR 与原值恒等，因为 `bitfieldString` 是 bit 0→31 的完备分解）；
  - 裸 GLbitfield 的数值（十进制无损）；
  - 整数、GLuint 句柄；
  - 0 值（空串结合签名推断）。
- **数值层面不可逆**：
  - 未知枚举（空串，场景 4）；
  - 非 0/1 的 GLboolean（场景 8）；
  - 浮点精确位模式（场景 12）；
  - 指针指向的数据（场景 11）；
  - 被无转义字符破坏行结构后无法可靠切分的参数（场景 13）。
- **语义层面（原始渲染调用含义）即使数值可逆也不可逆**：
  - 符号身份（别名选择，场景 2）；
  - 参数类别（场景 3，505 个跨类别同值枚举）；
  - 掩码的 C++ 类型（9 个跨类型共享位名，如 `GL_DEPTH_BUFFER_BIT` 同属 AttribMask/ClearBufferMask）；
  - 聚合位常量 vs 逐位 OR 的写法；
  - 指针参数所承载的数据语义。

---

## 5. 证据分级

### 5.1 源码已证实（静态可读，不依赖运行）

1. 日志 GLenum 走 `getStrings` 全别名 + ` | ` 连接，未知值输出空串（types_to_string.cpp:18-33）。
2. 位掩码逐位分解、未知位 `1 << i`、零值空串（types_to_string_private.h:16-51）。
3. `getString(GLenum)` 取最短名、等长保留首个（Meta.cpp:158-176）；日志不使用它。
4. 反向解析的三个失败哨兵：0xFFFFFFFF / 0xFFFFFFFF / 0xFF（Meta.cpp:146-156, 204-240）。
5. 裸 GLbitfield 走通用整数 `operator<<`（types_to_string.inl:13-18；types.h:34；19 个 Binding 实测计数）。
6. 字符串无转义、nullptr 特判（types_to_string_private.cpp:11-18）。
7. 参数/返回值捕获受 CallbackMask 门控（Function.inl:52-55, 69-72）。
8. 枚举同值异名的规模：4985 名 / 3724 值 / 980 组重复 / 505 组跨类别（对生成头文件的静态统计，可复算脚本见附录 A）。
9. `0xFFFFFFFF` 既是失败哨兵又是真实位常量（bitfield.h:189,285 与 Meta.cpp:209,220 对照）。
10. 库内无日志解析器（全仓库 grep 确认，仅 glisdeprecated 做单 token 查询）。

### 5.2 已取得运行证据（本机 g++ 13.3 / C++17 静态编译，无 GL 上下文）

用编译产物（`-DOPTION_BUILD_TOOLS=OFF -DOPTION_BUILD_EXAMPLES=OFF -DOPTION_BUILD_TESTS=OFF` 静态库）运行三个探针，结果与源码推断一致，关键记录：

- `0x77777777 → ''`（长度 0）；`0x140E → 'GL_INT64_ARB | GL_INT64_NV'`，`getEnum` 任一名均回 0x140E；
- `getString(0x140E) = GL_INT64_NV`（11 字符，短于 ARB 的 12 字符——并非平局，源码 `>` 严格比较的行为与实测自洽）；`getString(0) = GL_NONE`（7 字符，与 `GL_ZERO` 等长，生成表按字母序 `GL_NONE` 在 `GL_ZERO` 前，首个胜出）；
- `getEnum("GL_NOT_A_SYMBOL") = 0xffffffff`；`getBitfield("GL_ALL_BARRIER_BITS") = 0xffffffff`（哨兵冲突实测成立）；
- `getBitfield("GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT") = 0xffffffff`、`getBitfield("1 << 31") = 0xffffffff`（库不解析复合文本与自家兜底语法）；
- `MemoryBarrierMask(0xFFFFFFFF)` 展开为 16 名 + 16 个 `1 << i`；`AttribMask(0x20000000) → GL_MULTISAMPLE_BIT`；`PerformanceQueryCapsMaskINTEL(0) → ''`；
- `GLboolean(2) → ''`，`getBoolean("GL_MAYBE") = 0xff`；
- 裸 `GLbitfield 0x4100 → '16640'`；
- 浮点 `1.0f/3 → '0.333333'`，回读与原值 hexfloat 不同、`memcmp` 不等；`nan`/`inf` 原样文本；
- 字符串 `"a\"b\nc"` 输出跨行、内含未转义引号；nullptr 指针输出 `0`。

探针与复现命令见附录 A。

### 5.3 仍需运行证据 / 只能结合接入方环境判断的部分

1. **真实驱动产生的未知枚举/未知位实际出现频率**：本环境无 GL 上下文，未跑真实渲染；场景 4/6 的发生率取决于驱动版本与 gl.xml 修订（`GL_REVISION=20260804`）的差距，需在目标驱动上用 `aux::start()` 采日志统计空串参数数量。
2. **多线程日志行的原子性**：`logging.cpp` 写线程单线程消费 RingBuffer（g_buffer，5000 条），行内 `operator<<` 多次流插入在写线程内完成，理论上不交错；但 RingBuffer 满时 `log()` 自旋 1ms 等待（logging.cpp:157-161）可能造成调用线程阻塞与时序失真——需压测确认。
3. **时间戳的回放可用性**：日志时间是 `system_clock` 本地时间（logging.cpp:69-73），不含时区/单调时钟信息，跨时区采集的回放排序需接入方自行归一化。
4. **接入方回放器的实际解析容错**：第 4 节矩阵假设接入方按函数签名分派类别；若接入方仅做无签名的纯文本 token 映射，场景 3/5/9 的歧义会直接变成错误调用，需在接入方代码中验证。
5. **`std::multimap`/`unordered_map` 等长平局的可移植性**：`getString` 等长取首依赖生成表的排列（当前生成器按字母序）；换 gl.xml 版本重新生成后，最短名平局的具体选择可能变化（实测当前有 36 组等长最短名），跨版本日志混读需锁定 `GL_REVISION`。

---

## 6. 兼容现有格式的记录方案（保留原始渲染调用含义）

设计约束：`logging.cpp` 的行格式已被现有工具链消费，不能直接改语义；目标是**新增一条并行的、机器可回放的记录通道**，文本日志保留作人类诊断。

### 6.1 方案 A（推荐）：旁路结构化记录，数值 + 类别双写

在 `FunctionHelper::call`（Function.inl）已捕获 `FunctionCall` 的基础上，接入方注册自己的 `After` 回调（不改动 aux 文本日志），对每个参数输出三元组：

```
<函数名>#<参数序号>:<类型标签>:<原始数值>[ <符号名候选>]
```

示例（对照现有文本行）：

```
# 现有人类可读行（保持不变）
2026-... glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT)
# 新增机器可读行
glClear#0:ClearBufferMask:u32:0x00004100:GL_DEPTH_BUFFER_BIT|GL_COLOR_BUFFER_BIT
glDrawArrays#0:GLenum(PrimitiveType):u32:0x00000000:GL_POINTS
glFenceSync#1:GLbitfield:u32:0x00000001:
glUniform1f#1:f32:0x3f2aaaab:0.6666667
```

要点：

1. **原始数值始终以固定宽度十六进制落盘**（u32/u64），它是唯一权威回放源；符号名降级为注释性后缀，解析失败也不影响数值回放。这一条直接消灭场景 4/8/10 的全部哨兵与空串歧义。
2. **类型标签来自 Binding 的编译期形参类型**（`Function<R, Args...>` 已经知道每个 `Args`），类别随记录一起保存，消灭场景 3/5/9 的类别歧义；掩码类型（ClearBufferMask 等）写全限定名。
3. **浮点保存 IEEE-754 位模式**（hex 或 base64），十进制文本仅作注释，消灭场景 12。
4. **枚举别名只写"调用点实际可判定的符号"**：库在调用点只有数值、没有源码级符号身份，因此诚实的做法是写数值 + `getStrings` 全别名列表；符号身份在数值进库前就已不可得（见 6.3 责任边界），不应在记录格式里假装可恢复。
5. **指针参数写地址 + 长度 + 内容快照**（对 `const void* data + GLsizeiptr size` 这类成对形参按函数签名关联），以十六进制块或 base64 内嵌；无长度信息的指针（如 `glGet*` 输出参数）标记为 `out-only`，回放时跳过。这是场景 11 的唯一解。
6. **字符串参数引入显式转义**（`"`→`\"`、换行→`\n`、`\`→`\\`）并加长度前缀，消灭场景 13。
7. 记录头写入 `GL_REVISION`、库版本、指针宽度、时间戳时区，解决 5.3-5 的跨版本问题。

### 6.2 方案 B（最小改动，兼容纯文本消费方）：增强现有行而不破坏分词

若不能新增通道，仅在库内做两处低风险增强（旧解析器忽略不认识的部分即可）：

1. **未知值不再输出空串，输出数值兜底**：在 `operator<<(GLenum)` 的 `strings.size()==0` 分支输出 `0x%08X`；在 `bitfieldString` 零值分支输出 `0x0`；`GLboolean` 同理输出数值。配合在反向 API 增加 `getEnumHex`/十六进制前缀识别，即可闭合场景 4/7/8。
2. **复合文本提供官方解析器**：在 aux 新增 `parseBitfield(string)`（按 ` | ` 拆 token，识别符号名走 `getBitfield`、识别 `1 << n` 移位求和、识别 `0x` 十六进制），并保证 `bitfieldString` 与 `parseBitfield` 互为逆函数；`getBitfield` 增加输出参数或 `std::optional` 版本以消除 0xFFFFFFFF 哨兵冲突。
3. 字符串包装改为带转义版本（`wrapString` 集中一处，types_to_string_private.cpp:11-18，改动面小）。

方案 B 仍无法恢复类别与缓冲区内容，只能保证"数值不丢"，适用于接入方已持有函数签名表、仅缺健壮解析的场景。

### 6.3 必须由接入方在库外解决的部分（库边界之外）

- **调用点符号身份**：应用源码里写的是 `GL_INT64_ARB` 还是 `GL_INT64_NV`，在函数调用边界上已归约为同一个整数，glbinding 在形参位置拿不到源码 token。要保留它，接入方需在自己的渲染抽象层（RAII wrapper / 命令录制层）记录符号名，或编译期用 `__PRETTY_FUNCTION__`/常量表达式捕获，这不是运行期 binding 能反推的信息。
- **缓冲区内容的生命周期**：库只在调用瞬间看到指针；快照必须在调用点同步完成，接入方负责内存所有权与快照体积控制。
- **回放环境的对象句柄映射**：日志里的 GLuint 句柄是录制进程的命名空间，回放进程需接入方维护句柄重映射表，库不提供此状态。
- **函数签名/类别表**：`gl.xml` 派生的"函数→形参类型"表（生成器已有全部信息，建议作为方案 A 的随库数据发布）由接入方在回放时分派使用。

### 6.4 责任划分清单

| 责任 | glbinding 库侧 | 接入方（回放系统） |
|---|---|---|
| 按编译期实参类型无损捕获数值 | **应**：提供方案 A 的类型标签 + 十六进制数值回调（Binding 已具备类型信息，改动集中在 Function.inl/新增 serializer） | 消费结构化记录，按类型标签而非文本猜测解析 |
| 枚举别名全集与 gl.xml 修订 | 已提供 `getStrings` 与 `GL_REVISION`；**应**保证跨修订的数值表稳定可查 | 锁定录制/回放两端的 GL_REVISION，保存别名表版本 |
| 未知值/零值/异常 boolean 不静默丢失 | **应**：方案 B 的数值兜底输出 + 无哨兵冲突的解析 API | 对兜底数值按原始 u32 回放，不强制要求符号名 |
| 位掩码复合文本的逆解析 | **应**：提供官方 parseBitfield 并与 bitfieldString 互逆 | 不再手写 ` | ` 拆分与 `1 << i` 求值 |
| 浮点精确性 | **应**：结构化通道给位模式 | 回放时按位模式 `memcpy` 还原，禁止经十进制中转 |
| 指针/缓冲区内容 | 库边界外，无法承担 | 在调用层做带长度的内容快照与 out-only 标注 |
| 字符串转义 | **应**：`wrapString` 增加转义（单点修改） | 按长度前缀+转义规则解码 |
| 调用点符号身份、句柄重映射、时序/时区归一 | 不可承担 | 接入方渲染抽象层与回放器负责 |
| 人类诊断可读性 | 现有文本日志原样保留（方案 A/B 均不删除） | 诊断场景继续读文本行，回放场景读结构化通道 |

---

## 附录 A：复算方法

静态统计（无需编译，Python 3，`-I` 隔离模式）：

- 脚本：`/tmp/enum_analysis/analyze.py`（enum.h/bitfield.h 解析，输出 4985/3724/980/505 等统计）、`/tmp/enum_analysis/roundtrip.py`（映射表往返模拟）。
- 关键数字复算入口：枚举条目正则 `^\s*(GL_\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)\s*,`，类别取条目上方最近的 `// (\w+)` 注释。

运行证据（无 GL 上下文，仅链接 Meta/ostream 代码）：

```bash
cmake <repo> -DOPTION_BUILD_TOOLS=OFF -DOPTION_BUILD_EXAMPLES=OFF \
             -DOPTION_BUILD_TESTS=OFF -DOPTION_USE_GIT_INFORMATION=OFF \
             -DBUILD_SHARED_LIBS=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build . -j
g++ -std=c++17 \
    -I<repo>/source/glbinding/include -I<repo>/source/glbinding-aux/include \
    -I<build>/source/glbinding/include -I<build>/source/glbinding-aux/include \
    -I<repo>/source/3rdparty \
    runtime_probe.cpp <build>/libglbinding-aux.a <build>/libglbinding.a -lpthread -ldl -o runtime_probe
./runtime_probe    # 另：format_probe（数值/字符串/指针）、tie_probe（最短名规则）、bf_probe（位掩码）
```

探针源码位于 `/tmp/enum_analysis/{runtime_probe,format_probe,tie_probe,bf_probe}.cpp`，第 5.2 节所有实测输出均可由上述命令原样复现。
