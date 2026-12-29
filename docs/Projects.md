# 工程格式、补印和恢复

[接入指南](README.md) · [project.json Schema](../native/project.schema.json) · [16 页测试工程](../examples/contract/folded.mangapr)

## 多书合版工程

[合版清单 Schema](../native/gang-project.schema.json) · [可回放工程](../examples/contract/gang.mangapr) · [合版 CLI](API.md#11--gang)

先按根目录 `project.json` 的 format 区分单书 `MangaPr/1` 和合版 `MangaPr/Gang/1`。合版沿用下文的 ZIP 存储方式、总大小限制、原稿摘要和安全检查。两种工程均由 GUI 打包。

- 合版 `project.json` 的 sources 数组逐项对应 `plan.json` 的 books，各项包含 kind 和 hashes。原稿目录为 `sources/01` 至 `sources/32`，两位数对应书号。PDF、CBZ、ZIP 使用目录下的 book.pdf、book.cbz 或 book.zip，散图使用目录内从 00000.png 开始的五位序号。编号样书没有原稿文件，hashes 为空。
- `plan.json` 是完整的 gang 请求，包含共用原纸、可选的 stocks、printer、翻边、旋转、留空、间隔与标记。每本保留开本、装订、份数、页序、分帖、特殊页与印刷设置。原稿 input 必须是对应书号的相对路径，散图指向目录。编号样书只传 pages。禁止指定输出路径、覆盖指令或会话句柄。对可信样例，可在解包目录执行 `mangapr run plan.json`。
- `view.sheet` 是当前正文纸张在 items 中的零基索引，没有正文时为 0。`view.cut` 为从 1 开始的刀序，0 显示全部。`view.layout` 沿用下文 ECMAScript 的 SHA-256 算法，输入为不带 output 的完整 gang 响应 result，计算前移除顶层 subset。恢复时只使用自行生成的路径，校验每份原稿和 CLI 请求，核对真实页数、重算结果、指纹和预览位置，再替换当前清单。打印机配置是数据快照，恢复时无需访问驱动。保留单书界面已有的打印机选择。
- 合版工程将全卷分面进度放入 `plan.json` 的 `subset.completed`，可同时保存 `chunk_size` 和 `sheet_marks`。无记录的旧工程可省略 subset。禁止在工程内携带 mark、recovery、remaining 或单次筛选条件。重新打开后先校验整卷指纹与进度，再按需传 `remaining:true`。单书进度与合版进度相互独立。输出 ZIP 的 assembly.json 供打印分拣，不能代替工程。

## 单书工程

`.mangapr` 由 GUI 读写。单书 CLI 接收其中的 plan 请求及原稿路径。工程可离线带走原稿，也可能包含用户文件名、打印设置与校准值，分享前提醒用户。导出用的打印 ZIP 和工程 ZIP 用途不同。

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
| project.print_options | 可选的 chunk_size 和 sheet_marks，和 plan.json 的 subset 中同名字段保持一致 |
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

## 卡纸向导与分包

适用于 `plan`、`export` 和 `gang`。不接触打印队列。全卷状态以用户检查过的实物为准。

1. 用完整排版请求和原先导出时的 `subset` 选项重新预览。`chunk_size` 可选 1–10000，表示每包原纸张数，不改变帖、纸型、库存消耗或爬移。每个输出组从 1 开始编号，`files[].chunk` 和 `chunks` 表示当前包号和组内包数。手动双面先按正面顺序分包，再在每包内按校准倒序。不要跨包混放。续打会对剩余部分重新分包，应使用全卷纸号对照旧文件。
2. `sheet_marks:true` 请求废边识别标记。`marked_faces` 为实际可标注的面数，`items[].marks.front/back` 缺失表示该面不在本次选择内或没有可用外侧余纸。`text` 是标记文字，`box_mm` 是该面校准前的毫米矩形，`vertical` 代表文字顺时针旋转 90°。箭头始终指向该面名义上边。显示时再应用校准矩阵。不会缩小正文、移动折线或利用书页内部留白。未知打印机硬边距时建议先校样。
3. 按 `subset.files` 的实际顺序让用户选择出错文件，并依照该文件的 `sheets` 顺序展示全卷纸号。保持原请求和原 completed，另加 `subset.recovery`。`file` 是文件列表从 1 开始的索引，`last_good` 是本文件最后一张确认完好的全卷纸号，0 表示尚无。双面文件必须正背均完好。可选 `damaged` 是本文件中需换纸的全卷纸号串或数组，不能含 last_good。
4. `fronts_ready:true` 只用于背面文件，表示该文件所有对应正面已检查。`prior_files:true` 表示按清单排在当前文件之前的所有文件均已检查完毕。两项默认 false。先登记确认的面，再清除损坏纸的两面记录。其他原记录保留。禁止与 mark 合用。`subset.recovery.confirmed` 给出选中文件的确认前缀，`damaged` 给出作废纸号，最终记录以 `subset.completed` 为准。结果文件是全卷仍需打印的面，含独立插页。
5. 向导预览期间不覆盖旧进度。用户确认后保存新的 completed，删除 recovery 和本次范围、面别，设置 remaining 为 true，再导出。文件列表为空即已全部完成。使用原有尺寸、纸种、翻边与校准，损坏的纸另备同规格替换纸，不扣减后再次拼版。

下例 100 张纸的正面全部印好。背面正序打印到 #36，#37 损坏。返回 #37 双面和 #38–100 的背面，共 65 面。

```jsonl
{"command":"plan","pages":800,"detail":"summary","subset":{"side":"back","recovery":{"file":1,"last_good":36,"damaged":"37","fronts_ready":true}}}
```
