# MangaPr

**面向家用双面打印机的漫画裁切堆叠拼版工具。** 把 PDF、CBZ、ZIP 或图片排成可双面打印的印张，整批裁开后按叠号合并，得到连续页序的散页书。适合胶装、打孔或活页装订。

MangaPr is a C++20 command-line tool for duplex cut-and-stack imposition. It runs locally, accepts UTF-8 JSON and JSON Lines, and requires no Python runtime or AI model.

## Windows x64 免安装版

在 [GitHub Releases](https://github.com/kurokuroneko/MangaPr/releases/latest) 下载文件名以 `-windows-x64.zip` 结尾的压缩包。完整解压，在包含 `mangapr.exe` 的文件夹里打开 PowerShell。保留同目录的 DLL，无需安装 Python 或 MSYS2。

```powershell
.\mangapr.exe --version
.\mangapr.exe inspect --input examples\color-check.pdf --geometry --color
.\mangapr.exe proof --paper A4 --rows 2 --cols 2 --flip long --output proof.pdf
```

可用 `Get-FileHash .\MangaPr-v0.1.0-windows-x64.zip -Algorithm SHA256` 校验下载文件。按实际版本替换文件名，与同一发布页的 `.sha256` 文件对照。下文的构建示例使用 `./build/bin/mangapr`，免安装版在 PowerShell 中改用 `.\mangapr.exe`。

## 先试印两张纸

免安装版可直接打印上一步生成的 `proof.pdf`。从源码构建的用户可在项目根目录的 MSYS2 CLANG64 终端运行以下命令。

```bash
./build/bin/mangapr proof --paper A4 --rows 2 --cols 2 --flip long --output proof.pdf
```

1. 打开四面的 `proof.pdf`，选择 A4 纵向、长边翻转、实际大小 100%、每面一页。关闭打印驱动的多合一和跳过空白页。
2. 把第 1 张正面朝上放在第 2 张上，箭头朝上，对齐后沿虚线裁成四叠。
3. 按正面的 #01 至 #04 从上到下叠放。翻阅应依次看到 1–16。若背面倒置，先检查驱动翻边和纸张方向。

## 构建与测试

当前验证平台为 **Windows x64**。安装 [MSYS2](https://www.msys2.org/)，打开 **CLANG64** 终端，安装编译工具和原生依赖。

```bash
pacman -S --needed mingw-w64-clang-x86_64-{clang,cmake,ninja,nlohmann-json,libarchive,libwebp,libexif,libmupdf,llvm-tools}
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/bin/mangapr --version
```

构建、测试和运行 CLI 均无需安装 Python。本仓库仅包含命令行项目。要在普通 PowerShell 或其他目录运行，可在 PowerShell 中执行 [copy-runtime.ps1](copy-runtime.ps1)，把本地 MSYS2 依赖复制到可执行文件旁。工具链安装到其他位置时请传 `-LibraryDirs`。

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

单次调用成功时返回 `{"version":1,"ok":true,"result":{...}}`。失败时检查 `error.code` 和 `error.message`。退出码 0 表示成功，2 表示请求错误，3 表示文件错误，4 表示处理失败。`stdio` 逐行检查 `ok`，关闭输入后退出。

## 打包与发布

从源码完成 Release 构建后，在项目根目录用 PowerShell 7 运行 `./package-windows.ps1`。自定义 MSYS2 安装路径可传 `-MsysRoot D:\msys64`。脚本从安装记录收集依赖许可证和源码地址，在独立目录解压并测试，成功后将 ZIP 和 SHA-256 文件写入 `dist/`。

维护者将版本标签推到 GitHub 后，[Windows CLI 工作流](.github/workflows/windows.yml) 自动构建、测试并发布。标签格式为 `v主版本.次版本.修订号`，例如 `v0.1.1`。带后缀的版本（例如 `v0.2.0-rc.1`）标记为预发布。标签决定成品的版本号。本地构建同一版本可在 CMake 配置命令中加入 `-DMANGAPR_VERSION=0.1.1`。

```bash
git tag -a v0.1.1 -m "MangaPr CLI v0.1.1"
git push origin v0.1.1
```

## 许可

MangaPr CLI 采用 [GNU Affero General Public License v3.0](LICENSE)（`AGPL-3.0-only`）。项目链接 [MuPDF](https://mupdf.com/)、[libarchive](https://libarchive.org/)、[libwebp](https://chromium.googlesource.com/webm/libwebp/)、[libexif](https://libexif.github.io/) 和 [nlohmann/json](https://github.com/nlohmann/json)。各依赖沿用其各自的许可证。仓库不包含第三方库的二进制文件。
