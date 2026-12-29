# MangaPr

**面向家用双面打印机的漫画与书籍拼版工具。** 把 PDF、CBZ、ZIP 或图片排成可双面打印的印张。可选裁切堆叠制作散页书，也可对折套帖，按帖装订。

MangaPr is a C++20 command-line tool for duplex cut-and-stack and folded signature imposition. It runs locally, accepts UTF-8 JSON and JSON Lines, and requires no Python runtime or AI model.

**开发图形界面或接入自动化**　从[第三方 GUI 接入指南](docs/README.md)开始。参阅[全部命令](docs/API.md)、[响应 Schema](native/response.schema.json)、[预览与动画](docs/Rendering.md)、[工程格式](docs/Projects.md)和[版本变更](CHANGELOG.md)。免安装包内附同一套文档和可运行示例。

[项目职责和开发路线图](ROADMAP.md)

## Windows x64 免安装版

在 [GitHub Releases](https://github.com/kurokuroneko/MangaPr/releases/latest) 下载文件名以 `-windows-x64.zip` 结尾的压缩包。完整解压，在包含 `mangapr.exe` 的文件夹里打开 PowerShell。保留同目录的 DLL，无需安装 Python 或 MSYS2。

```powershell
.\mangapr.exe --version
.\mangapr.exe inspect --input examples\color-check.pdf --geometry --color
.\mangapr.exe proof --paper A4 --rows 2 --cols 2 --flip long --output proof.pdf
```

可用 `Get-FileHash .\MangaPr-v0.3.1-windows-x64.zip -Algorithm SHA256` 校验下载文件。按实际版本替换文件名，与同一发布页的 `.sha256` 文件对照。下文的构建示例使用 `./build/bin/mangapr`，免安装版在 PowerShell 中改用 `.\mangapr.exe`。

## 多书合版

`gang` 可把不同书稿、开本和装订方式拼到同一张原纸。v0.3.1 使用协议 1、Schema 1.5.0。每本书独立设置成品宽高和份数。保持原大，允许旋转 90°。CLI 在几种直线裁切方案里优先选用纸少的方案，再优先共纸和少裁切。未穷举全部排法。

```powershell
.\mangapr.exe gang --paper A4 --flip long --books examples/gang-books.json
.\mangapr.exe gang --paper A4 --flip long --books examples/gang-books.json --output gang.zip
```

[两本编号样书](examples/gang-books.json)的第一页为正面。A4 纵向、长边翻转、实际大小 100% 双面打印。先沿距上边 148 mm 的线裁开，再去除下半张底部 1 mm 余边。只把下半张在距左 105 mm 处裁开。得到一张 A5 书叶和两张 A6 书叶。A5 逆时针转 90° 还原。边缘无法印出标记时请按装配单坐标量取。

使用 `mangapr gang --books examples/gang-books.json --stocks examples/gang-stocks.json --output mixed.zip` 可试用[混合用纸清单](examples/gang-stocks.json)。清单先用一张 A5，再用 A4，按各自翻边分别出文件。也可在支持该格式的 GUI 打开[合版工程](examples/contract/gang.mangapr)，查看 A4 用完后接着用 A5 的例子。参阅[工程格式](docs/Projects.md)。

将书目中的 `pages` 换成 `input` 文件路径即可使用真实书稿。纸种、厚度、克重、印刷模式或单双面不一致的书块分组输出。ZIP 附逐张裁切及装配说明。单组且无独立插页、手动翻面时也可直接指定 .pdf。详见[合版请求与预览](docs/API.md#11--gang)。

## 同纸多本与分帖

适用于 v0.3.1，协议 1，Schema 1.5.0。旧版 v0.2.0 不含以下参数。

```powershell
# A4 纵向，上下各排一份对折小册。100% 双面打印，沿中间横线裁开
.\mangapr.exe proof --imposition signature --orientation portrait --flip long --copy-grid 2x1 --binding left --output twins.pdf
# 68 页，17 张分成 4、4、3、3、3 张
.\mangapr.exe plan --pages 68 --imposition signature --batch-size 4 --signature-mode balanced --detail summary
# 36 页，在正文 P10、P24 后分帖，同时拼两份，附装配单
.\mangapr.exe export --pages 36 --imposition signature --orientation portrait --flip long --copy-grid 2x1 --signature-breaks 10,24 --cut-marks --output custom.zip
```

- `--copy-grid 行x列` 将每份相同的正文排在同一原纸上，默认 1×1，每维 1–4。覆盖五种拼版方式。每份保留自己的网格和叠号，先沿份与份之间的裁线分开，再分别配帖或合叠。编号校样有 COPY 份号。实际成品受最小书叶尺寸、留白及折叠网格限制。明确指定成品尺寸时，放不下会报错。
- 对折套帖和裁一刀套帖支持 `--signature-mode fixed|balanced|custom`。默认 fixed 按上限排满。balanced 先取最少帖数，余张从第一帖开始每帖多分一张。`--batch-size 0` 无上限，均衡时整本一帖。
- `--signature-breaks 10,24` 自动启用 custom。按调序、拆跨页和抽出插页后的正文 P 页码指定分界，包含对位空白，不数分帖补白。用逗号分隔递增偶数，末页自动收尾，每帖单独补白。不可切开跨页。非零 batch-size 仍是上限。自定义校样请用 export 导出编号样书，proof 固定试印单份网格和翻边，支持同纸多本。
- [完整接口](docs/API.md#同纸多本与分帖)包含返回字段、插页处理和动画坐标。混纸、校准和局部补印继续使用原纸尺寸和全卷纸号。

## 先试印两张纸

免安装版可直接打印上一步生成的 `proof.pdf`。从源码构建的用户可在项目根目录的 MSYS2 CLANG64 终端运行以下命令。

```bash
./build/bin/mangapr proof --paper A4 --rows 2 --cols 2 --flip long --output proof.pdf
```

1. 打开四面的 `proof.pdf`，选择 A4 纵向、长边翻转、实际大小 100%、每面一页。关闭打印驱动的多合一和跳过空白页。
2. 把第 1 张正面朝上放在第 2 张上，箭头朝上，对齐后沿虚线裁成四叠。
3. 按正面的 #01 至 #04 从上到下叠放。翻阅应依次看到 1–16。若背面倒置，先检查驱动翻边和纸张方向。

## 单张 8 页

以下三种拼版每张原纸容纳 8 个页位，按原纸等分，不足 8 面在末尾留空。纸张预设和自定义尺寸均可用。默认右装订，以下示例选择左装订。先用 `proof` 印一张编号校样，折好后应顺序读到 1–8。

| `--imposition` | 默认打印方式 | 操作 |
|---|---|---|
| `cut-fold` | 纵向 2×2，双面长边翻转 | 横向裁开，正面朝上，下半张放到上半张下方，对齐后一起对折。按纸号由外向内套入。 |
| `quarto` | 纵向 2×2，双面长边翻转 | 上半张向后折，再将书脊一侧向后折。裁开顶部封闭边，保留书脊。每张一帖。 |
| `mini-zine` | 横向 2×4，单面 | 预折八格，横向中线只切开中间两格。印刷面朝外将上半张向后折，推拢两端，使中缝张成十字，再将纸翼绕到封面后。每张独立成册。 |

```powershell
.\mangapr.exe proof --imposition mini-zine --binding left --output sample.pdf
.\mangapr.exe export --imposition cut-fold --input book.pdf --batch-size 2 --cut-marks --output booklets.pdf
.\mangapr.exe plan --imposition quarto --pages 8 --binding left --animation
```

打印用实际大小 100%，关闭多合一和跳过空白页。上排倒置用于折后转正。`--cut-marks` 会印折痕两端的短虚线、裁一刀套帖的水平裁线或 Mini Zine 的局部切口。十字折的上封边在折好后才裁开。可导出 ZIP 查看 `assembly.txt` 的操作说明。

三种方式支持混纸和逐页印刷，网格固定。`cut-fold` 的 `--batch-size` 指每帖完整原纸张数，0 表示整本套一帖，图形界面默认每帖 1 张。其余两种每张独立，接受 0 或 1。

### 折叠数据接口

```json
{"command":"plan","imposition":"mini-zine","pages":12,"binding":"left","detail":"all","animation":true}
```

- `sides` 是每张的打印面数，单面模式的 `back` 为空数组。`guides_mm` 的线段以原纸左上为原点，依次给出两端的 x、y 毫米坐标。类型为 `fold`、`cut` 或 `slit`。仅 `cut` 是贯穿原纸的裁线。
- `fold_steps` 按加工顺序列出动作和操作提示。`line_mm` 在执行该动作时的纸张位置上标出操作线。`plan --animation` 为每一步附加 `frames`，原有 `signature` 模式同样支持。混纸时按实际使用的用纸分组返回步骤和动画，纸厚、翻边、折线和切口取自对应分组。
- `animation.panels` 把物理纸块映射到当前印张的正反面数组下标（从 0 开始）。背面贴图先补偿 `back_turn`，再按背面朝外放置。每帧 `panels` 使用 `pose_fields` 的顺序，坐标原点在平铺纸中心，向右、向下、向观察者为正，先绕纸块中心旋转 X，再旋转 Y。距离用毫米，角度用度。相机参数见 `camera_fields`。层间距由纸厚和显示倍数决定。

## 对折套帖

`--imposition signature` 为每面两页的书帖拼版。默认横向、短边翻转，沿用默认右装订。横排中文书通常选 `--binding left`。先用两张纸试折，再打印长书。

```powershell
.\mangapr.exe proof --imposition signature --binding left --output fold-test.pdf
.\mangapr.exe plan --imposition signature --binding left --pages 50 --detail all
.\mangapr.exe export --imposition signature --binding left --input book.pdf --batch-size 4 --cut-marks --output folded.pdf
```

- `--batch-size 0`（CLI 默认）将整本套成一帖，适合薄册。设为 4 则每帖最多 4 张纸，即 16 页。末帖自动缩短，只补到 4 页的倍数。1 表示每张单独对折，再按序配帖。
- 50 页左装订、整本一帖需要 13 张。外张正面为 50｜1，背面为 2｜49。最内张正面为 26｜25，背面全空。恰缺两面时默认在中心留一个空白对开，`--signature-padding end` 可改为在帖尾补白。缺一面或三面时均在帖尾补白。
- 以实际大小双面打印，关闭多合一和跳过空白页。正面朝外，每张沿中线对折，第 1 张包住第 2 张，依次套入。每帖独立成组，按帖号顺序配帖。两张校样应读出 1–8。启用 `--cut-marks` 后正面上下的短虚线为折标，**中线不可裁开**。自定成品尺寸时只裁外围余边。
- 该模式固定 1 行 2 列，支持其他纸型、翻边、调序、跨页和独立插页或折页。支持在同一帖内同时设置 `stocks` 和 `print_rules`。导出 ZIP 可获得逐帖装配单。厚纸宜减少每帖张数。

JSON 调用示例为 `{"command":"plan","pages":50,"imposition":"signature","binding":"left","batch_size":0,"signature_padding":"center","detail":"all"}`。返回的 `batches` 按帖排列，`items[].layer` 从外到内计数。`fold_mm` 为折线距原纸左边的距离，`cuts_mm` 只含裁线，`center_blank_after` 表示在哪个正文位置后留出两面空白。默认 `cut-stack` 保持原有裁切堆叠行为。

### 折叠拼版混纸

以下请求为 16 页左装订编号样书。普通 A5 内页用黑白，含第 1 页的最外张改用双面哑光彩喷纸彩印。运行 `mangapr run job.json` 查看计划。导出时把 `command` 改为 `export`，移除 `detail`，增加 `"output": "book.zip"` 和 `"cut_marks": true`。

```json
{
  "command": "plan", "detail": "all", "pages": 16,
  "imposition": "signature", "binding": "left", "leaf_mm": [105,148],
  "stocks": [
    {"paper": "A5", "mode": "mono"},
    {"paper": "A4", "sources": "1", "paper_profile": "duplex-inkjet"}
  ],
  "print_rules": [{"source": 1, "mode": "color"}]
}
```

- `signature`、`cut-fold`、`quarto`、`mini-zine` 按整张原纸分配库存。页序、帖号、补白和层次先确定，纸张变化不拆帖。跨页的每个半页都参与分配。插页和独立折页沿用各自的纸型设置。
- 原稿号决定专用纸，未指定的印张按库存顺序分配。同张原纸上指定不同用纸或同时要求黑白和彩印，会返回冲突的全卷纸号和原稿号。只改颜色时覆盖用纸行的默认模式并共用库存。每张纸只计一次。
- 省略 `leaf_mm` 时，以基础纸等分后的尺寸为上限，等比缩小到全部列出的正文纸型都能容纳固定折叠网格。包含未消耗的库存行。显式成品尺寸保持不变，放不下时返回错误。各纸居中放置，折前先去掉外裁线以外的余边。
- 混纸折叠的 `batches[]` 仍代表整帖，按 `items[].stock_id` 在 `stocks` 查找文件、纸厚、裁线、折线、校准和动画。编号从 1 开始。`sheet` 为全卷纸号，`layer` 为帖内顺序，`file_sheet` 为文件内纸号。手动双面另有 `pass_pages` 标明正背文件的实际页号。ZIP 的 `assembly.txt` 逐张列出配帖顺序。局部导出、续打仍按全卷纸号选择。

### 套帖爬移补偿

`signature` 和 `cut-fold` 的计划、导出和校样默认开启 `--creep auto`。需要保持原位时指定 `--creep off`，对应 JSON 字段为 `creep`。其余拼版不套帖，省略该选项即可。校样按校样自身的张数计算，检查正式书帖最内层时请查看实际计划或试印完整一帖。

每帖单独从外向内计数。最外层固定，混纸时每一层的内移量按它外侧各层的纸厚之和估算。同厚度时，第 k 层每页朝书脊内移约 `(k − 1) × 单张纸厚`。这是单页位移，左右页分别向内移相同距离。方向参考 [Adobe 的套帖内移说明](https://helpx.adobe.com/indesign/desktop/print/print-booklets/adjust-creep-settings-in-booklets.html)，估算参考 [Print Production Lab 的层数模型](https://printproductionlab.com/tools/booklet-creep-calculator.html)。纸张压实、折痕和装订方式都会影响实际结果，建议用同批纸试折核对。

对折套帖每张原纸算一层，裁一刀套帖每张原纸的上、下条依次算两层。末帖按实际套入层数计算，保留补白，独立插页和折页不参与。以 0.107 mm 的纸为例，4 张对折成一帖，每页依次内移 0、0.107、0.214、0.321 mm。每页最多移动安全边与装订留白之和，保证内容框不越过折线。达到限制时可减少每帖张数或增加装订留白。页面比例、裁线、折线及原稿顺序保持不变。

```powershell
mangapr plan --pages 50 --imposition signature --batch-size 4 --paper-profile copy --gsm 80 --thickness-mm 0.107 --sheet 4
mangapr export --input book.pdf --imposition cut-fold --batch-size 2 --thickness-mm 0.12 --creep auto --output print.pdf
```

- 整体 `creep` 汇总预计内移量最大的一帖，各帖的 `batches[].creep` 给出本帖数据。`nested_layers` 是套入层数，`estimated_mm` 是理论最大单页位移，`max_auto_mm` 是受留白限制后的值，`limited` 标明自动补偿是否受限，`max_shift_mm` 为当前设置实际采用的最大位移。
- 正反面各页位返回原始框 `box_before_mm`、自动补偿框 `box_auto_mm` 和实际输出框 `box_mm`。`auto_creep_mm` 与 `creep_mm` 分别表示自动和实际横向位移，按各印刷面的坐标向右为正，向左为负。关闭补偿时实际位移为零。

## 从 Windows 打印机驱动填写

CLI 通过 [EnumPrintersW](https://learn.microsoft.com/en-us/windows/win32/printdocs/enumprinters) 枚举本机已安装的队列，含已连接的共享打印机。只对指定的已安装队列调用 [DeviceCapabilitiesW](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-devicecapabilitiesw)。Windows 可能连接对应的打印服务器。查询不会提交打印作业、访问书稿或更改系统打印设置。

仅在用户明确同意后调用以下命令。第一条列出名称，第二条的设备名必须与列表中的名称完全相同。直接调用 CLI 每次都要传授权标志，普通拼版和导入配置均不会触发设备查询。

```powershell
mangapr printers --allow-printer-access
mangapr printers --allow-printer-access --device "列表中的打印机名称"
```

JSON 请求使用 `{"command":"printers","allow_printer_access":true}`。省略 `device` 返回 `result.devices`，指定名称则返回 `result.printer` 和驱动介质名 `result.media_names`。可将 `result.printer` 单独保存为 UTF-8 JSON，或直接作为 `plan`、`proof`、`export` 的 `printer` 参数。

驱动可能只报告部分能力。CLI 按毫米匹配纸型，保留可用范围内的非标准尺寸。只将明确识别的介质映射到通用纸种。打印技术、克重、纸厚、后部进纸、无边距及自动双面专用范围留给用户补充。读取不到的字段省略，未识别的介质名称可供手动核对。

## 打印机校准

各张测试纸和正式印张都按 **100% 实际大小** 打印。使用相同纸张、方向、进纸口和驱动选项，关闭适合页面、多合一、逆序和跳过空白页。驱动设置改变后建议重新测试。

1. **手动双面走纸**。取两张纸，标记进纸前缘。单面顺序打印 `feed` 第 1–2 页（F1、F2）。保持整叠，墨干后按选定动作放回原纸槽，让空白面受印。单面顺序打印第 3–4 页（B1、B2）。若同面重印要换动作重试。正面朝自己、箭头向上，绕选定翻边翻到背面。记录 B1 对应的正面纸号及其箭头是否倒置。B1 在 F2 背面表示背面文件要倒序，倒置表示背面需额外旋转 180°。
2. **可打印区域**。单面打印 `area`，TOP 向上。每小格 1 mm，长线间隔 5 mm。检查中央标尺，再用直尺测量纸边至墨条起始处的空白距离。`margins_mm` 顺序为左、上、右、下。若两面不同，每边取较大值。Windows 上经授权读取驱动时可传 `--device "已安装队列名" --paper 210x297`。CLI 使用临时设备信息上下文和 [GetDeviceCaps](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-getdevicecaps) 读取默认驱动设置下的可打印范围，尺寸不符则省略。以实测为准。边距仅影响检查和预览，不自动缩小原稿。
3. **正背套准**。将 `register` 的两页印在同一张纸正反面。自动双面选择校准指定的翻边。手动双面按刚才的放回动作分两次单面打印。按指定边翻纸，背面 BACK 朝自己、箭头向上。透光观察中间的背面实心十字相对正面空心十字的偏移，向右、向下为正，单位 mm。背面相对正面顺时针偏斜为正，单位度。可选填左右两个十字中心的实测距离，CLI 以标注的基准长度独立校正两面等比缩放。最后打印 `verify` 复测。重复校准请从未套准的 `register` 测试纸开始，以免重复计入补偿。

### CLI 与配置

校准文件为一个记录对象。最小示例为 `{"paper_mm":[210,297],"feed":"tray","flip":"long"}`。完整[示例](examples/calibration.json)包含演示测量值，不能直接当作本机的实测值。

```powershell
mangapr calibrate --calibration examples/calibration.json --test feed --output feed.pdf
mangapr calibrate --calibration examples/calibration.json --test verify --output verify.pdf
```

JSON 接口接收 `{"command":"calibrate","calibration":{"paper_mm":[210,297],"feed":"tray","flip":"long"}}`，未指定 `output` 时只返回计算结果。指定 PDF 路径可生成 `feed`、`area`、`register` 或 `verify`。测试纸也由 C++ CLI 生成。

| 配置 | 说明 |
| --- | --- |
| `printer.feed` | 当前进纸路径。主纸盒 `tray`（默认）、后部 `rear`、其他 `other`。不会代替用户切换驱动纸槽。 |
| `printer.calibrations` | 校准记录数组。用实际印张 `paper_mm`（宽、高，保留方向）、进纸路径 `feed`、翻边 `flip`（`long` 或 `short`）匹配。最多 100 组，同一组合不能重复。 |
| `manual` | 仅需分两次打印时提供。放回动作 `reload` 为 `lr` 左右翻、`tb` 上下翻、`rotate` 平转或 `keep` 原样放回。`paired` 为 1 或 2，`inverted` 为布尔值。 |
| `margins_mm` | 四边不可打印距离。校准结果的 `printable_mm` 为可用矩形左、上、右、下坐标。 |
| `registration` | 背面测量误差 `dx_mm`、`dy_mm`、`angle_deg`，正背标尺实测长度 `front_mm`、`back_mm`。省略的项目不补偿。 |

将记录放入打印机 JSON 的 `calibrations` 数组后，`plan`、`export` 和 `proof` 沿用 `--printer`。CLI 对内容和标记一起补偿，保持 PDF 纸张尺寸及原始拼版页序，`front_matrix`、`back_matrix` 使用左上角原点的毫米坐标。未匹配的双面规格使用原始拼版。单面文件只使用正面补偿。校准只能校正稳定的系统误差，无法消除每次进纸的随机偏差。

匹配手动双面记录时 `manual_bundle` 为真，请使用 ZIP 输出。每对文件先打印 `01-front`，再按 `assembly.txt` 的说明放回整叠，打印 `02-back`。两次均选择单面顺序打印，不要额外倒序、跳过空白或自行分拆同一对文件。`03-guide` 仅供参考。印张的 `pass_pages` 是它在前后两个文件中的页号。打印完先按正面纸号恢复顺序，再分批裁切或折叠。

## 打印机兼容性检查

无需提供品牌或型号。省略 `printer` 或传入 `{}` 时跳过检查。以下[示例配置](examples/printer.json)允许 A4 和 Letter 自动双面。用 A5 拼版会得到 `duplex_size` 提醒。

```powershell
mangapr plan --pages 20 --paper A5 --printer examples/printer.json --detail summary
```

`plan`、`proof` 和 `export` 都可用 `--printer FILE`。JSON 请求直接传 `printer` 对象，所有参数都可省略。未填的限制不参与判断。

| 字段 | 含义 |
| --- | --- |
| `technology`, `color` | `inkjet`、`laser` 或 `led`。布尔值 `color` 只核对明确指定的彩印任务。 |
| `max_paper`, `max_thickness_mm` | 最大原纸尺寸和单张厚度。尺寸为标准纸名或毫米数组，比较时允许旋转。 |
| `plain_min_gsm`, `plain_max_gsm`, `special_max_gsm` | 普通纸克重上下限与特殊纸克重上限。通用纸的类型未知时提醒手动确认。 |
| `papers`, `profiles` | 一般进纸支持的标准纸名或毫米尺寸列表、纸种 ID 列表。未列出时提示核对，独立于自动双面范围。 |
| `duplex` | `manual` 提醒手动翻面，`auto` 可进一步限定自动双面的适用范围。 |
| `duplex_papers`, `duplex_profiles` | 自动双面支持的尺寸列表、纸种 ID 列表。每组可独立省略，填写时至少包含一个选项。 |
| `duplex_min_gsm`, `duplex_max_gsm` | 自动双面克重上下限。单面小册与没有背稿的插页、折页跳过双面检查。独立页的 `sides` 为 1 时只需打印该文件第 1 页，PDF 仍保留空白背面。 |
| `rear_feed`, `borderless` | 布尔值。支持后部进纸时给出特殊纸进纸提示。不支持无边距且安全边为零时提示裁边风险。 |

`result.compatibility.items` 按实际使用的正文用纸、彩印分组和独立插页文件返回，跳过未用库存。每项包含 `status`、文件名、原纸尺寸、纸种及 `issues`。每条诊断提供 `code`、`severity` 和中文 `message`。`error` 表示与已填条件冲突，`warning` 表示需要核对，`ok` 仅表示已填条件内未发现冲突。顶层 `conflicts` 和 `warnings` 按每项最严重的结果计数。

检查不会更改拼版、发送打印任务或阻止导出。ZIP 内的 `assembly.json` 和 `assembly.txt` 保留检查结果。涂层适用范围、纸张双面可印性和真实走纸表现仍需按说明书及实物校样确认。

## 纸厚与装订估算

所有拼版、标准纸型和自定义尺寸都默认使用 **普通复印纸**（`copy`），80 g/m²，厚度 0.100 mm。选择 `generic` 可保留原来的未知克重和 0.100 mm 厚度。直接打印不需要准备纸张数据库。纸种与尺寸可以自由组合，改变纸张尺寸或方向会保留纸种、克重和厚度。

下表是软件提供的起始值，实际纸张可能不同。克重是单位面积的质量，同一克重可能对应不同厚度。克重用于检查进纸和自动双面限制，书芯估厚、套帖爬移及折叠动画使用单张厚度。可填入纸厂标称值，也可量取 100 张未折纸的总厚度后除以 100。

| 纸种 | `paper_profile` | 参考克重 (g/m²) | 参考单张厚度 (mm) |
| --- | --- | ---: | ---: |
| 普通复印纸 | `copy` | 80 | 0.100 |
| 通用纸（自定义） | `generic` | 留空 | 0.100 |
| 双胶纸 | `offset` | 80 | 0.100 |
| 轻型书纸 | `lightweight` | 70 | 0.110 |
| 再生纸 | `recycled` | 80 | 0.100 |
| 彩色复印纸 | `tinted` | 80 | 0.100 |
| 彩印纸 | `color` | 100 | 0.106 |
| 喷墨专用纸 | `inkjet` | 100 | 0.120 |
| 哑光彩喷纸 | `matte-inkjet` | 120 | 0.150 |
| 双面哑光彩喷纸 | `duplex-inkjet` | 140 | 0.170 |
| 哑光相纸 | `matte` | 170 | 0.220 |
| 高光相纸 | `glossy` | 200 | 0.210 |
| 半光相纸 | `satin` | 200 | 0.210 |
| 激光涂布纸 | `laser-coated` | 128 | 0.120 |
| 卡纸 | `card` | 180 | 0.210 |
| 牛皮纸 | `kraft` | 100 | 0.130 |

```powershell
mangapr plan --pages 198 --detail summary
mangapr plan --pages 50 --imposition signature --paper-profile copy --gsm 75 --thickness-mm 0.103 --detail summary
```

- `schema` 返回 `papers_mm`、`default_paper_profile` 和 `paper_profiles`。纸种的 `group` 决定按普通纸还是特殊纸检查克重。仅技术专用纸带 `technology`，其中 `toner` 适用于激光和 LED。旧任务中指定商品的 ID 需要改成通用纸种并填入原来的克重和厚度。
- `paper_profile` 选择纸种并载入参考值，`gsm`（正数，JSON 中用 `null` 表示未知）和 `thickness_mm`（0.001–5 mm）可分别覆盖。子项省略纸种时沿用上级设置，单独指定一项不会清掉另一项。
- `stocks` 中的各批用纸、`specials` 中的插页和折页可单独指定。对 `print_rules` 设置纸种、克重或厚度需同时指定专用纸 `paper`，其纸厚优先于插页设置。一个双面书叶只能用一种纸。拆分跨页跟随所在正文用纸。
- `paper_layers` 为保留的物理纸层数，`estimated_stack_mm` 为这些纸层在装订处的厚度之和。全卷含独立插页，每张插页或折页按一层计。批次仅统计本批正文。混纸按各纸种的实际用量相加。散页剔除两面均空的余料，折叠保留补白。对折套帖每张算 2 层，裁一刀套帖和十字折各算 4 层，单面 Mini Zine 算 8 层。多册合计与单册估厚可分别查看全卷和批次结果。
- 估算不计胶、折痕、折翼局部增厚和压实影响。纸厚会调整折叠动画的层间距，动画用 `animation.thickness_scale` 标出的倍数放大显示。估算值保持实际毫米数。套帖补偿始终按实际纸厚计算。

## 构建与测试

当前验证平台为 **Windows x64**。安装 [MSYS2](https://www.msys2.org/)，打开 **CLANG64** 终端，安装编译工具和原生依赖。

```bash
pacman -S --needed mingw-w64-clang-x86_64-{clang,cmake,ninja,nlohmann-json,libarchive,libwebp,libexif,libmupdf,llvm-tools}
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/bin/mangapr --version
```

维护者可用 `python tests/geometry.py ./build/bin/mangapr.exe --seed 3101 --cases 100` 复现 GitHub Actions 的几何检查。脚本只用 Python 标准库，换用其他种子可扩充随机样本。失败时会输出种子和最后一条 JSON 请求。

构建、运行 CLI 和 CTest 均无需安装 Python。额外的开发期 [Schema 校验](docs/Versioning.md)使用 Python。本仓库仅包含命令行项目。要在普通 PowerShell 或其他目录运行，可在 PowerShell 中执行 [copy-runtime.ps1](https://github.com/kurokuroneko/MangaPr/blob/main/copy-runtime.ps1)，把本地 MSYS2 依赖复制到可执行文件旁。工具链安装到其他位置时请传 `-LibraryDirs`。

```powershell
.\copy-runtime.ps1
.\build\bin\mangapr.exe plan --pages 198 --batch-size 10 --detail summary
```

## 从原稿到打印文件

```bash
# 内置 8 页样本。第 2、5 页有蓝色色块，第 2 页同时为横向大图
./build/bin/mangapr inspect --input examples/color-check.pdf --geometry --color

# 手动确认把第 2 张原稿拆成对开页，先看计划再导出
./build/bin/mangapr plan --input examples/color-check.pdf --spread 2 --detail summary
./build/bin/mangapr export --input examples/color-check.pdf --spread 2 --cut-marks --output book.pdf

# 用编号样书试验混合用纸和独立折页
./build/bin/mangapr export --pages 36 --leaf-mm 105x148 --stocks examples/stocks.json --cut-marks --output mixed.zip
./build/bin/mangapr export --pages 16 --specials examples/specials.json --gutter-mm 3 --output inserts.zip
```

- **原稿** 支持 PDF、CBZ、ZIP、图片目录和单张 JPEG、PNG、WebP。压缩包与目录中的图片按文件名自然排序。可用 `inspect --names` 核对顺序。每卷最多 10000 页。加密文件不支持，PDF 表单和批注请先扁平化。
- **拼版** 默认 A4 纵向、2 行 2 列、长边翻转、右装订、安全边 4 mm。纸张可用预设或 `--paper 216x280`。每边 40–1200 mm，每维 1–8 格。用 `--binding left` 切换左装订，用 `--gutter-mm 3` 指定额外装订留白。
- **调序** 页码从 1 开始。`--move 2,5-7:10` 将当前第 2、5、6、7 页按原顺序移动到从第 10 页开始的位置。多次移动顺序执行，特殊页规则始终按原稿编号定位。
- **批次** `--batch-size 10` 表示每批最多裁 10 张。默认 0 表示整卷。每批单独裁切、合叠，再按批号合并。保留对位空白，只丢弃装配单标出的全空填充叶。
- **输出** 默认不覆盖已有文件。确认替换时传 `--overwrite`，不能覆盖输入文件本身。工具生成打印文件，打印机选纸、单双面和颜色模式由用户设置。

## 特殊页面与混合用纸

| 规则 | 用途 |
| --- | --- |
| [specials.json](examples/specials.json) | `spread` 将横图拆到偶数面开始的对开页。可指定分割比例。`foldout` 和 `insert` 按独立纸张输出，支持正背面、展开净尺寸、折线和书脊避让 |
| [stocks.json](examples/stocks.json) | 每行填写纸型和可用张数，按列表顺序消耗普通纸。省略张数表示不限。使用 `sources` 预留专用纸。各纸型按统一书叶尺寸自动计算方向和拼数 |
| [print-rules.json](examples/print-rules.json) | 使用 `--print-rules` 指定原稿的彩印或黑白模式，也可另备纸张。正背面共用一张书叶，冲突会报错 |

尺寸和颜色检测只给建议。彩页预检采样最长边约 384 像素，以 RGB 最大、最小通道值相差至少 32 的像素占比达到 0.5% 为候选条件。扫描偏色、水印和低饱和度可能影响判断。可用 `thumbnail --input book.cbz --page 2` 获取 Base64 PNG 复核。

混合用纸、独立书叶或指定印刷模式时请导出 ZIP。解压后按 `assembly.txt` 逐文件设置纸张和颜色，按批号合叠。同一份 PDF 可能分属不同批次。PDF 保留原稿颜色。完整机器可读计划在 `assembly.json`。

## 局部导出与分面续打

`plan`、`export` 和 `gang` 使用相同的顶层 `subset`。始终传完整原稿、原始页序和同一套排版、校准、裁线设置。CLI 先完成全卷拼版，再按全局纸号筛选。正文纸号从 1 到 `sheets`，跨批次和用纸连续计数。独立插页与折页按 `inserts` 数组顺序接着编号。保留双面正文的空白面，单面小册和单面插页只有正面。

```powershell
mangapr plan --pages 48 --detail summary --sheets "2,4-5" --side back
mangapr export --pages 48 --sheets "2,4-5" --side back --output backs.pdf
mangapr plan --pages 48 --sheets "1-3" --side front --mark printed
mangapr export --pages 48 --completed progress.json --remaining --output resume.zip
```

`progress.json` 示例为 `{"front":[1,2,3],"back":[1,2]}`。最后一条命令单独输出第 3 张背面，再输出第 4–6 张双面。对应 JSON 请求为

```json
{
  "command": "export", "pages": 48, "output": "resume.zip",
  "subset": {
    "completed": {"front": [1,2,3], "back": [1,2]},
    "remaining": true
  }
}
```

| JSON 字段 | 命令行 | 作用 |
|---|---|---|
| `subset.sheets` | `--sheets "2,4-5"` | 省略为全部，也支持 JSON 数组。拒绝重复、空范围和越界。单张预览参数 `--sheet` 不能与之合用。 |
| `subset.side` | `--side both\|front\|back` | 默认取所选纸张的全部可印面。 |
| `subset.completed` | `--completed FILE` | 已成功打印的正背面纸号数组。 |
| `subset.remaining` | `--remaining` | 过滤已印面。省略时允许重复补印。 |
| `subset.chunk_size` | `--chunk-size 10` | 同一输出组每包最多 10 张实体纸。先分包后排背面，与装订用的 batch_size 相互独立。 |
| `subset.sheet_marks` | `--sheet-marks` | 只在能裁掉的外侧余纸印全卷纸号、正背面、名义尺寸和方向。核对 marked_faces。 |
| `subset.recovery` | `--recovery FILE` | 按实际文件顺序确认完好出纸，损坏纸清除两面记录，返回全卷未印面。见[恢复流程](docs/Projects.md#卡纸向导与分包)。 |
| `subset.mark` | `--mark printed\|pending` | 显式标记或取消所选面的完成记录，返回更新后的 `result.subset.completed`。CLI 无会话状态，调用方负责保存记录，并与同一份排版请求配套使用。 |

`result.sheets` 和 `result.pdf_pages` 仍描述整卷正文。局部结果读 `result.subset`。其中 `items` 给出原纸号、原文件内纸号、原稿、可印面和选中状态，`completed_faces/total_faces` 是全卷分面进度，`sheets` 和 `pdf_pages` 是本次张数与面数。即使使用 `detail: "summary"`，也会返回这份清单。若已无可印面，预览返回空文件列表，导出报错且不写文件。

`subset.files[].sheets` 给出文件内实际纸号顺序。双面文件每张占连续两页，先正后背。单面文件每张一页。手动双面的 `paired: true` 标记配套的新纸正背文件，已印过一面的旧纸另分组。背面已按校准处理，驱动关闭双面和逆序。使用 `subset.requires_bundle` 判断此次是否必须输出 ZIP。ZIP 中的 `assembly.txt` 仅列本次打印任务，`assembly.json` 同时保留全卷拼版与本次清单。

## 给 LLM 和自动化程序

```bash
./build/bin/mangapr schema
./build/bin/mangapr run examples/plan.json
echo '{"command":"plan","pages":198,"batch_size":10,"detail":"summary"}' | ./build/bin/mangapr run -
```

`schema` 返回 [v1 请求格式和示例](native/schema.json)。`run -` 从标准输入读取一个 JSON，`stdio` 为长驻模式，每行读取一个请求并输出一行结果。所有路径相对于进程工作目录。建议直接写入 JSON，避免把输入拼成 shell 命令。

```jsonl
{"command":"inspect","input":"examples/color-check.pdf","geometry":true,"color":true}
{"command":"plan","pages":198,"batch_size":10,"sheet":11}
{"command":"reorder","pages":8,"moves":[{"pages":"2,5-6","to":4}]}
```

单次调用成功时返回 `{"version":1,"command":"plan","ok":true,"result":{...}}` 等结果。失败时检查 `error.code` 和 `error.message`。退出码 0 表示成功，2 表示请求错误，3 表示文件错误，4 表示处理失败。`stdio` 逐行检查 `ok`，关闭输入后退出。

## 打包与发布

从源码完成 Release 构建后，在项目根目录用 PowerShell 7 运行 `./package-windows.ps1`。自定义 MSYS2 安装路径可传 `-MsysRoot D:\msys64`。脚本从安装记录收集依赖许可证和源码地址，在独立目录解压并测试，成功后将 ZIP 和 SHA-256 文件写入 `dist/`。

维护者将版本标签推到 GitHub 后，[Windows CLI 工作流](https://github.com/kurokuroneko/MangaPr/blob/main/.github/workflows/windows.yml) 自动构建、测试并发布。标签格式为 `v主版本.次版本.修订号`，例如 `v0.3.1`。带后缀的版本（例如 `v0.3.1-rc.1`）标记为预发布。标签的基础版本必须与 CMakeLists.txt 一致，见[版本管理](docs/Versioning.md)。以下为发布示例，已经存在的标签不要重复创建。

```bash
git tag -a v0.3.1 -m "MangaPr CLI v0.3.1"
git push origin v0.3.1
```

## 许可

MangaPr CLI 采用 [GNU Affero General Public License v3.0](LICENSE)（`AGPL-3.0-only`）。项目链接 [MuPDF](https://mupdf.com/)、[libarchive](https://libarchive.org/)、[libwebp](https://chromium.googlesource.com/webm/libwebp/)、[libexif](https://libexif.github.io/) 和 [nlohmann/json](https://github.com/nlohmann/json)。各依赖沿用其各自的许可证。仓库不包含第三方库的二进制文件。
