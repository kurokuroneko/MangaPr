# 从 plan 绘制打印预览

[接入指南](README.md) · [命令接口](API.md) · [可运行双面 SVG 示例](../examples/clients/preview.mts)

## 一张纸对应哪些页

取 `detail:"all"`，依次遍历 `result.batches[].items[]`。裁叠的 batch 是一批，套帖的 batch 是一帖。用如下逻辑绑定当前印张。保留空数组和显式 null 的区别。

```js
const id = item.stock_id ?? batch.stock_id
const g = id == null ? plan : plan.stocks.find(stock => stock.id === id)
const [W,H] = g.paper_mm
const [rows,cols] = g.grid
const [w,h] = g.leaf_mm
const [dx,dy] = g.offset_mm ?? [0,0]
const origin = i => [dx + i % cols * w, dy + Math.floor(i / cols) * h]
```

- `source` 为原稿号，缩略图用它。`order` 记录调序后的原稿号列表。`position` 是经过拆分、抽取独立页和对位的正文页位，留白时可能为 null。`pile` 对应裁叠编号。普通叶两面都为空时对照 `empty_leaves` 及装配单，保留所有对位空白。
- `sheet` 是全卷正文原纸号。`layer` 为套帖内由外向内的次序。`file_sheet` 是用纸分组内的文件纸号，手动双面读 `pass_pages`。独立页在 `plan.inserts`。正文可能为零张。补印以 `subset.items` 和 `subset.files` 为准。
- 上述业务编号从 1 开始。数组下标和动画贴图索引从 0 开始。混纸按 **返回的 id** 查找，印刷模式可从同一行库存拆出新文件，id 可以不等于输入行号。每张切换时同时更新纸幅、留白、翻边、厚度、补偿、裁线和动画。
- `front` 和 `back` 均按该面印刷时的左上到右下逐行排列，背面位置已经算好。单面小册的 back 为空数组。校对翻纸时可用 `axis` 做独立的透视叠加层，`left-right` 对称变换 x，另一方向变换 y。正常的并排打印预览直接画两面，勿再镜像。

**校验图**。执行 `plan --pages 8 --detail all` 时，第一张正面两行为 1、3 和 5、7，背面为 4、2 和 8、6。执行 `plan --pages 50 --imposition signature --binding left --sheet 13` 时，正面为 26、25，背面两个空格，输出仍保留这个背面。

## 多份印张

出现 `copy_grid` 时继续用整张 grid 绘制所有 cell，按 copy 分份，份间边界见 cuts_mm。折叠预览显示第 1 份。animation.panels 的下标仍直接指向整张 front、back，按整纸 origin 换算格内偏移。平面预览使用整张 paper_mm 和 guides_mm。播放时使用 fold_sheet_mm 和 fold_guides_mm 代替这两个字段，步骤线与帧已在分开后单份坐标系中。多份对折的各条折线从 guides_mm 中取 kind 为 fold 的线段，不使用单个 fold_mm。

## 平面与补偿

尺寸单位 mm，每一印刷面左上角为 (0,0)，向右和向下为正。`[W,H]` 是整纸，`[w,h]` 是成品书叶。`box_mm=[l,t,r,b]` 是内容框的两角。SVG 可直接用 `viewBox="0 0 W H"`。Canvas 取 `s=min(viewWidth/W,viewHeight/H)`，居中后乘同一个 s。PDF 使用 72/25.4 点每毫米，底部原点的画布要转换 y 方向。

1. 用 `origin(i)` 画书叶外框。正文格的 `source:null` 留白，`blank` 可区分 alignment 和 padding。普通图像按 `min((r-l)/图宽,(b-t)/图高)` 等比缩放并居中。`rotation` 为 0 或 180 度。使用缩略图可快速定位，最终细节以 CLI 导出的 PDF 为准。
2. `half` 标识原图的 left 或 right。以显示方向的左边为零，按 `split` 分割。栅格宽高 U、V，分割点 c 取 U×split 最近的有效内部像素边界。两半用同一比例 `min((r-l)/max(c,U-c),(b-t)/V)`。先裁出所指原图半边，转正本格角度后上下居中。`(half==="left") !== (rotation===180)` 时贴内容框右边，否则贴左边。避免把较窄的一半单独放大。
3. 套帖的 `box_before_mm` 是原位，`box_auto_mm` 是自动补偿，`box_mm` 是实际输出。切换比较时只换框，省略的框回退到实际框。`creep_mm` 和 `auto_creep_mm` 为有符号水平位移，框中已经包含。`creep.limited` 为真时提示用户检查装订留白。
4. `cuts_mm.x/y` 为贯穿裁线所在的坐标，`guides_mm[].segment` 为 `[x1,y1,x2,y2]`。按 kind 区分 fold 折线、cut 裁线、slit 局部切口。重合线只画一次。`fold_mm` 为对折中线的 x 坐标。辅助线可随时显示，PDF 的实际标记由 CLI 控制。
5. 若匹配 `calibration`，将内容和打印标记作为一组套用 `front_matrix` 或 `back_matrix`。六元数组 `[a,b,c,d,e,f]` 表示 `x'=a*x+c*y+e`、`y'=b*x+d*y+f`，等价于 SVG matrix。手动背面已含所需的整纸旋转，`back_aligned` 可看去除走纸旋转的套准效果。物理纸边和可打印范围不随内容变换。`printable_mm` 为矩形两角，`printable_percent` 为相同顺序的百分数。没有记录就用单位矩阵，未知区域不要标为可打印。

