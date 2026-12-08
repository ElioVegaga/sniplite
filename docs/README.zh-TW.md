<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite 圖示">

# sniplite

**極度輕量的截圖貼圖工具，核心用組合語言開發**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-1677e5?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![版本](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=%E7%89%88%E6%9C%AC&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![系統](https://img.shields.io/badge/%E7%B3%BB%E7%B5%B1-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#下載) [![授權](https://img.shields.io/badge/%E6%8E%88%E6%AC%8A-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly 週榜" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly 日榜" width="250" height="55"></a>

[**下載**](#下載) | [預設快速鍵](#預設快速鍵) | [常見問題](#常見問題)

<img src="../pics/zh/demo-edit.png" alt="框選一塊區域，直接在上面畫圈、箭頭、文字和序號" width="66%">
<br>
<img src="../pics/zh/demo-select.png" alt="截圖前自動辨識滑鼠下的視窗和控制項，放大鏡能看清像素和顏色" width="32.5%"> <img src="../pics/zh/demo-pin.png" alt="把截圖或文字釘在螢幕最上層，滾輪縮放" width="32.5%">
<br>
<img src="../pics/zh/demo-ocr.png" alt="辨識選取範圍裡的文字，表格保持分欄" width="66%">
<br>
<img src="../pics/zh/demo-long.png" alt="捲動頁面，自動拼成一張長截圖" width="66%">

</div>

## 特色

- **快**：按 F1 開始截圖
- **輕**：本體約 410 KB，不用安裝任何執行環境，截圖和繪圖的核心程式碼用組合語言撰寫
- **能貼圖**：把截圖釘在螢幕最上層，切到別的視窗也擋不住，對照著看很方便
- **夠用**：功能齊全，截圖、貼圖、箭頭、文字、馬賽克、聚光燈、放大鏡樣樣都有
- **能辨識文字**：截圖裡的文字和表格都能辨識出來，模組可選，全部在本機完成
- **長截圖**：自動捲動頁面，邊捲邊拼接
- **能錄影**：框選區域按 Ctrl+Shift+R，直接錄成 MP4（H.264、30 幀），錄完自動儲存，可隨時暫停；從托盤選單或在偏好設定的“快速鍵”分頁設定的快速鍵開始，選區後直接開錄
- **乾淨**：沒有廣告，開源，無記錄檔，不收集資料
- **多語言**：內建 8 種語言，預設跟隨系統，也可以自己選

## 下載

到 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) 下載最新版安裝。

一般免安裝版為 `sniplite_<版本>_portable_x64.exe`。需要離線文字辨識時，將 `sniplite_<版本>_portable_with_OCR_x64.exe` 放在可寫入的資料夾中執行，第一次辨識時會在同一位置建立 `ocr/` 資料夾。也可以用 7-Zip 解壓縮這個 EXE，再執行其中的 `sniplite.exe`。

> [!TIP]
> 圖示在工作列右下角，沒看到的話點一下那裡的小箭頭。想讓它一直顯示，在 Windows 設定裡搜尋“其他系統匣圖示”，把 sniplite 打開。

## 預設快速鍵

| 按鍵 | 功能 |
| --- | --- |
| **F1** | 截圖 |
| **Shift+F1** | 快速截圖：滑鼠所在的螢幕直接存成檔案（儲存位置在偏好設定裡設定） |
| **C**（截圖時） | 複製游標下的顏色 |
| **F3** | 把複製的圖片或文字貼到螢幕上 |
| **Shift+F3** | 隱藏 / 顯示所有貼圖 |
| **F4** | 截圖並辨識文字（需要文字辨識模組） |
| **Shift+F4** | 截圖並直接複製文字 |
| **Enter** | 複製截圖 |
| **Ctrl+S** | 儲存截圖 |
| **Ctrl+T** | 把截圖貼到螢幕上 |
| **滑鼠中鍵** | 把截圖貼到螢幕上 |
| **Ctrl+O** | 辨識選取範圍裡的文字 |
| **Ctrl+Shift+C** | 直接複製選取範圍裡的文字 |
| **Ctrl+L** | 長截圖，自動捲動頁面，點狀態文字可暫停 |
| **Ctrl+R** | 輸入選取範圍的位置和大小，或選一個預設尺寸 |
| **Ctrl+Shift+G** | 以 GIF 動圖模式開啟錄影工具列 |
| **Ctrl+Shift+R** | 開啟錄影工具列（MP4 / WMV / GIF），準備階段 Enter 開始、Esc 取消 |
| **Ctrl+Shift+P** | 錄影中暫停或繼續，暫停的時間不會算進影片 |
| **Shift+F10** | 選定區域後開啟「更多操作」 |
| **Tab / Shift+Tab** | 選取區域後在工具列按鈕之間移動焦點。按 Enter 或空白鍵執行目前的按鈕。 |
| **Esc** | 取消截圖 |
| **方向鍵**、**W A S D** | 把滑鼠或選取範圍移動一個像素，同時按住 Shift 移動十個 |
| **滾輪** | 截圖時換視窗範圍，貼圖時縮放 |
| **點兩下** | 關閉貼圖 |

標註工具的三個圓點可選擇預設粗細。拖曳右側滑桿或滾動滾輪可逐像素調整，三個圓點會取消選取。在圖片編輯器內，游標在圖片上時請用 Ctrl + 滾輪。

點選取範圍上方顯示尺寸的標籤也能開啟它：位置和大小以像素為單位，和 `sniplite capture --rect` 用的一樣，也可以選 1920 × 1080 等預設尺寸。

不選工具時，截圖上畫的東西都可以拖到別處；選著文字工具時，點一下文字是編輯，拖曳是移動。

輸入文字時，方向鍵、Home、End 和點擊可以移動游標；按住 Shift 或拖曳可以選取，輸入的內容會取代選取的部分。

貼圖取得焦點時，按空白鍵或在右鍵選單中選擇**編輯圖片**。按 Enter 將變更套用到貼圖並複製結果，按 Ctrl+T 只套用。截圖時可按 Ctrl+T 直接貼圖並保留剪貼簿內容。結束截圖後，F3 會貼出目前的剪貼簿內容。

“截圖並自動複製”預設沒有快速鍵，可以在偏好設定的“快速鍵”分頁設定：用它截圖時，框選放開滑鼠就直接複製，不再停在工具列。“取色器”同樣預設沒有快速鍵，可以在那裡設定；通知區域選單裡也能開啟，命令列用 `sniplite pick`。按一下複製游標下的顏色（#RRGGBB），按 Shift 在它和 R, G, B 之間切換，按 Esc 或右鍵結束。

若要在框選時辨識 Windows UI Automation 提供的控制項，請在**偏好設定 → 截圖 → 自動辨識**中選擇**視窗和介面元素**。將滑鼠移到目標上，用滾輪在辨識到的區域間切換。

## 常見問題

**軟體有多大？**

極其輕量，不到 1 MB。

**為什麼這麼快？**

截圖、畫面合成、繪製和截圖介面這些要快的部分用 x86-64 組合語言撰寫，其餘部分用 C，整個程式不依賴 C 執行階段程式庫。截圖直接從顯示卡讀取螢幕畫面，交給系統在顯示卡上合成顯示，比 Windows 常用的截圖方法快很多。

**和其他截圖軟體比怎麼樣？**

| 軟體 | 下載大小 | 閒置時記憶體 | 按下快速鍵到可以截圖 |
| --- | --- | --- | --- |
| **sniplite** | 0.4 MB | 11 MB | 12 毫秒 |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 毫秒 |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 毫秒 |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 毫秒 |
| Flameshot 15.0.0 | 18 MB | 6 MB | 沒測成 |
| ShareX 22.4.0 | 139 MB | 58 MB | 沒測成 |

<sub>這是一次不嚴謹的測試，僅供參考。</sub>

**怎麼把截圖裡的文字取出來？**

框選一塊區域，選擇**辨識文字**或按 Ctrl+O，文字會出現在選取範圍旁邊的面板裡，可以選取、修改和複製。表格會保持分欄，貼到 Excel 裡直接分格，也可以切換成 Markdown 格式。Ctrl+Shift+C 可以直接複製文字。這需要文字辨識模組（12 MB，模型是 PaddleOCR PP-OCRv6，執行庫是 ONNX Runtime，全部在本機執行）：可以在「偏好設定 → 文字辨識」裡安裝，安裝時勾選，或者直接用帶 OCR 的免安裝版。裝好模組後，工具列上會出現辨識文字和複製文字。按 F4 或 Shift+F4 可以直接開始截圖並辨識或複製文字。

**怎麼取色？**

從通知區域選單開啟取色器，或執行 `sniplite pick`。取色器預設沒有快速鍵。想用 F2，可在**偏好設定 → 快速鍵**中指定。按一下複製顏色並繼續取色。按 Shift 在 `#RRGGBB` 和 `R, G, B` 之間切換，按 Esc 或右鍵結束。截圖時按 C 即可複製游標下的顏色。 截圖編輯器的預設按鍵可在「偏好設定 → 快速鍵 → 內建快速鍵」中修改。

**怎麼截長圖？**

框選區域，按 Ctrl+L，sniplite 會自動捲動頁面並把內容拼起來。點工具列上的狀態文字可以暫停或繼續，也可以自己捲動頁面。旁邊的預覽條顯示已經拼好的部分。按 Enter 複製，按 Esc 取消，也可以儲存、貼圖或辨識其中的文字。

按下長截圖工具列上的鉛筆即可編輯拼接好的圖片。使用滾輪上下移動畫面，按住 Shift 則可左右移動。切換畫面時，標註會合併到編輯副本，復原只適用於目前的畫面。儲存時會保留整張圖片的尺寸。

**怎麼錄影？**

在「偏好設定 → 螢幕錄影」中可為錄影按鈕（Ctrl+Shift+R）選擇 MP4 (H.264)、WMV (WMV9) 或 GIF，也可直接點擊工具列上的 GIF 按鈕（或按 Ctrl+Shift+G）直接錄製 GIF 動圖，下次錄影時生效。

框選區域按 Ctrl+Shift+R（或按 Ctrl+Shift+G 直接錄 GIF）：會顯示可拖曳調整大小的空心錄影框與錄影工具列，可即時切換格式（MP4 / WMV / GIF）、幀率、MP4 音訊來源（無聲 / 系統音 / 麥克風 / 全部）、滑鼠游標、點擊高亮與 3 秒倒數；按 Enter 或點開始即可錄影（倒數畫面可點擊跳過）。錄影中可拖曳的控制列會顯示時間、格式與即時檔案大小，並支援切換游標、靜音、暫停（`Ctrl+Shift+P`）、放棄或停止。可在**偏好設定 → 螢幕錄影 → 錄影儲存位置**指定資料夾，留空則使用預設儲存位置。錄影優先使用顯卡（DXGI 桌面複製，必要時回退至 GDI）搭配 Media Foundation（H.264/AAC MP4 或 WMV9）或 WIC 增量髒矩形 GIF 編碼，需要 Windows 10/11，一次錄一個螢幕；受硬體保護的內容會錄成黑畫面。所有錄影介面本身都不會出現在錄影內容裡。

**截圖存在哪裡？**

按 Ctrl+S 時，儲存對話方塊會開在上次儲存的資料夾；第一次儲存，或那個資料夾不在了，就開在你改過的預設儲存位置，沒改過就開在“圖片”資料夾。快速截圖（Shift+F1）直接存到預設儲存位置，沒改過就是桌面，可以在偏好設定的“截圖”分頁變更。在那裡勾選“截圖時同時儲存檔案”，複製或貼圖的截圖也會同時存一份到這個資料夾。同一分頁的“檔案名稱格式”可以選檔案怎麼命名，有幾種日期時間格式。勾選下面的“檔案名稱前加上:”，檔案名稱前面會加上所截視窗的程式名稱，例如 `Obsidian_sniplite_2026-12-03_10-15-00.png`，也可以在它下方的清單裡改成視窗標題。

**快速鍵和遊戲衝突怎麼辦？**

在偏好設定的“快速鍵”分頁勾選“全螢幕程式（如遊戲）在前景時讓出快速鍵”後，只要佔滿螢幕的程式在前景，sniplite 就會暫時放開快速鍵，按鍵直接交給那個程式，切走後再拿回來。不是全螢幕執行的程式，可以加到“讓出快速鍵的程式”裡：點“管理”，用“新增”填程式的檔名（例如 `game.exe`），或用“瀏覽”直接選取程式。也可以在通知區域選單裡選“停用快速鍵”：所有快速鍵都會放開，再選一次才拿回來。

**佔多少記憶體？**

平時大約 50 MB，主要是顯示卡驅動程式佔的，剛截完圖會短暫多佔一些。想更省的話，可以在偏好設定的“截圖”分頁選“省記憶體”，只佔 2 MB 左右，代價是截圖會慢一點。

**能像 QQ 截圖那樣，開啟就截圖、截完就結束嗎？**

在偏好設定的「一般」頁勾選「開啟即截圖，截完結束」。之後開啟 sniplite 就直接進入截圖，截完（貼圖也都關閉後）自動結束。開機啟動的 sniplite 仍然常駐系統匣；按住 Shift 開啟 sniplite 進入偏好設定。命令列用 `sniplite capture --once` 也一樣。

**會在電腦上留下什麼？**

不需要系統管理員權限，不改登錄檔。改過設定，或用儲存對話方塊存過檔案（它會記住資料夾）後，會多一個設定檔，刪掉它就還原預設值。

**怎麼換語言？**

預設跟隨 Windows 的語言。想換的話，從系統匣圖示開啟偏好設定，在語言一欄選擇。

**怎麼更新？**

軟體每天會到 GitHub 看一眼有沒有新版本，有的話右下角會提示，點擊提示會開啟更新頁面。更新時會從 GitHub 官方發布頁下載安裝程式。也可以在 Releases 手動下載。只查版本號，不上傳任何資料，不想要可以在偏好設定裡關掉。免安裝版不檢查更新，需要新版本時到 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest) 重新下載。

**怎麼解除安裝？**

在開始功能表的 sniplite 資料夾裡點“解除安裝 sniplite”，程式、設定和捷徑都會刪掉。

**能用命令列嗎？**

能，執行 `sniplite help` 就能看到用法。

## 偏好設定

<img src="../pics/ui/zh-TW.png" alt="取色器偏好設定">

## 自己編譯

裝好 [w64devkit](https://github.com/skeeto/w64devkit)（或其他 MinGW-w64），把它的 `bin` 資料夾加進 PATH，然後執行 `build.bat`，程式會產生在 `build` 資料夾裡。原始碼在 `src` 裡：要快的部分是組合語言檔案（`.S`），由 gcc 呼叫 GNU 組譯器組譯，其餘是 C 檔案（`.c`）。不連結 C 執行階段程式庫，只用到 Windows 內建的系統程式庫。

## 授權

[MIT](../LICENSE)

## 第三方開源元件

sniplite 本身只用到 Windows 內建的系統程式庫。選用的文字辨識模組是他人的成果，原樣提供，並附帶它們的授權條款或其連結（在模組的 `ocr` 資料夾裡，也在[模組的發布頁](https://github.com/MrTangLuyao/sniplite/releases/tag/ocr-2)）：

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.26.0，Copyright (c) Microsoft Corporation，MIT 授權
- ONNX Runtime 需要的 [Microsoft Visual C++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) 執行階段程式庫 14.51.36247（`msvcp140.dll`、`msvcp140_1.dll`、`vcruntime140.dll`、`vcruntime140_1.dll`），Copyright (c) Microsoft Corporation，不是開源軟體，依 Microsoft 的[授權條款](https://visualstudio.microsoft.com/license-terms/)轉散發
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR) 的 PP-OCRv6 模型，Copyright (c) PaddlePaddle Authors，Apache 2.0 授權
- 模型的 ONNX 格式來自 [RapidOCR](https://github.com/RapidAI/RapidOCR)，Apache 2.0 授權
