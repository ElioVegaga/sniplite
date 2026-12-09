<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite 图标">

# sniplite

**极度轻量的截图贴图工具，核心用汇编开发**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-1677e5?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![版本](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=%E7%89%88%E6%9C%AC&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![系统](https://img.shields.io/badge/%E7%B3%BB%E7%BB%9F-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#下载) [![许可证](https://img.shields.io/badge/%E8%AE%B8%E5%8F%AF%E8%AF%81-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly 周榜" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly 日榜" width="250" height="55"></a>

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

- **快**：按 F1 开始截图
- **轻**：本体约410KB，无需安装任何运行库，截图和绘图的核心代码用汇编编写
- **能贴图**：把截图钉在屏幕最上层，切到别的窗口也挡不住，对照着看很方便
- **够用**：功能全面，截图，贴图，箭头，文字，马赛克，聚光灯，放大镜 样样都有
- **能识字**：截图里的文字和表格都能识别出来，模块可选，全部在本机完成
- **长截图**：自动滚动页面，边滚边拼接
- **能录屏**：框选区域按 Ctrl+Shift+R，直接录成 MP4（H.264、30 帧），录完自动保存，可随时暂停；从托盘菜单或在首选项的「快捷键」页设定的快捷键开始，选区后直接开录
- **干净**：没有广告，开源，无日志，不收集数据
- **多语言**：内置 8 种语言，默认跟随系统，也可以自己选

## 下载

到 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) 下载最新版安装。

普通便携版是 `sniplite_<版本>_portable_x64.exe`。需要离线文字识别，可以把 `sniplite_<版本>_portable_with_OCR_x64.exe` 放在可写目录中运行，首次识别时会在旁边生成 `ocr/` 文件夹。也可以用 7-Zip 解压这个 EXE，再运行里面的 `sniplite.exe`。

> [!TIP]
> 图标在任务栏右下角，没看到的话点一下那里的小箭头。想让它一直显示，在 Windows 设置里搜索“其他系统托盘图标”，把 sniplite 打开。

## 默认快捷键

| 按键 | 作用 |
| --- | --- |
| **F1** | 截图 |
| **Shift+F1** | 快速截屏：鼠标所在的屏幕直接存成文件（保存位置在首选项里设置） |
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
| **Ctrl+Shift+G** | 以 GIF 动图模式打开录制工具栏 |
| **Ctrl+Shift+R** | 打开录制工具栏（MP4 / WMV / GIF），准备阶段 Enter 开始、Esc 取消 |
| **Ctrl+Shift+P** | 录制中暂停或继续，暂停的时间不会算进视频 |
| **Shift+F10** | 选定区域后打开「更多操作」 |
| **Tab / Shift+Tab** | 选区完成后在工具栏按钮之间移动焦点。按 Enter 或空格执行当前按钮。 |
| **Esc** | 取消截图 |
| **方向键**、**W A S D** | 把鼠标或选区挪一个像素，同时按住 Shift 挪十个 |
| **滚轮** | 截图时换窗口范围，贴图时缩放 |
| **双击** | 关闭贴图 |

点主工具栏的图标即可开始画。在二级工具栏里可以切换矩形、椭圆、五角星或笔型。画线时，点击粗细和颜色之间的线条预览，可直接选择实线、虚线或点线的直线、渐细箭头和等宽箭头。首选项的截图页可设置是否记住每组上次使用的工具。

标注工具的三个圆点是粗细预设。拖动右侧滑块或滚动鼠标滚轮可逐像素调节，三个圆点会取消选中。在长截图和贴图编辑器内，将指针放在图片上时用 Ctrl + 滚轮调节。

点选区上方显示尺寸的标签也能打开它：位置和大小以像素为单位，和 `sniplite capture --rect` 用的一样，也可以选 1920 × 1080 等预设尺寸。

不选工具时，截图上画的东西都可以拖到别处；选着文字工具时，点一下文字是编辑，拖动是移动。

矩形和椭圆的属性栏右侧提供**空心 / 实心填充**按钮：可以在绘制前选择，也可以选中已有图形后修改；颜色和填充修改均可撤销。右键任意色格即可改色。要使用截图中的颜色，先选择色格，再点右侧吸管和目标像素。按 Esc 或右键可取消取色。放大镜边框也可以用这组颜色，取样框和放大图都能单独拖动。

输入文字时，方向键、Home、End 和点击可以移动光标；按住 Shift 或拖动可以选中，输入的内容会替换选中的部分。

按 Ctrl 点击已有标注可重新选中并修改样式。编辑贴图或长图时，按住 Ctrl 滚动可调整标注的粗细。

贴图有焦点时，按空格或从右键菜单选择**编辑图片**。按 Enter 将改动应用到贴图并复制，按 Ctrl+T 只应用到贴图。截图时也可按 Ctrl+T 直接贴图并保留当前剪贴板。退出截图后，F3 会贴出当前剪贴板的内容。

F3 贴出当前剪贴板的内容。直接贴图时会保留剪贴板，要让 F3 重复贴刚截的图片，请先按 Ctrl+C。

“截屏并自动复制”默认没有快捷键，可以在**首选项 → 快捷键**中指定。用这个快捷键截图时，框选松手就直接复制，不再停在工具栏。“取色器”也可在此处设置快捷键，或从托盘菜单打开。

要在框选时识别 Windows UI Automation 提供的控件，在**首选项 → 截图 → 自动识别**中选择**窗口和界面元素**。将鼠标移到目标上，用滚轮在识别到的区域之间切换。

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

框选一块区域，选择**识别文字**或按 Ctrl+O，文字会出现在选区旁边的面板里，可以选中、修改和复制。表格会保持分列，粘贴到 Excel 里直接分格，也可以切换成 Markdown 格式。Ctrl+Shift+C 可以直接复制文字。这需要文字识别模块（12 MB，模型是 PaddleOCR PP-OCRv6，运行库是 ONNX Runtime，全部在本机运行）：可以在「首选项 → 文字识别」里安装，安装时勾选，或者直接用带 OCR 的便携版。装好模块后，工具栏上会出现文字识别和复制文字。按 F4 或 Shift+F4 可以直接开始截图并识别或复制文字。

**怎么取色？**

从托盘菜单打开取色器，或运行 `sniplite pick`。取色器默认没有快捷键。想用 F2，可在**首选项 → 快捷键**中指定。单击复制颜色并继续取色。用 Shift 在 `#RRGGBB` 和 `R, G, B` 之间切换，按 Esc 或右键退出。截图时按 C 就能复制光标下的颜色。 截图编辑器的默认按键可在「首选项 → 快捷键 → 内置快捷键」中修改。

**怎么截长图？**

框选区域，按 Ctrl+L，sniplite 会自动滚动页面并把内容拼起来。点工具条上的状态文字可以暂停或继续，也可以自己滚动页面。旁边的预览条显示已经拼好的部分。按 Enter 复制，按 Esc 取消。工具栏可以直接保存、贴图、识别文字或点击画笔进入编辑。编辑大图时用滚轮移动画面，按住 Shift 横向移动。移动画面后，之前的标注会合成进编辑副本，撤销只作用于当前画面。退出编辑可以放弃整次修改。保存时保留整张图片的原始尺寸。

**怎么录屏？**

在录屏工具栏可选择 MP4 (H.264)、WMV (WMV9) 或 GIF，在首选项的录屏页可以设置默认格式。Ctrl+Shift+G 可直接打开 GIF 模式。

框选区域按 Ctrl+Shift+R（或直接按 Ctrl+Shift+G 录 GIF）：会出现可拖曳调整大小的空心录屏框与录制工具栏，可直接切换格式（MP4 / WMV / GIF）、帧率、MP4 音频源（无声 / 系统音 / 麦克风 / 全部）、是否录制鼠标光标、点击高亮以及 3 秒倒计时；按 Enter 或点开始即可开录（倒计时可点击跳过）。录制中控制条显示已录时长、格式和实时文件大小，支持随时开关鼠标光标、静音、暂停（`Ctrl+Shift+P`）、放弃或停止录制。**首选项 → 录屏**里有独立的“录屏保存位置”，留空则沿用默认保存位置，目录不存在会自动创建。录制优先走显卡（DXGI 桌面复制，不可用时自动回退到 GDI），配合 Media Foundation（MP4 H.264+AAC / WMV9）或 WIC 增量脏矩形 GIF 编码，需要 Windows 10/11，一次录一个显示器；受硬件保护的内容（部分播放器、DRM 视频）会录成黑屏。录屏边框、倒计时和控制条本身均不会出现在录制结果里。

**截图保存在哪里？**

按 Ctrl+S 时，保存对话框会打开上次保存的文件夹；第一次保存，或者那个文件夹不在了，就打开你改过的默认保存位置，没改过就打开“图片”文件夹。快速截屏（Shift+F1）直接存到默认保存位置，没改过就是桌面，可以在首选项的截屏页里更改。在那里勾选“截图时同时保存文件”，复制或贴图的截图也会同时存一份到这个文件夹。同一页的“文件名格式”一栏可以选文件怎么命名，有几种日期时间格式。勾选下面的“文件名前加上:”，文件名前面会加上所截窗口的程序名，例如 `Obsidian_sniplite_2026-12-03_10-15-00.png`，也可以在它下方的列表里改成窗口标题。

**快捷键和游戏冲突怎么办？**

在首选项的「快捷键」页勾选“全屏程序（如游戏）在前台时让出快捷键”后，只要占满屏幕的程序在前台，sniplite 就会暂时放开快捷键，按键直接交给那个程序，切走后再拿回来。不是全屏运行的程序，可以加到“让出快捷键的程序”里：点“管理”，用“新建”填程序的文件名（比如 `game.exe`），或者用“浏览”直接选中程序。也可以在托盘菜单里选“禁用快捷键”：所有快捷键都会放开，再选一次才拿回来。

**占多少内存？**

平时大约 50 MB，主要是显卡驱动占的，刚截完图会短暂多占一些。想更省的话，可以在首选项的截屏页里选省内存，只占 2 MB 左右，代价是截图会慢一点。

**能像 QQ 截图那样，打开就截图、截完就退出吗？**

在首选项的“常规”页勾选“打开即截图，截完退出”。之后打开 sniplite 就直接进入截图，截完（贴图也都关掉后）自动退出。开机启动的 sniplite 仍然驻留托盘；按住 Shift 打开 sniplite 进入首选项。命令行用 `sniplite capture --once` 也一样。

**会在电脑上留下什么？**

SnipLite 为当前用户安装。安装版会出现在 Windows 设置的应用列表里。首选项保存在 `sniplite.ini`，删除该文件即可恢复默认。

**怎么换语言？**

默认跟随 Windows 的语言。想换的话，从托盘图标打开首选项，在语言一栏里选。

**怎么更新？**

软件每天会到 GitHub 看一眼有没有新版本，有的话右下角会提示，点击提示会打开更新页。更新时会从 GitHub 官方发布页下载安装包。也可以在 Releases 手动下载。只查版本号，不上传任何数据，不想要可以在首选项里关掉。便携版不检查更新，需要新版本时到 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) 重新下载。

