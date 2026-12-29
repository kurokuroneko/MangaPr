# 版本、能力探测和维护策略

[开发指南](README.md) · [版本记录](../CHANGELOG.md)

## 先握手，再启用功能

| 标识 | 此版 | 用途 |
|---|---|---|
| `schema.result.cli_version` | `0.3.1` | 正式版使用标签去掉 v 的版本，未指定版本的源码构建带 -dev 后缀 |
| 响应顶层 `version` 和 `schema.result.protocol_version` | 整数 1 | 传输与响应外壳的主版本 |
| `schema.result.schema_version` | `1.5.0` | 请求、响应、装配清单的数据契约 |
| `project.json` 的 `format` | `MangaPr/1` 或 `MangaPr/Gang/1` | 单书或合版工程容器格式 |

在选定或更换可执行文件后调用 `{"command":"schema"}`。先用最小模型读取 version、ok 和 result/error，避免用新版完整 Schema 拒绝旧版握手。核对协议号，缓存该进程返回的契约、纸型和能力。不要仅凭文件名或 `--version` 决定可用选项。

```js
function negotiate(reply) {
  if (!reply.ok || reply.version !== 1) throw Error("无法使用该协议")
  const api = reply.result
  if ((api.protocol_version ?? 1) !== reply.version) throw Error("协议声明冲突")
  const commands = api.request_schema.discriminator.mapping
  const features = new Set(api.features ?? [])
  return {
    legacy: !api.schema_version,
    knownSchema: api.schema_version?.split(".")[0] === "1",
    canAnimate: features.has("fold_animation"),
    canReadDriver: api.windows_printers === true && "printers" in commands,
    canResume: features.has("partial_export") && features.has("resume")
  }
}
```

| features 成员 | 对应界面 |
|---|---|
| geometry_detection、color_detection | 两类原稿检测和人工确认 |
| fold_animation、mixed_folding、creep | 折叠播放器、折叠混纸、套帖补偿 |
| printer_profiles、calibration、manual_duplex | 可选配置、校准、手动双面分文件 |
| partial_export、resume | 补印和断点续打 |
| copy_grid | 五种拼版的同纸多本和编号校样 |
| balanced_signatures、custom_signatures | 均衡分帖和自定义正文分界 |
| gang | 不同书稿和开本共同拼版、逐刀预览与分文件输出 |
| gang_subset | 多书按全卷纸号分面补印与工程续打 |
| print_chunks | 按原纸张数分包，手动双面逐包配对 |
| sheet_marks | 废边标记坐标和可标记面数 |
| jam_recovery | 按指定文件的输出顺序确认断点并重建待印面 |
| gang_stocks | 多书有序共用库存、按原稿预留、各份按实际纸厚补偿 |

**兼容 v0.2.0**。该版本支持单书的 `partial_export` 和 `resume`。从表中 `copy_grid` 起的各项能力均为 v0.3.0 新增。旧版界面应隐藏对应设置并省略新键。打开使用这些字段的新工程时提示升级，禁止静默删掉字段后继续打印。

`windows_printers` 表示当前构建支持 Windows 查询。即使为 true，仍需用户授权，实际驱动也可能不提供某项指标。具体命令和枚举以该实例的 request_schema 为准。

**兼容 v0.1.0**。该版本也使用协议 1，提供 schema、sort、inspect、thumbnail、reorder、plan、export、proof。成功响应没有 command，schema 无能力表、版本三元组和响应 Schema。仅发送旧 request_schema 描述的字段，按当前请求识别结果，隐藏未确认的能力。需要完整功能的客户端可要求升级到 v0.2.0。未知协议或不兼容的 Schema 主版本应明确提示用户并停止自动输出，保留工程。

## 演进规则

- 程序版本用 X.Y.Z。0.x 开发阶段次版本可能带来工作流变更，修订版本用于修复。预发布与稳定包分开标记。同一标签不替换产物，发布修复使用新版本。
- 破坏通信结构或消息边界的更改提升协议号。Schema 主版本改变表示已有请求或响应不再兼容。新增命令、可选字段或可探测能力提升次版本，兼容的注释和约束修正提升修订号。首次明确标记版本的 1.1.0 增加成功响应的 command，旧的严格反序列化器需允许附加字段。
- 请求只发目标版本认识的键。读取响应时保留未知属性供工程指纹计算，业务层可忽略它们。未知诊断码显示原文，未知打印面或动作禁止擅自推断。新版本即使兼容通信也可能改变排版数据，跨版本复用进度前必须重算并检查[工程指纹](Projects.md)。
- 包内 `schema.json` 是静态目录，`request.schema.json` 和 `response.schema.json` 可独立加载，单书与合版工程分别用 `native/project.schema.json` 和 `native/gang-project.schema.json`。源码中的请求根为 [native/schema.json](../native/schema.json) 的 request_schema 属性。[响应根](../native/response.schema.json) 含成功、失败和 Assembly 定义。运行时 schema 另含版本、平台状态和完整响应根。客户端离线校验必须使用配套版本。

## 发布检查表

1. 更新 CMakeLists.txt 中 project 版本、CHANGELOG、配套文档。变更接口时同步 native 下的 Schema、features、示例和测试。更新 `tests/cli.cmake` 对契约版本的断言。
2. 配置并运行 [CMake 和 CTest](../README.md#构建与测试)。旧缓存可用 `cmake -S . -B build -UMANGAPR_VERSION` 清除显式覆盖。标签去掉 v 和预发布后缀后必须等于源码版本。`--version` 和握手取同一个编译值。
3. 可选的开发期黑盒验证需要 Python 3.10+、jsonschema 4.25.1。源码目录运行 `python tests/contract.py . build/bin/mangapr.exe`。验证正式包时只传解压后含 exe 的目录作参数。打印机成功响应使用合成数据，测试不会读取本机队列。
4. 将已验证提交推到 main。分支 CI 通过后给同一提交打带注释的 `vX.Y.Z` 或 `vX.Y.Z-rc.1` 标签并推送。Actions 重新构建，验证解压包、公共契约和客户端，核对 SHA-256 后创建 GitHub Release。预发布后缀触发 prerelease。检查发布页、文件名、解压包握手和校验文件。
