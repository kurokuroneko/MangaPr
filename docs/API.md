# JSON 接口参考

[开发指南](README.md) · [预览](Rendering.md) · [工程与打印进度](Projects.md) · [兼容策略](Versioning.md)

## 启动与通信

直接以参数数组启动可信的 CLI 绝对路径，指定工作目录。DLL 留在 exe 旁。所有相对路径均以进程工作目录为准，包括从文件读取的请求。优先使用绝对路径，Windows 路径交给 JSON 序列化器转义。输入和输出统一 UTF-8，写入时不带 BOM，十进制小数点为 `.`，布尔量使用 JSON 布尔类型。

| 入口 | 输入 | 输出 |
|---|---|---|
| `mangapr run job.json` | 文件中一个请求对象 | 一行 JSON，进程退出 |
| `mangapr run -` | stdin 一个对象，写完关闭输入 | 同上 |
| `mangapr stdio` | 每行一个紧凑对象，LF 结束并 flush，空行也会被解析 | 串行，每请求一行，输入 EOF 后正常退出 |
| `mangapr schema`、`mangapr plan ...` 等 | 命令行，开关用连字符，复杂选项可读文件 | 与相应 JSON 请求同一响应格式 |
| `--help`、`--version` | 无 | 纯文本 |

长驻进程没有请求 ID、主动通知、进度事件、取消指令或隐式任务状态。用一个写队列，每次等待一条完整响应，同时持续排空 stderr。允许读端跨多个缓冲区拼接大行，尤其是 Schema、动画和 Base64。不要用固定 64 KiB 的行缓冲。耗时检测与交互预览可用独立进程。在后台线程读写，按操作设超时。取消后可忽略迟到结果，强制终止时丢弃该进程的未完成队列，重启并重新握手。导出可在独立目录生成，成功后再移到目标路径。超时或中断后核对文件再决定是否重试。

### 成功与失败

```jsonl
{"command":"sort","ok":true,"result":{"order":[3,2,1]},"version":1}
{"error":{"code":"invalid_request","message":"folded sheet 1: conflicting print rules for sources 1, 16"},"ok":false,"version":1}
{"error":{"code":"invalid_request","fields":[{"loc":[],"msg":"invalid pages","type":"value_error"}],"message":"request does not match schema"},"ok":false,"version":1}
```

先检查协议号 `version` 和布尔值 `ok`。成功从 `result` 取值，0.2.0 起有 `command`。失败没有命令回显，按请求队列关联。`error.fields` 可省略，`loc:[]` 代表整条请求。错误文本供显示，不要按英文字符串拆分字段。单次调用先读取 stdout 的错误对象，再检查退出状态。

| 单次退出码 | 常见 code | 界面处理 |
|---|---|---|
| 0 | 成功 | 长驻进程正常退出也返回 0，逐条仍要看 ok |
| 2 | invalid_arguments、invalid_request | 核对参数、权限开关、页序、纸张容量和同纸规则 |
| 3 | file_error、output_exists、printer_not_found、printer_unavailable、unsupported_platform | 检查路径、权限、目标冲突和系统环境 |
| 4 | processing_error | 显示处理失败原因，保留设置和原稿 |

异常退出、提前 EOF、无效 UTF-8 或非 JSON 输出属于通信失败。保留诊断信息，不能据此确认打印成功。

## 1 · schema

```jsonl
{"command":"schema"}
```

读取 `cli_version`、`protocol_version`、`schema_version`、`features`、`windows_printers`。`papers_mm` 是预设尺寸表，`paper_profiles` 是通用纸种表，默认纸种由 `default_paper_profile` 指定。`examples` 含多种请求，不要自动执行其中的写文件或设备操作。

`request_schema` 验证请求对象，`response_schema` 验证含 version 的整个响应。各自作为独立 Draft 2020-12 根文档加载，保留各自的 `$defs`。不要把整个 schema 命令响应当验证器。请求按 `command` 选择分支，`discriminator` 只供辅助。忽略不认识的响应属性。请求仅发送该命令支持的字段，避免验证器自动填默认值。页号关联、物理尺寸、文件访问等约束由 CLI 最终检查。

