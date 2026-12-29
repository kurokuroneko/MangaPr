# 给第三方 GUI 作者的接入指南

适用于 MangaPr CLI v0.3.1，协议 1，Schema 1.5.0。只需要解压后的 CLI 和 DLL。下面用包内样书从零开始，所有命令以解压目录为工作目录。接口也适用于桌面插件、脚本和 LLM 工具。

| 想做什么 | 从这里开始 |
|---|---|
| 启动进程、加载原稿、编辑、导出、处理错误 | [通信和全部 11 条命令](API.md) |
| 多本书共用原纸、展示裁切顺序 | [多书合版](API.md#11--gang) · [两本样书](../examples/gang-books.json) · [共享库存](../examples/gang-stocks.json) · [合版工程](../examples/contract/gang.mangapr) |
| 画正背面、跨页、独立折页与装订动画 | [坐标和渲染](Rendering.md) |
| 保存工程、补印和续打 | [工程格式与打印状态](Projects.md) |
| 做打印机配置、校准和预检 | [校准向导](../README.md#打印机校准) · [兼容性](../README.md#打印机兼容性检查) |
| 兼容旧版、升级和维护发布 | [版本与能力探测](Versioning.md) · [更新记录](../CHANGELOG.md) |

## 五分钟跑通一条打印链路

在 PowerShell 中执行。先用可写的空目录存放输出，重跑时换一个文件名。

```powershell
$cli = (Resolve-Path .\mangapr.exe).Path
$api = (& $cli schema | ConvertFrom-Json).result
$api.cli_version
$api.features
& $cli inspect --input examples/color-check.pdf --geometry --color --names
& $cli thumbnail --input examples/color-check.pdf --page 2 --max-edge 240
& $cli plan --input examples/color-check.pdf --spread 2 --detail all
& $cli export --input examples/color-check.pdf --spread 2 --cut-marks --output first.pdf
```

样书有 8 页，第 2 页是横图。用户确认跨页后，同一原稿被分配到两个正文页位。最后生成两张双面纸，共 4 个 PDF 面。缩略图返回 Base64 字符串，正式文件由 CLI 直接写入磁盘。

在任意支持子进程的语言里启动 `mangapr.exe stdio`。下面是可以直接逐行发送的 UTF-8 数据。每发一行立即刷新并读取一行响应。

```jsonl
{"command":"schema"}
{"command":"inspect","input":"examples/color-check.pdf","geometry":true,"color":true,"names":true}
{"command":"reorder","pages":8,"moves":[{"pages":"2","to":4}]}
{"command":"plan","pages":8,"order":[1,3,4,2,5,6,7,8],"specials":[{"kind":"spread","source":2}],"detail":"all"}
{"command":"export","input":"examples/color-check.pdf","order":[1,3,4,2,5,6,7,8],"specials":[{"kind":"spread","source":2}],"output":"edited.pdf","cut_marks":true}
```

第二个例子同时演示移动原稿和确认跨页。大卷滑动预览时用已检查的 `pages` 代替 `input`，避免反复扫描压缩包。正式导出恢复 `input`，删除 `pages`。预览用的页数必须来自同一份未改动的原稿。

## 可运行客户端

这些例子各自独立，语言工具链只在运行相应示例时需要。无需安装 MangaPr 源码或 Python。若在源码树内运行，把下面的 exe 路径换成 `.\build\bin\mangapr.exe`。

| 示例 | 用途 | 在解压目录运行 |
|---|---|---|
| [C#](../examples/clients/Client.cs) | .NET 8，异步握手、调序、计划、超时与关闭 | `dotnet run --project examples/clients/Client.csproj -- .\mangapr.exe` |
| [TypeScript](../examples/clients/preview.mts) | Node.js 22.18+，用样书和真实缩略图生成可在浏览器打开的双面 SVG 预览，已有同名文件会拒绝覆盖 | `node --experimental-strip-types examples/clients/preview.mts .\mangapr.exe`，然后打开 `preview.html` |
| [Rust](../examples/clients/client.rs) | 仅标准库，用 `run -` 发送一个请求，返回原始 JSON 供界面反序列化 | `rustc --edition 2021 examples/clients/client.rs -o client-rs.exe` 后执行 `.\client-rs.exe .\mangapr.exe` |
| [C++](../examples/clients/client.cpp) | Windows，CreateProcessW 单次调用，使用 nlohmann/json 解析第 11 张 | MSYS2 CLANG64 终端安装 clang 与 nlohmann-json 后执行 `clang++ -std=c++20 -municode examples/clients/client.cpp -o client-cpp.exe`，再执行 `./client-cpp.exe ./mangapr.exe` |

TypeScript 例子聚焦单一纸型的套帖样书。混纸、拆分跨页、特殊页与校准的绘制规则见 [渲染规范](Rendering.md)。Web 前端需要本地宿主启动进程，纯浏览器页面无法直接启动 exe。由宿主管理文件选择、路径和授权，只对页面提供任务 ID。避免将任意命令、路径写入、驱动查询或执行权限开放给网页。

## 推荐的编辑器状态

1. **原稿库**。一次导入保存只读原稿副本或内容摘要、`inspect` 结果及缩略图缓存。多个散图先用 `sort` 获取顺序，再复制到独立目录，按 00000、00001 编序并保留支持的扩展名。重名文件不能互相覆盖。
2. **已应用设置**。保存完整的 `order`、`specials`、`alignment`、`print_rules`、用纸、拼版参数和可选 `printer`。撤销与重做保存这些输入快照。拖动给出当前成书前的原稿序号位置，用 `reorder` 返回的新顺序试算，拖动结束才提交。`moves` 只执行一次。
3. **待确认项**。分别保存已忽略的尺寸候选和颜色候选。候选只提示。确认后的特殊页、颜色和专用纸都绑定稳定的 `source`。编号样书无须 `inspect` 或 `thumbnail`。
4. **预览**。修改参数时递增本地修订号，合并连续变化。收到旧修订的结果就丢弃。试算失败保留上次成功的预览并标为过期，修复前禁用导出。单张查看用 `detail:"first"` 和 `sheet`。需要全书索引、同纸冲突展示或多选补印时取 `all` 或 `subset.items`。
5. **打印设置**。可跳过打印机查询。用户授权后插入 CLI 返回的已知值，未知字段缺省。向导计算得到的 `entry` 存入用户配置。兼容性检查的 `error` 是打印风险提示，和 CLI 请求失败分开显示。
6. **保存与输出**。导出冻结同一份设置。只替换命令专用字段，避免把响应直接传回 CLI。打印交给系统 PDF 查看器或 GUI 自己的打印层。按实际出纸显式记录进度。

## 不接打印机也能验收

- 将 [10 条请求](../examples/contract/requests.jsonl) 发给同一 `stdio` 进程，和 [真实响应](../examples/contract/replies.jsonl) 按行比较。第 8、9 行应失败，第 10 行仍成功。比较解析后的字段，不依赖 JSON 属性顺序、错误文案或跨平台像素统计的最后几位。
- 用 `plan --pages 8 --detail all` 检查右装订裁切堆叠的正背面和正文页号。用 `plan --pages 50 --imposition signature --binding left --sheet 13` 检查中间留白。背面为空仍需输出。
- 打开 [16 页混纸工程](../examples/contract/folded.mangapr)。外张为 A4 彩印，另三张为 A5 黑白。核对文件内纸号、折线和最大内移量 0.37 mm。试选第 1、3 张补印背面，检查 CLI 返回的两个文件分组。
- 用 [校准测量样本](../examples/calibration.json) 检查背面倒序和 180° 旋转。不要把示例值当作真实设备测量值。
- 验证空白、整卷只有插页、纸张不足、同纸冲突、已有输出、路径含中文和空格、子进程提前退出、取消后重新打开工程等场景。记录经脱敏的请求、CLI 版本和错误码，避免收集书稿、打印机队列名和绝对路径。
