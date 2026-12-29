# 工程格式、补印和恢复

[接入指南](README.md) · [project.json Schema](../native/project.schema.json) · [16 页测试工程](../examples/contract/folded.mangapr)

## 文件职责

`.mangapr` 由 GUI 读写。CLI 只接收其中的 plan 请求及原稿路径。工程可离线带走原稿，也可能包含用户文件名、打印设置与校准值，分享前提醒用户。导出用的打印 ZIP 和工程 ZIP 用途不同。

`MangaPr/1` 使用未加密的 ZIP，所有成员用 STORED 存储，允许 ZIP64，不写目录项。两份 UTF-8 JSON 在根目录。`project.json` 为恢复状态，`plan.json` 为可回放的 plan 请求。按 kind 存放其余成员。

| kind | 原稿成员 | plan.json 中的输入 | hashes |
|---|---|---|---|
| numbered | 无 | pages 为原稿数 | 空数组 |
| pdf、cbz、zip | `source/book.pdf`、`source/book.cbz`、`source/book.zip` 之一 | input 为该相对路径，使用 / | 单元素 |
| images | `source/00000.png` 起连续五位序号，按原稿顺序 | input 为 `source` | 每个文件一个 |

图片项目的文件名后缀固定，保留原始图像字节，包括 JPEG 和 WebP。hashes 是按上述顺序计算的每个原稿文件原始字节的 SHA-256 小写十六进制字符串。原稿与调序分离，调序不重命名成员。单份元数据不超过 8 MiB，单张散图不超过 128 MiB，原稿总计限制在 8 GiB 内，最多 10002 项。

### 最小结构示意

以下摘自样本的字段含义。完整可运行 JSON 在工程内，直接用 ZIP 阅读器查看。

| project.json 路径 | 用法 |
|---|---|
| format、kind、hashes | 固定格式名 `MangaPr/1`、原稿种类和摘要 |
| project.spec | 计划设置白名单见 Schema。paper 保存有方向的毫米数组，显式写入 rows、cols、batch_size、flip、binding、margin_mm、gutter_mm。裁叠省略 imposition，折叠指定模式，可选 printer、stocks、copy_grid、signature_mode、signature_breaks 等，省略未启用的能力 |
| project.edit.order | 1 到原稿数的全排列 |
| project.edit.selection | 当前选中的位置数组，从 1 开始，至少一项。对应原稿为 order[位置-1] |
| project.edit.rules、alignment、dismissed | specials 数组、pad 或 strict、忽略的尺寸候选原稿号数组 |
| project.edit.decisions | 以原稿号十进制字符串为键。不存在表示未决，false 表示忽略，确认则保存同一 source 的 PrintRule 对象 |
| project.names、paper、current | 原稿顺序的显示名数组，编号样书用 []。纸型选择框字符串如 A4 或 自定义。当前正文纸号从 1 开始，无正文用 1 |
| project.completed | 初次为 {}，以后保存 CLI 返回的分面记录 |
| project.layout | 完整计划的指纹，计算方式如下 |

### 生成、验证和恢复

先从已验证的 project 重建请求。JavaScript 示例中的 project 是清单的内层对象，call 返回成功响应的 result。

```js
const {spec, edit, completed} = project
const job = {
  ...spec, command:"plan", pages:edit.order.length, order:edit.order,
  specials:edit.rules, alignment:edit.alignment, detail:"all",
  print_rules:Object.values(edit.decisions).filter(Boolean),
  subset:{completed}
}
if (spec.imposition && spec.imposition !== "cut-stack") job.animation = true
const layout = await call(job)
const progress = layout.subset
delete layout.subset
const bytes = new TextEncoder().encode(JSON.stringify(layout))
const digest = new Uint8Array(await crypto.subtle.digest("SHA-256",bytes))
const hex = Array.from(digest,b=>b.toString(16).padStart(2,"0")).join("")
```

按原稿号升序提取已确认的 decisions。计算 `project.layout` 时始终用 pages 模拟，取 CLI 返回的完整计划（含动画），去除顶层 subset，不含响应外壳。保留 CLI 输出的键顺序，按 ECMAScript JSON.parse 后 JSON.stringify 的紧凑格式编码为 UTF-8，不加 BOM 或换行。注意 1.0 输出 1、负零输出 0，浮点数使用 ECMAScript 数字字符串，中文不做 ASCII 转义。不能直接散列 stdout、源文件 JSON 或格式化后的文本。保存 `plan.json` 时使用上述 job 的副本，有原稿则删掉 pages，加入表中的相对 input。写到新文件，校验成功再替换旧快照。

