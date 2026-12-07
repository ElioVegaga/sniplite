<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite 图标">

# sniplite

**极度轻量的截图贴图工具，核心用汇编开发**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-1677e5?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![版本](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=%E7%89%88%E6%9C%AC&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![系统](https://img.shields.io/badge/%E7%B3%BB%E7%BB%9F-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#下载) [![许可证](https://img.shields.io/badge/%E8%AE%B8%E5%8F%AF%E8%AF%81-MIT-3b82f6?style=flat-square)](../LICENSE)

[**下载**](#下载) | [默认快捷键](#默认快捷键) | [常见问题](#常见问题)

<img src="../pics/zh/demo-edit.png" alt="框选一块区域，直接在上面画圈、箭头、文字和序号" width="66%">
<br>
<img src="../pics/zh/demo-select.png" alt="截图前自动识别鼠标下的窗口和控件，放大镜能看清像素和颜色" width="32.5%"> <img src="../pics/zh/demo-pin.png" alt="把截图或文字钉在屏幕最上层，滚轮缩放" width="32.5%">
<br>
<img src="../pics/zh/demo-ocr.png" alt="识别选区里的文字，表格保持分列" width="66%">
<br>
<img src="../pics/zh/demo-long.png" alt="滚动页面，自动拼成一张长截图" width="66%">

</div>

## 特色

- **快**：按F1截图 领先99%截图软件的截图速度
- **轻**：本体约360KB，无需安装任何运行库，截图和绘图的核心代码用汇编编写
- **能贴图**：把截图钉在屏幕最上层，切到别的窗口也挡不住，对照着看很方便
- **够用**：功能全面，截图，贴图，箭头，文字，马赛克，聚光灯，放大镜 样样都有
- **能量尺寸**：屏幕标尺拖两点就能量出距离、尺寸和角度；按住 Shift 吸附 0°/45°/90°，按住 Alt 从中心量，Enter 复制读数；边缘刻度尺可以常驻屏幕顶部和左侧，细十字准线会跟随鼠标，鼠标停下时显示坐标框；刻度尺和十字线各自独立运行，在托盘菜单里分别开关
- **能识字**：截图里的文字和表格都能识别出来，模块可选，全部在本机完成
- **长截图**：自动滚动页面，边滚边拼接
- **能录屏**：框选区域按 Ctrl+Shift+R，直接录成 MP4（H.264、30 帧），录完自动保存，可随时暂停；从托盘菜单或在首选项的控制页设定的快捷键开始，选区后直接开录
- **干净**：没有广告，开源，无日志，不收集数据
- **多语言**：内置 8 种语言，默认跟随系统，也可以自己选

## 下载

到 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) 下载最新版安装。

也有两个免安装的便携版：`sniplite_<版本>_portable_x64.exe`，以及自带文字识别模块的 `sniplite_<版本>_portable_with_OCR_x64.exe`。

> [!TIP]
> 图标在任务栏右下角，没看到的话点一下那里的小箭头。想让它一直显示，在 Windows 设置里搜索“其他系统托盘图标”，把 sniplite 打开。

## 默认快捷键

| 按键 | 作用 |
| --- | --- |
| **F1** | 截图 |
| **Shift+F1** | 快速截屏：鼠标所在的屏幕直接存成文件（保存位置在首选项里设置） |
| **F2** | 取色器：单击复制颜色并继续取色；Shift 切换 HEX / RGB；Esc 或右键退出 |
| **R**（取色器或标尺里） | 在取色器和屏幕标尺之间切换 |
| **C**（截图时） | 复制光标下的颜色 |
| **F3** | 把复制的图片或文字贴到屏幕上 |
| **Shift+F3** | 隐藏 / 显示所有贴图 |
| **F4** | 截图并识别文字（需要文字识别模块） |
| **Shift+F4** | 截图并直接复制文字 |
| **Enter** | 复制截图 |
| **Ctrl+S** | 保存截图 |
| **Ctrl+T** | 把截图贴到屏幕上 |
| **鼠标中键** | 把截图贴到屏幕上 |
| **Ctrl+O** | 识别选区里的文字 |
| **Ctrl+Shift+C** | 直接复制选区里的文字 |
| **Ctrl+L** | 长截图，自动滚动页面，点状态文字可暂停 |
| **Ctrl+R** | 输入选区的位置和大小，或选一个预设尺寸 |
| **Ctrl+Shift+R** | 把选区录成 MP4 视频，点停止按钮或按 Esc 结束 |
| **暂停按钮** | 暂停或继续录制，暂停的时间不会算进视频 |
| **Esc** | 取消截图 |
| **方向键**、**W A S D** | 把鼠标或选区挪一个像素，同时按住 Shift 挪十个 |
| **滚轮** | 截图时换窗口范围，贴图时缩放 |
| **双击** | 关闭贴图 |

点选区上方显示尺寸的标签也能打开它：位置和大小以像素为单位，和 `sniplite capture --rect` 用的一样，也可以选 1920 × 1080 等预设尺寸。

不选工具时，截图上画的东西都可以拖到别处；选着文字工具时，点一下文字是编辑，拖动是移动。

矩形和椭圆的属性栏右侧提供**空心 / 实心填充**按钮：可以在绘制前选择，也可以选中已有图形后修改；颜色和填充修改均可撤销。点击带 **+** 的色块可打开自定义颜色窗口；旁边的**吸管**可从当前截屏取色，点击像素后应用到选中的标注和后续绘图，按 Esc 或右键仅取消取色，保留当前截图。

输入文字时，方向键、Home、End 和点击可以移动光标；按住 Shift 或拖动可以选中，输入的内容会替换选中的部分。

“截屏并自动复制”默认没有快捷键，可以在首选项的控制页设定：用它截图时，框选松手就直接复制，不再停在工具栏。“取色器”同样默认没有快捷键，可以在那里设定；托盘菜单里也能打开，命令行用 `sniplite pick`。单击复制光标下的颜色（#RRGGBB），按 Shift 在它和 R, G, B 之间切换，按 Esc 或右键退出。

## 常见问题

**软件有多大？**

极其轻量，不到 1 MB。

**为什么这么快？**

截图、画面合成、绘制和截图界面这些要快的部分用 x86-64 汇编编写，其余部分用 C，整个程序不依赖 C 运行库。截图直接从显卡读取屏幕画面，交给系统在显卡上合成显示，比 Windows 常用的截屏方法快很多。

**和其他截图软件比怎么样？**

| 软件 | 下载大小 | 空闲时内存 | 按下热键到可以截图 |
| --- | --- | --- | --- |
| **sniplite** | 0.4 MB | 11 MB | 12 毫秒 |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 毫秒 |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 毫秒 |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 毫秒 |
| Flameshot 15.0.0 | 18 MB | 6 MB | 没测成 |
| ShareX 22.4.0 | 139 MB | 58 MB | 没测成 |

<sub>这是一次不严谨的测试，仅供参考。</sub>

**怎么把截图里的文字提取出来？**

框选一块区域，点识别文字按钮（Ctrl+O），文字会出现在选区旁边的面板里，可以选中、修改和复制。表格会保持分列，粘贴到 Excel 里直接分格，也可以切换成 Markdown 格式。Ctrl+Shift+C 可以直接复制文字。这需要文字识别模块（12 MB，模型是 PaddleOCR PP-OCRv6，运行库是 ONNX Runtime，全部在本机运行）：可以在首选项的文字识别页安装，安装时勾选，或者直接用带 OCR 的便携版。没装模块时不显示文字按钮。按 F4 或 Shift+F4 可以直接开始截图并识别或复制文字。

**怎么取色？**

按 F2（或运行 `sniplite pick`），屏幕上会出现带放大镜的取色器。单击复制颜色并继续取色；Shift 在 `#RRGGBB` 和 `R, G, B` 之间切换；Esc 或右键退出。普通截图时按 C 也能复制光标下的颜色。

**怎么量屏幕上的尺寸？**

点托盘图标选“屏幕标尺”，或者运行 `sniplite ruler`。从一个点拖到另一个点，读数会显示宽 × 高、像素距离和角度。按住 Shift 吸附到 0°/45°/90°，按住 Alt 以按下的位置为中心向两边量；方向键微调终点一个像素，同时按住 Shift 微调十个。按 Enter 或 C 复制读数，按 R 切换到取色器，Esc 退出。想让刻度一直留在屏幕上，运行 `sniplite ruler --edge`（或点托盘菜单里的“边缘刻度尺”）：鼠标所在屏幕的顶部和左侧会出现刻度，按该屏的 DPI 缩放；它不抢焦点、不挡鼠标，也不会进入截图。十字线是另一个独立开关（托盘菜单里的“十字线”或 `sniplite ruler --cross`）：它跟着鼠标，鼠标离开这块屏幕时自动收起；鼠标停下后，旁边的小框会显示当前像素坐标，下方弹出带网格和中心像素标记的像素放大镜。托盘菜单里两项各有自己的勾选，可以只开其中一个。准线和坐标框的颜色可以在 `sniplite.ini` 的 `[sniplite]` 段里用 `cross_color=RRGGBB` 设置（默认 `00D6F5`），重启 sniplite 后生效。运行 `sniplite ruler --edge --hide` 关掉刻度尺，`--cross-hide` 关掉十字线。

**怎么截长图？**

框选区域，按 Ctrl+L，sniplite 会自动滚动页面并把内容拼起来。点工具条上的状态文字可以暂停或继续，也可以自己滚动页面。旁边的预览条显示已经拼好的部分。按 Enter 复制，按 Esc 取消，也可以保存、贴图或者识别其中的文字。

**怎么录屏？**

框选区域按 Ctrl+Shift+R，会出现一个带计时、暂停按钮和停止按钮的小条；点停止或按 Esc 结束，MP4 会存到“录屏保存位置”并弹出提示。设置 → 截屏里有独立的“录屏保存位置”，留空则沿用默认保存位置，目录不存在会自动创建。点暂停（或控制条有焦点时按空格）可以暂停，暂停的时间不会算进视频；鼠标光标也会录进去。录屏走显卡（DXGI 桌面复制 + Media Foundation），需要 Windows 10/11，一次录一个显示器；受硬件保护的内容（部分播放器、DRM 视频）会录成黑屏。录制条本身不会出现在视频里。

**截图保存在哪里？**

按 Ctrl+S 时，保存对话框会打开上次保存的文件夹；第一次保存，或者那个文件夹不在了，就打开你改过的默认保存位置，没改过就打开“图片”文件夹。快速截屏（Shift+F1）直接存到默认保存位置，没改过就是桌面，可以在首选项的截屏页里更改。在那里勾选“截图时同时保存文件”，复制或贴图的截图也会同时存一份到这个文件夹。同一页的“文件名格式”一栏可以选文件怎么命名，有几种日期时间格式。勾选下面的“文件名前加上:”，文件名前面会加上所截窗口的程序名，例如 `Obsidian_sniplite_2026-12-03_10-15-00.png`，也可以在它下方的列表里改成窗口标题。

**快捷键和游戏冲突怎么办？**

在首选项的控制页勾选“全屏程序（如游戏）在前台时让出快捷键”后，只要占满屏幕的程序在前台，sniplite 就会暂时放开快捷键，按键直接交给那个程序，切走后再拿回来。不是全屏运行的程序，可以加到“让出快捷键的程序”里：点“管理”，用“新建”填程序的文件名（比如 `game.exe`），或者用“浏览”直接选中程序。也可以在托盘菜单里选“禁用快捷键”：所有快捷键都会放开，再选一次才拿回来。

**占多少内存？**

平时大约 50 MB，主要是显卡驱动占的，刚截完图会短暂多占一些。想更省的话，可以在首选项的截屏页里选省内存，只占 2 MB 左右，代价是截图会慢一点。

**能像 QQ 截图那样，打开就截图、截完就退出吗？**

在首选项的“常规”页勾选“打开即截图，截完退出”。之后打开 sniplite 就直接进入截图，截完（贴图也都关掉后）自动退出。开机启动的 sniplite 仍然驻留托盘；按住 Shift 打开 sniplite 进入首选项。命令行用 `sniplite capture --once` 也一样。

**会在电脑上留下什么？**

不用管理员权限，不改注册表。改过设置，或者用保存对话框存过文件（它会记住文件夹）后，会多一个设置文件，删掉它就恢复默认。

**怎么换语言？**

默认跟随 Windows 的语言。想换的话，从托盘图标打开首选项，在语言一栏里选。

**怎么更新？**

软件每天会到 GitHub 看一眼有没有新版本，有的话右下角会提示，点一下就能更新。只查版本号，不上传任何数据，不想要可以在首选项里关掉。便携版不检查更新，需要新版本时到 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) 重新下载。

**怎么卸载？**

在开始菜单的 sniplite 文件夹里点“卸载 sniplite”，程序、设置和快捷方式都会删掉。

**能用命令行吗？**

能，运行 sniplite help 就能看到用法。

## 首选项

<img src="../pics/ui/zh-CN.png" alt="首选项的六个页面、快捷键列表和安装程序">

## 自己编译

装好 [w64devkit](https://github.com/skeeto/w64devkit)（或其他 MinGW-w64），把它的 `bin` 文件夹加进 PATH，然后运行 `build.bat`，程序会生成在 `build` 文件夹里。源码在 `src` 里：要快的部分是汇编文件（`.S`），由 gcc 调用 GNU 汇编器编译，其余是 C 文件（`.c`）。不链接 C 运行库，只用到 Windows 自带的系统库。

## 许可证

[MIT](../LICENSE)

## 第三方开源组件

sniplite 本身只用到 Windows 自带的系统库。可选的文字识别模块是别人的成果，原样提供，并附带它们的许可证或许可条款的链接（在模块的 `ocr` 文件夹里，也在[模块的发布页](https://github.com/MrTangLuyao/sniplite/releases/tag/ocr-2)）：

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.26.0，Copyright (c) Microsoft Corporation，MIT 许可证
- ONNX Runtime 需要的 [Microsoft Visual C++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) 运行库 14.51.36247（`msvcp140.dll`、`msvcp140_1.dll`、`vcruntime140.dll`、`vcruntime140_1.dll`），Copyright (c) Microsoft Corporation，不是开源软件，按微软的[许可条款](https://visualstudio.microsoft.com/license-terms/)再分发
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) 的 PP-OCRv6 模型，Copyright (c) PaddlePaddle Authors，Apache 2.0 许可证
- 模型的 ONNX 格式来自 [RapidOCR](https://github.com/RapidAI/RapidOCR)，Apache 2.0 许可证
