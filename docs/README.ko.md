<div align="center">

<img src="../pics/icon.png" width="96" alt="sniplite 아이콘">

# sniplite

**아주 가볍고 빠른 화면 캡처, 고정 도구. 핵심은 어셈블리로 작성했습니다**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-1677e5?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![버전](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=%EB%B2%84%EC%A0%84&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![시스템](https://img.shields.io/badge/%EC%8B%9C%EC%8A%A4%ED%85%9C-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#다운로드) [![라이선스](https://img.shields.io/badge/%EB%9D%BC%EC%9D%B4%EC%84%A0%EC%8A%A4-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Assembly 주간 순위" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Assembly 일간 순위" width="250" height="55"></a>

[**다운로드**](#다운로드) | [기본 단축키](#기본-단축키) | [자주 묻는 질문](#자주-묻는-질문)

<img src="../pics/demo-edit.png" alt="영역을 선택하고 그 위에 바로 원, 화살표, 텍스트, 번호를 그립니다" width="66%">
<br>
<img src="../pics/demo-select.png" alt="캡처 전에 마우스 아래의 창과 컨트롤을 자동으로 찾아 주고, 돋보기로 픽셀과 색을 확인할 수 있습니다" width="32.5%"> <img src="../pics/demo-pin.png" alt="스크린샷이나 텍스트를 모든 창 위에 고정하고 휠로 확대/축소합니다" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="선택한 영역의 글자를 읽습니다. 표는 열을 유지합니다" width="66%">
<br>
<img src="../pics/demo-long.png" alt="페이지를 스크롤하면 하나의 긴 스크린샷으로 이어집니다" width="66%">

</div>

## 특징

- **빠름**: F1을 눌러 캡처 시작
- **가벼움**: 본체 약 410KB, 따로 설치할 런타임이 없고 캡처와 그리기의 핵심 코드는 어셈블리입니다
- **화면 고정**: 스크린샷을 모든 창 위에 고정합니다. 다른 창으로 바꿔도 가려지지 않아 비교하며 보기 좋습니다
- **충분한 기능**: 캡처, 고정, 화살표, 텍스트, 모자이크, 스포트라이트, 돋보기까지 모두 있습니다
- **텍스트 인식**: 캡처 속의 글자와 표를 읽어 냅니다. 선택해서 설치하는 모듈이며 모두 이 컴퓨터에서 동작합니다
- **스크롤 캡처**: 페이지를 자동으로 스크롤하며 그 자리에서 이어 붙입니다
- **녹화**: 영역을 선택하고 Ctrl+Shift+R을 누르면 포인터와 함께 MP4(H.264, 30fps)로 녹화하고 자동 저장합니다. 바에서 일시 정지할 수 있습니다. 트레이 메뉴나 설정의 단축키 탭에서 정한 키로 시작하면 영역을 선택하는 즉시 녹화가 시작됩니다
- **깔끔함**: 광고 없음, 오픈 소스, 로그 없음, 데이터 수집 없음
- **다국어**: 8개 언어 지원. 기본은 Windows 언어를 따르고 직접 고를 수도 있습니다

## 다운로드

[Releases](https://github.com/MrTangLuyao/sniplite/releases/latest)에서 최신 설치 파일을 받으세요.

일반 포터블 버전은 `sniplite_<버전>_portable_x64.exe`입니다. 오프라인 OCR을 사용하려면 쓰기 권한이 있는 폴더에서 `sniplite_<버전>_portable_with_OCR_x64.exe`를 실행하세요. 처음 텍스트를 인식할 때 같은 위치에 `ocr/` 폴더가 생깁니다. 7-Zip으로 이 EXE의 압축을 풀고 안에 있는 `sniplite.exe`를 실행해도 됩니다.

> [!TIP]
> 아이콘은 작업 표시줄 오른쪽 끝에 있습니다. 보이지 않으면 그곳의 작은 화살표를 누르세요. 항상 보이게 하려면 Windows 설정에서 "기타 시스템 트레이 아이콘"을 검색해 sniplite를 켜세요.

## 기본 단축키

| 키 | 동작 |
| --- | --- |
| **F1** | 캡처 |
| **Shift+F1** | 빠른 캡처: 마우스가 있는 화면을 바로 파일로 저장 (저장 위치는 설정에서 지정) |
| **C** (캡처 중) | 커서 아래 색상 복사 |
| **F3** | 복사한 이미지나 텍스트를 화면에 고정 |
| **Shift+F3** | 고정 이미지 모두 숨기기 / 표시 |
| **F4** | 캡처하고 텍스트 인식 (텍스트 인식 모듈 필요) |
| **Shift+F4** | 캡처하고 텍스트 바로 복사 |
| **Enter** | 캡처 복사 |
| **Ctrl+S** | 캡처 저장 |
| **Ctrl+T** | 캡처를 화면에 고정 |
| **가운데 클릭** | 캡처를 화면에 고정 |
| **Ctrl+O** | 선택 영역의 텍스트 인식 |
| **Ctrl+Shift+C** | 선택 영역의 텍스트 바로 복사 |
| **Ctrl+L** | 스크롤 캡처 (자동 스크롤, 상태 문구를 클릭하면 일시정지) |
| **Ctrl+R** | 선택 영역의 위치와 크기를 입력하거나 프리셋에서 선택 |
| **Ctrl+Shift+G** | GIF 애니메이션 모드로 녹화 도구 모음 열기 |
| **Ctrl+Shift+R** | 녹화 도구 모음 열기 (MP4 / WMV / GIF). 준비 상태에서 Enter로 시작, Esc로 취소 |
| **Ctrl+Shift+P** | 녹화 일시 정지 또는 재개. 일시 정지한 시간은 영상에 포함되지 않습니다 |
| **Shift+F10** | 영역 선택 후 기타 작업 메뉴 열기 |
| **Tab / Shift+Tab** | 영역을 선택한 뒤 도구 모음 버튼 사이를 이동. Enter 또는 Space로 포커스에 있는 버튼 실행 |
| **Esc** | 캡처 취소 |
| **방향키**, **W A S D** | 커서나 선택 영역을 1픽셀 이동, Shift를 누른 채로는 10픽셀 |
| **휠** | 캡처 중에는 선택할 창 범위 변경, 고정 이미지에서는 확대/축소 |
| **더블클릭** | 고정 이미지 닫기 |

세 점은 기본 굵기입니다. 오른쪽 슬라이더나 휠로 픽셀 단위로 조절할 수 있습니다. 이미지 편집기에서 포인터가 이미지 위에 있으면 Ctrl + 휠을 사용합니다.

선택 영역 위의 크기 표시를 클릭해도 열립니다. 위치와 크기는 픽셀 단위로 `sniplite capture --rect`와 같은 값이며, 1920 × 1080 같은 프리셋도 고를 수 있습니다.

도구를 고르지 않았을 때는 그린 것을 끌어서 다른 곳으로 옮길 수 있습니다. 텍스트 도구에서는 텍스트를 클릭하면 편집, 끌면 이동입니다.

텍스트를 입력하는 동안에는 화살표 키, Home, End, 클릭으로 커서를 옮길 수 있습니다. Shift나 끌기로 선택하고, 입력하면 선택한 부분이 바뀝니다.

고정 이미지에 포커스가 있을 때 Space를 누르거나 마우스 오른쪽 버튼 메뉴에서 **이미지 편집**을 선택하세요. Enter는 변경 사항을 고정 이미지에 적용하고 결과를 복사합니다. Ctrl+T는 고정 이미지에만 적용합니다. 캡처 중 Ctrl+T를 누르면 클립보드 내용은 그대로 두고 캡처를 바로 고정합니다. 캡처를 마친 상태에서 F3를 누르면 현재 클립보드 내용을 고정합니다.

"캡처 후 자동 복사"는 설정의 단축키 탭에서 키를 정하기 전까지 쓰이지 않습니다. 이 키로 시작하면 영역을 고르고 마우스를 놓는 순간 바로 복사되며, 도구 모음은 나오지 않습니다. "색상 추출"도 같은 탭에서 키를 정하기 전까지 쓰이지 않으며, 트레이 메뉴나 `sniplite pick`으로도 열 수 있습니다. 클릭하면 커서 아래 색을 #RRGGBB로 복사하고, Shift로 R, G, B와 바꾸며, Esc나 오른쪽 클릭으로 닫습니다.

영역을 선택할 때 Windows UI Automation에 노출된 컨트롤도 감지하려면 **설정 → 캡처 → 자동 감지**에서 **창과 UI 요소**를 선택하세요. 대상에 마우스를 올리고 휠을 돌리면 감지된 영역을 바꿀 수 있습니다.

## 자주 묻는 질문

**크기는 얼마나 되나요?**

아주 작습니다. 1MB도 안 됩니다.

**왜 이렇게 빠른가요?**

빨라야 하는 부분(캡처, 화면 합성, 그리기, 선택 화면)은 x86-64 어셈블리로, 나머지는 C로 작성했으며 C 런타임에 의존하지 않습니다. 스크린샷은 그래픽 카드에서 직접 읽어 GPU에서 합성하도록 Windows에 넘기므로, Windows에서 흔히 쓰는 캡처 방식보다 훨씬 빠릅니다.

**다른 프로그램과 비교하면 어떤가요?**

| 프로그램 | 다운로드 | 대기 중 메모리 | 단축키부터 캡처 준비까지 |
| --- | --- | --- | --- |
| **sniplite** | 0.4MB | 11MB | 12ms |
| Snipaste 2.11.3 | 19MB | 50MB | 121ms |
| PixPin 3.6.6 | 66MB | 31MB | 142ms |
| Greenshot 1.3.328 | 4MB | 16MB | 252ms |
| Flameshot 15.0.0 | 18MB | 6MB | 측정 못 함 |
| ShareX 22.4.0 | 139MB | 58MB | 측정 못 함 |

<sub>엄밀한 테스트가 아니며 참고용입니다.</sub>

**스크린샷의 글자를 꺼내려면?**

영역을 선택하고 **텍스트 인식**을 선택하거나 Ctrl+O를 누르면 선택 영역 옆의 패널에 글자가 나타나며, 선택하고 고치고 복사할 수 있습니다. 표는 열을 그대로 유지해서 스프레드시트에 셀로 붙여 넣을 수 있고, Markdown 형식으로 바꿀 수도 있습니다. Ctrl+Shift+C는 글자를 바로 복사합니다. 이 기능에는 텍스트 인식 모듈(12MB, 모델은 PaddleOCR PP-OCRv6, 런타임은 ONNX Runtime이며 모두 이 컴퓨터에서 동작)이 필요합니다. 설정 → OCR에서 설치하거나, 설치 프로그램에서 선택하거나, OCR 포함 포터블 버전을 사용하세요. 모듈을 설치하면 도구 모음에 텍스트 관련 명령이 표시됩니다. F4와 Shift+F4는 캡처한 뒤 바로 텍스트를 인식하거나 복사합니다.

**색상을 추출하려면?**

트레이 메뉴에서 색상 추출기를 열거나 `sniplite pick`을 실행하세요. 기본 단축키는 지정되어 있지 않습니다. F2를 쓰려면 **설정 → 단축키**에서 지정하세요. 클릭하면 색상을 복사하고 계속 추출할 수 있습니다. Shift로 `#RRGGBB`와 `R, G, B`를 전환하고 Esc 또는 오른쪽 클릭으로 닫습니다. 캡처 중에는 C로 커서 아래 색상을 복사할 수 있습니다. 편집기의 기본 단축키는 설정의 단축키 페이지에서 변경할 수 있습니다.

**긴 스크린샷은 어떻게 찍나요?**

영역을 선택하고 Ctrl+L을 누르면 sniplite가 페이지를 자동으로 스크롤하며 이어 붙입니다. 막대의 상태 문구를 클릭하면 일시정지하거나 다시 시작하며, 직접 스크롤해도 됩니다. 옆의 띠에 지금까지의 결과가 보입니다. Enter로 복사하고 Esc로 취소합니다. 저장, 고정, 텍스트 인식도 할 수 있습니다.

긴 스크린샷 막대의 연필 버튼을 누르면 이어 붙인 이미지를 편집할 수 있습니다. 휠로 위아래로 이동하고 Shift를 누른 채 휠을 돌리면 좌우로 이동합니다. 화면을 이동하면 주석이 편집본에 합쳐지므로 실행 취소는 현재 보이는 영역에 적용됩니다. 저장할 때 전체 이미지 크기가 유지됩니다.

**화면을 어떻게 녹화하나요?**

설정의 화면 녹화 페이지에서 기본 녹화 버튼(Ctrl+Shift+R)의 형식으로 MP4 (H.264), WMV (WMV9) 또는 GIF를 선택할 수 있으며, 도구 모음의 GIF 버튼(또는 Ctrl+Shift+G)으로 바로 GIF 애니메이션을 녹화할 수도 있습니다. 설정은 다음 녹화부터 적용됩니다.

영역을 선택하고 Ctrl+Shift+R(또는 GIF용 Ctrl+Shift+G)을 누르면 크기를 조절할 수 있는 테두리와 녹화 도구 모음이 나타납니다. 여기서 형식(MP4 / WMV / GIF), FPS, MP4 오디오(끔 / 시스템 / 마이크 / 모두), 커서, 클릭 강조, 3초 카운트다운을 전환하고 Enter 또는 시작 버튼으로 녹화를 시작할 수 있습니다(카운트다운 클릭 시 즉시 시작). 녹화 중에는 드래그 가능한 제어 막대에 경과 시간·형식·실시간 파일 크기가 표시되며 커서, 음소거, 일시 정지(`Ctrl+Shift+P`), 버리기, 중지를 한 번에 제어할 수 있습니다. **설정 → 화면 녹화 → 녹화 저장 위치**에서 폴더를 지정할 수 있습니다. 비워 두면 기본 저장 위치에 저장됩니다. 녹화는 GPU(DXGI 데스크톱 복제, 불가 시 GDI 자동 전환)와 Media Foundation(H.264/AAC MP4 또는 WMV9) 또는 WIC 증분 영역 GIF 인코더를 사용하며 Windows 10/11이 필요합니다. 한 번에 모니터 하나를 녹화하고, DRM 등으로 보호된 콘텐츠는 검게 나옵니다. 녹화 도구 모음과 테두리는 영상에 포함되지 않습니다.

**캡처는 어디에 저장되나요?**

Ctrl+S로 여는 저장 대화 상자는 마지막으로 저장한 폴더에서 열립니다(처음 저장할 때나 그 폴더가 없어졌을 때는 바꾼 기본 저장 위치에서 열리고, 바꾸지 않았다면 사진 폴더에서 열립니다). 빠른 캡처(Shift+F1)는 기본 저장 위치에 바로 저장됩니다. 기본 저장 위치는 바꾸지 않았다면 바탕 화면이며, 설정의 캡처 탭에서 바꿀 수 있습니다. 거기서 "캡처할 때 파일로도 저장"을 켜면 복사하거나 고정한 캡처도 같은 폴더에 파일로 저장됩니다. 같은 탭의 "파일 이름 형식"에서는 날짜와 시간을 쓰는 몇 가지 형식 가운데 이름 짓는 방식을 고를 수 있습니다. 그 아래 "파일 이름 앞에 붙이기:"를 켜면 `Obsidian_sniplite_2026-12-03_10-15-00.png`처럼 캡처한 창의 프로그램 이름이 앞에 붙고, 바로 아래 목록에서 창 제목으로 바꿀 수도 있습니다.

**게임할 때 단축키가 방해되면 어떻게 하나요?**

설정의 단축키 탭에서 "전체 화면 앱(게임 등)에 단축키 양보"를 켜면, 화면 전체를 쓰는 프로그램이 앞에 있는 동안 sniplite가 단축키를 잠시 해제해 키 입력이 그 프로그램으로 전달됩니다. 다른 창으로 바꾸면 다시 등록합니다. 전체 화면으로 실행되지 않는 프로그램은 "단축키를 양보할 앱"에 추가할 수 있습니다. "관리"를 클릭한 뒤 "새로 만들기"로 파일 이름(예: `game.exe`)을 입력하거나 "찾아보기"로 프로그램을 고르세요. 트레이 메뉴에서 "단축키 비활성화"를 고르면 다시 고를 때까지 모든 단축키를 해제합니다.

**메모리는 얼마나 쓰나요?**

평소에는 약 50MB이며 대부분 그래픽 드라이버가 차지합니다. 캡처 직후에는 잠깐 조금 더 씁니다. 더 줄이려면 설정의 캡처 탭에서 메모리 절약을 고르세요. 약 2MB만 쓰지만 캡처가 조금 느려집니다.

**실행하자마자 캡처하고, 끝나면 종료하게 할 수 있나요?**

설정의 "일반" 페이지에서 "실행하면 캡처하고 끝나면 종료"를 켜세요. sniplite를 실행하면 바로 캡처가 시작되고, 끝나면(고정 이미지도 모두 닫으면) 종료합니다. Windows 시작 시 실행된 sniplite는 트레이에 남습니다. Shift를 누른 채 실행하면 설정이 열립니다. 명령줄에서는 `sniplite capture --once`가 같은 일을 합니다.

**컴퓨터에 무엇이 남나요?**

관리자 권한이 필요 없고 레지스트리를 건드리지 않습니다. 설정을 바꾸거나 저장 대화 상자로 저장하면(폴더를 기억하기 위해) 설정 파일이 하나 생기며, 지우면 기본값으로 돌아갑니다.

**언어는 어떻게 바꾸나요?**

기본은 Windows 언어를 따릅니다. 바꾸려면 트레이 아이콘에서 설정을 열고 언어에서 고르세요.

**업데이트는 어떻게 하나요?**

하루에 한 번 GitHub에 새 버전이 있는지 확인합니다. 있으면 화면 오른쪽 아래에 알림이 뜨고, 클릭하면 업데이트 페이지가 열립니다. 업데이트에는 GitHub 공식 릴리스의 설치 프로그램을 사용합니다. Releases에서도 내려받을 수 있습니다. 버전 번호만 확인하며 데이터는 보내지 않습니다. 설정에서 끌 수 있습니다. 포터블 버전은 업데이트를 확인하지 않으니 새 버전은 [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest)에서 받으세요.

**제거는 어떻게 하나요?**

시작 메뉴의 sniplite 폴더에서 "sniplite 제거"를 누르세요. 프로그램, 설정, 바로 가기가 모두 삭제됩니다.

**명령줄에서 쓸 수 있나요?**

네. `sniplite help`를 실행하면 사용법이 나옵니다.

## 설정 화면

<img src="../pics/ui/ko.png" alt="색상 추출 설정">

## 직접 빌드하기

[w64devkit](https://github.com/skeeto/w64devkit)(또는 다른 MinGW-w64)을 설치하고 `bin` 폴더를 PATH에 추가한 뒤 `build.bat`을 실행하면 `build` 폴더에 프로그램이 만들어집니다. 소스는 `src`에 있습니다. 빨라야 하는 부분은 어셈블리 파일(`.S`)이며 gcc가 GNU 어셈블러로 어셈블하고, 나머지는 C 파일(`.c`)입니다. C 런타임은 링크하지 않고 Windows에 기본으로 들어 있는 시스템 라이브러리만 씁니다.

## 라이선스

[MIT](../LICENSE)

## 서드파티 오픈 소스

sniplite 자체는 Windows에 기본으로 들어 있는 시스템 라이브러리만 씁니다. 선택 사항인 텍스트 인식 모듈은 다른 분들의 작업물이며, 수정 없이 라이선스와 함께 제공합니다(라이선스 또는 그 링크는 모듈의 `ocr` 폴더와 [모듈 릴리스 페이지](https://github.com/MrTangLuyao/sniplite/releases/tag/ocr-2)에 있습니다).

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.26.0, Copyright (c) Microsoft Corporation, MIT 라이선스
- ONNX Runtime에 필요한 [Microsoft Visual C++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) 런타임 14.51.36247(`msvcp140.dll`, `msvcp140_1.dll`, `vcruntime140.dll`, `vcruntime140_1.dll`), Copyright (c) Microsoft Corporation, 오픈 소스가 아니며 Microsoft의 [라이선스 조건](https://visualstudio.microsoft.com/license-terms/)에 따라 재배포
- [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR)의 PP-OCRv6 모델, Copyright (c) PaddlePaddle Authors, Apache License 2.0
- 모델의 ONNX 형식은 [RapidOCR](https://github.com/RapidAI/RapidOCR)에서 제공, Apache License 2.0
