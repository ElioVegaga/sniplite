<div align="center">

<img src="../pics/icon.png" width="96" alt="icône de sniplite">

# sniplite

**Un outil de capture d'écran et d'épinglage minuscule et rapide, dont le cœur est écrit en assembleur**

[![English](https://img.shields.io/badge/English-eaeef2?style=flat-square)](../README.md) [![简体中文](https://img.shields.io/badge/%E7%AE%80%E4%BD%93%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-CN.md) [![繁體中文](https://img.shields.io/badge/%E7%B9%81%E9%AB%94%E4%B8%AD%E6%96%87-eaeef2?style=flat-square)](README.zh-TW.md) [![日本語](https://img.shields.io/badge/%E6%97%A5%E6%9C%AC%E8%AA%9E-eaeef2?style=flat-square)](README.ja.md) [![한국어](https://img.shields.io/badge/%ED%95%9C%EA%B5%AD%EC%96%B4-eaeef2?style=flat-square)](README.ko.md) [![Français](https://img.shields.io/badge/Fran%C3%A7ais-1677e5?style=flat-square)](README.fr.md) [![Deutsch](https://img.shields.io/badge/Deutsch-eaeef2?style=flat-square)](README.de.md) [![Español](https://img.shields.io/badge/Espa%C3%B1ol-eaeef2?style=flat-square)](README.es.md)

[![version](https://img.shields.io/github/v/tag/MrTangLuyao/sniplite?sort=date&label=version&style=flat-square&color=1677e5)](https://github.com/MrTangLuyao/sniplite/releases) [![système](https://img.shields.io/badge/syst%C3%A8me-Windows%2010%20%2F%2011-3b82f6?style=flat-square)](#télécharger) [![licence](https://img.shields.io/badge/licence-MIT-3b82f6?style=flat-square)](../LICENSE)

<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/weekly?language=Assembly" alt="Trendshift — Classement hebdomadaire Assembly" width="250" height="55"></a>
<a href="https://trendshift.io/repositories/360581" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/360581/daily?language=Assembly" alt="Trendshift — Classement quotidien Assembly" width="250" height="55"></a>

[**Télécharger**](#télécharger) | [Raccourcis par défaut](#raccourcis-par-défaut) | [Questions fréquentes](#questions-fréquentes)

<img src="../pics/demo-edit.png" alt="Sélectionnez une zone et dessinez-y directement des cercles, des flèches, du texte et des numéros" width="66%">
<br>
<img src="../pics/demo-select.png" alt="Avant la capture, la fenêtre ou le contrôle sous la souris est repéré pour vous ; la loupe montre les pixels et les couleurs" width="32.5%"> <img src="../pics/demo-pin.png" alt="Épinglez une capture ou du texte à l'écran ; la molette zoome" width="32.5%">
<br>
<img src="../pics/demo-ocr.png" alt="Lire le texte de la sélection ; un tableau garde ses colonnes" width="66%">
<br>
<img src="../pics/demo-long.png" alt="Faites défiler une page : elle devient une seule longue capture" width="66%">

</div>

## Points forts

- **Rapide** : appuyez sur F1 pour démarrer une capture
- **Léger** : environ 410 Ko, rien d'autre à installer ; le cœur de la capture et du dessin est écrit en assembleur
- **Épingles** : épinglez une capture au-dessus de toutes les fenêtres pour la garder sous les yeux pendant que vous travaillez
- **Complet** : captures, épingles, flèches, texte, mosaïque, projecteur, loupe : tout y est
- **Reconnaissance de texte** : lit le texte d'une capture, tableaux compris ; un module facultatif qui fonctionne entièrement sur votre ordinateur
- **Captures défilantes** : la page défile toute seule et elle est assemblée au fur et à mesure
- **Enregistrement** : sélectionnez une zone et appuyez sur Ctrl+Shift+R pour l'enregistrer avec le pointeur en MP4 (H.264, 30 i/s) ; la barre permet de mettre en pause ; le menu de la zone de notification, ou un raccourci que vous définissez dans l'onglet Raccourcis des préférences, lance l'enregistrement dès que la zone est choisie
- **Propre** : sans publicité, open source, sans journaux, sans collecte de données
- **Multilingue** : 8 langues ; suit celle de Windows, sauf si vous en choisissez une

## Télécharger

Récupérez le dernier installeur dans [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

La version portable standard est `sniplite_<version>_portable_x64.exe`. Pour la reconnaissance de texte hors ligne, lancez `sniplite_<version>_portable_with_OCR_x64.exe` depuis un dossier où vous pouvez écrire. À la première reconnaissance, le programme y crée le dossier `ocr/`. Vous pouvez aussi extraire cet EXE avec 7-Zip et lancer le fichier `sniplite.exe` qu’il contient.

> [!TIP]
> L'icône se trouve à droite de la barre des tâches ; si vous ne la voyez pas, cliquez sur la petite flèche. Pour la garder visible, cherchez « Autres icônes de la barre d'état système » dans les paramètres de Windows et activez sniplite.

## Raccourcis par défaut

| Touche | Action |
| --- | --- |
| **F1** | Capturer |
| **Shift+F1** | Capture rapide : l'écran où se trouve la souris, directement dans un fichier (dossier à choisir dans les préférences) |
| **C** (pendant une capture) | Copier la couleur sous le curseur |
| **F3** | Épingler à l'écran l'image ou le texte copié |
| **Shift+F3** | Masquer / afficher toutes les épingles |
| **F4** | Capturer et lire le texte (avec le module de reconnaissance de texte) |
| **Shift+F4** | Capturer et copier le texte |
| **Enter** | Copier la capture |
| **Ctrl+S** | Enregistrer la capture |
| **Ctrl+T** | Épingler la capture à l'écran |
| **Clic du milieu** | Épingler la capture à l'écran |
| **Ctrl+O** | Reconnaître le texte de la sélection |
| **Ctrl+Shift+C** | Copier le texte de la sélection |
| **Ctrl+L** | Capture défilante : la page défile seule, cliquez sur le texte d'état pour suspendre |
| **Ctrl+R** | Saisir la position et la taille de la sélection, ou choisir un préréglage |
| **Ctrl+Shift+G** | Ouvrir la barre d'enregistrement en mode GIF animé |
| **Ctrl+Shift+R** | Ouvrir la barre d'enregistrement (MP4, WMV ou GIF) ; Entrée démarre, Esc annule |
| **Ctrl+Shift+P** | Suspendre ou reprendre l'enregistrement ; le temps en pause n'est pas dans la vidéo |
| **Shift+F10** | Ouvrir les autres actions après avoir sélectionné une zone |
| **Tab / Shift+Tab** | Après la sélection, déplacer le focus entre les boutons. Entrée ou Espace active le bouton sélectionné. |
| **Esc** | Annuler la capture |
| **Flèches**, **W A S D** | Déplacer le curseur ou la sélection d'un pixel ; de dix avec Shift |
| **Molette** | Pendant la capture : choisir une fenêtre plus grande ou plus petite ; sur une épingle : zoomer |
| **Double-clic** | Fermer une épingle |

Les trois points sélectionnent des tailles prédéfinies. Le curseur à droite et la molette règlent la taille au pixel près. Dans l’éditeur, utilisez Ctrl + molette sur l’image.

Un clic sur l'étiquette de taille au-dessus d'une sélection ouvre la même fenêtre : position et taille en pixels, comme les prend `sniplite capture --rect`, et des préréglages comme 1920 × 1080.

Sans outil choisi, tout ce qui est dessiné sur une capture se fait glisser ailleurs ; avec l'outil Texte, un clic sur un texte le modifie et un glisser le déplace.

Pendant la saisie d'un texte, les flèches, Début, Fin et un clic déplacent le curseur ; Maj ou un glisser sélectionne, et la frappe remplace la sélection.

Lorsque l’image épinglée a le focus, appuyez sur Espace ou choisissez **Modifier l’image** dans le menu contextuel. Entrée applique les modifications à l’image épinglée et copie le résultat. Ctrl+T applique les modifications à l’image seule. Pendant une capture, Ctrl+T l’épingle directement et préserve le presse-papiers. En dehors d’une capture, F3 épingle le contenu actuel du presse-papiers.

« Capturer et copier » n'a pas de touche tant que vous ne lui en donnez pas une dans l'onglet Raccourcis des préférences : avec elle, la sélection est copiée dès que la souris la relâche, sans barre d'outils. La pipette n'a pas non plus de touche tant que vous ne lui en donnez pas une ; elle est aussi dans le menu de la zone de notification, et `sniplite pick` l'ouvre. Un clic copie la couleur sous le curseur en #RRGGBB, Maj bascule vers R, G, B, et Échap ou un clic droit la ferme.

Pour inclure les contrôles exposés via Windows UI Automation lors de la sélection d’une zone, choisissez **Fenêtres et éléments d'interface** dans **Préférences → Capture → Détection**. Survolez la cible et utilisez la molette pour parcourir les zones détectées.

## Questions fréquentes

**Quelle est sa taille ?**

Minuscule : moins de 1 Mo.

**Pourquoi est-il si rapide ?**

Les parties qui doivent aller vite (capture, composition, dessin et écran de capture) sont écrites en assembleur x86-64, le reste en C, sans bibliothèque d'exécution C. La capture est lue directement depuis la carte graphique et confiée à Windows pour être composée sur le GPU, ce qui est bien plus rapide que les méthodes de capture habituelles de Windows.

**Et par rapport aux autres outils ?**

| Outil | Téléchargement | Mémoire au repos | Délai après le raccourci |
| --- | --- | --- | --- |
| **sniplite** | 0,4 Mo | 11 Mo | 12 ms |
| Snipaste 2.11.3 | 19 Mo | 50 Mo | 121 ms |
| PixPin 3.6.6 | 66 Mo | 31 Mo | 142 ms |
| Greenshot 1.3.328 | 4 Mo | 16 Mo | 252 ms |
| Flameshot 15.0.0 | 18 Mo | 6 Mo | non mesuré |
| ShareX 22.4.0 | 139 Mo | 58 Mo | non mesuré |

<sub>Test informel, à titre indicatif seulement.</sub>

**Comment récupérer le texte d'une capture ?**

Sélectionnez une zone, puis choisissez **Reconnaître le texte** ou appuyez sur Ctrl+O : le texte apparaît dans un panneau à côté de la sélection, où vous pouvez le sélectionner, le modifier et le copier. Un tableau garde ses colonnes et se colle dans un tableur cellule par cellule, ou en Markdown si vous préférez. Ctrl+Shift+C copie le texte directement. Il faut le module de reconnaissance de texte (12 Mo ; les modèles PaddleOCR PP-OCRv6 avec ONNX Runtime, entièrement sur votre ordinateur) : installez-le dans Préférences → OCR, cochez-le dans l'installeur, ou prenez la version portable avec OCR. Les commandes de texte apparaissent dans la barre d’outils après installation du module. F4 et Shift+F4 lancent une capture qui lit ou copie le texte aussitôt.

**Comment prélever une couleur ?**

Ouvrez la pipette depuis le menu de la zone de notification ou lancez `sniplite pick`. Aucun raccourci ne lui est attribué par défaut. Pour utiliser F2, attribuez-le dans **Préférences → Raccourcis**. Cliquez pour copier la couleur et continuer. Maj bascule entre `#RRGGBB` et `R, G, B`. Échap ou un clic droit ferme la pipette. Pendant une capture, C copie la couleur sous le curseur. Les raccourcis de l’éditeur sont modifiables dans les préférences des raccourcis clavier.

**Comment faire une capture défilante ?**

Sélectionnez la zone et appuyez sur Ctrl+L : sniplite fait défiler la page et l'assemble au fur et à mesure. Cliquez sur le texte d'état de la barre pour suspendre ou reprendre, ou faites défiler vous-même. Une bande à côté de la zone montre le résultat. Enter copie et Esc annule ; vous pouvez aussi enregistrer, épingler ou lire le texte.

Cliquez sur le crayon de la barre de capture défilante pour retoucher l'image assemblée. La molette déplace la vue verticalement. Maintenez Maj pour la déplacer horizontalement. Un déplacement fusionne les annotations avec la copie de travail, et l'annulation porte sur la vue actuelle. L'enregistrement conserve les dimensions de l'image entière.

**Comment enregistrer l'écran ?**

Dans les préférences d’enregistrement, choisissez MP4 (H.264), WMV (WMV9) ou GIF pour le bouton d’enregistrement principal (Ctrl+Shift+R), ou utilisez directement le bouton GIF (Ctrl+Shift+G) de la barre d’outils pour enregistrer un GIF animé. Le choix s’applique au prochain enregistrement.

Sélectionnez une zone et appuyez sur Ctrl+Shift+R (ou Ctrl+Shift+G pour GIF) : un cadre redimensionnable et une barre de réglages rapides s'affichent pour choisir le format (MP4 / WMV / GIF), les FPS, l'audio MP4 (Muet / Système / Micro / Les deux), le curseur, le surlignage des clics et un compte à rebours de 3 s. Appuyez sur Entrée ou cliquez sur Démarrer (le compte à rebours est cliquable pour passer). Pendant l'enregistrement, la barre déplaçable affiche la durée, le format et la taille en direct, avec des boutons pour basculer le curseur, couper le son, suspendre (`Ctrl+Shift+P`), supprimer ou arrêter. Dans **Préférences → Enregistrement → Dossier des enregistrements**, vous pouvez choisir un dossier distinct. L'enregistrement privilégie DXGI Desktop Duplication (avec repli GDI) et Media Foundation (H.264/AAC MP4 ou WMV9) ou un encodeur GIF WIC incrémental, requiert Windows 10/11 et couvre un écran à la fois ; les contenus protégés (DRM) apparaissent en noir. L'interface d'enregistrement n'apparaît jamais dans la capture.

**Où sont enregistrées les captures ?**

Ctrl+S ouvre la fenêtre d'enregistrement dans le dernier dossier utilisé ; la première fois, ou si ce dossier n'existe plus, dans le dossier d'enregistrement par défaut si vous l'avez changé, sinon dans Images. Les captures rapides (Shift+F1) vont directement dans le dossier d'enregistrement par défaut : le bureau, tant que vous ne le changez pas dans l'onglet Capture des préférences. Cochez-y « Enregistrer aussi chaque capture dans un fichier » : chaque capture copiée ou épinglée est alors aussi enregistrée dans ce dossier. Dans le même onglet, « Format du nom » permet de choisir comment les fichiers sont nommés, parmi quelques modèles avec la date et l'heure. Cochez en dessous « Commencer le nom du fichier par : » : chaque nom commence alors par le programme dont vous avez capturé la fenêtre, par exemple `Obsidian_sniplite_2026-12-03_10-15-00.png`, ou par le titre de cette fenêtre, selon le choix fait dans la liste juste en dessous.

**Et si les raccourcis gênent un jeu ?**

Dans l'onglet Raccourcis des préférences, cochez « Laisser les raccourcis aux applis plein écran (jeux…) » : tant qu'un programme qui occupe tout l'écran est au premier plan, sniplite libère ses raccourcis et les touches vont à ce programme ; il les reprend quand vous passez à autre chose. Les programmes qui ne tournent pas en plein écran peuvent être ajoutés sous « Laisser les raccourcis à » : cliquez sur « Gérer », puis sur « Nouveau » pour taper un nom de fichier comme `game.exe`, ou sur « Parcourir » pour choisir le programme. Vous pouvez aussi choisir « Désactiver les raccourcis » dans le menu de la zone de notification : tous les raccourcis sont libérés jusqu'à ce que vous le choisissiez de nouveau.

**Combien de mémoire utilise-t-il ?**

Environ 50 Mo la plupart du temps, presque entièrement pris par le pilote graphique, et un peu plus juste après une capture. Pour en utiliser moins, choisissez « Économe » dans l'onglet Capture des préférences : environ 2 Mo, avec des captures plus lentes.

**Peut-il s'ouvrir directement sur une capture et se fermer ensuite ?**

Cochez « Capturer à l'ouverture, puis quitter » sur la page Général des préférences. Ouvrir sniplite lance alors une capture, et il se ferme une fois celle-ci finie (et ses épingles fermées). Lancé au démarrage de Windows, il reste dans la zone de notification ; maintenez Maj en l'ouvrant pour les préférences. En ligne de commande, `sniplite capture --once` fait de même.

**Que laisse-t-il sur mon ordinateur ?**

Il ne demande pas de droits d'administrateur et ne touche pas au registre. Modifier un réglage, ou enregistrer avec la fenêtre d'enregistrement (qui retient le dossier), crée un fichier de réglages ; supprimez-le pour revenir aux valeurs par défaut.

**Comment changer de langue ?**

sniplite suit la langue de Windows. Pour en utiliser une autre, ouvrez les préférences depuis l'icône de la zone de notification et choisissez-la dans Langue.

**Comment le mettre à jour ?**

Une fois par jour, sniplite demande à GitHub s'il existe une version plus récente. Si oui, une notification apparaît en bas à droite, et ouvre la page de mise à jour. La mise à jour utilise l’installeur de la version officielle sur GitHub. Il est aussi disponible dans Releases. Seul le numéro de version est vérifié, rien n'est envoyé ; vous pouvez désactiver cela dans les préférences. Les versions portables ne recherchent pas les mises à jour : téléchargez la nouvelle depuis [Releases](https://github.com/MrTangLuyao/sniplite/releases/latest).

**Comment le désinstaller ?**

Cliquez sur « Désinstaller sniplite » dans le dossier sniplite du menu Démarrer. Le programme, ses réglages et ses raccourcis sont supprimés.

**Y a-t-il une ligne de commande ?**

Oui. Lancez `sniplite help` pour la découvrir.

## Préférences

<img src="../pics/ui/fr.png" alt="Préférences de la pipette">

## Le compiler soi-même

Installez [w64devkit](https://github.com/skeeto/w64devkit) (ou un autre MinGW-w64), ajoutez son dossier `bin` au PATH et lancez `build.bat` ; les programmes apparaissent dans le dossier `build`. Les sources sont dans `src` : les parties rapides sont des fichiers assembleur (`.S`), assemblés par gcc avec l'assembleur GNU, le reste est en C (`.c`). Aucune bibliothèque d'exécution C n'est liée, seulement les bibliothèques système fournies avec Windows.

## Licence

[MIT](../LICENSE)

## Logiciels libres tiers

sniplite lui-même n'utilise que les bibliothèques système de Windows. Le module facultatif de reconnaissance de texte est le travail d'autres personnes, redistribué tel quel avec leurs licences ou des liens vers celles-ci (dans le dossier `ocr` du module et sur la [page du module](https://github.com/MrTangLuyao/sniplite/releases/tag/ocr-2)) :

- [ONNX Runtime](https://github.com/microsoft/onnxruntime) 1.26.0, Copyright (c) Microsoft Corporation, licence MIT
- Le runtime [Microsoft Visual C++](https://learn.microsoft.com/cpp/windows/redistributing-visual-cpp-files) 14.51.36247 dont ONNX Runtime a besoin (`msvcp140.dll`, `msvcp140_1.dll`, `vcruntime140.dll`, `vcruntime140_1.dll`), Copyright (c) Microsoft Corporation, pas open source : redistribué selon les [conditions de licence](https://visualstudio.microsoft.com/license-terms/) de Microsoft
- Les modèles PP-OCRv6 de [PaddleOCR](https://github.com/PaddlePaddle/PaddleOCR), Copyright (c) PaddlePaddle Authors, licence Apache 2.0
- Leur version ONNX vient de [RapidOCR](https://github.com/RapidAI/RapidOCR), licence Apache 2.0