## 独立插页和折页

`inserts[]` 各有自己的 `paper_mm`、`front` 和 `back` 对象、`file`、`sides`。按 `after_body_leaf` 或 `after_body_position` 在书芯插入，`assembled_leaf` 给出装配位置。用 `trim_box_mm` 画展开净边，`relief_box_mm` 标出避让区，显示 `warnings`。仅有正稿时用 sides 判断实际打印面。留意完整 PDF 可能保留空白背页。

展开图按印张坐标绘制。改为折叠视图时先裁出 `trim_mm` 范围。按 `folds` 顺序播放，每项的 `axis` 为 x 或 y，`at_mm` 是印张绝对折线坐标，先减去净边的左或上坐标。`from_edge` 给出移动翼所在边，`flap_mm` 为宽度。进度 p 从 0 到 1，第 i 条折线的局部进度为 `clamp(p*folds.length-i,0,1)`。正投影时翼上坐标 q 映射到 `at+(q-at)*cos(π*局部进度)`，越过 90° 换背面纹理。双轴时侧翼先折，下翼连同重叠层翻起，层次反转。合拢尺寸核对 `closed_mm`。这是用 CLI 折线做的显示插值，独立页没有书帖的 frames。

## 书帖和单面小册动画

请求 `{"command":"plan","pages":8,"imposition":"mini-zine","animation":true}`。从当前用纸 g 读取 `fold_steps` 及 `animation`。只需要文字教程时可关闭 animation，仍可用 `title,instruction,action,line_mm`，步骤线位于该步骤的纸面。折叠动画表现名义纸块运动，校准后的打印偏移在平面预览核对。

1. 每个 `animation.panels[j]` 对应一块 `panel_mm` 大小的双面平面，中心为旋转原点。用 front 和 back 下标分别取 item 对应面的 cell，null 留白。贴图时从 box 减去该下标的 origin，得到局部坐标。若 `back_turn=180`，把局部框 `[l,t,r,b]` 变为 `[w-r,h-b,w-l,h-t]`，同时给图像旋转角加 180°。背面相对正面绕 Y 转 180°，两面开启背面剔除，父节点保留 3D。
2. 平铺原纸中心为世界原点，x 右、y 下、z 朝观察者。长度用 mm，角度用度。按 `pose_fields` 解读每帧的 `panels[j]`，按 `camera_fields` 解读 camera。厚度的演示放大已计入坐标，勿再乘 `thickness_scale`。
3. 进度 p 在 0 和步骤数减一之间，0 为平铺。每一步 frames 数量独立。对同一索引的位姿和相机分量做线性插值，不重算折纸轨迹。

```js
const i = Math.ceil(p)
const frames = g.fold_steps[i].frames
const f = (i ? p-i+1 : 1) * (frames.length-1)
const a = frames[Math.floor(f)], b = frames[Math.ceil(f)]
const mix = (u,v) => u.map((x,k) => x+(v[k]-x)*(f-Math.floor(f)))
const [pitch,yaw,tx,ty,zoom] = mix(a.camera,b.camera)
const poses = a.panels.map((pose,j) => mix(pose,b.panels[j]))
```

4. 例如用 `s=min(viewWidth/(W*1.23),viewHeight/(H*1.27))` 像素每毫米。每块 `[x,y,z,rx,ry]` 按 CSS 顺序 `translate3d(x*s,y*s,z*s) rotateY(ry) rotateX(rx)`，世界节点 `rotateX(pitch) rotateY(yaw) scale3d(zoom,zoom,zoom) translate3d(-tx*s,-ty*s,0)`。实现时长度加 px、角度加 deg。非 CSS 引擎按右侧变换先执行。切换纸张时重建纹理和动画映射，拖动时间轴只更新位姿。