## 2–4 · 导入与缩略图

```jsonl
{"command":"sort","names":["10.png","2.png","1.png"]}
{"command":"inspect","input":"examples/color-check.pdf","names":true,"geometry":true,"color":true}
{"command":"thumbnail","input":"examples/color-check.pdf","page":2,"max_edge":384}
```

- `sort` 给出按自然顺序读取原数组的 **1 起始** 下标，例中为 `[3,2,1]`。只排序名字，不打开文件。`input` 接受单个 PDF、CBZ、ZIP、图片目录或 JPEG、PNG、WebP。每卷最多 10000 页。导入压缩包使用 CLI 返回的顺序。
- `inspect` 最小结果为 `pages`。可选 `names` 返回按原稿顺序的字符串数组。PDF 用数字字符串。勾选检测时读取 `geometry.unit`、`median`、`sizes[source-1]` 和 `candidates[]`。候选含 `source,size,flags,suggestion`。`spread` 可建议拆对开，`wide/tall/both` 提示检查宽、高或两个方向，`review` 留给人工。图片像素不能直接当毫米使用。
- `color.candidates` 是原稿号数组。`color.pages[]` 含 `source,pixels,color_pixels,ratio`，比例 0–1。按响应的 `max_edge,min_chroma,min_ratio` 解释采样和阈值。样书原稿 2、5 命中，2 同时为尺寸候选。两类确认独立。只有用户接受后才生成 `specials` 或 `print_rules`。
- `thumbnail.page` 用原稿号，`max_edge` 默认 960，范围 64–2048。解码 `result.base64` 为 PNG，显示时沿用图像方向。缓存键至少含原稿版本、原稿号和边长。直接拼接 `data:image/png;base64,` 可以在 WebView 使用。

## 5 · reorder

```jsonl
{"command":"reorder","pages":8,"moves":[{"pages":"2,5-6","to":4}]}
{"command":"reorder","order":[1,3,4,2,5,6,7,8],"moves":[{"pages":"4","to":2}]}
```

以 `pages` 初始化自然顺序或提交当前 `order` 全排列。`moves` 中每条按当时的 **位置** 选择，移除选中项、保持它们的相对次序，使第一项最终位于 `to`。多次移动依次执行。第一例返回 `order:[1,3,4,2,5,6,7,8]` 和新选区 `selection:[4,5,6]`。界面保存新排列并清空动作列表。特殊规则始终跟随原稿号。

## 6 · plan

```jsonl
{"command":"plan","pages":50,"imposition":"signature","binding":"left","sheet":13,"animation":true}
{"command":"plan","input":"examples/color-check.pdf","specials":[{"kind":"spread","source":2,"split":0.5}],"alignment":"pad","detail":"all"}
{"command":"plan","pages":16,"imposition":"signature","leaf_mm":[105,148],"stocks":[{"paper":"A5","mode":"mono"},{"paper":"A4","sources":"1","paper_profile":"duplex-inkjet"}],"print_rules":[{"source":1,"mode":"color"}],"detail":"all","subset":{"sheets":"1,3","side":"back"}}
```

`input` 与编号样书 `pages` 二选一。`order`、`moves`、`specials` 依次作用。`detail:"summary"` 省略 batches，`first` 为默认，使用 `sheet` 定位全卷正文纸号，`all` 取全部。`sheet` 不与 `subset` 同用。折叠模式需要逐帧播放时加 `animation:true`。图层、单位、文件索引和空白处理见[渲染规范](Rendering.md)。

| imposition | 省略时的网格、方向、翻边 | batch_size 含义 |
|---|---|---|
| cut-stack 默认 | 2×2，A4 纵向，long | 每批最多几张，0 为整卷 |
| signature | 1×2，横向，short | 每帖张数，0 为整本一帖 |
| cut-fold | 2×2，纵向，long | 每帖原纸张数，每张分两条 |
| quarto | 2×2，纵向，long | 0 或 1，每张一帖 |
| mini-zine | 2×4，横向，单面 | 0 或 1，每张一册 |