**怎么卸载？**

在开始菜单里点“卸载 sniplite”，或在 Windows 设置的应用列表中卸载。程序、快捷方式和安装目录内的设置文件会被移除，自己放进去的其他文件会保留。

**能用命令行吗？**

运行 `sniplite.exe help` 可以查看命令。便携版单个 EXE 即可使用。安装版也保留了用于交互终端的 `sniplite.com`。

## 首选项

<img src="../pics/ui/zh-CN.png" alt="取色器首选项">

## 自己编译

装好 [w64devkit](https://github.com/skeeto/w64devkit)（或其他 MinGW-w64），把它的 `bin` 文件夹和 [NSIS 3 Unicode](https://nsis.sourceforge.io/) 编译器加进 PATH，然后运行 `build.bat`，程序会生成在 `build` 文件夹里。源码在 `src` 里：要快的部分是汇编文件（`.S`），由 gcc 调用 GNU 汇编器编译，其余是 C 文件（`.c`）。不链接 C 运行库，只用到 Windows 自带的系统库。

## 许可证

[MIT](../LICENSE)

## 第三方开源组件

sniplite 本身只用到 Windows 自带的系统库。可选的文字识别模块是别人的成果，原样提供，并附带它们的许可证或许可条款的链接（在模块的 `ocr` 文件夹里，也在[模块的发布页](https://github.com/MrTangLuyao/sniplite/releases/tag/ocr-2)）：

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.26.0，Copyright (c) Microsoft Corporation，MIT 许可证
- ONNX Runtime 需要的 [Microsoft Visual C++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) 运行库 14.51.36247（`msvcp140.dll`、`msvcp140_1.dll`、`vcruntime140.dll`、`vcruntime140_1.dll`），Copyright (c) Microsoft Corporation，不是开源软件，按微软的[许可条款](https://visualstudio.microsoft.com/license-terms/)再分发
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) 的 PP-OCRv6 模型，Copyright (c) PaddlePaddle Authors，Apache 2.0 许可证
- 模型的 ONNX 格式来自 [RapidOCR](https://github.com/RapidAI/RapidOCR)，Apache 2.0 许可证
