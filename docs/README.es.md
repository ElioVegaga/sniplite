<div align="center">

<img src="../pics/icon.png" width="96" alt="icono de sniplite">

# sniplite

**Una herramienta diminuta y rápida para capturar la pantalla y fijar imágenes, con el núcleo escrito en ensamblador**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-eaeef2?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-1677e5?style=flat-square)](README.es.md)

[![versión](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=versi%C3%B3n&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![sistema](https://img.shields.io/badge/sistema-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#descargar) [![licencia](https://img.shields.io/badge/licencia-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Clasificación semanal de Assembly" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Clasificación diaria de Assembly" width="250" height="55"></a>

[**Descargar**](#descargar) | [Atajos predeterminados](#atajos-predeterminados) | [Preguntas frecuentes](#preguntas-frecuentes)

<img src="../pics/demo-edit.png" alt="Selecciona una zona y dibuja encima círculos, flechas, texto y números" width="66%">
<br>
<img src="../pics/demo-select.png" alt="Antes de capturar, se detecta la ventana o el control bajo el cursor; la lupa muestra píxeles y colores" width="32.5%"> <img src="../pics/demo-pin.png" alt="Fija en pantalla una captura o un texto; la rueda hace zoom" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="Lee el texto de la selección; una tabla conserva sus columnas" width="66%">
<br>
<img src="../pics/demo-long.png" alt="Desplaza una página y se convierte en una sola captura larga" width="66%">

</div>

## Características

- **Rápido**: pulsa F1 para iniciar una captura
- **Ligero**: unos 410 KB, sin nada más que instalar; el núcleo de captura y dibujo está escrito en ensamblador
- **Fijar**: fija una captura por encima de todas las ventanas para tenerla a la vista mientras trabajas
- **Completo**: capturas, imágenes fijadas, flechas, texto, mosaico, foco, lupa: no falta nada
- **Reconocimiento de texto**: lee el texto de una captura, tablas incluidas; un módulo opcional que funciona por completo en tu equipo
- **Capturas con desplazamiento**: la página se desplaza sola y se va uniendo
- **Grabación**: selecciona una zona y pulsa Ctrl+Shift+R para grabarla con el puntero en MP4 (H.264, 30 fps); la barra permite pausar; el menú de la bandeja, o un atajo que pongas en la pestaña Atajos de los ajustes, empieza a grabar en cuanto eliges la zona
- **Limpio**: sin anuncios, de código abierto, sin archivos de registro, sin recopilar datos
- **Multilingüe**: 8 idiomas; sigue el de Windows salvo que elijas otro

## Descargar

Descarga el instalador más reciente en [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

La versión portátil estándar es `sniplite_<versión>_portable_x64.exe`. Para reconocer texto sin conexión, ejecuta `sniplite_<versión>_portable_with_OCR_x64.exe` desde una carpeta con permiso de escritura. Al reconocer texto por primera vez, el programa crea allí la carpeta `ocr/`. También puedes extraer el contenido del EXE con 7-Zip y ejecutar el archivo `sniplite.exe` que contiene.

> [!TIP]
> El icono está en el extremo derecho de la barra de tareas; si no lo ves, haz clic en la flecha pequeña. Para tenerlo siempre a la vista, busca «Otros iconos de la bandeja del sistema» en la configuración de Windows y activa sniplite.

## Atajos predeterminados

| Tecla | Qué hace |
| --- | --- |
| **F1** | Capturar |
| **Shift+F1** | Captura rápida: la pantalla donde está el ratón, directamente a un archivo (la carpeta se elige en los ajustes) |
| **C** (durante una captura) | Copiar el color bajo el cursor |
| **F3** | Fijar en pantalla la imagen o el texto copiado |
| **Shift+F3** | Ocultar / mostrar todas las imágenes fijadas |
| **F4** | Capturar y leer el texto (con el módulo de reconocimiento de texto) |
| **Shift+F4** | Capturar y copiar el texto |
| **Enter** | Copiar la captura |
| **Ctrl+S** | Guardar la captura |
| **Ctrl+T** | Fijar la captura en pantalla |
| **Clic central** | Fijar la captura en pantalla |
| **Ctrl+O** | Reconocer el texto de la selección |
| **Ctrl+Shift+C** | Copiar el texto de la selección |
| **Ctrl+L** | Captura con desplazamiento: se desplaza sola, clic en el texto de estado para pausar |
| **Ctrl+R** | Escribir la posición y el tamaño de la selección, o elegir uno predefinido |
| **Ctrl+Shift+G** | Abrir la barra de grabación en modo GIF animado |
| **Ctrl+Shift+R** | Abrir la barra de grabación (MP4, WMV o GIF); Intro inicia, Esc cancela antes de empezar |
| **Ctrl+Shift+P** | Pausar o reanudar la grabación; el tiempo en pausa no aparece en el vídeo |
| **Shift+F10** | Abrir Más acciones tras seleccionar una zona |
| **Tab / Shift+Tab** | Después de seleccionar una zona, mover el foco entre los botones. Intro o Espacio activa el botón enfocado. |
| **Esc** | Cancelar la captura |
| **Flechas**, **W A S D** | Mover el cursor o la selección un píxel; con Shift, diez |
| **Rueda** | Al capturar: elegir una ventana mayor o menor; sobre una imagen fijada: zoom |
| **Doble clic** | Cerrar una imagen fijada |

Los tres puntos seleccionan tamaños predefinidos. El deslizador a la derecha y la rueda ajustan el tamaño en píxeles. En el editor, usa Ctrl + rueda sobre la imagen.

Un clic en la etiqueta de tamaño sobre una selección abre la misma ventana: posición y tamaño en píxeles, como los toma `sniplite capture --rect`, y tamaños predefinidos como 1920 × 1080.

Sin ninguna herramienta elegida, todo lo dibujado sobre una captura se puede arrastrar a otro sitio; con la herramienta Texto, un clic en un texto lo edita y arrastrarlo lo mueve.

Mientras escribes un texto, las flechas, Inicio, Fin y un clic mueven el cursor; Mayús o arrastrar selecciona, y lo que escribes sustituye a la selección.

Cuando una imagen fijada tenga el foco, pulsa Espacio o elige **Editar imagen** en el menú del botón derecho. Intro aplica los cambios a la imagen fijada y copia el resultado. Ctrl+T solo aplica los cambios a la imagen fijada. Durante una captura, Ctrl+T fija la selección directamente y conserva el portapapeles. Fuera de una captura, F3 fija el contenido actual del portapapeles.

«Capturar y copiar» no tiene tecla hasta que le pongas una en la pestaña Atajos de los ajustes: con ella, la selección se copia en cuanto sueltas el ratón, sin pasar por la barra de herramientas. El cuentagotas tampoco tiene tecla hasta que le pongas una allí; también está en el menú de la bandeja, y `sniplite pick` lo abre. Un clic copia el color bajo el cursor como #RRGGBB, Mayús cambia a R, G, B, y Esc o un clic derecho lo cierra.

Para incluir los controles que expone Windows UI Automation al seleccionar una zona, elige **Ventanas y elementos de interfaz** en **Ajustes → Captura → Detección**. Sitúa el puntero sobre el elemento y recorre las zonas detectadas con la rueda.

## Preguntas frecuentes

**¿Cuánto ocupa?**

Muy poco: menos de 1 MB.

**¿Por qué es tan rápido?**

Las partes que deben ser rápidas (captura, composición, dibujo y la pantalla de captura) están escritas en ensamblador x86-64 y el resto en C, sin el runtime de C. La captura se lee directamente de la tarjeta gráfica y se entrega a Windows para componerla en la GPU, mucho más rápido que los métodos habituales de captura en Windows.

**¿Cómo se compara con otras herramientas?**

| Programa | Descarga | Memoria en reposo | Del atajo a listo |
| --- | --- | --- | --- |
| **sniplite** | 0,4 MB | 11 MB | 12 ms |
| Snipaste 2.11.3 | 19 MB | 50 MB | 121 ms |
| PixPin 3.6.6 | 66 MB | 31 MB | 142 ms |
| Greenshot 1.3.328 | 4 MB | 16 MB | 252 ms |
| Flameshot 15.0.0 | 18 MB | 6 MB | sin medir |
| ShareX 22.4.0 | 139 MB | 58 MB | sin medir |

<sub>Es una prueba informal, solo como referencia.</sub>

**¿Cómo saco el texto de una captura?**

Selecciona una zona y elige **Reconocer texto**, o pulsa Ctrl+O: el texto aparece en un panel junto a la selección, donde puedes seleccionarlo, editarlo y copiarlo. Una tabla conserva sus columnas y se pega en una hoja de cálculo celda por celda, o como Markdown si lo prefieres. Ctrl+Shift+C copia el texto directamente. Hace falta el módulo de reconocimiento de texto (12 MB; los modelos PaddleOCR PP-OCRv6 con ONNX Runtime, todo en tu equipo): instálalo en Ajustes → OCR, márcalo en el instalador o usa la versión portable con OCR. Las acciones de texto aparecen en la barra de herramientas al instalar el módulo. F4 y Shift+F4 inician una captura que lee o copia el texto al momento.

**¿Cómo cojo un color?**

Abre el cuentagotas desde el menú de la bandeja o ejecuta `sniplite pick`. Su atajo viene sin asignar. Para usar F2, asígnalo en **Ajustes → Atajos**. Haz clic para copiar el color y seguir eligiendo. Mayús alterna entre `#RRGGBB` y `R, G, B`. Esc o el clic derecho lo cierran. Durante una captura, C copia el color bajo el cursor. Los atajos del editor se pueden cambiar en los ajustes de atajos de teclado.

**¿Cómo hago una captura larga?**

Selecciona la zona y pulsa Ctrl+L: sniplite desplaza la página y la va uniendo. Haz clic en el texto de estado de la barra para pausar o continuar, o desplázala tú mismo. Una franja junto a la zona muestra el resultado. Enter copia y Esc cancela; también puedes guardarla, fijarla o leer su texto.

Haz clic en el lápiz de la barra de captura larga para editar la imagen unida. Usa la rueda para mover la vista en vertical y mantén Mayús para moverla en horizontal. Al mover la vista, las anotaciones se integran en la copia de trabajo. Deshacer se aplica a la vista actual. Al guardar se conservan las dimensiones de la imagen completa.

**¿Cómo grabo la pantalla?**

En los ajustes de grabación se puede elegir MP4 (H.264), WMV (WMV9) o GIF para el botón principal de grabación (Ctrl+Shift+R), o usar directamente el botón GIF (Ctrl+Shift+G) de la barra para grabar un GIF animado. El cambio se aplica a la próxima grabación.

Selecciona una zona y pulsa Ctrl+Shift+R (o Ctrl+Shift+G para GIF): aparece un marco ajustable y una barra rápida para cambiar formato (MP4 / WMV / GIF), FPS, audio MP4 (Sin audio / Sistema / Micro / Ambos), cursor, resaltado de clics y cuenta atrás de 3 s. Pulsa Intro o Iniciar para empezar (haz clic en la cuenta atrás para saltarla). Durante la grabación, la barra movible muestra el tiempo, el formato y el tamaño del archivo en directo, con botones para cursor, silencio, pausa (`Ctrl+Shift+P`), descartar o detener. En **Ajustes → Grabación → Carpeta de grabaciones** puedes elegir otra carpeta. La grabación usa DXGI Desktop Duplication (con respaldo GDI) y Media Foundation (MP4 H.264/AAC o WMV9) o codificación GIF incremental con WIC, requiere Windows 10 u 11 y cubre un monitor a la vez; el contenido DRM sale en negro. Los controles y el marco de grabación quedan excluidos de la captura.

**¿Dónde se guardan las capturas?**

Ctrl+S abre el cuadro de diálogo de guardar en la última carpeta que usaste; la primera vez, o si esa carpeta ya no existe, en la carpeta de guardado predeterminada si la cambiaste, y si no, en Imágenes. Las capturas rápidas (Shift+F1) van directamente a la carpeta de guardado predeterminada: el escritorio, mientras no la cambies en la pestaña Captura de los ajustes. Marca allí «Guardar también cada captura en un archivo» y cada captura que copies o fijes se guarda también en esa carpeta. En «Formato del nombre», en la misma pestaña, eliges cómo se llaman los archivos, entre unos cuantos formatos de fecha y hora. Si marcas debajo «Empezar el nombre del archivo con:», cada nombre empieza por el programa cuya ventana capturaste, como `Obsidian_sniplite_2026-12-03_10-15-00.png`, o por el título de esa ventana, según lo que elijas en la lista de debajo.

**¿Y si los atajos molestan en un juego?**

En la pestaña Atajos de los ajustes, marca «Ceder los atajos en pantalla completa (juegos, etc.)»: mientras un programa que ocupa toda la pantalla está en primer plano, sniplite libera sus atajos y las teclas le llegan a ese programa; los recupera cuando cambias a otra cosa. Los programas que no se ejecutan a pantalla completa se pueden añadir en «Ceder los atajos a»: haz clic en «Gestionar» y luego en «Nuevo» para escribir un nombre de archivo como `game.exe`, o en «Examinar» para elegir el programa. O elige «Desactivar atajos» en el menú de la bandeja: se liberan todos los atajos hasta que vuelvas a elegirlo.

**¿Cuánta memoria usa?**

Unos 50 MB casi siempre, la mayor parte ocupada por el controlador gráfico, y un poco más justo después de capturar. Para usar menos, elige Ligero en la pestaña Captura de los ajustes: unos 2 MB, con capturas más lentas.

**¿Puede abrirse directamente en una captura y cerrarse después?**

Marca «Capturar al abrir y luego salir» en la página General de los ajustes. Así, abrir sniplite inicia una captura al momento, y se cierra al terminarla (y cerrar sus imágenes fijadas). Iniciado con Windows, sigue en la bandeja; mantén Mayús al abrirlo para los ajustes. En la línea de comandos, `sniplite capture --once` hace lo mismo.

**¿Qué deja en mi equipo?**

No necesita permisos de administrador ni toca el registro. Al cambiar un ajuste, o al guardar con el cuadro de diálogo de guardar (que recuerda la carpeta), se crea un archivo de ajustes; bórralo para volver a los valores predeterminados.

**¿Cómo cambio el idioma?**

sniplite sigue el idioma de Windows. Para usar otro, abre los ajustes desde el icono de la bandeja y elígelo en Idioma.

**¿Cómo se actualiza?**

Una vez al día, sniplite pregunta a GitHub si hay una versión más reciente. Si la hay, aparece un aviso abajo a la derecha que abre la página de actualización. La actualización usa el instalador de la versión oficial en GitHub. También puedes descargarlo desde Releases. Solo se comprueba el número de versión y no se envía nada; puedes desactivarlo en los ajustes. Las versiones portables no buscan actualizaciones: descarga la nueva en [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

**¿Cómo se desinstala?**

Haz clic en «Desinstalar sniplite» en la carpeta sniplite del menú Inicio. Se eliminan el programa, sus ajustes y sus accesos directos.

**¿Tiene línea de comandos?**

Sí. Ejecuta `sniplite help` para ver los comandos.

## Ajustes

<img src="../pics/ui/es.png" alt="Preferencias del cuentagotas">

## Compilarlo tú mismo

Instala [w64devkit](https://github.com/skeeto/w64devkit) (u otro MinGW-w64), añade su carpeta `bin` al PATH y ejecuta `build.bat`; los programas aparecen en la carpeta `build`. El código está en `src`: las partes rápidas son archivos en ensamblador (`.S`), ensamblados por gcc con el ensamblador de GNU, y el resto es C (`.c`). No se enlaza el runtime de C, solo las bibliotecas del sistema que trae Windows.

## Licencia

[MIT](../LICENSE)

## Software libre de terceros

sniplite en sí solo usa las bibliotecas del sistema de Windows. El módulo opcional de reconocimiento de texto es obra de otros y se distribuye sin cambios, con sus licencias o enlaces a ellas (en la carpeta `ocr` del módulo y en la [página del módulo](https://github.com/MrTangLuyao/sniplite/releases/tag/ocr-2)):

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.26.0, Copyright (c) Microsoft Corporation, licencia MIT
- El runtime de [Microsoft Visual C++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) 14.51.36247 que ONNX Runtime necesita (`msvcp140.dll`, `msvcp140_1.dll`, `vcruntime140.dll`, `vcruntime140_1.dll`), Copyright (c) Microsoft Corporation, no es de código abierto: se redistribuye según los [términos de licencia](https://visualstudio.microsoft.com/license-terms/) de Microsoft
- Los modelos PP-OCRv6 de [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR), Copyright (c) PaddlePaddle Authors, licencia Apache 2.0
- Su versión ONNX procede de [RapidOCR](https://github.com/RapidAI/RapidOCR), licencia Apache 2.0