通用设置有 `paper` 预设或毫米宽高、`orientation`、`rows,cols`、`flip` 长短边、`binding` 左右装订（默认 right）、`margin_mm` 每格安全边（4）、`gutter_mm` 书脊额外留白（0）以及 `leaf_mm` 成品宽高。折叠网格固定，切换模式时清除旧的网格、方向和翻边让 CLI 选默认。对折用 `signature_padding:center|end`。两类套帖支持 `creep:auto|off`，默认自动。界面按结果显示 `paper_layers` 和 `estimated_stack_mm`。

**原稿规则** 见[特殊页样本](../examples/specials.json)。`spread.split` 从图像左侧量起，严格处于 0 和 1 之间。跨页从偶数面起，`alignment:pad` 允许自动对位空白，`strict` 拒绝错位。`insert`、`foldout` 使用独立纸张，填写展开 `trim_mm`，可选纸型、方向、翻边、折翼避让 `clearance_mm`。`back` 必须紧随正稿，省略留空。原稿不能重复占用。调序后重新验证相邻关系。

**用纸与彩印** 见[库存](../examples/stocks.json)和[印刷规则](../examples/print-rules.json)。`stocks` 按序消耗，`sheets` 省略表示不限，`sources` 为指定原稿预留。统一成品尺寸建议显式给出。`paper_profile` 载入参考值，`gsm` 和 `thickness_mm` 单独覆盖，未知克重传 null。子项省略纸种沿用上级。`print_rules` 以 `source` 指定 `mode:color|mono`，可指定 `paper` 与介质说明 `media`。PDF 保留颜色，实际黑白依赖打印设置。裁叠时正背共用纸叶，折叠时整张原纸共用纸和模式。冲突应让用户修改，用无冲突的计划定位同张原稿。

### 同纸多本与分帖

```jsonl
{"command":"plan","pages":68,"imposition":"signature","signature_mode":"balanced","batch_size":4,"detail":"summary"}
{"command":"plan","pages":36,"imposition":"signature","orientation":"portrait","flip":"long","copy_grid":[2,1],"signature_breaks":[10,24],"detail":"all","animation":true}
{"command":"export","pages":36,"imposition":"signature","orientation":"portrait","flip":"long","copy_grid":[2,1],"signature_breaks":[10,24],"cut_marks":true,"output":"custom.zip"}
```

- `plan/export/proof.copy_grid=[份数行,份数列]`，缺省 [1,1]，各为 1–4。输入 rows、cols 指单份页位。多份时结果含 copies、copy_grid，实际用纸的 grid_per_copy 是单份网格，grid 是整张网格。混纸时逐张取对应 stock。每个 cell.copy 按原纸正面逐行从 1 编号，背面按翻边对应。对同一原稿，先归组 copy 再找 position。capacity、pages、padding、paper_layers、estimated_stack_mm、assembled_leaves 和 piles 按单本计，sheets、pdf_pages 和库存用量按实际原纸或文件计。各份等大且紧邻，未指定 leaf_mm 时等分基础纸，显式尺寸保持不变。
- 正文补印选择整张纸上的所有份。独立插页和折页保持各自纸型，各份分别生成文件，按份号再按原插页顺序在正文后编号。读取 inserts[].copy 和 subset.items[].copy。有插页时 total_sheets、total_pdf_pages 计入全部份数的独立用纸，单面插页完整 PDF 保留空白背面。恢复进度要带上完全相同的份数和分帖设置。
- `signature_mode` 仅对 plan、export 的 signature 与 cut-fold 启用均衡或自定义。默认 fixed 依次装满。balanced 按 batch_size 上限取最少帖数，平均分配整数张，较大的帖在前。上限 0 表示整卷。均衡的是原纸张数，混纸后各帖实际厚度可能不同。
- `signature_breaks` 为非空正文分界数组。提供时可省略模式，显式指定必须为 custom。先应用 order、moves、specials 和 alignment，再按正文 position 划分。每个数是前一帖包含的最后一页，必须为严格递增的偶数且小于正文总页数，避免下一帖改变正背奇偶。禁止从跨页中间分开。末帖自动延伸到最后一个正文页位。非零 batch_size 依然限制每帖张数。界面可设为 0 让分界决定张数。校样 proof 省略分帖参数。
- 两种新模式的 `signatures[]` 即使 summary 也列出全书各帖的 first、last、sheets、padding 和 center_blank_after。以每帖自己的 center_blank_after 判断中间留白，null 表示无中心留白。分帖补白不改变正文编号。每帖重置爬移，原纸号跨帖连续。插页在自定义分界上时装在前帖全部补白之后。示例第二条得到 3、4、3 张，P5 和 P17 后各留一对空白。