使用自带样本核对其他语言的序列化。以下只适用于可信的包内样本，在解压目录运行一次。

```powershell
$exe = (Resolve-Path .\mangapr.exe).Path
$client = (Resolve-Path .\examples\clients\preview.mts).Path
$sample = (Resolve-Path .\examples\contract\folded.mangapr).Path
$dir = New-Item -ItemType Directory -Path ("check-" + [guid]::NewGuid())
[IO.Compression.ZipFile]::ExtractToDirectory($sample,$dir.FullName)
Push-Location $dir
try {
    & $exe run plan.json
    node --experimental-strip-types $client $exe --layout
} finally { Pop-Location }
```

0.2.0 样本预期 `305b2d3c16e58f7146fe94528cb84328eb5c60feb3c338dddbd5104827f3292c`。外张为 A4 彩印，内三张为 A5 黑白，最内层补偿 0.37 mm。

打开用户工程时先检查格式、成员数量、压缩方法、声明大小及实际读入大小。拒绝重复名、加密、链接和任何不在精确白名单上的成员。用新建私有目录和自行生成的文件名逐个写入，边读边核对摘要。不要直接解压陌生工程，也不要直接执行其中的请求。检查 project Schema、原稿摘要、inspect 页数、names 长度、排列和选择范围，再重建请求，对照 plan.json。禁止任意外部路径、执行或输出指令、打印机授权。通过 CLI 重新计算并比对 layout 后才替换当前状态。摘要只能发现差异，不能证明来源可信。

升级 CLI、原稿变化或摘要不符时暂停旧进度。可保留原工程，用原版本打开，或另存为新工程，重新预览并清空旧记录。工程 v1 不保存任意应用扩展。额外的输出偏好如裁切标记应由客户端另存，恢复时再次核对。

## 分面补印与断点续打

始终保留完整输入和原拼版参数，在完成全卷拼版后由 CLI 筛选。纸号是 `1..sheets` 的正文印张，后接 inserts 数组顺序的独立页。正文即使一面全白也要保留该面。单面印张没有可补的背面。按 CLI 返回的 `subset.items` 建表，不根据阅读页号反推。

```jsonl
{"command":"plan","pages":48,"detail":"summary","subset":{"completed":{}}}
{"command":"plan","pages":48,"subset":{"sheets":"1-3","side":"front","mark":"printed","completed":{}}}
{"command":"plan","pages":48,"subset":{"sheets":[1,2],"side":"back","mark":"printed","completed":{"front":[1,2,3],"back":[]}}}
{"command":"export","pages":48,"subset":{"completed":{"front":[1,2,3],"back":[1,2]},"remaining":true},"output":"resume.zip"}
```

1. 首次取 `subset:{completed:{}}`。全卷正文统计仍在 result。打印队列用 `subset.total_faces,completed_faces,items,files,sheets,pdf_pages`。区分 requested 与筛选后的 selected。局部命令即使 detail 为 summary 也能获得清单。
2. 用户勾选 `sheets`，可传唯一编号数组或范围串。`side` 选 both、front 或 back。临时补印已完成的纸张时省略 remaining。只有确认实际出纸成功后才提交 mark printed，卡纸或作废用 pending 取消记录。每次带上原 completed 并保存返回的新 completed。导出文件、打开 PDF、关闭打印对话框都不能推断成功。
3. 续打设置 remaining，CLI 剔除已完成的面。上例只需第 3 张背面和第 4–6 张双面。先 plan，再原样传 subset 给 export，清除 mark。files 为空时禁用导出。有多组文件时按 `subset.requires_bundle` 选择 ZIP。
4. `files[].sheets` 给出实际顺序。双面每张连续两页，先正后背，单面每张一页。`paired:true` 的手动正背面配套使用，原来已印一面的旧纸单独处理。背面文件已按校准旋转和排序，遵循 assembly.txt，关闭驱动逆序、自动缩放、多合一和跳过空白。
5. 进度绑定原稿摘要、排版、校准、用纸和输出设置。变更后立即停用不匹配的进度。CLI 无会话存储，逐批确认后保存快照，异常退出后从最后一次成功保存继续。