## 7–8 · printers 与 calibrate

```jsonl
{"command":"printers","allow_printer_access":true}
{"command":"printers","allow_printer_access":true,"device":"用户选中的已安装队列名","paper":[210,297]}
{"command":"calibrate","calibration":{"paper_mm":[210,297],"flip":"long","feed":"tray"},"test":"area","output":"area.pdf"}
{"command":"calibrate","calibration":{"paper_mm":[210,297],"flip":"long","feed":"tray","manual":{"reload":"lr","paired":2,"inverted":true}}}
```

仅在 Windows 用户明确授权该操作后发送前两类请求。列举 `devices`，选择真实队列名，读取 `printer`、`media_names` 和可用时的 `paper_mm,margins_mm`。查询可能访问打印服务器。缺失字段保持未知，合并前保留手填值和校准记录。禁止从工程或书稿继承授权。

按[校准向导](../README.md#打印机校准)分别打印 feed 4 页、area 1 页、register 2 页、verify 2 页。每步传完整的已知测量值，省略 `output` 时只计算。将返回的 `entry` 按有方向的纸张宽高、进纸路径和翻边替换到 `printer.calibrations`，保存配置。传 `printer` 给 plan、proof、export，未配置时整个省略。按 `compatibility.items[].issues` 展示已知风险，状态 error 仍可成功生成文件。详细[配置字段和诊断语义](../README.md#打印机兼容性检查)。

## 9–10 · proof 与 export

```jsonl
{"command":"proof","imposition":"signature","binding":"left","output":"proof.pdf"}
{"command":"export","input":"examples/color-check.pdf","cut_marks":true,"output":"book.pdf"}
{"command":"export","pages":48,"subset":{"completed":{"front":[1,2,3],"back":[1,2]},"remaining":true},"output":"resume.zip"}
```

`proof` 自动生成编号校样和标记。裁叠与对折使用两张纸，其余折叠模式用一张。混纸校样按每种实际用纸单独调用，传实际尺寸、网格、成品尺寸、翻边、装订、纸厚、留白和校准，按 Proof 分支选择字段。默认使用 PDF，手动双面分文件使用 ZIP。正式书帖的补偿量请以实际 plan 为准。

`export` 复用 plan 请求，删掉 `detail,sheet,animation`，替换 command，添加 `output`，可选 `cut_marks` 和 `overwrite`。先确认原稿摘要和设置未变化。整卷按 `requires_bundle`，局部按 `subset.requires_bundle` 判断，真时必须用 ZIP，其余情况也允许 ZIP。输出默认拒绝覆盖，用户确认后才传 `overwrite:true`。两条命令成功时返回计划摘要及 `output`，不含 batches。

ZIP 中有打印 PDF、人工装配说明 `assembly.txt` 和完整 `assembly.json`。后者直接是计划对象，没有 version、ok、command 外壳，使用响应 Schema 根下的 `#/$defs/Assembly` 校验，需保留整套 `$defs`。按其中的文件分组与纸号关联，避免从文件名猜顺序。单张补印和手动双面见[分面进度](Projects.md)。CLI 不向系统打印队列提交任务。

## 11 · gang

通过 `features` 中的 `gang` 探测。`mangapr gang --books books.json` 的文件内容是书目数组。使用 `run` 和 `stdio` 时直接传完整对象。省略 output 预览，指定 output 重新以相同设置排版并导出。预览可用已核对的 pages 加速，导出时替换成原稿 input。所有 input 均相对进程工作目录。预览与导出之间保持原稿和页数不变。

```jsonl
{"command":"gang","paper":"A4","books":[{"pages":2,"leaf_mm":[148,210]},{"pages":4,"leaf_mm":[105,148]}]}
{"command":"gang","paper":[210,297],"flip":"long","edge_mm":0,"gap_mm":0,"rotate":true,"books":[{"input":"examples/color-check.pdf","leaf_mm":[105,148],"imposition":"signature","binding":"left"},{"pages":16,"leaf_mm":[74,105],"imposition":"signature","binding":"right"}],"output":"gang.zip"}
```

### 书目与原纸

- `books` 包含 1–32 本书。每本提供 `input` 或 `pages` 二选一，`leaf_mm` 必填。`label` 是显示名，`copies` 为 1–100，`mode` 选 default、mono 或 color。展开后含各份和插页共计最多 10000 个纸块。
- 每本独立处理 order、moves、alignment、specials、print_rules、paper_profile、thickness_mm、gsm、margin_mm、gutter_mm、binding、imposition、batch_size、signature_mode、signature_breaks、signature_padding 和 creep。裁叠以一张双面书叶为单位，折叠保留整个展开网格。每块必须按原大放下。每本书内部不传 stocks、rows、cols、copy_grid 和 subset。多书的 stocks 和 subset 均传在顶层。多个书目可使用同一个文件。
- 顶层 `paper` 默认 A4，可选 `orientation`、`flip`（默认 long）、`printer`、`rotate`（默认允许顺时针旋转 90°）、`edge_mm`（原纸四边统一留空）、`gap_mm`（纸块净间距），两种留空均默认 0。`cut_marks` 默认 true，控制正文裁线及折标。`overwrite` 默认 false。印刷要求不一致时自动分组，独立插页与折页按份另出。全局纸张选择与逐页专用纸冲突时，指定页按专用纸输出。
- 采用直线裁切。每组比较大块优先与异书优先、横裁优先与竖裁优先的组合。依次比较需要的纸张数、不同书共纸的张数、裁切次数。复杂排法不保证最优。可以调整原纸方向、间距和旋转设置作比较。

### 多书共用库存

v0.3.1 允许旋转时同时比较不旋转、规则网格和自由旋转方案。有限库存无法排完时会尝试其他书块或方向，搜索次数有上限，不能保证全局最优。排法变化可能改变全卷纸号，升级后应重新核对预览与工程指纹。

通过 `features` 中的 `gang_stocks` 探测。命令行使用 `--stocks stocks.json`，文件内是数组。下面的例子先用一张 A4，剩下的两张 A6 书叶放在一张 A5 上。

```jsonl
{"command":"gang","stocks":[{"paper":"A4","sheets":1},{"paper":"A5","flip":"short"}],"books":[{"pages":2,"leaf_mm":[148,210]},{"pages":8,"leaf_mm":[105,148]}]}
```

- 顶层 `stocks` 是 1–100 项有序清单。可用命名纸型或毫米对，`orientation` 省略时按原宽高进纸，`flip` 省略时沿用顶层值。`sheets` 是所有书、份数及印刷模式合计可用的原纸张数，缺省或 null 表示不限。按顺序使用，跳过不合适的纸。库存不足会报错，可调整顺序、张数或尺寸。不会自动改用顶层 `paper` 补足。独立插页或折页按自身设置或顶层原纸另备，`print_rules` 明确另选的专用纸也单独备纸。
- 未指定库存纸种时沿用书目。书目和普通库存都明确指定 `paper_profile` 时，两者须相符。库存明确设置的纸种带入其参考值，可再覆盖 gsm 和 thickness_mm。逐页模式优先，其次是书目模式和共用库存模式。不同实际印刷要求分开输出。要预留纸张，同时指定 `book` 和 `sources`，如 `{"paper":"A5","book":2,"sources":"1,4-6","sheets":3}`。绑定原稿编号和所在完整双面书叶或展开印张，适用于该书的所有份。预留行的纸种和模式覆盖该书的默认值。
- `result.supplies` 与输入顺序相同。每项 id 从 1 开始，available、consumed、remaining 为可用、使用、剩余张数，不限量时前者和后者为 null。`result.stocks[].supply_id` 指向库存行，多个输出文件可共用一行。另备纸的输出组没有此字段。使用实际输出组的纸型、翻边和校准渲染。
- 混用纸厚时各份分别重算爬移与厚度。`books[].copy_details[]` 给出 copy、estimated_stack_mm 和 batches。书目顶层厚度和批次对应第一份。未使用库存时仍沿用单一原纸格式。

### 合版补印与恢复

通过 `gang_subset`、`print_chunks`、`sheet_marks` 和 `jam_recovery` 分别探测。`gang` 的顶层 `subset` 与单书 `plan/export` 共用同一选择器。按全卷实体纸号选择，先排完整书目，再提取要打印的面。每张合版原纸的多个书块作为一个整体导出。`subset.items[].pieces` 区分书号、份号、批次、书内纸号与各面原稿。跨书的 batch 为 0，独立插页直接读 book 和 copy。全卷清单、原稿和用纸分配保持不变。导出局部任务时必须以 `subset.requires_bundle` 为准，`requires_bundle` 仍表示整卷。详见[卡纸向导与分包](Projects.md#卡纸向导与分包)。

```jsonl
{"command":"gang","books":[{"pages":8,"imposition":"signature","leaf_mm":[85,120]},{"pages":28,"leaf_mm":[85,120]}],"stocks":[{"paper":"A4","sheets":2},{"paper":"A5"}],"edge_mm":8,"subset":{"sheet_marks":true,"chunk_size":2,"completed":{"front":[1,2,3],"back":[1,2,3]},"remaining":true},"output":"remaining.zip"}
```

### 返回与渲染

1. `result.books[]` 按请求顺序给出从 1 开始的 id、label、单份页数、成品与展开尺寸、帖次和厚度。`stocks[]` 是按用纸与印刷要求划分的实际输出组。`items[]` 按正文全局纸号 sheet 排列，用 stock_id 查找纸张尺寸、文件、翻边与校准，file_sheet 给出文件内纸号。`sheets` 和 `pdf_pages` 只算正文，`total_sheets` 和 `total_pdf_pages` 包含独立页。`utilization` 为正文纸块面积除以实际正文原纸总面积，范围 0–1。
2. 每张的 `pieces[]` 包含 book、copy、batch、book_sheet，依次表示书号、份号、帖或批号、书内原纸号，均从 1 开始。按此四元组分拣。`box_mm` 是正面原纸上的左、上、右、下。`rotation` 为正面顺时针旋转角，裁下后逆向旋回。`front`、`back` 格内坐标以及 `guides_mm` 是以未旋转纸块左上为原点的局部毫米值。格内按[常规绘制规则](Rendering.md)处理原稿号、跨页、180° 和爬移，缩略图键要包含书号。
3. 把局部内容用纸块的 `front_matrix` 或 `back_matrix` 转到原纸，之后应用输出组 calibration 相应面的矩阵。均用 [a,b,c,d,e,f] 表示 x'=ax+cy+e，y'=bx+dy+f。旋转、翻边和背面配对都已纳入纸块矩阵。切勿再应用 rotation 或额外镜像。`items[].cuts_mm` 是按刀序排列的正面原纸线段 [x1,y1,x2,y2]。只切指定线段，分拣后再处理各块内部折线及切口。
4. `requires_bundle` 为真必须选择 ZIP。否则允许单个 PDF。手动翻面按各输出组 calibration.manual 指定的文件顺序打印。ZIP 包含 `assembly.txt`、各打印文件和 `assembly.json`，最后一项按响应 Schema 下 `#/$defs/GangResult` 验证，内容与 result 一致但省略 output。独立页从 inserts 取 book、copy 和 assembled_leaf。保存或分享装配单前注意 label 可能含书名。完整的多书清单和原稿使用[合版工程格式](Projects.md)。
