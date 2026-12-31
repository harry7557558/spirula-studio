#pragma once

// What a reconstruction says while it runs.
//
// `spirula sfm` is a subcommand of this program, not a foreign tool, so its
// output is ours to write and ours to translate -- see src/sfm/core/Log.h for
// the mechanism (a localized, equal-width [tag] in front of every line) and
// for what deliberately stays English.
//
// Conventions, on top of the two in src/i18n/README.md:
//   * Numbers, paths, file names, camera-model names and flag spellings are
//     ARGUMENTS, never part of the translated text. A flag is an identifier;
//     `--max-image-size` is the same in every language.
//   * Count labels, not counted nouns ("Images: 5", not "5 images"), so no
//     language needs a plural rule for a progress line.
//   * The tags are what the log's left column is made of, so keep every one of
//     them SHORT -- the column is as wide as the widest tag in the language.

#include "i18n/BeginCatalog.h"

namespace spirula {
namespace i18n {
namespace msg {
namespace sfm {

// ===========================================================================
// Stage tags -- the [bracketed] column. Short, and no longer than they need
// to be: two Han characters is four columns, and that sets the column width
// for the whole log in that language.
// ===========================================================================

SS_MSG(tag_run,
    EN("run"),      JA("実行"),      ZH_HANS("运行"),   ZH_HANT("執行"),
    KO("실행"),      DE("Lauf"),     FR("exéc"),       ES("ejec"),
    PT("exec"),     IT("esec"),     NL("run"),        RU("запуск"),
    TR("çalışma"));

SS_MSG(tag_extract,
    EN("extract"),  JA("抽出"),      ZH_HANS("提取"),   ZH_HANT("擷取"),
    KO("추출"),      DE("Merkmale"), FR("extrait"),    ES("extraer"),
    PT("extrair"),  IT("estrai"),   NL("kenmerk"),    RU("признак"),
    TR("çıkarım"));

SS_MSG(tag_match,
    EN("match"),    JA("照合"),      ZH_HANS("匹配"),   ZH_HANT("匹配"),
    KO("정합"),      DE("Paare"),    FR("paires"),     ES("pares"),
    PT("pares"),    IT("coppie"),   NL("paren"),      RU("пары"),
    TR("eşleme"));

SS_MSG(tag_map,
    EN("map"),      JA("復元"),      ZH_HANS("重建"),   ZH_HANT("重建"),
    KO("복원"),      DE("Modell"),   FR("modèle"),     ES("modelo"),
    PT("modelo"),   IT("modello"),  NL("model"),      RU("модель"),
    TR("model"));

SS_MSG(tag_merge,
    EN("merge"),    JA("統合"),      ZH_HANS("合并"),   ZH_HANT("合併"),
    KO("병합"),      DE("Fusion"),   FR("fusion"),     ES("fusión"),
    PT("fusão"),    IT("fusione"),  NL("fusie"),      RU("слияние"),
    TR("birleşim"));

SS_MSG(tag_orient,
    EN("orient"),   JA("座標"),      ZH_HANS("坐标"),   ZH_HANT("座標"),
    KO("좌표"),      DE("Achsen"),   FR("axes"),       ES("ejes"),
    PT("eixos"),    IT("assi"),     NL("assen"),      RU("оси"),
    TR("eksen"));

SS_MSG(tag_device,
    EN("device"),   JA("機器"),      ZH_HANS("设备"),   ZH_HANT("裝置"),
    KO("장치"),      DE("Gerät"),    FR("appareil"),   ES("equipo"),
    PT("aparelho"), IT("unità"),    NL("apparaat"),   RU("GPU"),
    TR("aygıt"));

// The word in front of a warning or an error, inside the tagged line.
SS_MSG(word_warning,
    EN("WARNING:"),      JA("警告:"),        ZH_HANS("警告:"),    ZH_HANT("警告:"),
    KO("경고:"),          DE("WARNUNG:"),    FR("AVERTISSEMENT :"), ES("AVISO:"),
    PT("AVISO:"),        IT("AVVISO:"),     NL("WAARSCHUWING:"), RU("ПРЕДУПРЕЖДЕНИЕ:"),
    TR("UYARI:"));

SS_MSG(word_error,
    EN("ERROR:"),        JA("エラー:"),      ZH_HANS("错误:"),    ZH_HANT("錯誤:"),
    KO("오류:"),          DE("FEHLER:"),     FR("ERREUR :"),     ES("ERROR:"),
    PT("ERRO:"),         IT("ERRORE:"),     NL("FOUT:"),        RU("ОШИБКА:"),
    TR("HATA:"));


// ===========================================================================
// The run: what it was asked to do
// ===========================================================================

SS_MSG(run_header,
    EN("{0} -> {1}"),
    JA("{0} -> {1}"),
    ZH_HANS("{0} -> {1}"),
    ZH_HANT("{0} -> {1}"),
    KO("{0} -> {1}"),
    DE("{0} -> {1}"),
    FR("{0} -> {1}"),
    ES("{0} -> {1}"),
    PT("{0} -> {1}"),
    IT("{0} -> {1}"),
    NL("{0} -> {1}"),
    RU("{0} -> {1}"),
    TR("{0} -> {1}"));

SS_MSG(run_quality,
    EN("Quality: {0}   Image size limit: {1} px   Feature limit: {2}"),
    JA("品質: {0}   画像サイズ上限: {1} px   特徴点の上限: {2}"),
    ZH_HANS("质量: {0}   图像尺寸上限: {1} px   特征点上限: {2}"),
    ZH_HANT("品質: {0}   影像尺寸上限: {1} px   特徵點上限: {2}"),
    KO("품질: {0}   이미지 크기 상한: {1} px   특징점 상한: {2}"),
    DE("Qualität: {0}   Bildgrößengrenze: {1} px   Merkmalsgrenze: {2}"),
    FR("Qualité : {0}   Taille d'image max : {1} px   Points max : {2}"),
    ES("Calidad: {0}   Tamaño máximo de imagen: {1} px   Máximo de puntos: {2}"),
    PT("Qualidade: {0}   Tamanho máximo de imagem: {1} px   Máximo de pontos: {2}"),
    IT("Qualità: {0}   Dimensione massima immagine: {1} px   Massimo di punti: {2}"),
    NL("Kwaliteit: {0}   Maximale beeldgrootte: {1} px   Maximum kenmerken: {2}"),
    RU("Качество: {0}   Предел размера изображения: {1} px   Предел числа точек: {2}"),
    TR("Kalite: {0}   Görüntü boyutu sınırı: {1} px   Öznitelik sınırı: {2}"));

SS_MSG(run_cameras,
    EN("Lens: {0}   Camera grouping: {1}"),
    JA("レンズ: {0}   カメラのまとめ方: {1}"),
    ZH_HANS("镜头: {0}   相机分组方式: {1}"),
    ZH_HANT("鏡頭: {0}   相機分組方式: {1}"),
    KO("렌즈: {0}   카메라 묶는 방식: {1}"),
    DE("Objektiv: {0}   Kameragruppierung: {1}"),
    FR("Objectif : {0}   Regroupement des caméras : {1}"),
    ES("Objetivo: {0}   Agrupación de cámaras: {1}"),
    PT("Lente: {0}   Agrupamento de câmeras: {1}"),
    IT("Obiettivo: {0}   Raggruppamento delle fotocamere: {1}"),
    NL("Lens: {0}   Cameragroepering: {1}"),
    RU("Объектив: {0}   Группировка камер: {1}"),
    TR("Objektif: {0}   Kamera gruplaması: {1}"));

// A lens folder given the factory calibration its video carries
// (sfm/core/LensCalibration.h): {0} the folder, {1} DJI's lens name, {2} the
// file, {3} the camera model, {4}-{7} pixels, {8} the refit's worst pixel error.
SS_MSG(lens_calib_used,
    EN("{0}: factory calibration of the {1} lens from {2}, as {3}: fx {4} fy {5} cx {6} cy {7}, "
       "its 5-term radial curve refitted to within {8} px"),
    JA("{0}: {2} の {1} レンズの工場キャリブレーションを {3} として使用: fx {4} fy {5} cx {6} cy {7}、"
       "5 項の放射曲線を最大 {8} px の誤差で再フィット"),
    ZH_HANS("{0}: 使用 {2} 中 {1} 镜头的出厂标定，作为 {3}: fx {4} fy {5} cx {6} cy {7}，"
            "5 项径向曲线重新拟合，误差不超过 {8} px"),
    ZH_HANT("{0}: 使用 {2} 中 {1} 鏡頭的出廠校正，作為 {3}: fx {4} fy {5} cx {6} cy {7}，"
            "5 項徑向曲線重新擬合，誤差不超過 {8} px"),
    KO("{0}: {2} 의 {1} 렌즈 공장 보정을 {3} 로 사용: fx {4} fy {5} cx {6} cy {7}, "
       "5항 방사 곡선을 최대 {8} px 오차로 다시 맞춤"),
    DE("{0}: Werkskalibrierung des Objektivs {1} aus {2}, als {3}: fx {4} fy {5} cx {6} cy {7}, "
       "die radiale Kurve mit 5 Termen auf höchstens {8} px neu angepasst"),
    FR("{0} : calibration d'usine de l'objectif {1} tirée de {2}, en {3} : fx {4} fy {5} cx {6} cy {7}, "
       "courbe radiale à 5 termes réajustée à {8} px près"),
    ES("{0}: calibración de fábrica del objetivo {1} de {2}, como {3}: fx {4} fy {5} cx {6} cy {7}, "
       "curva radial de 5 términos reajustada con {8} px como máximo"),
    PT("{0}: calibração de fábrica da lente {1} de {2}, como {3}: fx {4} fy {5} cx {6} cy {7}, "
       "curva radial de 5 termos reajustada com {8} px no máximo"),
    IT("{0}: calibrazione di fabbrica dell'obiettivo {1} da {2}, come {3}: fx {4} fy {5} cx {6} cy {7}, "
       "curva radiale a 5 termini riadattata entro {8} px"),
    NL("{0}: fabriekskalibratie van lens {1} uit {2}, als {3}: fx {4} fy {5} cx {6} cy {7}, "
       "radiale curve met 5 termen opnieuw gepast tot op {8} px"),
    RU("{0}: заводская калибровка объектива {1} из {2}, как {3}: fx {4} fy {5} cx {6} cy {7}, "
       "радиальная кривая из 5 членов переподогнана с ошибкой не более {8} px"),
    TR("{0}: {2} içindeki {1} objektifinin fabrika kalibrasyonu, {3} olarak: fx {4} fy {5} cx {6} cy {7}, "
       "5 terimli radyal eğri en çok {8} px hatayla yeniden oturtuldu"));

// The same, not used; {3} is one of the lens_skip_* reasons below.
SS_MSG(lens_calib_skipped,
    EN("{0}: factory calibration of the {1} lens from {2} not used: {3}"),
    JA("{0}: {2} の {1} レンズの工場キャリブレーションは使いません: {3}"),
    ZH_HANS("{0}: 未使用 {2} 中 {1} 镜头的出厂标定: {3}"),
    ZH_HANT("{0}: 未使用 {2} 中 {1} 鏡頭的出廠校正: {3}"),
    KO("{0}: {2} 의 {1} 렌즈 공장 보정을 쓰지 않습니다: {3}"),
    DE("{0}: Werkskalibrierung des Objektivs {1} aus {2} nicht verwendet: {3}"),
    FR("{0} : calibration d'usine de l'objectif {1} tirée de {2} non utilisée : {3}"),
    ES("{0}: no se usa la calibración de fábrica del objetivo {1} de {2}: {3}"),
    PT("{0}: calibração de fábrica da lente {1} de {2} não usada: {3}"),
    IT("{0}: calibrazione di fabbrica dell'obiettivo {1} da {2} non usata: {3}"),
    NL("{0}: fabriekskalibratie van lens {1} uit {2} niet gebruikt: {3}"),
    RU("{0}: заводская калибровка объектива {1} из {2} не используется: {3}"),
    TR("{0}: {2} içindeki {1} objektifinin fabrika kalibrasyonu kullanılmadı: {3}"));

SS_MSG(lens_skip_override,
    EN("a camera setting given for it wins"),
    JA("指定されたカメラ設定が優先されます"),
    ZH_HANS("为它指定的相机设置优先"),
    ZH_HANT("為它指定的相機設定優先"),
    KO("지정한 카메라 설정이 우선합니다"),
    DE("eine dafür angegebene Kameraeinstellung hat Vorrang"),
    FR("un réglage de caméra donné pour lui l'emporte"),
    ES("prevalece un ajuste de cámara indicado para él"),
    PT("prevalece uma definição de câmera indicada para ela"),
    IT("prevale un'impostazione della fotocamera indicata per esso"),
    NL("een daarvoor opgegeven camera-instelling gaat voor"),
    RU("приоритет у заданной для него настройки камеры"),
    TR("onun için verilen kamera ayarı önceliklidir"));

SS_MSG(lens_skip_off,
    EN("switched off for it"),
    JA("このカメラではオフにされています"),
    ZH_HANS("已为它关闭"),
    ZH_HANT("已為它關閉"),
    KO("이 카메라에서는 꺼져 있습니다"),
    DE("dafür ausgeschaltet"),
    FR("désactivée pour lui"),
    ES("desactivada para él"),
    PT("desligada para ela"),
    IT("disattivata per esso"),
    NL("daarvoor uitgeschakeld"),
    RU("отключена для него"),
    TR("onun için kapatıldı"));

SS_MSG(lens_skip_dataset,
    EN("a dataset-wide focal, distortion or calibration wins"),
    JA("データセット全体の焦点距離、歪み、キャリブレーションが優先されます"),
    ZH_HANS("整个数据集的焦距、畸变或标定优先"),
    ZH_HANT("整個資料集的焦距、畸變或校正優先"),
    KO("데이터셋 전체의 초점 거리, 왜곡 또는 보정이 우선합니다"),
    DE("eine Brennweite, Verzeichnung oder Kalibrierung für den ganzen Datensatz hat Vorrang"),
    FR("une focale, une distorsion ou une calibration pour tout le jeu de données l'emporte"),
    ES("prevalece una focal, distorsión o calibración para todo el conjunto de datos"),
    PT("prevalece uma focal, distorção ou calibração para todo o conjunto de dados"),
    IT("prevale una focale, distorsione o calibrazione per l'intero dataset"),
    NL("een brandpuntsafstand, vervorming of kalibratie voor de hele dataset gaat voor"),
    RU("приоритет у фокусного расстояния, дисторсии или калибровки для всего набора данных"),
    TR("tüm veri kümesi için odak uzaklığı, bozulma ya da kalibrasyon önceliklidir"));

SS_MSG(lens_skip_model,
    EN("{0} is not a fisheye model"),
    JA("{0} は魚眼モデルではありません"),
    ZH_HANS("{0} 不是鱼眼模型"),
    ZH_HANT("{0} 不是魚眼模型"),
    KO("{0} 은 어안 모델이 아닙니다"),
    DE("{0} ist kein Fischaugenmodell"),
    FR("{0} n'est pas un modèle fisheye"),
    ES("{0} no es un modelo de ojo de pez"),
    PT("{0} não é um modelo olho de peixe"),
    IT("{0} non è un modello fisheye"),
    NL("{0} is geen fisheyemodel"),
    RU("{0} не модель «рыбий глаз»"),
    TR("{0} bir balıkgözü modeli değil"));

SS_MSG(lens_skip_size,
    EN("its frames are {0}x{1}, the calibration is for {2}x{3}"),
    JA("フレームは {0}x{1}、キャリブレーションは {2}x{3} 用です"),
    ZH_HANS("其帧为 {0}x{1}，标定针对 {2}x{3}"),
    ZH_HANT("其影格為 {0}x{1}，校正針對 {2}x{3}"),
    KO("프레임은 {0}x{1}, 보정은 {2}x{3} 용입니다"),
    DE("die Bilder sind {0}x{1}, die Kalibrierung gilt für {2}x{3}"),
    FR("ses images font {0}x{1}, la calibration vaut pour {2}x{3}"),
    ES("sus fotogramas son de {0}x{1} y la calibración es para {2}x{3}"),
    PT("os quadros são {0}x{1} e a calibração é para {2}x{3}"),
    IT("i fotogrammi sono {0}x{1}, la calibrazione è per {2}x{3}"),
    NL("de beelden zijn {0}x{1}, de kalibratie geldt voor {2}x{3}"),
    RU("кадры {0}x{1}, а калибровка для {2}x{3}"),
    TR("kareleri {0}x{1}, kalibrasyon {2}x{3} için"));

SS_MSG(lens_skip_images,
    EN("no frame in its folder can be read"),
    JA("フォルダー内に読めるフレームがありません"),
    ZH_HANS("其文件夹中没有可读取的帧"),
    ZH_HANT("其資料夾中沒有可讀取的影格"),
    KO("폴더에 읽을 수 있는 프레임이 없습니다"),
    DE("in seinem Ordner lässt sich kein Bild lesen"),
    FR("aucune image de son dossier n'est lisible"),
    ES("no se puede leer ningún fotograma de su carpeta"),
    PT("nenhum quadro da pasta pode ser lido"),
    IT("nessun fotogramma della sua cartella è leggibile"),
    NL("geen enkel beeld in de map is leesbaar"),
    RU("в его папке нет читаемых кадров"),
    TR("klasöründe okunabilen kare yok"));

// The images declare their colour space -- an EXR's header, a TIFF's ICC
// profile -- and the transfer was left to them. {0} is the format ("EXR",
// "TIFF"), {1} the gamut in force.
SS_MSG(run_file_color_linear,
    EN("{0} input read as linear {1}"),
    JA("{0} 入力を線形 {1} として読み込みます"),
    ZH_HANS("{0} 输入按线性 {1} 读取"),
    ZH_HANT("{0} 輸入依線性 {1} 讀取"),
    KO("{0} 입력을 선형 {1}(으)로 읽습니다"),
    DE("{0}-Eingabe wird als lineares {1} gelesen"),
    FR("Entrée {0} lue comme {1} linéaire"),
    ES("Entrada {0} leída como {1} lineal"),
    PT("Entrada {0} lida como {1} linear"),
    IT("Ingresso {0} letto come {1} lineare"),
    NL("{0}-invoer gelezen als lineair {1}"),
    RU("Вход {0} читается как линейный {1}"),
    TR("{0} girdisi doğrusal {1} olarak okunuyor"));

SS_MSG(run_file_color_display,
    EN("{0} input read as display-encoded {1}"),
    JA("{0} 入力を表示用エンコードの {1} として読み込みます"),
    ZH_HANS("{0} 输入按显示编码的 {1} 读取"),
    ZH_HANT("{0} 輸入依顯示編碼的 {1} 讀取"),
    KO("{0} 입력을 디스플레이 인코딩된 {1}(으)로 읽습니다"),
    DE("{0}-Eingabe wird als anzeigecodiertes {1} gelesen"),
    FR("Entrée {0} lue comme {1} encodé pour l'affichage"),
    ES("Entrada {0} leída como {1} codificado para pantalla"),
    PT("Entrada {0} lida como {1} codificado para exibição"),
    IT("Ingresso {0} letto come {1} codificato per lo schermo"),
    NL("{0}-invoer gelezen als weergavegecodeerd {1}"),
    RU("Вход {0} читается как экранно закодированный {1}"),
    TR("{0} girdisi ekran kodlu {1} olarak okunuyor"));

SS_MSG(run_file_gamut_from_file,
    EN("{0} colour space: {1}, from the file"),
    JA("{0} の色空間: {1}（ファイルの情報）"),
    ZH_HANS("{0} 色彩空间: {1}（取自文件）"),
    ZH_HANT("{0} 色彩空間: {1}（取自檔案）"),
    KO("{0} 색 공간: {1}(파일에서 읽음)"),
    DE("{0}-Farbraum: {1}, aus der Datei"),
    FR("Espace colorimétrique {0} : {1}, d'après le fichier"),
    ES("Espacio de color {0}: {1}, según el archivo"),
    PT("Espaço de cor {0}: {1}, conforme o arquivo"),
    IT("Spazio colore {0}: {1}, dal file"),
    NL("{0}-kleurruimte: {1}, uit het bestand"),
    RU("Цветовое пространство {0}: {1}, из файла"),
    TR("{0} renk uzayı: {1}, dosyadan"));

SS_MSG(run_file_gamut_unknown,
    EN("The {0} input's color primaries match no known color space; reading it as Rec.709"),
    JA("{0} 入力の原色はどの既知の色空間とも一致しません。Rec.709 として読み込みます"),
    ZH_HANS("{0} 输入的色彩基色不属于任何已知色彩空间，按 Rec.709 读取"),
    ZH_HANT("{0} 輸入的色彩基色不屬於任何已知色彩空間，依 Rec.709 讀取"),
    KO("{0} 입력의 원색이 알려진 색 공간과 일치하지 않습니다. Rec.709로 읽습니다"),
    DE("Die Primärfarben der {0}-Eingabe passen zu keinem bekannten Farbraum; "
       "sie wird als Rec.709 gelesen"),
    FR("Les primaires de l'entrée {0} ne correspondent à aucun espace connu ; "
       "lecture en Rec.709"),
    ES("Los primarios de la entrada {0} no coinciden con ningún espacio conocido; "
       "se lee como Rec.709"),
    PT("Os primários da entrada {0} não correspondem a nenhum espaço conhecido; "
       "lida como Rec.709"),
    IT("I primari dell'ingresso {0} non corrispondono ad alcuno spazio noto; "
       "viene letto come Rec.709"),
    NL("De primaire kleuren van de {0}-invoer passen bij geen bekende kleurruimte; "
       "die wordt als Rec.709 gelezen"),
    RU("Основные цвета входа {0} не совпадают ни с одним известным пространством; "
       "вход читается как Rec.709"),
    TR("{0} girdisinin ana renkleri bilinen hiçbir renk uzayıyla eşleşmiyor; "
       "Rec.709 olarak okunuyor"));

SS_MSG(run_masks,
    EN("Masks: {0}"),
    JA("マスク: {0}"),
    ZH_HANS("蒙版: {0}"),
    ZH_HANT("遮罩: {0}"),
    KO("마스크: {0}"),
    DE("Masken: {0}"),
    FR("Masques : {0}"),
    ES("Máscaras: {0}"),
    PT("Máscaras: {0}"),
    IT("Maschere: {0}"),
    NL("Maskers: {0}"),
    RU("Маски: {0}"),
    TR("Maskeler: {0}"));

SS_MSG(run_preset_moved,
    EN("The presets set {0} to {1} (was {2})"),
    JA("プリセットにより {0} は {1} になりました（元は {2}）"),
    ZH_HANS("预设把 {0} 设为 {1}（原为 {2}）"),
    ZH_HANT("預設把 {0} 設為 {1}（原為 {2}）"),
    KO("프리셋이 {0} 을(를) {1} 로 설정했습니다(원래 {2})"),
    DE("Die Voreinstellungen setzen {0} auf {1} (vorher {2})"),
    FR("Les préréglages fixent {0} à {1} (auparavant {2})"),
    ES("Los ajustes preestablecidos fijan {0} en {1} (antes {2})"),
    PT("As predefinições definem {0} como {1} (antes {2})"),
    IT("I preimpostati portano {0} a {1} (prima {2})"),
    NL("De voorinstellingen zetten {0} op {1} (was {2})"),
    RU("Предустановки задают {0} = {1} (было {2})"),
    TR("Ön ayarlar {0} değerini {1} yaptı (önceki {2})"));

SS_MSG(run_too_few_images,
    EN("Only {0} image(s) could be read, and at least 2 are needed."),
    JA("読み込めた画像は {0} 枚だけで、少なくとも2枚必要です。"),
    ZH_HANS("只读到 {0} 张图像，至少需要 2 张。"),
    ZH_HANT("只讀到 {0} 張影像，至少需要 2 張。"),
    KO("읽어들인 이미지가 {0} 장뿐이며, 최소 2장이 필요합니다."),
    DE("Es konnten nur {0} Bild(er) gelesen werden; mindestens 2 sind nötig."),
    FR("Seulement {0} image(s) ont pu être lues, or il en faut au moins 2."),
    ES("Solo se pudieron leer {0} imagen(es), y hacen falta al menos 2."),
    PT("Só foi possível ler {0} imagem(ns), e são necessárias pelo menos 2."),
    IT("È stato possibile leggere solo {0} immagine/i, e ne servono almeno 2."),
    NL("Er konden maar {0} afbeelding(en) worden gelezen; er zijn er minstens 2 nodig."),
    RU("Удалось прочитать только изображений: {0}, а нужно не менее 2."),
    TR("Yalnızca {0} görüntü okunabildi; en az 2 gerekiyor."));

SS_MSG(run_not_a_directory,
    EN("{0} is not a directory."),
    JA("{0} はディレクトリではありません。"),
    ZH_HANS("{0} 不是目录。"),
    ZH_HANT("{0} 不是目錄。"),
    KO("{0} 은(는) 디렉터리가 아닙니다."),
    DE("{0} ist kein Verzeichnis."),
    FR("{0} n'est pas un répertoire."),
    ES("{0} no es un directorio."),
    PT("{0} não é um diretório."),
    IT("{0} non è una directory."),
    NL("{0} is geen map."),
    RU("{0} — не каталог."),
    TR("{0} bir dizin değil."));

SS_MSG(run_nested_images,
    EN("{0} contains an images/ folder and nothing else to reconstruct, so {1} is the image directory."),
    JA("{0} には images/ フォルダしか復元対象がないため、画像ディレクトリは {1} を使います。"),
    ZH_HANS("{0} 里除了 images/ 文件夹没有别的可重建内容，因此图像目录用 {1}。"),
    ZH_HANT("{0} 裡除了 images/ 資料夾沒有別的可重建內容，因此影像目錄用 {1}。"),
    KO("{0} 안에는 images/ 폴더 말고 복원할 것이 없어 이미지 디렉터리로 {1} 을(를) 씁니다."),
    DE("{0} enthält außer einem images/-Ordner nichts zu Rekonstruierendes, daher ist {1} das Bildverzeichnis."),
    FR("{0} ne contient rien à reconstruire hormis un dossier images/ ; le répertoire d'images est donc {1}."),
    ES("{0} no contiene nada que reconstruir salvo una carpeta images/, así que el directorio de imágenes es {1}."),
    PT("{0} não contém nada a reconstruir além de uma pasta images/, então o diretório de imagens é {1}."),
    IT("{0} non contiene nulla da ricostruire tranne una cartella images/, quindi la directory delle immagini è {1}."),
    NL("{0} bevat behalve een map images/ niets om te reconstrueren, dus {1} is de afbeeldingenmap."),
    RU("В {0} нет ничего для восстановления, кроме папки images/, поэтому каталог изображений — {1}."),
    TR("{0} içinde images/ klasöründen başka yeniden oluşturulacak bir şey yok, bu yüzden görüntü dizini {1}."));

SS_MSG(run_workspace_busy,
    EN("Another run is using this workspace: {0}"),
    JA("別の実行がこの作業フォルダーを使用しています: {0}"),
    ZH_HANS("另一个任务正在使用此工作区：{0}"),
    ZH_HANT("另一個工作正在使用此工作區：{0}"),
    KO("다른 실행에서 이 작업 공간을 사용 중입니다: {0}"),
    DE("Ein anderer Lauf verwendet diesen Arbeitsordner: {0}"),
    FR("Une autre exécution utilise ce dossier de travail : {0}"),
    ES("Otra ejecución está usando este espacio de trabajo: {0}"),
    PT("Outra execução está a usar esta pasta de trabalho: {0}"),
    IT("Un'altra esecuzione sta usando questa cartella di lavoro: {0}"),
    NL("Een andere taak gebruikt deze werkmap: {0}"),
    RU("Это рабочее пространство уже используется: {0}"),
    TR("Bu çalışma alanı başka bir çalıştırmada kullanılıyor: {0}"));

SS_MSG(run_workspace_lock_failed,
    EN("Cannot lock workspace. Check write access: {0}"),
    JA("作業フォルダーをロックできません。書き込み権限を確認してください: {0}"),
    ZH_HANS("无法锁定工作区。请检查写入权限：{0}"),
    ZH_HANT("無法鎖定工作區。請檢查寫入權限：{0}"),
    KO("작업 공간을 잠글 수 없습니다. 쓰기 권한을 확인하세요: {0}"),
    DE("Arbeitsordner kann nicht gesperrt werden. Schreibrechte prüfen: {0}"),
    FR("Impossible de verrouiller le dossier. Vérifiez les droits d'écriture : {0}"),
    ES("No se puede bloquear el espacio de trabajo. Compruebe los permisos de escritura: {0}"),
    PT("Não é possível bloquear a pasta de trabalho. Verifique as permissões de escrita: {0}"),
    IT("Impossibile bloccare la cartella di lavoro. Verifica i permessi di scrittura: {0}"),
    NL("Kan de werkmap niet vergrendelen. Controleer de schrijfrechten: {0}"),
    RU("Не удалось заблокировать рабочее пространство. Проверьте права на запись: {0}"),
    TR("Çalışma alanı kilitlenemedi. Yazma iznini kontrol edin: {0}"));

SS_MSG(device_using,
    EN("Using {0}"),
    JA("{0} を使用します"),
    ZH_HANS("使用 {0}"),
    ZH_HANT("使用 {0}"),
    KO("{0} 을(를) 사용합니다"),
    DE("Es wird {0} verwendet"),
    FR("Utilisation de {0}"),
    ES("Se usa {0}"),
    PT("Usando {0}"),
    IT("Si usa {0}"),
    NL("{0} wordt gebruikt"),
    RU("Используется {0}"),
    TR("{0} kullanılıyor"));


// ===========================================================================
// Extraction
// ===========================================================================

SS_MSG(extract_plan,
    EN("Images: {0}   Decoding threads: {1}   Window: {2}   Peak memory: about {3} MB"),
    JA("画像: {0}   デコードのスレッド: {1}   ウィンドウ: {2}   メモリのピーク: 約 {3} MB"),
    ZH_HANS("图像: {0}   解码线程: {1}   窗口: {2}   内存峰值: 约 {3} MB"),
    ZH_HANT("影像: {0}   解碼執行緒: {1}   視窗: {2}   記憶體尖峰: 約 {3} MB"),
    KO("이미지: {0}   디코딩 스레드: {1}   윈도: {2}   최대 메모리: 약 {3} MB"),
    DE("Bilder: {0}   Dekodier-Threads: {1}   Fenster: {2}   Speicherspitze: etwa {3} MB"),
    FR("Images : {0}   Fils de décodage : {1}   Fenêtre : {2}   Pic mémoire : environ {3} Mo"),
    ES("Imágenes: {0}   Hilos de decodificación: {1}   Ventana: {2}   Pico de memoria: unos {3} MB"),
    PT("Imagens: {0}   Threads de decodificação: {1}   Janela: {2}   Pico de memória: cerca de {3} MB"),
    IT("Immagini: {0}   Thread di decodifica: {1}   Finestra: {2}   Picco di memoria: circa {3} MB"),
    NL("Afbeeldingen: {0}   Decodeerthreads: {1}   Venster: {2}   Geheugenpiek: ongeveer {3} MB"),
    RU("Изображений: {0}   Потоков декодирования: {1}   Окно: {2}   Пик памяти: около {3} МБ"),
    TR("Görüntü: {0}   Çözme iş parçacığı: {1}   Pencere: {2}   Bellek tepesi: yaklaşık {3} MB"));

SS_MSG(extract_frontend,
    EN("Detector: {0}"),
    JA("検出器: {0}"),
    ZH_HANS("检测器: {0}"),
    ZH_HANT("偵測器: {0}"),
    KO("검출기: {0}"),
    DE("Detektor: {0}"),
    FR("Détecteur : {0}"),
    ES("Detector: {0}"),
    PT("Detector: {0}"),
    IT("Rilevatore: {0}"),
    NL("Detector: {0}"),
    RU("Детектор: {0}"),
    TR("Sezici: {0}"));

SS_MSG(extract_progress,
    EN("{0}/{1}   {2}   Features: {3}"),
    JA("{0}/{1}   {2}   特徴点: {3}"),
    ZH_HANS("{0}/{1}   {2}   特征点: {3}"),
    ZH_HANT("{0}/{1}   {2}   特徵點: {3}"),
    KO("{0}/{1}   {2}   특징점: {3}"),
    DE("{0}/{1}   {2}   Merkmale: {3}"),
    FR("{0}/{1}   {2}   Points : {3}"),
    ES("{0}/{1}   {2}   Puntos: {3}"),
    PT("{0}/{1}   {2}   Pontos: {3}"),
    IT("{0}/{1}   {2}   Punti: {3}"),
    NL("{0}/{1}   {2}   Kenmerken: {3}"),
    RU("{0}/{1}   {2}   Точек: {3}"),
    TR("{0}/{1}   {2}   Öznitelik: {3}"));

SS_MSG(extract_progress_masked,
    EN("{0}/{1}   {2}   Features: {3}   Masked out: {4}"),
    JA("{0}/{1}   {2}   特徴点: {3}   マスクで除外: {4}"),
    ZH_HANS("{0}/{1}   {2}   特征点: {3}   被蒙版排除: {4}"),
    ZH_HANT("{0}/{1}   {2}   特徵點: {3}   被遮罩排除: {4}"),
    KO("{0}/{1}   {2}   특징점: {3}   마스크로 제외: {4}"),
    DE("{0}/{1}   {2}   Merkmale: {3}   Von Masken entfernt: {4}"),
    FR("{0}/{1}   {2}   Points : {3}   Écartés par les masques : {4}"),
    ES("{0}/{1}   {2}   Puntos: {3}   Descartados por máscara: {4}"),
    PT("{0}/{1}   {2}   Pontos: {3}   Descartados pela máscara: {4}"),
    IT("{0}/{1}   {2}   Punti: {3}   Scartati dalle maschere: {4}"),
    NL("{0}/{1}   {2}   Kenmerken: {3}   Door maskers weggelaten: {4}"),
    RU("{0}/{1}   {2}   Точек: {3}   Отсечено масками: {4}"),
    TR("{0}/{1}   {2}   Öznitelik: {3}   Maskeyle elenen: {4}"));

SS_MSG(extract_done,
    EN("Done. Images: {0}   Features: {1}"),
    JA("完了。画像: {0}   特徴点: {1}"),
    ZH_HANS("完成。图像: {0}   特征点: {1}"),
    ZH_HANT("完成。影像: {0}   特徵點: {1}"),
    KO("완료. 이미지: {0}   특징점: {1}"),
    DE("Fertig. Bilder: {0}   Merkmale: {1}"),
    FR("Terminé. Images : {0}   Points : {1}"),
    ES("Listo. Imágenes: {0}   Puntos: {1}"),
    PT("Concluído. Imagens: {0}   Pontos: {1}"),
    IT("Fatto. Immagini: {0}   Punti: {1}"),
    NL("Klaar. Afbeeldingen: {0}   Kenmerken: {1}"),
    RU("Готово. Изображений: {0}   Точек: {1}"),
    TR("Bitti. Görüntü: {0}   Öznitelik: {1}"));

SS_MSG(extract_masks_matched,
    EN("Masks matched: {0}/{1} images, from {2}"),
    JA("マスクが一致した画像: {0}/{1}（{2} から）"),
    ZH_HANS("匹配到蒙版的图像: {0}/{1}（来自 {2}）"),
    ZH_HANT("對應到遮罩的影像: {0}/{1}（來自 {2}）"),
    KO("마스크가 맞은 이미지: {0}/{1}（{2} 에서）"),
    DE("Zugeordnete Masken: {0}/{1} Bilder, aus {2}"),
    FR("Masques appariés : {0}/{1} images, depuis {2}"),
    ES("Máscaras emparejadas: {0}/{1} imágenes, desde {2}"),
    PT("Máscaras correspondidas: {0}/{1} imagens, de {2}"),
    IT("Maschere abbinate: {0}/{1} immagini, da {2}"),
    NL("Gekoppelde maskers: {0}/{1} afbeeldingen, uit {2}"),
    RU("Сопоставлено масок: {0}/{1} изображений, из {2}"),
    TR("Eşleşen maske: {0}/{1} görüntü, {2} içinden"));

SS_MSG(extract_output_contains_images,
    EN("The output folder {0} contains your images. Choose another folder."),
    JA("出力フォルダー {0} に画像が入っています。別のフォルダーを選んでください。"),
    ZH_HANS("输出文件夹 {0} 中有您的图像。请选择其他文件夹。"),
    ZH_HANT("輸出資料夾 {0} 中有您的影像。請選擇其他資料夾。"),
    KO("출력 폴더 {0}에 이미지가 있습니다. 다른 폴더를 선택하세요."),
    DE("Der Ausgabeordner {0} enthält Ihre Bilder. Wählen Sie einen anderen Ordner."),
    FR("Le dossier de sortie {0} contient vos images. Choisissez un autre dossier."),
    ES("La carpeta de salida {0} contiene tus imágenes. Elige otra carpeta."),
    PT("A pasta de saída {0} contém suas imagens. Escolha outra pasta."),
    IT("La cartella di output {0} contiene le tue immagini. Scegli un'altra cartella."),
    NL("De uitvoermap {0} bevat uw afbeeldingen. Kies een andere map."),
    RU("В папке вывода {0} находятся ваши изображения. Выберите другую папку."),
    TR("Çıktı klasörü {0} görüntülerinizi içeriyor. Başka bir klasör seçin."));

SS_MSG(extract_not_feature_file,
    EN("{0} is not a feature file, so it was not replaced. Choose another output."),
    JA("{0} は特徴量ファイルではないため、上書きしませんでした。別の出力先を選んでください。"),
    ZH_HANS("{0} 不是特征文件，因此未被替换。请选择其他输出路径。"),
    ZH_HANT("{0} 不是特徵檔案，因此未被取代。請選擇其他輸出路徑。"),
    KO("{0}은(는) 특징 파일이 아니므로 덮어쓰지 않았습니다. 다른 출력 경로를 선택하세요."),
    DE("{0} ist keine Merkmalsdatei und wurde daher nicht ersetzt. Wählen Sie ein anderes Ausgabeziel."),
    FR("{0} n'est pas un fichier de caractéristiques et n'a donc pas été remplacé. Choisissez une autre destination."),
    ES("{0} no es un archivo de características y no se ha reemplazado. Elige otro destino."),
    PT("{0} não é um arquivo de características e não foi substituído. Escolha outro destino."),
    IT("{0} non è un file di caratteristiche e non è stato sostituito. Scegli un'altra destinazione."),
    NL("{0} is geen bestand met kenmerken en is daarom niet vervangen. Kies een andere uitvoerlocatie."),
    RU("{0} не является файлом признаков и поэтому не заменён. Выберите другой путь вывода."),
    TR("{0} bir özellik dosyası olmadığı için değiştirilmedi. Başka bir çıktı yolu seçin."));

SS_MSG(extract_no_images,
    EN("No images in {0}."),
    JA("{0} に画像がありません。"),
    ZH_HANS("{0} 里没有图像。"),
    ZH_HANT("{0} 裡沒有影像。"),
    KO("{0} 안에 이미지가 없습니다."),
    DE("Keine Bilder in {0}."),
    FR("Aucune image dans {0}."),
    ES("No hay imágenes en {0}."),
    PT("Não há imagens em {0}."),
    IT("Nessuna immagine in {0}."),
    NL("Geen afbeeldingen in {0}."),
    RU("В {0} нет изображений."),
    TR("{0} içinde görüntü yok."));

SS_MSG(extract_no_decodable,
    EN("Nothing in {0} could be decoded as an image."),
    JA("{0} の中に画像として読めるものがありませんでした。"),
    ZH_HANS("{0} 里没有能作为图像解码的文件。"),
    ZH_HANT("{0} 裡沒有能當作影像解碼的檔案。"),
    KO("{0} 안에서 이미지로 디코딩할 수 있는 파일이 없습니다."),
    DE("In {0} ließ sich nichts als Bild dekodieren."),
    FR("Rien dans {0} n'a pu être décodé comme une image."),
    ES("No se pudo decodificar nada de {0} como imagen."),
    PT("Nada em {0} pôde ser decodificado como imagem."),
    IT("Niente in {0} è stato decodificabile come immagine."),
    NL("Niets in {0} kon als afbeelding worden gedecodeerd."),
    RU("Ничто в {0} не удалось декодировать как изображение."),
    TR("{0} içindekilerin hiçbiri görüntü olarak çözülemedi."));

SS_MSG(extract_skipping_file,
    EN("Skipping {0}: it is not a decodable image."),
    JA("{0} を飛ばします: 画像として読み取れません。"),
    ZH_HANS("跳过 {0}: 无法作为图像解码。"),
    ZH_HANT("略過 {0}: 無法當作影像解碼。"),
    KO("{0} 을(를) 건너뜁니다: 디코딩할 수 있는 이미지가 아닙니다."),
    DE("{0} wird übersprungen: kein dekodierbares Bild."),
    FR("{0} est ignoré : ce n'est pas une image décodable."),
    ES("Se omite {0}: no es una imagen decodificable."),
    PT("Ignorando {0}: não é uma imagem decodificável."),
    IT("Si salta {0}: non è un'immagine decodificabile."),
    NL("{0} wordt overgeslagen: geen decodeerbare afbeelding."),
    RU("Пропуск {0}: это не декодируемое изображение."),
    TR("{0} atlanıyor: çözülebilir bir görüntü değil."));

SS_MSG(extract_failed_file,
    EN("{0} failed: {1}"),
    JA("{0} は失敗しました: {1}"),
    ZH_HANS("{0} 失败: {1}"),
    ZH_HANT("{0} 失敗: {1}"),
    KO("{0} 실패: {1}"),
    DE("{0} fehlgeschlagen: {1}"),
    FR("Échec de {0} : {1}"),
    ES("Falló {0}: {1}"),
    PT("{0} falhou: {1}"),
    IT("{0} non è riuscito: {1}"),
    NL("{0} is mislukt: {1}"),
    RU("{0} не удалось: {1}"),
    TR("{0} başarısız: {1}"));

SS_MSG(extract_mask_dir_missing,
    EN("The mask directory {0} does not exist; extracting without masks."),
    JA("マスクのディレクトリ {0} がありません。マスクなしで抽出します。"),
    ZH_HANS("蒙版目录 {0} 不存在，将不使用蒙版进行提取。"),
    ZH_HANT("遮罩目錄 {0} 不存在，將不使用遮罩進行擷取。"),
    KO("마스크 디렉터리 {0} 이(가) 없습니다. 마스크 없이 추출합니다."),
    DE("Das Maskenverzeichnis {0} existiert nicht; es wird ohne Masken extrahiert."),
    FR("Le répertoire de masques {0} n'existe pas ; extraction sans masques."),
    ES("El directorio de máscaras {0} no existe; se extrae sin máscaras."),
    PT("O diretório de máscaras {0} não existe; extraindo sem máscaras."),
    IT("La directory delle maschere {0} non esiste; si estrae senza maschere."),
    NL("De maskermap {0} bestaat niet; er wordt zonder maskers geëxtraheerd."),
    RU("Каталог масок {0} не существует; извлечение без масок."),
    TR("Maske dizini {0} yok; maskesiz çıkarım yapılıyor."));

SS_MSG(extract_no_mask_matches,
    EN("No mask in {0} matches any image (tried \"{1}.png\" and \"<name>.png\"). Fix --masks or drop it: continuing unmasked would quietly produce a different reconstruction."),
    JA("{0} のどのマスクも画像に一致しません（\"{1}.png\" と \"<名前>.png\" を試しました）。--masks を直すか外してください。マスクなしで続けると、黙って別の復元結果になります。"),
    ZH_HANS("{0} 里没有任何蒙版能对应到图像（试过 \"{1}.png\" 和 \"<名称>.png\"）。请修正 --masks 或去掉它: 不用蒙版继续会悄悄得到另一个重建结果。"),
    ZH_HANT("{0} 裡沒有任何遮罩能對應到影像（試過 \"{1}.png\" 和 \"<名稱>.png\"）。請修正 --masks 或拿掉它: 不用遮罩繼續會悄悄得到另一個重建結果。"),
    KO("{0} 안의 어떤 마스크도 이미지와 맞지 않습니다(\"{1}.png\" 와 \"<이름>.png\" 를 시도). --masks 를 고치거나 빼세요. 마스크 없이 계속하면 조용히 다른 복원 결과가 나옵니다."),
    DE("Keine Maske in {0} passt (versucht: \"{1}.png\", \"<Name>.png\"). --masks korrigieren oder entfernen; ohne Masken ändert sich die Rekonstruktion."),
    FR("Aucun masque de {0} ne correspond (\"{1}.png\", \"<nom>.png\" essayés). Corriger ou retirer --masks ; sans masques, la reconstruction change."),
    ES("Ninguna máscara en {0} coincide (probados \"{1}.png\", \"<nombre>.png\"). Corrige o quita --masks; sin máscaras cambia la reconstrucción."),
    PT("Nenhuma máscara em {0} corresponde (testados \"{1}.png\", \"<nome>.png\"). Corrija ou remova --masks; sem máscaras a reconstrução muda."),
    IT("Nessuna maschera in {0} coincide (provati \"{1}.png\", \"<nome>.png\"). Correggi o rimuovi --masks; senza maschere la ricostruzione cambia."),
    NL("Geen passend masker in {0} (\"{1}.png\", \"<naam>.png\" geprobeerd). Corrigeer of verwijder --masks; zonder maskers verandert de reconstructie."),
    RU("Нет подходящей маски в {0} (проверены \"{1}.png\", \"<имя>.png\"). Исправьте или уберите --masks; без масок реконструкция меняется."),
    TR("{0} içinde eşleşen maske yok (\"{1}.png\", \"<ad>.png\" denendi). --masks düzeltin ya da kaldırın; maskesiz yeniden yapım değişir."));

SS_MSG(extract_some_unmasked,
    EN("Images with no mask: {0} (for example {1}); their features are kept in full."),
    JA("マスクのない画像: {0} 枚（例: {1}）。それらの特徴点はすべて残します。"),
    ZH_HANS("没有蒙版的图像: {0} 张（例如 {1}），它们的特征点全部保留。"),
    ZH_HANT("沒有遮罩的影像: {0} 張（例如 {1}），它們的特徵點全部保留。"),
    KO("마스크가 없는 이미지: {0} 장(예: {1}). 그 특징점은 모두 남깁니다."),
    DE("Bilder ohne Maske: {0} (zum Beispiel {1}); ihre Merkmale bleiben vollständig erhalten."),
    FR("Images sans masque : {0} (par exemple {1}) ; leurs points sont conservés en entier."),
    ES("Imágenes sin máscara: {0} (por ejemplo {1}); sus puntos se conservan enteros."),
    PT("Imagens sem máscara: {0} (por exemplo {1}); seus pontos são mantidos por inteiro."),
    IT("Immagini senza maschera: {0} (per esempio {1}); i loro punti restano interi."),
    NL("Afbeeldingen zonder masker: {0} (bijvoorbeeld {1}); hun kenmerken blijven volledig."),
    RU("Изображений без маски: {0} (например, {1}); их точки сохранены целиком."),
    TR("Maskesi olmayan görüntü: {0} (örneğin {1}); öznitelikleri tümüyle korunur."));

SS_MSG(extract_mask_undecodable,
    EN("The mask {0} could not be decoded, so {1} is kept unmasked."),
    JA("マスク {0} を読み取れなかったため、{1} はマスクなしで扱います。"),
    ZH_HANS("无法解码蒙版 {0}，因此 {1} 不使用蒙版。"),
    ZH_HANT("無法解碼遮罩 {0}，因此 {1} 不使用遮罩。"),
    KO("마스크 {0} 을(를) 디코딩하지 못해 {1} 은(는) 마스크 없이 처리합니다."),
    DE("Die Maske {0} ließ sich nicht dekodieren, daher bleibt {1} unmaskiert."),
    FR("Le masque {0} n'a pas pu être décodé, {1} reste donc non masquée."),
    ES("No se pudo decodificar la máscara {0}, así que {1} queda sin máscara."),
    PT("A máscara {0} não pôde ser decodificada, então {1} fica sem máscara."),
    IT("La maschera {0} non è stata decodificabile, quindi {1} resta senza maschera."),
    NL("Het masker {0} kon niet worden gedecodeerd, dus {1} blijft ongemaskeerd."),
    RU("Маску {0} не удалось декодировать, поэтому {1} остаётся без маски."),
    TR("{0} maskesi çözülemedi, bu yüzden {1} maskesiz bırakıldı."));

SS_MSG(extract_mask_aspect,
    EN("The mask {0} is {1}x{2} but the image is {3}x{4};\n- a different aspect ratio means it will be stretched over the wrong content.\n- Further warnings for this size pair are suppressed."),
    JA("マスク {0} は {1}x{2} ですが画像は {3}x{4} です。 縦横比が違うので、誤った位置に引き伸ばされます。\nこのサイズの組み合わせの警告は以後省略します。"),
    ZH_HANS("蒙版 {0} 是 {1}x{2}，而图像是 {3}x{4}; 长宽比不同意味着它会被拉伸到错误的内容上。此尺寸组合的后续警告将不再显示。"),
    ZH_HANT("遮罩 {0} 是 {1}x{2}，而影像是 {3}x{4}; 長寬比不同表示它會被拉伸到錯誤的內容上。此尺寸組合的後續警告將不再顯示。"),
    KO("마스크 {0} 은(는) {1}x{2} 인데 이미지는 {3}x{4} 입니다. 종횡비가 달라 엉뚱한 내용 위로 늘어납니다.\n이 크기 조합에 대한 이후 경고는 생략합니다."),
    DE("Die Maske {0} ist {1}x{2}, das Bild aber {3}x{4};\n- bei abweichendem Seitenverhältnis wird sie über den falschen Inhalt gezogen.\n- Weitere Warnungen zu diesem Größenpaar werden unterdrückt."),
    FR("Le masque {0} fait {1}x{2} alors que l'image fait {3}x{4} ;\n- un rapport d'aspect différent signifie qu'il sera étiré sur le mauvais contenu.\n- Les avertissements suivants pour ce couple de tailles sont supprimés."),
    ES("La máscara {0} es de {1}x{2} pero la imagen es de {3}x{4};\n- una relación de aspecto distinta significa que se estirará sobre el contenido equivocado.\n- Se omiten los avisos siguientes para este par de tamaños."),
    PT("A máscara {0} é {1}x{2} mas a imagem é {3}x{4};\n- uma proporção diferente significa que ela será esticada sobre o conteúdo errado.\n- Os avisos seguintes para este par de tamanhos são suprimidos."),
    IT("La maschera {0} è {1}x{2} ma l'immagine è {3}x{4};\n- un rapporto d'aspetto diverso significa che verrà stirata sul contenuto sbagliato.\n- Gli avvisi successivi per questa coppia di dimensioni sono soppressi."),
    NL("Het masker {0} is {1}x{2} maar de afbeelding is {3}x{4};\n- een andere beeldverhouding betekent dat het over de verkeerde inhoud wordt uitgerekt.\n- Verdere waarschuwingen voor dit maatpaar blijven achterwege."),
    RU("Маска {0} имеет размер {1}x{2}, а изображение {3}x{4};\n- иное соотношение сторон означает, что она растянется по неверному содержимому.\n- Дальнейшие предупреждения для этой пары размеров подавлены."),
    TR("{0} maskesi {1}x{2}, ama görüntü {3}x{4};\n- farklı en-boy oranı, maskenin yanlış içeriğin üzerine gerileceği anlamına gelir.\n- Bu boyut çifti için sonraki uyarılar gösterilmez."));

// {0} is an image file name.
SS_MSG(extract_exif_mirror_dropped,
    EN("{0} and others request EXIF mirroring. Rotation alone is applied: cameras cannot fit mirrored images without mirroring the scene."),
    JA("{0} などにEXIF反転指定があります。回転だけ適用します。画像を反転するとシーンも鏡像になるためです。"),
    ZH_HANS("{0} 等图像要求 EXIF 镜像。仅应用旋转：镜像图像若要拟合相机，也会使场景镜像。"),
    ZH_HANT("{0} 等影像要求 EXIF 鏡像。僅套用旋轉：鏡像影像若要擬合相機，也會使場景鏡像。"),
    KO("{0} 등에 EXIF 반전이 지정되어 있습니다. 회전만 적용합니다. 반전된 이미지에 카메라를 맞추면 장면도 거울상이 됩니다."),
    DE("{0} und weitere verlangen EXIF-Spiegelung. Nur Drehung angewandt: Gespiegelte Bilder würden auch die Szene spiegeln."),
    FR("{0} et d’autres demandent un miroir EXIF. Rotation seule appliquée : ajuster les caméras aux images miroir inverserait la scène."),
    ES("{0} y otras piden reflejo EXIF. Solo se aplica rotación: ajustar cámaras a imágenes reflejadas invertiría la escena."),
    PT("{0} e outras pedem espelhamento EXIF. Só se aplica rotação: ajustar câmaras a imagens espelhadas inverteria a cena."),
    IT("{0} e altre richiedono specchiatura EXIF. Applico solo la rotazione: adattare le camere a immagini specchiate invertirebbe la scena."),
    NL("{0} en andere vragen EXIF-spiegeling. Alleen rotatie toegepast: camera’s op gespiegelde beelden passen zou ook de scène spiegelen."),
    RU("{0} и другие требуют отражения EXIF. Применён лишь поворот: подбор камер к отражённым снимкам отразил бы и сцену."),
    TR("{0} ve diğerleri EXIF aynalama istiyor. Yalnız döndürme uygulanır: aynalanan görüntülere kamera uydurmak sahneyi de aynalar."));

SS_MSG(extract_mask_empty,
    EN("The mask {0} left no keypoints at all in {1}. Masks keep the white pixels and ignore the black ones, so an inverted mask masks out the whole image."),
    JA("マスク {0} により {1} の特徴点がすべて消えました。マスクは白い画素を残し黒い画素を無視するので、白黒が逆のマスクは画像全体を消してしまいます。"),
    ZH_HANS("蒙版 {0} 让 {1} 里一个特征点也没剩下。蒙版保留白色像素、忽略黑色像素，所以反相的蒙版会把整张图都排除掉。"),
    ZH_HANT("遮罩 {0} 讓 {1} 裡一個特徵點也沒剩下。遮罩保留白色像素、忽略黑色像素，所以反相的遮罩會把整張圖都排除掉。"),
    KO("마스크 {0} 때문에 {1} 의 특징점이 하나도 남지 않았습니다. 마스크는 흰 픽셀을 남기고 검은 픽셀을 무시하므로, 반전된 마스크는 이미지 전체를 가려버립니다."),
    DE("Maske {0} ließ keine Merkmale in {1}. Weiß bleibt, Schwarz wird ignoriert; eine invertierte Maske kann das ganze Bild ausschließen."),
    FR("Le masque {0} n'a laissé aucun point dans {1}. Les masques conservent les pixels blancs et ignorent les noirs : un masque inversé écarte donc toute l'image."),
    ES("La máscara {0} no dejó ni un punto en {1}. Las máscaras conservan los píxeles blancos e ignoran los negros, así que una máscara invertida descarta la imagen entera."),
    PT("A máscara {0} não deixou nenhum ponto em {1}. As máscaras mantêm os pixels brancos e ignoram os pretos, então uma máscara invertida descarta a imagem inteira."),
    IT("La maschera {0} non ha lasciato alcun punto in {1}. Le maschere tengono i pixel bianchi e ignorano i neri, quindi una maschera invertita esclude l'intera immagine."),
    NL("Het masker {0} liet in {1} geen enkel kenmerkpunt over. Maskers behouden de witte pixels en negeren de zwarte, dus een omgekeerd masker maskeert het hele beeld weg."),
    RU("Маска {0} не оставила в {1} ни одной точки. Маски сохраняют белые пиксели и игнорируют чёрные, поэтому инвертированная маска убирает всё изображение."),
    TR("{0} maskesi {1} içinde tek bir anahtar nokta bırakmadı. Maskeler beyaz pikselleri tutar, siyahları yok sayar; ters çevrilmiş bir maske tüm görüntüyü eler."));

// --image-exposure: what the detectors were shown, in signed EV. {0} and {1}
// are the least and the most any one image was given.
SS_MSG(extract_exposure_auto,
    EN("Exposure for the detectors: auto, {0} to {1} EV"),
    JA("検出器向けの露出: 自動、{0} ～ {1} EV"),
    ZH_HANS("检测器所用曝光：自动，{0} 至 {1} EV"),
    ZH_HANT("偵測器所用曝光：自動，{0} 至 {1} EV"),
    KO("검출기용 노출: 자동, {0} ~ {1} EV"),
    DE("Belichtung für die Detektoren: automatisch, {0} bis {1} EV"),
    FR("Exposition pour les détecteurs : auto, de {0} à {1} EV"),
    ES("Exposición para los detectores: auto, de {0} a {1} EV"),
    PT("Exposição para os detectores: auto, de {0} a {1} EV"),
    IT("Esposizione per i rilevatori: auto, da {0} a {1} EV"),
    NL("Belichting voor de detectoren: automatisch, {0} tot {1} EV"),
    RU("Экспозиция для детекторов: авто, от {0} до {1} EV"),
    TR("Algılayıcılar için pozlama: otomatik, {0} ile {1} EV arası"));

SS_MSG(extract_exposure_fixed,
    EN("Exposure for the detectors: {0} EV"),
    JA("検出器向けの露出: {0} EV"),
    ZH_HANS("检测器所用曝光：{0} EV"),
    ZH_HANT("偵測器所用曝光：{0} EV"),
    KO("검출기용 노출: {0} EV"),
    DE("Belichtung für die Detektoren: {0} EV"),
    FR("Exposition pour les détecteurs : {0} EV"),
    ES("Exposición para los detectores: {0} EV"),
    PT("Exposição para os detectores: {0} EV"),
    IT("Esposizione per i rilevatori: {0} EV"),
    NL("Belichting voor de detectoren: {0} EV"),
    RU("Экспозиция для детекторов: {0} EV"),
    TR("Algılayıcılar için pozlama: {0} EV"));

// Read as linear, and the largest value across all of them is exactly 1.0 --
// what display-encoded pixels labelled linear look like.
SS_MSG(extract_linear_peak_one,
    EN("No image exceeds 1.0. Linear-light images usually do: these may be display-encoded (use --no-image-linear) or clipped at white."),
    JA("リニア光として読み込む画像は通常 1.0 を超えますが、これらはどれも超えていません。表示用エンコードの画像（--no-image-linear）か、ハイライトが白でクリップされています"),
    ZH_HANS("按线性光读取的图像通常会超过 1.0，而这些图像都没有：要么是显示编码的（--no-image-linear），要么高光已在白点处被截断"),
    ZH_HANT("依線性光讀取的影像通常會超過 1.0，而這些影像都沒有：要麼是顯示編碼的（--no-image-linear），要麼高光已在白點處被截斷"),
    KO("선형 광으로 읽는 이미지는 보통 1.0을 넘지만 이 이미지들은 하나도 넘지 않습니다. 디스플레이 인코딩된 이미지이거나(--no-image-linear) 하이라이트가 흰색에서 잘렸습니다"),
    DE("Kein Bild überschreitet 1.0, wie bei linearem Licht üblich. Evtl. anzeigecodiert (--no-image-linear) oder Lichter bei Weiß abgeschnitten."),
    FR("Aucune image ne dépasse 1.0, contrairement au linéaire habituel : encodage d’affichage (--no-image-linear) ou hautes lumières écrêtées."),
    ES("Las imágenes leídas como luz lineal suelen pasar de 1.0, y ninguna de estas lo hace: o están codificadas para pantalla (--no-image-linear), o sus luces se recortaron en el blanco"),
    PT("Imagens lidas como luz linear costumam passar de 1.0, e nenhuma destas passa: ou estão codificadas para exibição (--no-image-linear), ou os realces foram cortados no branco"),
    IT("Nessuna immagine supera 1.0, come tipico della luce lineare: forse codifica per schermo (--no-image-linear) o luci tagliate al bianco."),
    NL("Geen beeld boven 1.0, wat bij lineair licht gebruikelijk is. Mogelijk weergavegecodeerd (--no-image-linear) of hooglichten afgekapt."),
    RU("Изображения, читаемые как линейный свет, обычно выходят за 1.0, а эти — нет: либо они экранно закодированы (--no-image-linear), либо их света обрезаны на белом"),
    TR("Doğrusal ışık olarak okunan görüntüler genellikle 1.0'ı aşar; bunların hiçbiri aşmıyor: ya ekran kodlular (--no-image-linear) ya da parlak alanları beyazda kırpılmış"));

SS_MSG(extract_reusing,
    EN("Features an earlier run already wrote: {0}/{1} images -- keeping them."),
    JA("前回の実行が書き出した特徴点: {0}/{1} 枚。そのまま使います。"),
    ZH_HANS("上次运行已写出的特征：{0}/{1} 张图像，直接沿用。"),
    ZH_HANT("上次執行已寫出的特徵：{0}/{1} 張影像，直接沿用。"),
    KO("이전 실행이 이미 써 둔 특징점: {0}/{1} 장. 그대로 씁니다."),
    DE("Von einem früheren Lauf geschriebene Merkmale: {0}/{1} Bilder -- sie werden behalten."),
    FR("Points déjà écrits par une exécution précédente : {0}/{1} images -- conservés."),
    ES("Rasgos ya escritos por una ejecución anterior: {0}/{1} imágenes; se conservan."),
    PT("Pontos já escritos por uma execução anterior: {0}/{1} imagens -- mantidos."),
    IT("Punti già scritti da un'esecuzione precedente: {0}/{1} immagini -- si conservano."),
    NL("Kenmerken die een eerdere run al schreef: {0}/{1} afbeeldingen -- die blijven."),
    RU("Признаков, записанных прошлым запуском: {0}/{1} изображений — используем их."),
    TR("Önceki çalıştırmanın yazdığı öznitelik: {0}/{1} görüntü -- korunuyor."));

SS_MSG(extract_kept_other_settings,
    EN("Keeping the features in {0} although other settings made them (--reuse-features keep)."),
    JA("{0} の特徴点は別の設定で作られていますが、そのまま使います（--reuse-features keep）。"),
    ZH_HANS("{0} 里的特征是用别的设置做的，仍然沿用（--reuse-features keep）。"),
    ZH_HANT("{0} 裡的特徵是用別的設定做的，仍然沿用（--reuse-features keep）。"),
    KO("{0} 의 특징점은 다른 설정으로 만든 것이지만 그대로 씁니다（--reuse-features keep）."),
    DE("Die Merkmale in {0} werden behalten, obwohl andere Einstellungen sie erzeugt haben (--reuse-features keep)."),
    FR("Les points de {0} sont conservés bien que d'autres réglages les aient faits (--reuse-features keep)."),
    ES("Se conservan los rasgos de {0} aunque los hicieron otros ajustes (--reuse-features keep)."),
    PT("Os pontos em {0} são mantidos embora outras definições os tenham feito (--reuse-features keep)."),
    IT("I punti in {0} si conservano anche se li hanno fatti altre impostazioni (--reuse-features keep)."),
    NL("De kenmerken in {0} blijven, al zijn ze met andere instellingen gemaakt (--reuse-features keep)."),
    RU("Признаки в {0} сохраняются, хотя сделаны с другими настройками (--reuse-features keep)."),
    TR("{0} içindeki öznitelikler başka ayarlarla yapılmış olsa da korunuyor (--reuse-features keep)."));

SS_MSG(extract_masks_look_inverted,
    EN("Masks removed {0}% of keypoints. Unless isolating one subject, masks may be inverted: WHITE is kept. Check with --no-masks."),
    JA("マスクで特徴点の {0}% が除外されました。単一の被写体切り抜きでなければ反転の疑い：白が保持領域です。--no-masks で確認してください。"),
    ZH_HANS("蒙版移除了 {0}% 的特征点。若非只保留单一主体，蒙版可能反转：白色保留。用 --no-masks 检查。"),
    ZH_HANT("遮罩移除了 {0}% 的特徵點。若非只保留單一主體，遮罩可能反轉：白色保留。用 --no-masks 檢查。"),
    KO("마스크가 특징점 {0}%를 제거했습니다. 단일 피사체만 남기는 경우가 아니면 반전일 수 있습니다. 흰색이 유지됩니다. --no-masks로 확인하세요."),
    DE("Masken entfernten {0}% der Merkmale. Außer bei einzelnen freigestellten Motiven evtl. invertiert: WEISS bleibt. Mit --no-masks prüfen."),
    FR("Masques : {0}% des points retirés. Sauf pour isoler un sujet, ils sont peut-être inversés : BLANC conservé. Vérifier avec --no-masks."),
    ES("Las máscaras quitaron {0}% de puntos. Salvo si aíslan un sujeto, quizá estén invertidas: se conserva BLANCO. Comprueba con --no-masks."),
    PT("As máscaras retiraram {0}% dos pontos. Exceto ao isolar um sujeito, podem estar invertidas: BRANCO fica. Verifique com --no-masks."),
    IT("Le maschere hanno tolto {0}% dei punti. Se non isolano un soggetto, potrebbero essere invertite: BIANCO conservato. Verifica con --no-masks."),
    NL("Maskers verwijderden {0}% van kenmerken. Tenzij één onderwerp wordt vrijgesteld mogelijk omgekeerd: WIT blijft. Controleer met --no-masks."),
    RU("Маски убрали {0}% признаков. Если это не выделение одного объекта, возможна инверсия: БЕЛОЕ сохраняется. Проверьте с --no-masks."),
    TR("Maskeler noktaların %{0} kadarını çıkardı. Tek özne ayırmıyorsanız ters olabilir: BEYAZ korunur. --no-masks ile denetleyin."));

// ===========================================================================
// Matching and the camera grouping it settles
// ===========================================================================

SS_MSG(match_plan,
    EN("Images: {0}   Pairs: {1}   Pairing: {2}"),
    JA("画像: {0}   ペア: {1}   ペアの選び方: {2}"),
    ZH_HANS("图像: {0}   图像对: {1}   配对方式: {2}"),
    ZH_HANT("影像: {0}   影像對: {1}   配對方式: {2}"),
    KO("이미지: {0}   쌍: {1}   짝짓는 방식: {2}"),
    DE("Bilder: {0}   Paare: {1}   Paarbildung: {2}"),
    FR("Images : {0}   Paires : {1}   Appariement : {2}"),
    ES("Imágenes: {0}   Pares: {1}   Emparejamiento: {2}"),
    PT("Imagens: {0}   Pares: {1}   Pareamento: {2}"),
    IT("Immagini: {0}   Coppie: {1}   Accoppiamento: {2}"),
    NL("Afbeeldingen: {0}   Paren: {1}   Paarvorming: {2}"),
    RU("Изображений: {0}   Пар: {1}   Способ подбора пар: {2}"),
    TR("Görüntü: {0}   Çift: {1}   Çift seçimi: {2}"));

SS_MSG(match_camera_mode,
    EN("Camera grouping: {0}   Cameras: {1}   Images: {2}"),
    JA("カメラのまとめ方: {0}   カメラ: {1}   画像: {2}"),
    ZH_HANS("相机分组方式: {0}   相机数: {1}   图像: {2}"),
    ZH_HANT("相機分組方式: {0}   相機數: {1}   影像: {2}"),
    KO("카메라 묶는 방식: {0}   카메라: {1}   이미지: {2}"),
    DE("Kameragruppierung: {0}   Kameras: {1}   Bilder: {2}"),
    FR("Regroupement des caméras : {0}   Caméras : {1}   Images : {2}"),
    ES("Agrupación de cámaras: {0}   Cámaras: {1}   Imágenes: {2}"),
    PT("Agrupamento de câmeras: {0}   Câmeras: {1}   Imagens: {2}"),
    IT("Raggruppamento delle fotocamere: {0}   Fotocamere: {1}   Immagini: {2}"),
    NL("Cameragroepering: {0}   Camera's: {1}   Afbeeldingen: {2}"),
    RU("Группировка камер: {0}   Камер: {1}   Изображений: {2}"),
    TR("Kamera gruplaması: {0}   Kamera: {1}   Görüntü: {2}"));

SS_MSG(match_camera_line,
    EN("Camera {0}: images {1}, {2}x{3}, {4}, focal {5} px ({6})"),
    JA("カメラ {0}: 画像 {1}、{2}x{3}、{4}、焦点距離 {5} px（{6}）"),
    ZH_HANS("相机 {0}: 图像 {1}，{2}x{3}，{4}，焦距 {5} px（{6}）"),
    ZH_HANT("相機 {0}: 影像 {1}，{2}x{3}，{4}，焦距 {5} px（{6}）"),
    KO("카메라 {0}: 이미지 {1}, {2}x{3}, {4}, 초점거리 {5} px({6})"),
    DE("Kamera {0}: Bilder {1}, {2}x{3}, {4}, Brennweite {5} px ({6})"),
    FR("Caméra {0} : images {1}, {2}x{3}, {4}, focale {5} px ({6})"),
    ES("Cámara {0}: imágenes {1}, {2}x{3}, {4}, focal {5} px ({6})"),
    PT("Câmera {0}: imagens {1}, {2}x{3}, {4}, focal {5} px ({6})"),
    IT("Fotocamera {0}: immagini {1}, {2}x{3}, {4}, focale {5} px ({6})"),
    NL("Camera {0}: afbeeldingen {1}, {2}x{3}, {4}, brandpunt {5} px ({6})"),
    RU("Камера {0}: изображений {1}, {2}x{3}, {4}, фокус {5} px ({6})"),
    TR("Kamera {0}: görüntü {1}, {2}x{3}, {4}, odak {5} px ({6})"));

SS_MSG(focal_guessed,
    EN("guessed"),   JA("推定"),      ZH_HANS("推测"),   ZH_HANT("推測"),
    KO("추정"),       DE("geschätzt"), FR("estimée"),   ES("estimada"),
    PT("estimada"),  IT("stimata"),  NL("geschat"),    RU("оценка"),
    TR("tahmin"));

SS_MSG(focal_given,
    EN("given"),     JA("指定"),      ZH_HANS("指定"),   ZH_HANT("指定"),
    KO("지정"),       DE("angegeben"), FR("fournie"),   ES("indicada"),
    PT("informada"), IT("indicata"), NL("opgegeven"),  RU("задан"),
    TR("verilen"));

SS_MSG(focal_exact,
    EN("given as exact, held"), JA("正確な値として指定、固定"), ZH_HANS("指定为精确值，保持不变"),
    ZH_HANT("指定為精確值，保持不變"), KO("정확한 값으로 지정, 고정"), DE("als exakt angegeben, fest"),
    FR("fournie comme exacte, figée"), ES("indicada como exacta, fija"), PT("informada como exata, fixa"),
    IT("indicata come esatta, fissa"), NL("als exact opgegeven, vast"), RU("задан как точный, зафиксирован"),
    TR("kesin olarak verildi, sabit"));

SS_MSG(focal_exif,
    EN("from EXIF"), JA("EXIFより"),  ZH_HANS("来自 EXIF"), ZH_HANT("來自 EXIF"),
    KO("EXIF에서"),  DE("aus EXIF"), FR("depuis EXIF"), ES("desde EXIF"),
    PT("do EXIF"),   IT("da EXIF"),  NL("uit EXIF"),   RU("из EXIF"),
    TR("EXIF'ten"));

SS_MSG(focal_factory,
    EN("factory calibration"), JA("工場キャリブレーション"), ZH_HANS("出厂标定"),
    ZH_HANT("出廠校正"), KO("공장 캘리브레이션"), DE("Werkskalibrierung"),
    FR("calibrage d'usine"), ES("calibración de fábrica"), PT("calibração de fábrica"),
    IT("calibrazione di fabbrica"), NL("fabriekskalibratie"), RU("заводская калибровка"),
    TR("fabrika kalibrasyonu"));

SS_MSG(focal_factory_held,
    EN("factory calibration, held"), JA("工場キャリブレーション、固定"), ZH_HANS("出厂标定，保持不变"),
    ZH_HANT("出廠校正，保持不變"), KO("공장 캘리브레이션, 고정"), DE("Werkskalibrierung, fest"),
    FR("calibrage d'usine, figé"), ES("calibración de fábrica, fija"), PT("calibração de fábrica, fixa"),
    IT("calibrazione di fabbrica, fissa"), NL("fabriekskalibratie, vast"), RU("заводская калибровка, зафиксирована"),
    TR("fabrika kalibrasyonu, sabit"));

SS_MSG(focal_track,
    EN("from the camera track"), JA("カメラトラッキングより"), ZH_HANS("来自相机跟踪"),
    ZH_HANT("來自相機追蹤"), KO("카메라 추적에서"), DE("aus der Kameraverfolgung"),
    FR("du suivi de caméra"), ES("del seguimiento de cámara"), PT("do rastreamento da câmera"),
    IT("dal tracciamento della camera"), NL("uit het cameraspoor"), RU("из трекинга камеры"),
    TR("kamera takibinden"));

SS_MSG(focal_measured,
    EN("measured on the matches"), JA("マッチから計測"), ZH_HANS("由匹配测得"),
    ZH_HANT("由匹配測得"), KO("매칭에서 측정"), DE("an den Zuordnungen gemessen"),
    FR("mesurée sur les appariements"), ES("medida en las correspondencias"),
    PT("medida nas correspondências"), IT("misurata sulle corrispondenze"),
    NL("gemeten op de overeenkomsten"), RU("измерено по сопоставлениям"),
    TR("eşleşmelerden ölçüldü"));

SS_MSG(focal_panorama,
    EN("set by the panorama size"), JA("パノラマのサイズで決定"), ZH_HANS("由全景图尺寸决定"),
    ZH_HANT("由全景圖尺寸決定"), KO("파노라마 크기로 결정"), DE("durch die Panoramagröße bestimmt"),
    FR("fixée par la taille du panorama"), ES("fijada por el tamaño del panorama"),
    PT("definida pelo tamanho do panorama"), IT("fissata dalla dimensione del panorama"),
    NL("bepaald door de panoramagrootte"), RU("задано размером панорамы"),
    TR("panorama boyutuyla belirlendi"));

SS_MSG(focal_known,
    EN("known"), JA("既知"), ZH_HANS("已知"), ZH_HANT("已知"), KO("알려짐"),
    DE("bekannt"), FR("connue"), ES("conocida"), PT("conhecida"), IT("nota"),
    NL("bekend"), RU("известно"), TR("biliniyor"));

SS_MSG(match_camera_mode_switched,
    EN("Distinct frame sizes: {0} over {1} images -- this is a photo collection "
       "rather than one camera's capture. --camera-mode folder overrides."),
    JA("フレームサイズの種類: {0}（画像 {1} 枚）。1台のカメラの撮影ではなく写真のコレクションです。"
       "--camera-mode folder で上書きできます。"),
    ZH_HANS("不同的画幅尺寸: {0} 种（共 {1} 张图像）——这是一批收集来的照片，而不是同一台相机的拍摄。"
            "可用 --camera-mode folder 覆盖。"),
    ZH_HANT("不同的畫幅尺寸: {0} 種（共 {1} 張影像）——這是一批收集來的相片，而不是同一台相機的拍攝。"
            "可用 --camera-mode folder 覆蓋。"),
    KO("서로 다른 프레임 크기: {0} 종(이미지 {1} 장) -- 한 대의 카메라 촬영이 아니라 사진 모음입니다. "
       "--camera-mode folder 로 덮어쓸 수 있습니다."),
    DE("Verschiedene Bildgrößen: {0} bei {1} Bildern -- das ist eine Fotosammlung und nicht "
       "die Aufnahme einer Kamera. --camera-mode folder setzt sich darüber hinweg."),
    FR("Tailles d'image distinctes : {0} sur {1} images -- il s'agit d'une collection de photos, "
       "pas de la prise de vue d'une seule caméra. --camera-mode folder passe outre."),
    ES("Tamaños de fotograma distintos: {0} en {1} imágenes: esto es una colección de fotos, "
       "no la captura de una sola cámara. --camera-mode folder lo anula."),
    PT("Tamanhos de quadro distintos: {0} em {1} imagens -- isto é uma coleção de fotos, "
       "não a captura de uma única câmera. --camera-mode folder sobrepõe isso."),
    IT("Dimensioni di fotogramma distinte: {0} su {1} immagini: è una raccolta di foto, "
       "non la ripresa di una sola fotocamera. --camera-mode folder ha la precedenza."),
    NL("Verschillende beeldformaten: {0} bij {1} afbeeldingen -- dit is een fotoverzameling "
       "en niet de opname van één camera. --camera-mode folder gaat hieroverheen."),
    RU("Различных размеров кадра: {0} на {1} изображений — это подборка фотографий, а не съёмка "
       "одной камерой. --camera-mode folder переопределяет это."),
    TR("Farklı kare boyutu: {0} adet, {1} görüntüde -- bu tek bir kameranın çekimi değil, "
       "bir fotoğraf derlemesi. --camera-mode folder bunu geçersiz kılar."));

SS_MSG(match_camera_size_split,
    EN("Camera groups split by frame size: {0} -- images of different sizes "
       "cannot share one camera."),
    JA("フレームサイズで分割したカメラのまとまり: {0}。サイズの違う画像は1台のカメラを"
       "共有できません。"),
    ZH_HANS("按画幅尺寸拆分的相机分组: {0}——尺寸不同的图像无法共用一台相机。"),
    ZH_HANT("按畫幅尺寸拆分的相機分組: {0}——尺寸不同的影像無法共用一台相機。"),
    KO("프레임 크기로 나뉜 카메라 묶음: {0} -- 크기가 다른 이미지는 카메라 하나를 "
       "함께 쓸 수 없습니다."),
    DE("Nach Bildgröße aufgeteilte Kameragruppen: {0} -- Bilder verschiedener "
       "Größe können sich keine Kamera teilen."),
    FR("Groupes de caméras séparés par taille d'image : {0} -- des images de "
       "tailles différentes ne peuvent pas partager une caméra."),
    ES("Grupos de cámaras separados por tamaño de fotograma: {0}: imágenes de "
       "distinto tamaño no pueden compartir una cámara."),
    PT("Grupos de câmeras separados por tamanho de quadro: {0} -- imagens de "
       "tamanhos diferentes não podem compartilhar uma câmera."),
    IT("Gruppi di fotocamere separati per dimensione del fotogramma: {0}: "
       "immagini di dimensioni diverse non possono condividere una fotocamera."),
    NL("Cameragroepen gesplitst op beeldformaat: {0} -- afbeeldingen van "
       "verschillend formaat kunnen geen camera delen."),
    RU("Групп камер, разделённых по размеру кадра: {0} — изображения разных "
       "размеров не могут использовать одну камеру."),
    TR("Kare boyutuna göre ayrılan kamera grubu sayısı: {0} -- farklı boyuttaki "
       "görüntüler tek bir kamerayı paylaşamaz."));

SS_MSG(match_exif_focals,
    EN("Images carrying an EXIF focal length: {0}/{1}"),
    JA("EXIFに焦点距離がある画像: {0}/{1}"),
    ZH_HANS("带有 EXIF 焦距的图像: {0}/{1}"),
    ZH_HANT("帶有 EXIF 焦距的影像: {0}/{1}"),
    KO("EXIF 초점거리가 있는 이미지: {0}/{1}"),
    DE("Bilder mit EXIF-Brennweite: {0}/{1}"),
    FR("Images portant une focale EXIF : {0}/{1}"),
    ES("Imágenes con focal EXIF: {0}/{1}"),
    PT("Imagens com focal EXIF: {0}/{1}"),
    IT("Immagini con focale EXIF: {0}/{1}"),
    NL("Afbeeldingen met EXIF-brandpuntsafstand: {0}/{1}"),
    RU("Изображений с фокусным расстоянием в EXIF: {0}/{1}"),
    TR("EXIF odak uzaklığı taşıyan görüntü: {0}/{1}"));

SS_MSG(match_exif_focals_ignored,
    EN("Images carrying an EXIF focal length: {0}/{1} (ignored, --no-exif-focal)"),
    JA("EXIFに焦点距離がある画像: {0}/{1}（--no-exif-focal のため無視）"),
    ZH_HANS("带有 EXIF 焦距的图像: {0}/{1}（因 --no-exif-focal 而忽略）"),
    ZH_HANT("帶有 EXIF 焦距的影像: {0}/{1}（因 --no-exif-focal 而忽略）"),
    KO("EXIF 초점거리가 있는 이미지: {0}/{1}(--no-exif-focal 이므로 무시)"),
    DE("Bilder mit EXIF-Brennweite: {0}/{1} (ignoriert, --no-exif-focal)"),
    FR("Images portant une focale EXIF : {0}/{1} (ignorée, --no-exif-focal)"),
    ES("Imágenes con focal EXIF: {0}/{1} (ignorada, --no-exif-focal)"),
    PT("Imagens com focal EXIF: {0}/{1} (ignorada, --no-exif-focal)"),
    IT("Immagini con focale EXIF: {0}/{1} (ignorata, --no-exif-focal)"),
    NL("Afbeeldingen met EXIF-brandpuntsafstand: {0}/{1} (genegeerd, --no-exif-focal)"),
    RU("Изображений с фокусным расстоянием в EXIF: {0}/{1} (игнорируется, --no-exif-focal)"),
    TR("EXIF odak uzaklığı taşıyan görüntü: {0}/{1} (--no-exif-focal ile yok sayıldı)"));

SS_MSG(match_more_cameras,
    EN("... and {0} more camera(s)"),
    JA("…ほかに {0} 台のカメラ"),
    ZH_HANS("…还有 {0} 台相机"),
    ZH_HANT("…還有 {0} 台相機"),
    KO("…그 외 카메라 {0} 대"),
    DE("… und {0} weitere Kamera(s)"),
    FR("… et {0} caméra(s) de plus"),
    ES("… y {0} cámara(s) más"),
    PT("… e mais {0} câmera(s)"),
    IT("… e altre {0} fotocamera/e"),
    NL("… en nog {0} camera('s)"),
    RU("… и ещё камер: {0}"),
    TR("… ve {0} kamera daha"));

SS_MSG(match_verifying,
    EN("Verifying on {0} thread(s)"),
    JA("{0} スレッドで検証しています"),
    ZH_HANS("正在用 {0} 个线程做几何验证"),
    ZH_HANT("正在用 {0} 個執行緒做幾何驗證"),
    KO("{0} 개 스레드로 검증하는 중"),
    DE("Prüfung mit {0} Thread(s)"),
    FR("Vérification sur {0} fil(s)"),
    ES("Verificando en {0} hilo(s)"),
    PT("Verificando em {0} thread(s)"),
    IT("Verifica su {0} thread"),
    NL("Verifiëren met {0} thread(s)"),
    RU("Проверка в потоках: {0}"),
    TR("{0} iş parçacığında doğrulanıyor"));

SS_MSG(match_progress,
    EN("{0}/{1} pairs matched"),
    JA("{0}/{1} ペアを照合しました"),
    ZH_HANS("已匹配 {0}/{1} 对"),
    ZH_HANT("已匹配 {0}/{1} 對"),
    KO("{0}/{1} 쌍 정합 완료"),
    DE("{0}/{1} Paare abgeglichen"),
    FR("{0}/{1} paires appariées"),
    ES("{0}/{1} pares emparejados"),
    PT("{0}/{1} pares pareados"),
    IT("{0}/{1} coppie abbinate"),
    NL("{0}/{1} paren gekoppeld"),
    RU("Сопоставлено пар: {0}/{1}"),
    TR("{0}/{1} çift eşleştirildi"));

SS_MSG(focal_sample_progress,
    EN("{0}/{1} pairs matched for the focal search"),
    JA("焦点距離の探索用に {0}/{1} ペアを照合しました"),
    ZH_HANS("已为焦距搜索匹配 {0}/{1} 对"),
    ZH_HANT("已為焦距搜尋匹配 {0}/{1} 對"),
    KO("초점 거리 탐색용 {0}/{1} 쌍 정합 완료"),
    DE("{0}/{1} Paare für die Brennweitensuche abgeglichen"),
    FR("{0}/{1} paires appariées pour la recherche de focale"),
    ES("{0}/{1} pares emparejados para la búsqueda de la focal"),
    PT("{0}/{1} pares pareados para a busca da focal"),
    IT("{0}/{1} coppie abbinate per la ricerca della focale"),
    NL("{0}/{1} paren gekoppeld voor het zoeken van de brandpuntsafstand"),
    RU("Сопоставлено пар для поиска фокусного расстояния: {0}/{1}"),
    TR("Odak uzaklığı araması için {0}/{1} çift eşleştirildi"));

SS_MSG(match_reusing_pairs,
    EN("Image pairs chosen by an earlier run: {0} -- keeping them."),
    JA("前回の実行が選んだ画像ペア: {0} 件。そのまま使います。"),
    ZH_HANS("上次运行已选出的图像对：{0} 组，直接沿用。"),
    ZH_HANT("上次執行已選出的影像對：{0} 組，直接沿用。"),
    KO("이전 실행이 고른 이미지 쌍: {0} 개. 그대로 씁니다."),
    DE("Von einem früheren Lauf gewählte Bildpaare: {0} -- sie werden behalten."),
    FR("Paires d'images choisies par une exécution précédente : {0} -- conservées."),
    ES("Pares de imágenes elegidos por una ejecución anterior: {0}; se conservan."),
    PT("Pares de imagens escolhidos por uma execução anterior: {0} -- mantidos."),
    IT("Coppie di immagini scelte da un'esecuzione precedente: {0} -- si conservano."),
    NL("Beeldparen uit een eerdere run: {0} -- die blijven behouden."),
    RU("Пар изображений, отобранных прошлым запуском: {0} — используем их."),
    TR("Önceki çalıştırmanın seçtiği görüntü çifti: {0} -- korunuyor."));

SS_MSG(match_resuming,
    EN("Pairs an earlier run already verified: {0}/{1} -- continuing from there."),
    JA("前回の実行が検証済みのペア: {0}/{1}。その続きから進めます。"),
    ZH_HANS("上次运行已验证的像对：{0}/{1}，从这里接着做。"),
    ZH_HANT("上次執行已驗證的影像對：{0}/{1}，從這裡接著做。"),
    KO("이전 실행이 이미 검증한 쌍: {0}/{1}. 그다음부터 이어서 합니다."),
    DE("Von einem früheren Lauf bereits geprüfte Paare: {0}/{1} -- es geht dort weiter."),
    FR("Paires déjà vérifiées par une exécution précédente : {0}/{1} -- reprise à cet endroit."),
    ES("Pares ya verificados por una ejecución anterior: {0}/{1}; se continúa desde ahí."),
    PT("Pares já verificados por uma execução anterior: {0}/{1} -- seguindo daí."),
    IT("Coppie già verificate da un'esecuzione precedente: {0}/{1} -- si riprende da lì."),
    NL("Paren die een eerdere run al verifieerde: {0}/{1} -- daar gaat het verder."),
    RU("Пар, уже проверенных прошлым запуском: {0}/{1} — продолжаем с этого места."),
    TR("Önceki çalıştırmanın doğruladığı çift: {0}/{1} -- oradan devam ediliyor."));

SS_MSG(match_checkpoint_disabled,
    EN("Matching will not checkpoint to {0}: {1}"),
    JA("照合の途中結果を {0} に保存しません: {1}"),
    ZH_HANS("不在 {0} 保存匹配进度：{1}"),
    ZH_HANT("不在 {0} 儲存匹配進度：{1}"),
    KO("정합 진행 상황을 {0}에 저장하지 않습니다: {1}"),
    DE("Kein Zwischenstand der Paarbildung in {0}: {1}"),
    FR("La progression de l'appariement ne sera pas sauvegardée dans {0} : {1}"),
    ES("No se guardará el progreso del emparejamiento en {0}: {1}"),
    PT("O progresso do pareamento não será salvo em {0}: {1}"),
    IT("L'avanzamento dell'abbinamento non verrà salvato in {0}: {1}"),
    NL("De voortgang van het koppelen wordt niet opgeslagen in {0}: {1}"),
    RU("Ход сопоставления не будет сохранён в {0}: {1}"),
    TR("Eşleme ilerlemesi {0} konumuna kaydedilmeyecek: {1}"));

SS_MSG(match_reusing_matches,
    EN("Matching is already done: pairs kept: {0}, from {1}"),
    JA("照合は完了済みです。残っているペア: {0}（{1} から）"),
    ZH_HANS("匹配已经完成：保留的像对 {0} 组（来自 {1}）"),
    ZH_HANT("匹配已經完成：保留的影像對 {0} 組（來自 {1}）"),
    KO("정합은 이미 끝나 있습니다. 남은 쌍: {0}（{1} 에서）"),
    DE("Die Paarbildung ist bereits erledigt: behaltene Paare: {0}, aus {1}"),
    FR("L'appariement est déjà fait : paires conservées : {0}, depuis {1}"),
    ES("El emparejamiento ya está hecho: pares conservados: {0}, desde {1}"),
    PT("O pareamento já está pronto: pares mantidos: {0}, de {1}"),
    IT("L'accoppiamento è già fatto: coppie conservate: {0}, da {1}"),
    NL("Koppelen is al gedaan: behouden paren: {0}, uit {1}"),
    RU("Сопоставление уже выполнено: оставлено пар: {0}, из {1}"),
    TR("Eşleme zaten tamam: tutulan çift: {0}, {1} içinden"));

SS_MSG(match_reuse_failed,
    EN("The matches an earlier run left could not be read ({0}); matching again."),
    JA("前回の実行が残した照合結果を読めませんでした（{0}）。もう一度照合します。"),
    ZH_HANS("读不出上次运行留下的匹配结果（{0}），重新匹配。"),
    ZH_HANT("讀不出上次執行留下的匹配結果（{0}），重新匹配。"),
    KO("이전 실행이 남긴 정합 결과를 읽지 못했습니다（{0}）. 다시 정합합니다."),
    DE("Die Paare eines früheren Laufs waren nicht lesbar ({0}); es wird erneut gepaart."),
    FR("Les appariements d'une exécution précédente sont illisibles ({0}) ; on recommence."),
    ES("No se pudieron leer los emparejamientos de una ejecución anterior ({0}); se repiten."),
    PT("Não foi possível ler os pareamentos de uma execução anterior ({0}); pareando de novo."),
    IT("Non è stato possibile leggere gli abbinamenti precedenti ({0}); si riparte."),
    NL("De koppelingen van een eerdere run waren onleesbaar ({0}); opnieuw koppelen."),
    RU("Не удалось прочитать сопоставления прошлого запуска ({0}); сопоставляем заново."),
    TR("Önceki çalıştırmanın eşlemeleri okunamadı ({0}); yeniden eşleniyor."));

SS_MSG(match_kept_other_settings,
    EN("Keeping the matches in {0} although other settings made them (--reuse-matches keep)."),
    JA("{0} の照合結果は別の設定で作られていますが、そのまま使います（--reuse-matches keep）。"),
    ZH_HANS("{0} 里的匹配结果是用别的设置做的，仍然沿用（--reuse-matches keep）。"),
    ZH_HANT("{0} 裡的匹配結果是用別的設定做的，仍然沿用（--reuse-matches keep）。"),
    KO("{0} 의 정합 결과는 다른 설정으로 만든 것이지만 그대로 씁니다（--reuse-matches keep）."),
    DE("Die Paare in {0} werden behalten, obwohl andere Einstellungen sie erzeugt haben (--reuse-matches keep)."),
    FR("Les appariements de {0} sont conservés bien que d'autres réglages les aient faits (--reuse-matches keep)."),
    ES("Se conservan los emparejamientos de {0} aunque los hicieron otros ajustes (--reuse-matches keep)."),
    PT("Os pareamentos em {0} são mantidos embora outras definições os tenham feito (--reuse-matches keep)."),
    IT("Gli abbinamenti in {0} si conservano anche se li hanno fatti altre impostazioni (--reuse-matches keep)."),
    NL("De koppelingen in {0} blijven, al zijn ze met andere instellingen gemaakt (--reuse-matches keep)."),
    RU("Сопоставления в {0} сохраняются, хотя сделаны с другими настройками (--reuse-matches keep)."),
    TR("{0} içindeki eşlemeler başka ayarlarla yapılmış olsa da korunuyor (--reuse-matches keep)."));

SS_MSG(match_keep_refused,
    EN("The matches in {0} cannot be kept: the features they index changed; matching again."),
    JA("{0} の照合結果は使えません。参照している特徴点が変わったので、照合し直します。"),
    ZH_HANS("{0} 里的匹配结果不能沿用：它们引用的特征变了，重新匹配。"),
    ZH_HANT("{0} 裡的匹配結果不能沿用：它們引用的特徵變了，重新比對。"),
    KO("{0} 의 정합 결과는 쓸 수 없습니다. 가리키는 특징점이 바뀌어 다시 정합합니다."),
    DE("Die Paare in {0} lassen sich nicht behalten: die Merkmale, auf die sie verweisen, haben sich geändert; es wird neu gepaart."),
    FR("Les appariements de {0} ne peuvent être conservés : les points qu'ils désignent ont changé ; on apparie à nouveau."),
    ES("No se pueden conservar los emparejamientos de {0}: cambiaron los rasgos a los que apuntan; se emparejan de nuevo."),
    PT("Os pareamentos em {0} não podem ser mantidos: os pontos a que se referem mudaram; pareando de novo."),
    IT("Gli abbinamenti in {0} non si possono conservare: i punti a cui rimandano sono cambiati; si confronta di nuovo."),
    NL("De koppelingen in {0} kunnen niet blijven: de kenmerken waarnaar ze verwijzen zijn veranderd; opnieuw koppelen."),
    RU("Сопоставления в {0} нельзя сохранить: изменились признаки, на которые они ссылаются; сопоставляем заново."),
    TR("{0} içindeki eşlemeler korunamaz: gösterdikleri öznitelikler değişti; yeniden eşleniyor."));

SS_MSG(match_need_two,
    EN("At least 2 feature files are needed in {0}."),
    JA("{0} には特徴点ファイルが少なくとも2つ必要です。"),
    ZH_HANS("{0} 里至少需要 2 个特征文件。"),
    ZH_HANT("{0} 裡至少需要 2 個特徵檔案。"),
    KO("{0} 안에 특징 파일이 최소 2개 필요합니다."),
    DE("In {0} werden mindestens 2 Merkmalsdateien benötigt."),
    FR("Il faut au moins 2 fichiers de points dans {0}."),
    ES("Hacen falta al menos 2 archivos de puntos en {0}."),
    PT("São necessários pelo menos 2 arquivos de pontos em {0}."),
    IT("Servono almeno 2 file di punti in {0}."),
    NL("Er zijn minstens 2 kenmerkbestanden nodig in {0}."),
    RU("В {0} нужно не менее 2 файлов признаков."),
    TR("{0} içinde en az 2 öznitelik dosyası gerekli."));

SS_MSG(match_exhaustive_quadratic,
    EN("Images: {0} with exhaustive pairing means {1} pairs, which grows with the square "
       "of the image count. Drop --pairs exhaustive to get pair selection."),
    JA("画像 {0} 枚を総当たりでペアにすると {1} ペアになり、枚数の2乗で増えます。"
       "--pairs exhaustive を外すとペア選択になります。"),
    ZH_HANS("{0} 张图像做穷举配对会产生 {1} 对，数量随图像数的平方增长。去掉 --pairs exhaustive "
            "即可改用配对选择。"),
    ZH_HANT("{0} 張影像做窮舉配對會產生 {1} 對，數量隨影像數的平方成長。拿掉 --pairs exhaustive "
            "即可改用配對選擇。"),
    KO("이미지 {0} 장을 전수 비교하면 {1} 쌍이 되며, 장수의 제곱으로 늘어납니다. "
       "--pairs exhaustive 를 빼면 짝 선택을 씁니다."),
    DE("Bilder: {0} bei vollständiger Paarbildung ergibt {1} Paare und wächst quadratisch mit "
       "der Bildzahl. Lassen Sie --pairs exhaustive weg, um die Paarauswahl zu bekommen."),
    FR("Images : {0} en appariement exhaustif donne {1} paires, ce qui croît comme le carré du "
       "nombre d'images. Retirez --pairs exhaustive pour obtenir la sélection de paires."),
    ES("Imágenes: {0} con emparejamiento exhaustivo da {1} pares y crece con el cuadrado del "
       "número de imágenes. Quite --pairs exhaustive para usar la selección de pares."),
    PT("Imagens: {0} com pareamento exaustivo dá {1} pares e cresce com o quadrado do número de "
       "imagens. Remova --pairs exhaustive para usar a seleção de pares."),
    IT("Immagini: {0} con accoppiamento esaustivo dà {1} coppie e cresce col quadrato del numero "
       "di immagini. Tolga --pairs exhaustive per avere la selezione di coppie."),
    NL("Afbeeldingen: {0} met uitputtende paarvorming geeft {1} paren en groeit met het kwadraat "
       "van het aantal afbeeldingen. Laat --pairs exhaustive weg voor paarselectie."),
    RU("Изображений: {0} при полном переборе даёт {1} пар и растёт как квадрат числа изображений. "
       "Уберите --pairs exhaustive, чтобы включить отбор пар."),
    TR("{0} görüntüyle tam tarama {1} çift demektir ve görüntü sayısının karesiyle büyür. "
       "Çift seçimini kullanmak için --pairs exhaustive seçeneğini kaldırın."));

SS_MSG(focal_search,
    EN("Focal search over {0} pairs: {1} px (half-diagonal field of view {2} degrees)"),
    JA("{0} ペアで焦点距離を探索: {1} px（対角半分の画角 {2} 度）"),
    ZH_HANS("在 {0} 对图像上搜索焦距: {1} px（半对角视场 {2} 度）"),
    ZH_HANT("在 {0} 對影像上搜尋焦距: {1} px（半對角視場 {2} 度）"),
    KO("{0} 쌍에서 초점거리 탐색: {1} px(대각선 절반 화각 {2} 도)"),
    DE("Brennweitensuche über {0} Paare: {1} px (halbdiagonales Sichtfeld {2} Grad)"),
    FR("Recherche de focale sur {0} paires : {1} px (champ demi-diagonal {2} degrés)"),
    ES("Búsqueda de focal sobre {0} pares: {1} px (campo de visión semidiagonal {2} grados)"),
    PT("Busca de focal em {0} pares: {1} px (campo de visão semidiagonal {2} graus)"),
    IT("Ricerca della focale su {0} coppie: {1} px (campo visivo semidiagonale {2} gradi)"),
    NL("Brandpuntzoektocht over {0} paren: {1} px (halfdiagonaal gezichtsveld {2} graden)"),
    RU("Поиск фокуса по {0} парам: {1} px (полудиагональное поле зрения {2} градусов)"),
    TR("{0} çift üzerinde odak araması: {1} px (yarı köşegen görüş alanı {2} derece)"));


// ===========================================================================
// Mapping
// ===========================================================================

SS_MSG(map_feature_compaction,
    EN("- Unused-feature compaction: features {0} -> {1}; removed {2} ({3}%); images {4}; zero-active images {5};\n- stored pairs {6}; correspondences {7}"),
    JA("- 未使用特徴点の整理: 特徴点 {0} -> {1}; 削除 {2} ({3}%); 画像 {4}; 使用特徴点がない画像 {5}; 保存されたペア {6};\n- 対応点 {7}"),
    ZH_HANS("- 整理未用特征点: 特征点 {0} -> {1}; 移除 {2} ({3}%); 图像 {4}; 使用特征点为零的图像 {5}; 已存储图像对 {6};\n- 对应关系 {7}"),
    ZH_HANT("- 整理未用特徵點: 特徵點 {0} -> {1}; 移除 {2} ({3}%); 影像 {4}; 使用特徵點為零的影像 {5}; 已儲存影像對 {6};\n- 對應關係 {7}"),
    KO("- 미사용 특징점 정리: 특징점 {0} -> {1}; 제거 {2} ({3}%); 이미지 {4}; 사용 특징점이 없는 이미지 {5}; 저장된 쌍 {6};\n- 대응점 {7}"),
    DE("- Komprimierung ungenutzter Merkmale: Merkmale {0} -> {1}; entfernt {2} ({3}%); Bilder {4};\n- Bilder ohne aktive Merkmale {5}; gespeicherte Paare {6}; Korrespondenzen {7}"),
    FR("- Compactage des points inutilisés : points {0} -> {1} ; retirés {2} ({3} %) ; images {4} ;\n- images sans point actif {5} ; paires stockées {6} ; correspondances {7}"),
    ES("- Compactación de puntos no usados: puntos {0} -> {1}; eliminados {2} ({3}%); imágenes {4};\n- imágenes sin puntos activos {5}; pares almacenados {6}; correspondencias {7}"),
    PT("- Compactação de pontos não usados: pontos {0} -> {1}; removidos {2} ({3}%); imagens {4};\n- imagens sem pontos ativos {5}; pares armazenados {6}; correspondências {7}"),
    IT("- Compattazione dei punti inutilizzati: punti {0} -> {1}; rimossi {2} ({3}%); immagini {4};\n- immagini senza punti attivi {5}; coppie memorizzate {6}; corrispondenze {7}"),
    NL("- Compactie van ongebruikte kenmerken: kenmerken {0} -> {1}; verwijderd {2} ({3}%); afbeeldingen {4};\n- afbeeldingen zonder actieve kenmerken {5}; opgeslagen paren {6}; overeenkomsten {7}"),
    RU("- Сжатие неиспользуемых признаков: признаки {0} -> {1}; удалено {2} ({3}%); изображения {4};\n- изображения без активных признаков {5}; сохранённые пары {6}; соответствия {7}"),
    TR("- Kullanılmayan öznitelik sıkıştırması: öznitelikler {0} -> {1}; kaldırılan {2} ({3}%); görüntüler {4};\n- etkin özniteliği olmayan görüntüler {5}; saklanan çiftler {6}; eşleşmeler {7}"));

SS_MSG(map_seed_relax,
    EN("No seed pair passed the current thresholds; relaxing to inliers {0}, angle {1} degrees"),
    JA("現在のしきい値では初期ペアが見つかりません。インライア {0}、角度 {1} 度まで緩めます"),
    ZH_HANS("当前阈值下没有可用的初始配对; 放宽到内点 {0}、角度 {1} 度"),
    ZH_HANT("目前門檻下沒有可用的初始配對; 放寬到內點 {0}、角度 {1} 度"),
    KO("현재 임계값으로는 초기 쌍이 없습니다. 인라이어 {0}, 각도 {1} 도로 완화합니다"),
    DE("Kein Startpaar bei den aktuellen Schwellen; gelockert auf Inlier {0}, Winkel {1} Grad"),
    FR("Aucune paire d'amorçage ne passe les seuils actuels ; assouplissement à inliers {0}, angle {1} degrés"),
    ES("Ninguna pareja inicial supera los umbrales actuales; se relajan a inliers {0}, ángulo {1} grados"),
    PT("Nenhum par inicial passou nos limiares atuais; afrouxando para inliers {0}, ângulo {1} graus"),
    IT("Nessuna coppia iniziale supera le soglie attuali; si allentano a inlier {0}, angolo {1} gradi"),
    NL("Geen startpaar haalde de huidige drempels; versoepeld naar inliers {0}, hoek {1} graden"),
    RU("Ни одна стартовая пара не прошла текущие пороги; ослабляем до инлаеров {0}, угол {1} градусов"),
    TR("Geçerli eşiklerde başlangıç çifti yok; içeriler {0}, açı {1} dereceye gevşetiliyor"));

SS_MSG(map_seed_relax_forward,
    EN("No seed pair passed the current thresholds; relaxing to inliers {0}, angle {1} degrees, "
       "forward motion allowed"),
    JA("現在のしきい値では初期ペアが見つかりません。インライア {0}、角度 {1} 度まで緩め、"
       "前進方向の動きも許可します"),
    ZH_HANS("当前阈值下没有可用的初始配对; 放宽到内点 {0}、角度 {1} 度，并允许前向运动"),
    ZH_HANT("目前門檻下沒有可用的初始配對; 放寬到內點 {0}、角度 {1} 度，並允許前向運動"),
    KO("현재 임계값으로는 초기 쌍이 없습니다. 인라이어 {0}, 각도 {1} 도로 완화하고 전진 운동도 허용합니다"),
    DE("Kein Startpaar bei den aktuellen Schwellen; gelockert auf Inlier {0}, Winkel {1} Grad, "
       "Vorwärtsbewegung erlaubt"),
    FR("Aucune paire d'amorçage ne passe les seuils actuels ; assouplissement à inliers {0}, "
       "angle {1} degrés, mouvement vers l'avant autorisé"),
    ES("Ninguna pareja inicial supera los umbrales actuales; se relajan a inliers {0}, ángulo {1} "
       "grados, con movimiento hacia delante permitido"),
    PT("Nenhum par inicial passou nos limiares atuais; afrouxando para inliers {0}, ângulo {1} "
       "graus, com movimento para a frente permitido"),
    IT("Nessuna coppia iniziale supera le soglie attuali; si allentano a inlier {0}, angolo {1} "
       "gradi, con moto in avanti ammesso"),
    NL("Geen startpaar haalde de huidige drempels; versoepeld naar inliers {0}, hoek {1} graden, "
       "voorwaartse beweging toegestaan"),
    RU("Ни одна стартовая пара не прошла текущие пороги; ослабляем до инлаеров {0}, угол {1} "
       "градусов, движение вперёд разрешено"),
    TR("Geçerli eşiklerde başlangıç çifti yok; içeriler {0}, açı {1} dereceye gevşetiliyor, "
       "ileri hareket serbest"));

SS_MSG(map_init_pair,
    EN("Seed pair ({0},{1}): points {2}, median angle {3} degrees, baseline {4}"),
    JA("初期ペア ({0},{1}): 点 {2}、角度の中央値 {3} 度、基線 {4}"),
    ZH_HANS("初始配对 ({0},{1}): 点数 {2}，角度中位数 {3} 度，基线 {4}"),
    ZH_HANT("初始配對 ({0},{1}): 點數 {2}，角度中位數 {3} 度，基線 {4}"),
    KO("초기 쌍 ({0},{1}): 점 {2}, 각도 중앙값 {3} 도, 기선 {4}"),
    DE("Startpaar ({0},{1}): Punkte {2}, Medianwinkel {3} Grad, Basislinie {4}"),
    FR("Paire d'amorçage ({0},{1}) : points {2}, angle médian {3} degrés, base {4}"),
    ES("Pareja inicial ({0},{1}): puntos {2}, ángulo mediano {3} grados, línea base {4}"),
    PT("Par inicial ({0},{1}): pontos {2}, ângulo mediano {3} graus, linha de base {4}"),
    IT("Coppia iniziale ({0},{1}): punti {2}, angolo mediano {3} gradi, base {4}"),
    NL("Startpaar ({0},{1}): punten {2}, mediane hoek {3} graden, basislijn {4}"),
    RU("Стартовая пара ({0},{1}): точек {2}, медианный угол {3} градусов, база {4}"),
    TR("Başlangıç çifti ({0},{1}): nokta {2}, ortanca açı {3} derece, taban çizgisi {4}"));

SS_MSG(baseline_forward,
    EN("forward"),   JA("前進"),      ZH_HANS("前向"),   ZH_HANT("前向"),
    KO("전진"),       DE("vorwärts"), FR("avant"),      ES("hacia delante"),
    PT("para a frente"), IT("in avanti"), NL("voorwaarts"), RU("вперёд"),
    TR("ileri"));

SS_MSG(baseline_sideways,
    EN("sideways"),  JA("横移動"),    ZH_HANS("横向"),   ZH_HANT("橫向"),
    KO("옆으로"),     DE("seitwärts"), FR("latérale"),  ES("lateral"),
    PT("lateral"),   IT("laterale"), NL("zijwaarts"),  RU("вбок"),
    TR("yana"));

SS_MSG(map_global_ba,
    EN("Global bundle adjustment (cost {0}): filtered {1} observations / {2} points, {3} points remain"),
    JA("全体バンドル調整（コスト {0}）: 観測 {1} 個 / 点 {2} 個を除外、残り {3} 点"),
    ZH_HANS("全局光束法平差（代价 {0}）: 剔除观测 {1} 个 / 点 {2} 个，剩余 {3} 点"),
    ZH_HANT("全域光束法平差（代價 {0}）: 剔除觀測 {1} 個 / 點 {2} 個，剩餘 {3} 點"),
    KO("전역 번들 조정(비용 {0}): 관측 {1} 개 / 점 {2} 개 제거, {3} 점 남음"),
    DE("Globale Bündelausgleichung (Kosten {0}): {1} Beobachtungen / {2} Punkte gefiltert, {3} Punkte bleiben"),
    FR("Ajustement de faisceaux global (coût {0}) : {1} observations / {2} points filtrés, {3} points restants"),
    ES("Ajuste de haces global (coste {0}): filtradas {1} observaciones / {2} puntos, quedan {3} puntos"),
    PT("Ajustamento de feixes global (custo {0}): filtradas {1} observações / {2} pontos, restam {3} pontos"),
    IT("Bundle adjustment globale (costo {0}): filtrate {1} osservazioni / {2} punti, restano {3} punti"),
    NL("Globale bundelaanpassing (kosten {0}): {1} waarnemingen / {2} punten gefilterd, {3} punten over"),
    RU("Глобальное уравнивание связок (стоимость {0}): отсеяно наблюдений {1} / точек {2}, осталось точек: {3}"),
    TR("Genel demet düzeltmesi (maliyet {0}): {1} gözlem / {2} nokta elendi, {3} nokta kaldı"));

SS_MSG(ba_host_fallback,
    EN("Bundle adjustment could not finish on the GPU ({0}). Running it on the CPU instead: slower, but it finishes.\n--ba-real cpu --ba-real-coarse cpu starts there next time."),
    JA("バンドル調整を GPU で完了できませんでした（{0}）。 代わりに CPU で実行します。 遅くなりますが最後まで進みます。\n次回から --ba-real cpu --ba-real-coarse cpu を渡すと最初から CPU で計算します。"),
    ZH_HANS("光束法平差无法在 GPU 上完成（{0}）。 改在 CPU 上运行: 更慢，但能跑完。\n下次加上 --ba-real cpu --ba-real-coarse cpu 就直接从 CPU 开始。"),
    ZH_HANT("光束法平差無法在 GPU 上完成（{0}）。 改在 CPU 上執行: 更慢，但能跑完。\n下次加上 --ba-real cpu --ba-real-coarse cpu 就直接從 CPU 開始。"),
    KO("번들 조정을 GPU에서 끝내지 못했습니다({0}). 대신 CPU에서 실행합니다. 느리지만 끝까지 갑니다.\n다음부터는 --ba-real cpu --ba-real-coarse cpu 로 처음부터 CPU에서 계산합니다."),
    DE("Die Bündelausgleichung konnte auf der GPU nicht abgeschlossen werden ({0}).\n- Sie läuft stattdessen auf der CPU: langsamer, aber sie kommt zu Ende.\n- Mit --ba-real cpu --ba-real-coarse cpu beginnt sie beim nächsten Mal dort."),
    FR("L'ajustement de faisceaux n'a pas pu se terminer sur le GPU ({0}).\n- Il tourne sur le CPU à la place : plus lent, mais il aboutit.\n- --ba-real cpu --ba-real-coarse cpu y commence la prochaine fois."),
    ES("El ajuste de haces no pudo terminar en la GPU ({0}). Se ejecuta en la CPU: más lento, pero termina.\nCon --ba-real cpu --ba-real-coarse cpu empieza allí la próxima vez."),
    PT("O ajustamento de feixes não conseguiu terminar na GPU ({0}). Está rodando na CPU: mais lento, mas termina.\nCom --ba-real cpu --ba-real-coarse cpu ele começa aí da próxima vez."),
    IT("Il bundle adjustment non è riuscito a finire sulla GPU ({0}). Ora gira sulla CPU: più lento, ma arriva in fondo.\nCon --ba-real cpu --ba-real-coarse cpu parte da lì la prossima volta."),
    NL("De bundelaanpassing kon niet op de GPU worden afgemaakt ({0}).\n- Hij draait nu op de CPU: langzamer, maar hij komt klaar.\n- Met --ba-real cpu --ba-real-coarse cpu begint hij daar de volgende keer."),
    RU("Уравнивание связок не удалось завершить на GPU ({0}). Оно выполняется на CPU: медленнее, но доходит до конца.\nС --ba-real cpu --ba-real-coarse cpu оно сразу начнётся там в следующий раз."),
    TR("Demet düzeltmesi GPU'da tamamlanamadı ({0}). Bunun yerine CPU'da çalışıyor: daha yavaş ama bitiyor.\n--ba-real cpu --ba-real-coarse cpu bir dahaki sefere doğrudan orada başlatır."));

SS_MSG(lens_prior_cpu,
    EN("Using the {0} for bundle adjustment with the fisheye prior."),
    JA("魚眼レンズの事前情報を使うバンドル調整は {0} で実行します。"),
    ZH_HANS("使用 {0} 执行带鱼眼先验的光束法平差。"),
    ZH_HANT("使用 {0} 執行含魚眼先驗的光束法平差。"),
    KO("어안 렌즈 사전 정보가 있는 번들 조정을 {0}에서 실행합니다."),
    DE("Bündelausgleichung mit Fischaugen-Prior läuft auf der {0}."),
    FR("Ajustement de faisceaux avec a priori fisheye sur le {0}."),
    ES("Ajuste de haces con prior de ojo de pez en la {0}."),
    PT("Ajustamento de feixes com prior olho de peixe na {0}."),
    IT("Bundle adjustment con prior fisheye sulla {0}."),
    NL("Bundelaanpassing met fisheye-prior draait op de {0}."),
    RU("Уравнивание связок с априорными параметрами фишай на {0}."),
    TR("Balık gözü önseliyle demet düzeltmesi {0} üzerinde çalışıyor."));

SS_MSG(lens_prior_no_samples,
    EN("Shared camera {0}: no usable lens circle samples. Prior skipped."),
    JA("共有カメラ {0}: レンズ円に有効なサンプルがなく、事前情報を使いません。"),
    ZH_HANS("共享相机 {0}: 镜头成像圆无有效采样点，跳过先验。"),
    ZH_HANT("共用相機 {0}: 鏡頭成像圓無有效取樣點，略過先驗。"),
    KO("공유 카메라 {0}: 렌즈 원에 유효한 표본이 없어 사전 정보를 건너뜁니다."),
    DE("Gemeinsame Kamera {0}: keine gültigen Bildkreisproben. Prior entfällt."),
    FR("Caméra partagée {0} : aucun point valide dans le cercle image. A priori ignoré."),
    ES("Cámara compartida {0}: no hay muestras válidas del círculo de imagen. Se omite el prior."),
    PT("Câmera compartilhada {0}: sem amostras válidas do círculo de imagem. Prior ignorado."),
    IT("Fotocamera condivisa {0}: nessun campione valido nel cerchio d'immagine. Prior ignorato."),
    NL("Gedeelde camera {0}: geen bruikbare monsters in de beeldcirkel. Prior overgeslagen."),
    RU("Общая камера {0}: нет пригодных отсчётов в круге изображения. Априорные данные пропущены."),
    TR("Paylaşılan kamera {0}: görüntü çemberinde geçerli örnek yok. Önsel atlandı."));

SS_MSG(lens_prior_singular,
    EN("Camera {0}: singular lens circle metric. Prior skipped."),
    JA("カメラ {0}: レンズ円の計量が特異なため、事前情報を使いません。"),
    ZH_HANS("相机 {0}: 镜头成像圆的度量矩阵奇异，跳过先验。"),
    ZH_HANT("相機 {0}: 鏡頭成像圓的度量矩陣奇異，略過先驗。"),
    KO("카메라 {0}: 렌즈 원의 계량 행렬이 특이해 사전 정보를 건너뜁니다."),
    DE("Kamera {0}: singuläre Bildkreismetrik. Prior entfällt."),
    FR("Caméra {0} : métrique du cercle image singulière. A priori ignoré."),
    ES("Cámara {0}: métrica singular del círculo de imagen. Se omite el prior."),
    PT("Câmera {0}: métrica singular do círculo de imagem. Prior ignorado."),
    IT("Fotocamera {0}: metrica del cerchio d'immagine singolare. Prior ignorato."),
    NL("Camera {0}: singuliere beeldcirkelmetriek. Prior overgeslagen."),
    RU("Камера {0}: вырожденная метрика круга изображения. Априорные данные пропущены."),
    TR("Kamera {0}: görüntü çemberi metriği tekil. Önsel atlandı."));

SS_MSG(lens_prior_weight,
    EN("Lens prior weight too high. Lower {0} (maximum {1})."),
    JA("レンズの事前情報の重みが大きすぎます。{0} を下げてください（上限 {1}）。"),
    ZH_HANS("镜头先验权重过高。请降低 {0}（上限 {1}）。"),
    ZH_HANT("鏡頭先驗權重過高。請降低 {0}（上限 {1}）。"),
    KO("렌즈 사전 정보의 가중치가 너무 높습니다. {0} 값을 낮추세요(최대 {1})."),
    DE("Objektiv-Prior zu stark. {0} senken (maximal {1})."),
    FR("Poids de l'a priori de l'objectif trop élevé. Réduisez {0} (maximum {1})."),
    ES("El peso del prior del objetivo es demasiado alto. Reduce {0} (máximo {1})."),
    PT("O peso do prior da lente é alto demais. Reduza {0} (máximo {1})."),
    IT("Peso del prior dell'obiettivo troppo alto. Ridurre {0} (massimo {1})."),
    NL("Lensprior te zwaar. Verlaag {0} (maximaal {1})."),
    RU("Вес априорных параметров объектива слишком велик. Уменьшите {0} (максимум {1})."),
    TR("Lens önselinin ağırlığı çok yüksek. {0} değerini azaltın (en çok {1})."));

SS_MSG(map_registered,
    EN("Registered image {0} (PnP inliers {1}/{2}); images in the model: {3}"),
    JA("画像 {0} を登録（PnPインライア {1}/{2}）。モデル内の画像: {3}"),
    ZH_HANS("已配准图像 {0}（PnP 内点 {1}/{2}）; 模型中的图像: {3}"),
    ZH_HANT("已註冊影像 {0}（PnP 內點 {1}/{2}）; 模型中的影像: {3}"),
    KO("이미지 {0} 등록(PnP 인라이어 {1}/{2}). 모델 안의 이미지: {3}"),
    DE("Bild {0} registriert (PnP-Inlier {1}/{2}); Bilder im Modell: {3}"),
    FR("Image {0} enregistrée (inliers PnP {1}/{2}) ; images dans le modèle : {3}"),
    ES("Imagen {0} registrada (inliers PnP {1}/{2}); imágenes en el modelo: {3}"),
    PT("Imagem {0} registrada (inliers PnP {1}/{2}); imagens no modelo: {3}"),
    IT("Immagine {0} registrata (inlier PnP {1}/{2}); immagini nel modello: {3}"),
    NL("Afbeelding {0} geregistreerd (PnP-inliers {1}/{2}); afbeeldingen in het model: {3}"),
    RU("Изображение {0} зарегистрировано (инлаеры PnP {1}/{2}); изображений в модели: {3}"),
    TR("{0} numaralı görüntü kaydedildi (PnP içerileri {1}/{2}); modeldeki görüntü: {3}"));

SS_MSG(rig_table,
    EN("Rig {0}: members {1}; {2} frames, {3} with every lens; extrinsics {4}"),
    JA("リグ {0}: メンバー {1}、フレーム {2} 枚、全レンズ揃い {3} 枚、外部パラメータ {4}"),
    ZH_HANS("装置 {0}: 成员 {1}; {2} 帧，其中 {3} 帧齐全; 外参{4}"),
    ZH_HANT("裝置 {0}: 成員 {1}; {2} 幀，其中 {3} 幀齊全; 外參{4}"),
    KO("리그 {0}: 멤버 {1}, 프레임 {2}개, 렌즈가 모두 있는 프레임 {3}개, 외부 파라미터 {4}"),
    DE("Rig {0}: Mitglieder {1}; {2} Frames, {3} mit jedem Objektiv; Extrinsik {4}"),
    FR("Rig {0} : membres {1} ; {2} images, {3} avec chaque objectif ; extrinsèques {4}"),
    ES("Rig {0}: miembros {1}; {2} cuadros, {3} con todas las lentes; extrínsecos {4}"),
    PT("Rig {0}: membros {1}; {2} quadros, {3} com todas as lentes; extrínsecos {4}"),
    IT("Rig {0}: membri {1}; {2} fotogrammi, {3} con ogni obiettivo; estrinseci {4}"),
    NL("Rig {0}: leden {1}; {2} frames, {3} met elke lens; extrinsieken {4}"),
    RU("Риг {0}: элементы {1}; кадров {2}, из них {3} со всеми объективами; экстринсики {4}"),
    TR("Rig {0}: üyeler {1}; {2} kare, {3} tanesinde tüm lensler var; dış parametreler {4}"));

SS_MSG(rig_ext_given,
    EN("given"), JA("指定済み"), ZH_HANS("已给定"), ZH_HANT("已給定"), KO("지정됨"),
    DE("vorgegeben"), FR("fournis"), ES("dados"), PT("dados"), IT("dati"), NL("opgegeven"),
    RU("заданы"), TR("verildi"));

SS_MSG(rig_ext_estimated,
    EN("estimated from the reconstruction"), JA("再構築から推定"), ZH_HANS("由重建估计"),
    ZH_HANT("由重建估計"), KO("재구성에서 추정"), DE("aus der Rekonstruktion geschätzt"),
    FR("estimés d'après la reconstruction"), ES("estimados a partir de la reconstrucción"),
    PT("estimados a partir da reconstrução"), IT("stimati dalla ricostruzione"),
    NL("geschat uit de reconstructie"), RU("оцениваются по реконструкции"),
    TR("yeniden kurulumdan kestirilir"));

SS_MSG(rig_bad,
    EN("The rig definition cannot be applied: {0}"),
    JA("リグ定義を適用できません: {0}"),
    ZH_HANS("无法应用装置定义: {0}"),
    ZH_HANT("無法套用裝置定義: {0}"),
    KO("리그 정의를 적용할 수 없습니다: {0}"),
    DE("Die Rig-Definition lässt sich nicht anwenden: {0}"),
    FR("La définition du rig ne peut pas être appliquée : {0}"),
    ES("La definición del rig no se puede aplicar: {0}"),
    PT("A definição do rig não pode ser aplicada: {0}"),
    IT("La definizione del rig non può essere applicata: {0}"),
    NL("De rigdefinitie kan niet worden toegepast: {0}"),
    RU("Определение рига не может быть применено: {0}"),
    TR("Rig tanımı uygulanamıyor: {0}"));

SS_MSG(map_free_rig_done,
    EN("Final bundle adjustment with the rig released over {0} model(s): {1}"),
    JA("リグ拘束を外した最終バンドル調整、モデル {0} 個: {1}"),
    ZH_HANS("解除装置约束的最终光束法平差，{0} 个模型: {1}"),
    ZH_HANT("解除裝置約束的最終光束法平差，{0} 個模型: {1}"),
    KO("리그 제약을 푼 최종 번들 조정, 모델 {0}개: {1}"),
    DE("Letzte Bündelausgleichung ohne Rig-Bindung über {0} Modell(e): {1}"),
    FR("Ajustement de faisceaux final sans la contrainte du rig sur {0} modèle(s) : {1}"),
    ES("Ajuste de haces final con el rig liberado sobre {0} modelo(s): {1}"),
    PT("Ajuste de feixes final com o rig liberado sobre {0} modelo(s): {1}"),
    IT("Bundle adjustment finale con il rig rilasciato su {0} modello/i: {1}"),
    NL("Laatste bundelvereffening met het rig losgelaten over {0} model(len): {1}"),
    RU("Финальное уравнивание связок без привязки рига по {0} модел(ям): {1}"),
    TR("Rig serbest bırakılmış son demet ayarı, {0} model: {1}"));

SS_MSG(map_rig_calibrated,
    EN("Rig {0}: member {1} calibrated against {2} from {3}/{4} frames (spread {5} deg)"),
    JA("リグ {0}: メンバー {1} を {2} 基準で {3}/{4} フレームから校正（ばらつき {5} 度）"),
    ZH_HANS("装置 {0}: 成员 {1} 相对 {2} 由 {3}/{4} 帧标定（离散 {5} 度）"),
    ZH_HANT("裝置 {0}: 成員 {1} 相對 {2} 由 {3}/{4} 幀標定（離散 {5} 度）"),
    KO("리그 {0}: 멤버 {1}을(를) {2} 기준으로 {3}/{4} 프레임에서 보정(편차 {5}도)"),
    DE("Rig {0}: Mitglied {1} gegen {2} aus {3}/{4} Frames kalibriert (Streuung {5} Grad)"),
    FR("Rig {0} : membre {1} calibré par rapport à {2} sur {3}/{4} images (dispersion {5} deg)"),
    ES("Rig {0}: miembro {1} calibrado respecto a {2} con {3}/{4} cuadros (dispersión {5} grados)"),
    PT("Rig {0}: membro {1} calibrado em relação a {2} com {3}/{4} quadros (dispersão {5} graus)"),
    IT("Rig {0}: membro {1} calibrato rispetto a {2} da {3}/{4} fotogrammi (dispersione {5} gradi)"),
    NL("Rig {0}: lid {1} gekalibreerd ten opzichte van {2} uit {3}/{4} frames (spreiding {5} graden)"),
    RU("Риг {0}: элемент {1} откалиброван относительно {2} по {3}/{4} кадрам (разброс {5} град)"),
    TR("Rig {0}: {1} üyesi {2} referansıyla {3}/{4} kareden kalibre edildi (yayılım {5} derece)"));

SS_MSG(map_rig_declined,
    EN("Rig {0}: member {1} is not synchronized -- only {2}/{3} frames agree (spread {4} deg); its images register on their own"),
    JA("リグ {0}: メンバー {1} は同期していません -- 一致するフレームは {2}/{3} のみ（ばらつき {4} 度）。その画像は単独で登録します"),
    ZH_HANS("装置 {0}: 成员 {1} 未同步 -- 仅 {2}/{3} 帧一致（离散 {4} 度）; 其图像将独立配准"),
    ZH_HANT("裝置 {0}: 成員 {1} 未同步 -- 僅 {2}/{3} 幀一致（離散 {4} 度）; 其影像將獨立註冊"),
    KO("리그 {0}: 멤버 {1}이(가) 동기화되지 않음 -- {2}/{3} 프레임만 일치(편차 {4}도). 그 이미지는 개별 등록됩니다"),
    DE("Rig {0}: Mitglied {1} ist nicht synchron -- nur {2}/{3} Frames stimmen überein (Streuung {4} Grad); seine Bilder registrieren sich einzeln"),
    FR("Rig {0} : membre {1} non synchronisé -- seulement {2}/{3} images concordent (dispersion {4} deg) ; ses images s'enregistrent seules"),
    ES("Rig {0}: miembro {1} no sincronizado -- solo {2}/{3} cuadros concuerdan (dispersión {4} grados); sus imágenes se registran por sí solas"),
    PT("Rig {0}: membro {1} não sincronizado -- só {2}/{3} quadros concordam (dispersão {4} graus); suas imagens registram-se sozinhas"),
    IT("Rig {0}: membro {1} non sincronizzato -- solo {2}/{3} fotogrammi concordano (dispersione {4} gradi); le sue immagini si registrano da sole"),
    NL("Rig {0}: lid {1} loopt niet synchroon -- slechts {2}/{3} frames komen overeen (spreiding {4} graden); zijn beelden registreren op zichzelf"),
    RU("Риг {0}: элемент {1} не синхронизирован -- согласуются лишь {2}/{3} кадров (разброс {4} град); его изображения регистрируются сами по себе"),
    TR("Rig {0}: {1} üyesi eşzamanlı değil -- yalnızca {2}/{3} kare uyuşuyor (yayılım {4} derece); görüntüleri kendi başına kaydedilir"));

SS_MSG(map_rig_summary,
    EN("Images placed by the rig: {0}, of them on the rig's word alone: {1}"),
    JA("リグにより配置した画像: {0}、うちリグの予測のみで配置した画像: {1}"),
    ZH_HANS("由装置放置的图像: {0}，其中仅凭装置预测放置的: {1}"),
    ZH_HANT("由裝置放置的影像: {0}，其中僅憑裝置預測放置的: {1}"),
    KO("리그가 배치한 이미지: {0}, 그중 리그의 예측만으로 배치한 이미지: {1}"),
    DE("Vom Rig platzierte Bilder: {0}, davon allein auf das Wort des Rigs: {1}"),
    FR("Images placées par le rig : {0}, dont sur la seule parole du rig : {1}"),
    ES("Imágenes colocadas por el rig: {0}, de ellas solo por la palabra del rig: {1}"),
    PT("Imagens posicionadas pelo rig: {0}, das quais só pela palavra do rig: {1}"),
    IT("Immagini posizionate dal rig: {0}, di cui sulla sola parola del rig: {1}"),
    NL("Door het rig geplaatste beelden: {0}, waarvan alleen op het woord van het rig: {1}"),
    RU("Изображений размещено ригом: {0}, из них только по предсказанию рига: {1}"),
    TR("Rig tarafından yerleştirilen görüntü: {0}, bunlardan yalnızca rigin sözüyle: {1}"));

SS_MSG(map_camera_focal,
    EN("Camera {0}: focal {1} -> {2} px (searched and refined, {3} inliers)"),
    JA("カメラ {0}: 焦点距離 {1} -> {2} px（探索と微調整、インライア {3}）"),
    ZH_HANS("相机 {0}: 焦距 {1} -> {2} px（搜索并精化，内点 {3}）"),
    ZH_HANT("相機 {0}: 焦距 {1} -> {2} px（搜尋並精化，內點 {3}）"),
    KO("카메라 {0}: 초점거리 {1} -> {2} px(탐색 후 보정, 인라이어 {3})"),
    DE("Kamera {0}: Brennweite {1} -> {2} px (gesucht und verfeinert, {3} Inlier)"),
    FR("Caméra {0} : focale {1} -> {2} px (recherchée puis affinée, {3} inliers)"),
    ES("Cámara {0}: focal {1} -> {2} px (buscada y refinada, {3} inliers)"),
    PT("Câmera {0}: focal {1} -> {2} px (buscada e refinada, {3} inliers)"),
    IT("Fotocamera {0}: focale {1} -> {2} px (cercata e affinata, {3} inlier)"),
    NL("Camera {0}: brandpunt {1} -> {2} px (gezocht en verfijnd, {3} inliers)"),
    RU("Камера {0}: фокус {1} -> {2} px (найден и уточнён, инлаеров {3})"),
    TR("Kamera {0}: odak {1} -> {2} px (arandı ve iyileştirildi, {3} içeri)"));

SS_MSG(map_runaway_params,
    EN("Camera {0}: reset {1} runaway parameter(s)"),
    JA("カメラ {0}: 発散したパラメータ {1} 個をリセットしました"),
    ZH_HANS("相机 {0}: 重置了 {1} 个发散的参数"),
    ZH_HANT("相機 {0}: 重設了 {1} 個發散的參數"),
    KO("카메라 {0}: 발산한 파라미터 {1} 개를 초기화했습니다"),
    DE("Kamera {0}: {1} entlaufene(r) Parameter zurückgesetzt"),
    FR("Caméra {0} : {1} paramètre(s) divergent(s) réinitialisé(s)"),
    ES("Cámara {0}: se reiniciaron {1} parámetro(s) desbocado(s)"),
    PT("Câmera {0}: {1} parâmetro(s) descontrolado(s) reiniciado(s)"),
    IT("Fotocamera {0}: reimpostati {1} parametro/i fuori controllo"),
    NL("Camera {0}: {1} op hol geslagen parameter(s) hersteld"),
    RU("Камера {0}: сброшено разошедшихся параметров: {1}"),
    TR("Kamera {0}: {1} kaçak parametre sıfırlandı"));

SS_MSG(map_model_too_small,
    EN("The model is too small ({0} images, under the {1} needed; {2} covered by every "
       "attempt so far). Retrying from another seed."),
    JA("モデルが小さすぎます（画像 {0} 枚、必要な {1} 枚未満。これまでの試行で {2} 枚をカバー）。"
       "別の初期ペアからやり直します。"),
    ZH_HANS("模型太小（图像 {0} 张，少于所需的 {1} 张; 到目前为止所有尝试共覆盖 {2} 张）。"
            "将从另一个初始配对重试。"),
    ZH_HANT("模型太小（影像 {0} 張，少於所需的 {1} 張; 到目前為止所有嘗試共涵蓋 {2} 張）。"
            "將從另一個初始配對重試。"),
    KO("모델이 너무 작습니다(이미지 {0} 장으로 필요한 {1} 장 미만. 지금까지의 시도로 {2} 장 포함). "
       "다른 초기 쌍에서 다시 시도합니다."),
    DE("Das Modell ist zu klein ({0} Bilder, unter den nötigen {1}; {2} von allen bisherigen "
       "Versuchen abgedeckt). Neuer Versuch mit einem anderen Startpaar."),
    FR("Le modèle est trop petit ({0} images, sous les {1} requises ; {2} couvertes par toutes "
       "les tentatives jusqu'ici). Nouvel essai depuis une autre amorce."),
    ES("El modelo es demasiado pequeño ({0} imágenes, por debajo de las {1} necesarias; {2} "
       "cubiertas por todos los intentos hasta ahora). Se reintenta desde otra semilla."),
    PT("O modelo é pequeno demais ({0} imagens, abaixo das {1} necessárias; {2} cobertas por "
       "todas as tentativas até agora). Tentando de novo a partir de outra semente."),
    IT("Il modello è troppo piccolo ({0} immagini, sotto le {1} necessarie; {2} coperte da tutti "
       "i tentativi finora). Si riprova da un'altra coppia iniziale."),
    NL("Het model is te klein ({0} afbeeldingen, onder de benodigde {1}; {2} gedekt door alle "
       "pogingen tot nu toe). Opnieuw proberen vanaf een ander startpaar."),
    RU("Модель слишком мала ({0} изображений при необходимых {1}; всеми попытками охвачено {2}). "
       "Пробуем с другой стартовой пары."),
    TR("Model çok küçük ({0} görüntü, gereken {1} altında; şimdiye dek tüm denemeler {2} görüntüyü "
       "kapsadı). Başka bir başlangıç çiftinden yeniden denenecek."));

SS_MSG(map_done,
    EN("Models: {0}, covering {1}/{2} distinct images"),
    JA("モデル: {0} 個、異なる画像 {1}/{2} 枚をカバー"),
    ZH_HANS("模型: {0} 个，覆盖不同图像 {1}/{2} 张"),
    ZH_HANT("模型: {0} 個，涵蓋不同影像 {1}/{2} 張"),
    KO("모델: {0} 개, 서로 다른 이미지 {1}/{2} 장 포함"),
    DE("Modelle: {0}, decken {1}/{2} verschiedene Bilder ab"),
    FR("Modèles : {0}, couvrant {1}/{2} images distinctes"),
    ES("Modelos: {0}, que cubren {1}/{2} imágenes distintas"),
    PT("Modelos: {0}, cobrindo {1}/{2} imagens distintas"),
    IT("Modelli: {0}, che coprono {1}/{2} immagini distinte"),
    NL("Modellen: {0}, die {1}/{2} verschillende afbeeldingen dekken"),
    RU("Моделей: {0}, охвачено различных изображений: {1}/{2}"),
    TR("Model: {0}, {1}/{2} ayrı görüntüyü kapsıyor"));

SS_MSG(map_model_line,
    EN("Model {0}: images {1}, points {2}"),
    JA("モデル {0}: 画像 {1}、点 {2}"),
    ZH_HANS("模型 {0}: 图像 {1}，点 {2}"),
    ZH_HANT("模型 {0}: 影像 {1}，點 {2}"),
    KO("모델 {0}: 이미지 {1}, 점 {2}"),
    DE("Modell {0}: Bilder {1}, Punkte {2}"),
    FR("Modèle {0} : images {1}, points {2}"),
    ES("Modelo {0}: imágenes {1}, puntos {2}"),
    PT("Modelo {0}: imagens {1}, pontos {2}"),
    IT("Modello {0}: immagini {1}, punti {2}"),
    NL("Model {0}: afbeeldingen {1}, punten {2}"),
    RU("Модель {0}: изображений {1}, точек {2}"),
    TR("Model {0}: görüntü {1}, nokta {2}"));

SS_MSG(map_model_line_error,
    EN("Model {0}: images {1}, points {2}, mean reprojection {3} px"),
    JA("モデル {0}: 画像 {1}、点 {2}、再投影誤差の平均 {3} px"),
    ZH_HANS("模型 {0}: 图像 {1}，点 {2}，平均重投影误差 {3} px"),
    ZH_HANT("模型 {0}: 影像 {1}，點 {2}，平均重投影誤差 {3} px"),
    KO("모델 {0}: 이미지 {1}, 점 {2}, 평균 재투영 오차 {3} px"),
    DE("Modell {0}: Bilder {1}, Punkte {2}, mittlerer Rückprojektionsfehler {3} px"),
    FR("Modèle {0} : images {1}, points {2}, reprojection moyenne {3} px"),
    ES("Modelo {0}: imágenes {1}, puntos {2}, reproyección media {3} px"),
    PT("Modelo {0}: imagens {1}, pontos {2}, reprojeção média {3} px"),
    IT("Modello {0}: immagini {1}, punti {2}, riproiezione media {3} px"),
    NL("Model {0}: afbeeldingen {1}, punten {2}, gemiddelde herprojectie {3} px"),
    RU("Модель {0}: изображений {1}, точек {2}, средняя перепроекция {3} px"),
    TR("Model {0}: görüntü {1}, nokta {2}, ortalama yeniden izdüşüm {3} px"));

SS_MSG(map_wrote_model,
    EN("Wrote model {0} ({1} images, {2} points) to {3}"),
    JA("モデル {0}（画像 {1}、点 {2}）を {3} に書き出しました"),
    ZH_HANS("已把模型 {0}（图像 {1}，点 {2}）写入 {3}"),
    ZH_HANT("已把模型 {0}（影像 {1}，點 {2}）寫入 {3}"),
    KO("모델 {0}(이미지 {1}, 점 {2})을 {3} 에 썼습니다"),
    DE("Modell {0} ({1} Bilder, {2} Punkte) nach {3} geschrieben"),
    FR("Modèle {0} ({1} images, {2} points) écrit dans {3}"),
    ES("Modelo {0} ({1} imágenes, {2} puntos) escrito en {3}"),
    PT("Modelo {0} ({1} imagens, {2} pontos) gravado em {3}"),
    IT("Modello {0} ({1} immagini, {2} punti) scritto in {3}"),
    NL("Model {0} ({1} afbeeldingen, {2} punten) geschreven naar {3}"),
    RU("Модель {0} ({1} изображений, {2} точек) записана в {3}"),
    TR("Model {0} ({1} görüntü, {2} nokta) {3} konumuna yazıldı"));

SS_MSG(map_removed_stale,
    EN("Removed {0}, a model directory left by an earlier run"),
    JA("以前の実行が残したモデルのディレクトリ {0} を削除しました"),
    ZH_HANS("已删除 {0}，那是上一次运行留下的模型目录"),
    ZH_HANT("已刪除 {0}，那是上一次執行留下的模型目錄"),
    KO("이전 실행이 남긴 모델 디렉터리 {0} 을(를) 삭제했습니다"),
    DE("{0} entfernt -- ein Modellverzeichnis aus einem früheren Lauf"),
    FR("{0} supprimé : un répertoire de modèle laissé par une exécution précédente"),
    ES("Se eliminó {0}, un directorio de modelo dejado por una ejecución anterior"),
    PT("Removido {0}, um diretório de modelo deixado por uma execução anterior"),
    IT("Rimosso {0}, una directory di modello lasciata da un'esecuzione precedente"),
    NL("{0} verwijderd: een modelmap uit een eerdere run"),
    RU("Удалён {0} — каталог модели, оставшийся от прошлого запуска"),
    TR("Önceki bir çalışmadan kalan model dizini {0} kaldırıldı"));

SS_MSG(map_pp_skipped,
    EN("Camera groups: {0} -- skipping the final principal-point pass, which would move them apart"),
    JA("カメラのグループ: {0} 個。最後の主点調整は各グループを引き離すため省略します"),
    ZH_HANS("相机分组: {0} 组——跳过最后的主点优化，它会把这些分组拉开"),
    ZH_HANT("相機分組: {0} 組——略過最後的主點最佳化，它會把這些分組拉開"),
    KO("카메라 그룹: {0} 개 -- 마지막 주점 보정은 그룹을 서로 벌려 놓으므로 건너뜁니다"),
    DE("Kameragruppen: {0} -- der abschließende Hauptpunkt-Durchgang entfiele, da er sie auseinandertreiben würde"),
    FR("Groupes de caméras : {0} -- la passe finale sur le point principal est omise, elle les écarterait"),
    ES("Grupos de cámaras: {0}: se omite la pasada final del punto principal, que los separaría"),
    PT("Grupos de câmeras: {0} -- pulando a passagem final do ponto principal, que os afastaria"),
    IT("Gruppi di fotocamere: {0}: si salta la passata finale sul punto principale, che li allontanerebbe"),
    NL("Cameragroepen: {0} -- de laatste hoofdpuntronde wordt overgeslagen; die zou ze uit elkaar drijven"),
    RU("Групп камер: {0} — финальный проход по главной точке пропущен: он развёл бы их"),
    TR("Kamera grubu: {0} -- son ana nokta geçişi atlanıyor; grupları birbirinden uzaklaştırırdı"));

SS_MSG(map_final_intrinsics,
    EN("Final intrinsics refinement over {0} model(s): {1}"),
    JA("{0} 個のモデルに対する最後の内部パラメータ調整: {1}"),
    ZH_HANS("对 {0} 个模型做最后的内参优化: {1}"),
    ZH_HANT("對 {0} 個模型做最後的內參最佳化: {1}"),
    KO("모델 {0} 개에 대한 마지막 내부 파라미터 보정: {1}"),
    DE("Abschließende Verfeinerung der inneren Orientierung über {0} Modell(e): {1}"),
    FR("Affinage final des paramètres internes sur {0} modèle(s) : {1}"),
    ES("Refinamiento final de los parámetros internos sobre {0} modelo(s): {1}"),
    PT("Refinamento final dos parâmetros internos em {0} modelo(s): {1}"),
    IT("Affinamento finale dei parametri interni su {0} modello/i: {1}"),
    NL("Laatste verfijning van de interne parameters over {0} model(len): {1}"),
    RU("Финальное уточнение внутренних параметров по {0} моделям: {1}"),
    TR("{0} model üzerinde son iç parametre iyileştirmesi: {1}"));

SS_MSG(map_per_image_done,
    EN("Per-image intrinsics refinement over {0} model(s): {1}"),
    JA("{0} 個のモデルに対する画像ごとの内部パラメータ調整: {1}"),
    ZH_HANS("对 {0} 个模型做逐图像内参优化: {1}"),
    ZH_HANT("對 {0} 個模型做逐影像內參最佳化: {1}"),
    KO("모델 {0} 개에 대한 이미지별 내부 파라미터 보정: {1}"),
    DE("Verfeinerung der inneren Orientierung je Bild über {0} Modell(e): {1}"),
    FR("Affinage des paramètres internes par image sur {0} modèle(s) : {1}"),
    ES("Refinamiento de los parámetros internos por imagen sobre {0} modelo(s): {1}"),
    PT("Refinamento dos parâmetros internos por imagem em {0} modelo(s): {1}"),
    IT("Affinamento dei parametri interni per immagine su {0} modello/i: {1}"),
    NL("Verfijning van de interne parameters per beeld over {0} model(len): {1}"),
    RU("Уточнение внутренних параметров по кадрам, по {0} моделям: {1}"),
    TR("{0} model üzerinde görüntü başına iç parametre iyileştirmesi: {1}"));

SS_MSG(map_per_image_failed,
    EN("Per-image intrinsics refinement failed. Keeping shared intrinsics. {0}"),
    JA("画像ごとの内部パラメータ調整に失敗しました。共有パラメータを維持します。{0}"),
    ZH_HANS("逐图像内参优化失败。保留共享内参。{0}"),
    ZH_HANT("逐影像內參最佳化失敗。保留共用內參。{0}"),
    KO("이미지별 내부 파라미터 보정에 실패했습니다. 공유 내부 파라미터를 유지합니다. {0}"),
    DE("Innere Orientierung je Bild nicht verfeinert. Gemeinsame Parameter bleiben. {0}"),
    FR("Échec de l'affinage par image. Les paramètres internes restent partagés. {0}"),
    ES("Falló el refinamiento por imagen. Se mantienen los parámetros internos compartidos. {0}"),
    PT("Falha no refinamento por imagem. Os parâmetros internos compartilhados serão mantidos. {0}"),
    IT("Affinamento per immagine non riuscito. I parametri interni restano condivisi. {0}"),
    NL("Verfijning per beeld mislukt. De interne parameters blijven gedeeld. {0}"),
    RU("Сбой уточнения по кадрам. Общие внутренние параметры сохранены. {0}"),
    TR("Görüntü başına iyileştirme başarısız. Ortak iç parametreler korunuyor. {0}"));

SS_MSG(map_init_failed,
    EN("Initialization failed after {0} pairs; best median triangulation angle {1} degrees. Insufficient parallax: camera still or views too similar."),
    JA("初期化失敗：{0} ペアを試行、最良の三角測量角中央値は {1} 度。視差不足です。カメラが動いていないか、視点が似すぎています。"),
    ZH_HANS("尝试 {0} 对后初始化失败；最佳三角测量角中位数为 {1} 度。视差不足：相机未移动或视图过于相似。"),
    ZH_HANT("嘗試 {0} 對後初始化失敗；最佳三角測量角中位數為 {1} 度。視差不足：相機未移動或視圖過於相似。"),
    KO("{0}쌍 후 초기화 실패. 최고 삼각측량 각도 중앙값 {1}도. 시차 부족: 카메라가 고정됐거나 뷰가 너무 비슷합니다."),
    DE("Initialisierung nach {0} Paaren gescheitert; bester Median-Triangulationswinkel {1} Grad. Zu wenig Parallaxe: Kamera still oder Ansichten zu ähnlich."),
    FR("Échec après {0} paires ; meilleur angle médian de triangulation : {1} degrés. Parallaxe insuffisante : caméra fixe ou vues trop proches."),
    ES("Falló tras {0} pares; mejor ángulo mediano de triangulación: {1} grados. Falta paralaje: cámara fija o vistas demasiado similares."),
    PT("Falhou após {0} pares; melhor ângulo mediano de triangulação: {1} graus. Falta paralaxe: câmara fixa ou vistas semelhantes demais."),
    IT("Fallita dopo {0} coppie; miglior angolo mediano di triangolazione: {1} gradi. Parallasse insufficiente: camera ferma o viste troppo simili."),
    NL("Initialisatie mislukt na {0} paren; beste mediane triangulatiehoek {1} graden. Te weinig parallax: camera stil of beelden te gelijk."),
    RU("Сбой инициализации после {0} пар; лучший медианный угол триангуляции {1} градусов. Мало параллакса: камера неподвижна или виды слишком похожи."),
    TR("{0} çift sonrası başlatma başarısız; en iyi medyan üçgenleme açısı {1} derece. Paralaks yetersiz: kamera sabit veya görünümler çok benzer."));

SS_MSG(map_assembled,
    EN("Assembly: {0}   Models: {1} -> {2} over {3} level(s)   Merged: {4}   Refused: {5}   "
       "Grown: {6} image(s)   Coverage: {7} -> {8} images"),
    JA("組み立て: {0}   モデル: {1} -> {2}（{3} 段階）   統合: {4}   却下: {5}   "
       "追加登録: {6} 枚   カバー: {7} -> {8} 枚"),
    ZH_HANS("装配: {0}   模型: {1} -> {2}（{3} 层）   合并: {4}   拒绝: {5}   "
            "补充注册: {6} 张   覆盖: {7} -> {8} 张"),
    ZH_HANT("組裝: {0}   模型: {1} -> {2}（{3} 層）   合併: {4}   拒絕: {5}   "
            "補充註冊: {6} 張   涵蓋: {7} -> {8} 張"),
    KO("조립: {0}   모델: {1} -> {2}({3} 단계)   병합: {4}   거부: {5}   "
       "추가 등록: {6} 장   포함: {7} -> {8} 장"),
    DE("Zusammenbau: {0}   Modelle: {1} -> {2} über {3} Ebene(n)   Verschmolzen: {4}   "
       "Abgelehnt: {5}   Zugewachsen: {6} Bild(er)   Abdeckung: {7} -> {8} Bilder"),
    FR("Assemblage : {0}   Modèles : {1} -> {2} sur {3} niveau(x)   Fusionnés : {4}   "
       "Refusés : {5}   Ajoutés : {6} image(s)   Couverture : {7} -> {8} images"),
    ES("Ensamblaje: {0}   Modelos: {1} -> {2} en {3} nivel(es)   Fusionados: {4}   "
       "Rechazados: {5}   Añadidas: {6} imagen(es)   Cobertura: {7} -> {8} imágenes"),
    PT("Montagem: {0}   Modelos: {1} -> {2} em {3} nível(is)   Fundidos: {4}   "
       "Recusados: {5}   Acrescentadas: {6} imagem(ns)   Cobertura: {7} -> {8} imagens"),
    IT("Assemblaggio: {0}   Modelli: {1} -> {2} su {3} livello/i   Fusi: {4}   "
       "Rifiutati: {5}   Aggiunte: {6} immagine/i   Copertura: {7} -> {8} immagini"),
    NL("Assemblage: {0}   Modellen: {1} -> {2} over {3} niveau(s)   Samengevoegd: {4}   "
       "Geweigerd: {5}   Aangegroeid: {6} afbeelding(en)   Dekking: {7} -> {8} afbeeldingen"),
    RU("Сборка: {0}   Моделей: {1} -> {2} за уровней: {3}   Объединено: {4}   Отклонено: {5}   "
       "Добавлено изображений: {6}   Охват: {7} -> {8} изображений"),
    TR("Birleştirme: {0}   Model: {1} -> {2}, {3} düzeyde   Kaynaşan: {4}   Reddedilen: {5}   "
       "Eklenen: {6} görüntü   Kapsama: {7} -> {8} görüntü"));

SS_MSG(map_finishing,
    EN("Finishing passes ({0}): split {1}, folds cut {2}, reseeded {3}, dropped {4}, repaired by the audit {5}, dropped by the audit {6}, seams welded {7}"),
    JA("仕上げ処理（{0}）: 分割 {1}、折り返しの切断 {2}、再シード {3}、除外 {4}、監査で修復 {5}、監査で除外 {6}、継ぎ目の結合 {7}"),
    ZH_HANS("收尾处理（{0}）: 拆分 {1}，切开折叠 {2}，重新播种 {3}，丢弃 {4}，审查修复 {5}，审查丢弃 {6}，接缝合并 {7}"),
    ZH_HANT("收尾處理（{0}）: 拆分 {1}，切開折疊 {2}，重新播種 {3}，丟棄 {4}，稽核修復 {5}，稽核丟棄 {6}，接縫合併 {7}"),
    KO("마무리 단계({0}): 분할 {1}, 접힘 절단 {2}, 재시드 {3}, 제외 {4}, 감사로 복구 {5}, 감사로 제외 {6}, 이음매 결합 {7}"),
    DE("Abschlussdurchgänge ({0}): geteilt {1}, Faltungen getrennt {2}, neu gesät {3}, verworfen {4}, von der Prüfung repariert {5}, von der Prüfung verworfen {6}, Nähte verschweißt {7}"),
    FR("Passes finales ({0}) : scindés {1}, plis coupés {2}, réamorcés {3}, écartés {4}, réparés par l'audit {5}, écartés par l'audit {6}, coutures soudées {7}"),
    ES("Pasadas finales ({0}): divididos {1}, pliegues cortados {2}, resembrados {3}, descartados {4}, reparados por la auditoría {5}, descartados por la auditoría {6}, costuras soldadas {7}"),
    PT("Passagens finais ({0}): divididos {1}, dobras cortadas {2}, ressemeados {3}, descartados {4}, reparados pela auditoria {5}, descartados pela auditoria {6}, costuras soldadas {7}"),
    IT("Passate finali ({0}): divisi {1}, pieghe tagliate {2}, riseminati {3}, scartati {4}, riparati dall'audit {5}, scartati dall'audit {6}, cuciture saldate {7}"),
    NL("Afronding ({0}): splits {1}, vouwen geknipt {2}, herzaaid {3}, verwijderd {4}, audit hersteld {5}/verwijderd {6}, naden gelast {7}"),
    RU("Завершающие проходы ({0}): разделено {1}, складок разрезано {2}, пересеяно {3}, отброшено {4}, исправлено проверкой {5}, отброшено проверкой {6}, сварено швов {7}"),
    TR("Bitirme geçişleri ({0}): bölünen {1}, kesilen katlanma {2}, yeniden tohumlanan {3}, elenen {4}, denetimle onarılan {5}, denetimle elenen {6}, kaynatılan dikiş {7}"));


// ===========================================================================
// The gauge fix, and the summary
// ===========================================================================

SS_MSG(orient_done,
    EN("Model {0}: levelled and centred on the cameras, scaled by {1}"),
    JA("モデル {0}: カメラに合わせて水平・中心を取り、{1} 倍に縮尺しました"),
    ZH_HANS("模型 {0}: 已按相机摆正并居中，缩放 {1} 倍"),
    ZH_HANT("模型 {0}: 已依相機擺正並置中，縮放 {1} 倍"),
    KO("모델 {0}: 카메라에 맞춰 수평·중심을 잡고 {1} 배로 조정했습니다"),
    DE("Modell {0}: an den Kameras ausgerichtet und zentriert, um {1} skaliert"),
    FR("Modèle {0} : mis d'aplomb et centré sur les caméras, mis à l'échelle de {1}"),
    ES("Modelo {0}: nivelado y centrado en las cámaras, escalado por {1}"),
    PT("Modelo {0}: nivelado e centrado nas câmeras, escalado por {1}"),
    IT("Modello {0}: raddrizzato e centrato sulle fotocamere, scalato di {1}"),
    NL("Model {0}: waterpas gezet en op de camera's gecentreerd, geschaald met {1}"),
    RU("Модель {0}: выровнена и центрирована по камерам, масштаб {1}"),
    TR("Model {0}: kameralara göre düzlendi ve ortalandı, {1} ile ölçeklendi"));

SS_MSG(orient_ground,
    EN("Model {0}: levelled on the ground plane ({1}% of the points), scaled by {2}"),
    JA("モデル {0}: 地面の平面 (点の {1}%) に合わせて水平にし、{2} 倍に縮尺しました"),
    ZH_HANS("模型 {0}: 已按地面平面（{1}% 的点）调平，缩放 {2} 倍"),
    ZH_HANT("模型 {0}: 已依地面平面（{1}% 的點）調平，縮放 {2} 倍"),
    KO("모델 {0}: 바닥 평면 (점의 {1}%) 에 맞춰 수평을 잡고 {2} 배로 조정했습니다"),
    DE("Modell {0}: an der Bodenebene ausgerichtet ({1} % der Punkte), um {2} skaliert"),
    FR("Modèle {0} : mis de niveau sur le plan du sol ({1} % des points), mis à l'échelle de {2}"),
    ES("Modelo {0}: nivelado sobre el plano del suelo ({1} % de los puntos), escalado por {2}"),
    PT("Modelo {0}: nivelado pelo plano do chão ({1}% dos pontos), escalado por {2}"),
    IT("Modello {0}: livellato sul piano del suolo ({1}% dei punti), scalato di {2}"),
    NL("Model {0}: waterpas gezet op het grondvlak ({1}% van de punten), geschaald met {2}"),
    RU("Модель {0}: выровнена по плоскости земли ({1}% точек), масштаб {2}"),
    TR("Model {0}: zemin düzlemine göre düzlendi (noktaların %{1}'i), {2} ile ölçeklendi"));

SS_MSG(orient_ground_missed,
    EN("Model {0}: no ground plane found, levelled on the cameras instead"),
    JA("モデル {0}: 地面の平面が見つからないため、カメラに合わせて水平にしました"),
    ZH_HANS("模型 {0}: 未找到地面平面，改按相机调平"),
    ZH_HANT("模型 {0}: 未找到地面平面，改依相機調平"),
    KO("모델 {0}: 바닥 평면을 찾지 못해 카메라에 맞춰 수평을 잡았습니다"),
    DE("Modell {0}: keine Bodenebene gefunden, stattdessen an den Kameras ausgerichtet"),
    FR("Modèle {0} : aucun plan de sol trouvé, mis de niveau sur les caméras à la place"),
    ES("Modelo {0}: no se encontró plano del suelo; nivelado según las cámaras"),
    PT("Modelo {0}: nenhum plano do chão encontrado; nivelado pelas câmeras"),
    IT("Modello {0}: nessun piano del suolo trovato, livellato sulle fotocamere"),
    NL("Model {0}: geen grondvlak gevonden, in plaats daarvan waterpas gezet op de camera's"),
    RU("Модель {0}: плоскость земли не найдена, выровнена по камерам"),
    TR("Model {0}: zemin düzlemi bulunamadı, bunun yerine kameralara göre düzlendi"));

SS_MSG(orient_ground_height,
    EN("Model {0}: ground plane put at z = 0 ({1}% of the points)"),
    JA("モデル {0}: 地面の平面 (点の {1}%) を z = 0 に置きました"),
    ZH_HANS("模型 {0}: 已把地面平面（{1}% 的点）放到 z = 0"),
    ZH_HANT("模型 {0}: 已把地面平面（{1}% 的點）放到 z = 0"),
    KO("모델 {0}: 바닥 평면 (점의 {1}%) 을 z = 0 에 두었습니다"),
    DE("Modell {0}: Bodenebene auf z = 0 gelegt ({1} % der Punkte)"),
    FR("Modèle {0} : plan du sol placé à z = 0 ({1} % des points)"),
    ES("Modelo {0}: plano del suelo puesto en z = 0 ({1} % de los puntos)"),
    PT("Modelo {0}: plano do chão posto em z = 0 ({1}% dos pontos)"),
    IT("Modello {0}: piano del suolo portato a z = 0 ({1}% dei punti)"),
    NL("Model {0}: grondvlak op z = 0 gelegd ({1}% van de punten)"),
    RU("Модель {0}: плоскость земли помещена на z = 0 ({1}% точек)"),
    TR("Model {0}: zemin düzlemi z = 0'a kondu (noktaların %{1}'i)"));

SS_MSG(sum_header,
    EN("Summary"),      JA("まとめ"),      ZH_HANS("小结"),    ZH_HANT("小結"),
    KO("요약"),          DE("Zusammenfassung"), FR("Récapitulatif"), ES("Resumen"),
    PT("Resumo"),       IT("Riepilogo"),  NL("Samenvatting"), RU("Итоги"),
    TR("Özet"));

SS_MSG(sum_extract,
    EN("Extraction: {0}   Images: {1}   Features: {2}"),
    JA("抽出: {0}   画像: {1}   特徴点: {2}"),
    ZH_HANS("提取: {0}   图像: {1}   特征点: {2}"),
    ZH_HANT("擷取: {0}   影像: {1}   特徵點: {2}"),
    KO("추출: {0}   이미지: {1}   특징점: {2}"),
    DE("Extraktion: {0}   Bilder: {1}   Merkmale: {2}"),
    FR("Extraction : {0}   Images : {1}   Points : {2}"),
    ES("Extracción: {0}   Imágenes: {1}   Puntos: {2}"),
    PT("Extração: {0}   Imagens: {1}   Pontos: {2}"),
    IT("Estrazione: {0}   Immagini: {1}   Punti: {2}"),
    NL("Extractie: {0}   Afbeeldingen: {1}   Kenmerken: {2}"),
    RU("Извлечение: {0}   Изображений: {1}   Точек: {2}"),
    TR("Çıkarım: {0}   Görüntü: {1}   Öznitelik: {2}"));

SS_MSG(sum_masks,
    EN("Masks: {0}/{1} images   Keypoints dropped: {2} ({3}%)"),
    JA("マスク: 画像 {0}/{1}   除外した特徴点: {2}（{3}%）"),
    ZH_HANS("蒙版: 图像 {0}/{1}   被排除的特征点: {2}（{3}%）"),
    ZH_HANT("遮罩: 影像 {0}/{1}   被排除的特徵點: {2}（{3}%）"),
    KO("마스크: 이미지 {0}/{1}   제외된 특징점: {2}({3}%)"),
    DE("Masken: {0}/{1} Bilder   Entfernte Merkmalspunkte: {2} ({3}%)"),
    FR("Masques : {0}/{1} images   Points écartés : {2} ({3}%)"),
    ES("Máscaras: {0}/{1} imágenes   Puntos descartados: {2} ({3}%)"),
    PT("Máscaras: {0}/{1} imagens   Pontos descartados: {2} ({3}%)"),
    IT("Maschere: {0}/{1} immagini   Punti scartati: {2} ({3}%)"),
    NL("Maskers: {0}/{1} afbeeldingen   Weggelaten kenmerkpunten: {2} ({3}%)"),
    RU("Маски: {0}/{1} изображений   Отсечено точек: {2} ({3}%)"),
    TR("Maske: {0}/{1} görüntü   Elenen anahtar nokta: {2} (%{3})"));

SS_MSG(sum_match,
    EN("Matching: {0}   Pairs kept: {1}/{2}   Inliers: {3}/{4}"),
    JA("照合: {0}   残ったペア: {1}/{2}   インライア: {3}/{4}"),
    ZH_HANS("匹配: {0}   保留的图像对: {1}/{2}   内点: {3}/{4}"),
    ZH_HANT("匹配: {0}   保留的影像對: {1}/{2}   內點: {3}/{4}"),
    KO("정합: {0}   남은 쌍: {1}/{2}   인라이어: {3}/{4}"),
    DE("Abgleich: {0}   Behaltene Paare: {1}/{2}   Inlier: {3}/{4}"),
    FR("Appariement : {0}   Paires conservées : {1}/{2}   Inliers : {3}/{4}"),
    ES("Emparejamiento: {0}   Pares conservados: {1}/{2}   Inliers: {3}/{4}"),
    PT("Pareamento: {0}   Pares mantidos: {1}/{2}   Inliers: {3}/{4}"),
    IT("Accoppiamento: {0}   Coppie tenute: {1}/{2}   Inlier: {3}/{4}"),
    NL("Koppelen: {0}   Behouden paren: {1}/{2}   Inliers: {3}/{4}"),
    RU("Сопоставление: {0}   Оставлено пар: {1}/{2}   Инлаеров: {3}/{4}"),
    TR("Eşleme: {0}   Tutulan çift: {1}/{2}   İçeri: {3}/{4}"));

SS_MSG(sum_match_reused,
    EN("Matching: reused an earlier run's   Pairs kept: {0}   Inliers: {1}"),
    JA("照合: 前回の実行の結果を再利用   残ったペア: {0}   インライア: {1}"),
    ZH_HANS("匹配: 沿用上次运行的结果   保留的图像对: {0}   内点: {1}"),
    ZH_HANT("匹配: 沿用上次執行的結果   保留的影像對: {0}   內點: {1}"),
    KO("정합: 이전 실행의 결과를 재사용   남은 쌍: {0}   인라이어: {1}"),
    DE("Abgleich: aus einem früheren Lauf   Behaltene Paare: {0}   Inlier: {1}"),
    FR("Appariement : repris d'une exécution précédente   Paires conservées : {0}   "
       "Inliers : {1}"),
    ES("Emparejamiento: reutilizado de una ejecución anterior   Pares conservados: {0}   "
       "Inliers: {1}"),
    PT("Pareamento: reaproveitado de uma execução anterior   Pares mantidos: {0}   "
       "Inliers: {1}"),
    IT("Accoppiamento: ripreso da un'esecuzione precedente   Coppie tenute: {0}   "
       "Inlier: {1}"),
    NL("Koppelen: hergebruikt uit een eerdere run   Behouden paren: {0}   Inliers: {1}"),
    RU("Сопоставление: взято из прошлого запуска   Оставлено пар: {0}   Инлаеров: {1}"),
    TR("Eşleme: önceki çalıştırmadan alındı   Tutulan çift: {0}   İçeri: {1}"));

SS_MSG(sum_map,
    EN("Mapping: {0}   Registered: {1}/{2} images   Points: {3}   Cameras: {4}"),
    JA("復元: {0}   登録: 画像 {1}/{2}   点: {3}   カメラ: {4}"),
    ZH_HANS("重建: {0}   已配准: 图像 {1}/{2}   点: {3}   相机: {4}"),
    ZH_HANT("重建: {0}   已註冊: 影像 {1}/{2}   點: {3}   相機: {4}"),
    KO("복원: {0}   등록: 이미지 {1}/{2}   점: {3}   카메라: {4}"),
    DE("Kartierung: {0}   Registriert: {1}/{2} Bilder   Punkte: {3}   Kameras: {4}"),
    FR("Cartographie : {0}   Enregistrées : {1}/{2} images   Points : {3}   Caméras : {4}"),
    ES("Mapeo: {0}   Registradas: {1}/{2} imágenes   Puntos: {3}   Cámaras: {4}"),
    PT("Mapeamento: {0}   Registradas: {1}/{2} imagens   Pontos: {3}   Câmeras: {4}"),
    IT("Mappatura: {0}   Registrate: {1}/{2} immagini   Punti: {3}   Fotocamere: {4}"),
    NL("Kartering: {0}   Geregistreerd: {1}/{2} afbeeldingen   Punten: {3}   Camera's: {4}"),
    RU("Построение: {0}   Зарегистрировано: {1}/{2} изображений   Точек: {3}   Камер: {4}"),
    TR("Haritalama: {0}   Kaydedilen: {1}/{2} görüntü   Nokta: {3}   Kamera: {4}"));

SS_MSG(sum_total,
    EN("Total: {0}"),
    JA("合計: {0}"),
    ZH_HANS("合计: {0}"),
    ZH_HANT("合計: {0}"),
    KO("합계: {0}"),
    DE("Gesamt: {0}"),
    FR("Total : {0}"),
    ES("Total: {0}"),
    PT("Total: {0}"),
    IT("Totale: {0}"),
    NL("Totaal: {0}"),
    RU("Всего: {0}"),
    TR("Toplam: {0}"));

SS_MSG(sum_model_error,
    EN("Reprojection error: mean {0} px, median {1} px, over {2} observations"),
    JA("再投影誤差: 平均 {0} px、中央値 {1} px（観測 {2} 個）"),
    ZH_HANS("重投影误差: 平均 {0} px，中位数 {1} px，共 {2} 个观测"),
    ZH_HANT("重投影誤差: 平均 {0} px，中位數 {1} px，共 {2} 個觀測"),
    KO("재투영 오차: 평균 {0} px, 중앙값 {1} px, 관측 {2} 개"),
    DE("Rückprojektionsfehler: Mittel {0} px, Median {1} px, über {2} Beobachtungen"),
    FR("Erreur de reprojection : moyenne {0} px, médiane {1} px, sur {2} observations"),
    ES("Error de reproyección: media {0} px, mediana {1} px, sobre {2} observaciones"),
    PT("Erro de reprojeção: média {0} px, mediana {1} px, sobre {2} observações"),
    IT("Errore di riproiezione: media {0} px, mediana {1} px, su {2} osservazioni"),
    NL("Herprojectiefout: gemiddeld {0} px, mediaan {1} px, over {2} waarnemingen"),
    RU("Ошибка перепроекции: среднее {0} px, медиана {1} px, по {2} наблюдениям"),
    TR("Yeniden izdüşüm hatası: ortalama {0} px, ortanca {1} px, {2} gözlem üzerinde"));

SS_MSG(sum_components,
    EN("Components: {0}, covering {1}/{2} distinct images"),
    JA("成分: {0} 個、異なる画像 {1}/{2} 枚をカバー"),
    ZH_HANS("连通成分: {0} 个，覆盖不同图像 {1}/{2} 张"),
    ZH_HANT("連通成分: {0} 個，涵蓋不同影像 {1}/{2} 張"),
    KO("구성 요소: {0} 개, 서로 다른 이미지 {1}/{2} 장 포함"),
    DE("Komponenten: {0}, decken {1}/{2} verschiedene Bilder ab"),
    FR("Composantes : {0}, couvrant {1}/{2} images distinctes"),
    ES("Componentes: {0}, que cubren {1}/{2} imágenes distintas"),
    PT("Componentes: {0}, cobrindo {1}/{2} imagens distintas"),
    IT("Componenti: {0}, che coprono {1}/{2} immagini distinte"),
    NL("Componenten: {0}, die {1}/{2} verschillende afbeeldingen dekken"),
    RU("Компонент: {0}, охвачено различных изображений: {1}/{2}"),
    TR("Bileşen: {0}, {1}/{2} ayrı görüntüyü kapsıyor"));

SS_MSG(sum_per_folder,
    EN("Per folder:"),
    JA("フォルダごと:"),
    ZH_HANS("按文件夹:"),
    ZH_HANT("依資料夾:"),
    KO("폴더별:"),
    DE("Pro Ordner:"),
    FR("Par dossier :"),
    ES("Por carpeta:"),
    PT("Por pasta:"),
    IT("Per cartella:"),
    NL("Per map:"),
    RU("По папкам:"),
    TR("Klasör başına:"));

SS_MSG(sum_folder_line,
    EN("{0}: {1}/{2} images registered"),
    JA("{0}: 画像 {1}/{2} を登録"),
    ZH_HANS("{0}: 已配准图像 {1}/{2}"),
    ZH_HANT("{0}: 已註冊影像 {1}/{2}"),
    KO("{0}: 이미지 {1}/{2} 등록"),
    DE("{0}: {1}/{2} Bilder registriert"),
    FR("{0} : {1}/{2} images enregistrées"),
    ES("{0}: {1}/{2} imágenes registradas"),
    PT("{0}: {1}/{2} imagens registradas"),
    IT("{0}: {1}/{2} immagini registrate"),
    NL("{0}: {1}/{2} afbeeldingen geregistreerd"),
    RU("{0}: зарегистрировано изображений {1}/{2}"),
    TR("{0}: {1}/{2} görüntü kaydedildi"));

SS_MSG(sum_folder_empty,
    EN("No image in {0} was registered; only the rest of the capture is modeled. Check feature overlap and the camera model for these views."),
    JA("{0} の画像は登録されず、他の撮影範囲だけをモデル化しました。これらの視点の特徴の重なりとカメラモデルを確認してください。"),
    ZH_HANS("{0} 中无图像注册成功；仅重建了其他部分。请检查这些视图的特征重叠和相机模型。"),
    ZH_HANT("{0} 中無影像註冊成功；僅重建了其他部分。請檢查這些視圖的特徵重疊與相機模型。"),
    KO("{0}의 이미지가 등록되지 않아 나머지 촬영만 모델링됐습니다. 이 뷰들의 특징 겹침과 카메라 모델을 확인하세요."),
    DE("Kein Bild in {0} registriert; nur der übrige Teil wurde modelliert. Merkmalsüberlappung und Kameramodell dieser Ansichten prüfen."),
    FR("Aucune image de {0} enregistrée ; seul le reste est modélisé. Vérifier les caractéristiques communes et le modèle de caméra."),
    ES("Ninguna imagen de {0} registrada; solo se modeló el resto. Comprueba el solapamiento de rasgos y el modelo de cámara."),
    PT("Nenhuma imagem de {0} registada; só o resto foi modelado. Verifique características comuns e o modelo de câmara."),
    IT("Nessuna immagine di {0} registrata; modellato solo il resto. Controlla caratteristiche comuni e modello di camera."),
    NL("Geen beeld in {0} geregistreerd; alleen de rest is gemodelleerd. Controleer kenmerkoverlap en het cameramodel van deze beelden."),
    RU("В {0} нет зарегистрированных снимков; построена лишь остальная съёмка. Проверьте общие признаки и модель камеры этих видов."),
    TR("{0} içinde görüntü kaydedilmedi; yalnız çekimin kalanı modellendi. Bu görünümlerin özellik örtüşmesini ve kamera modelini denetleyin."));

SS_MSG(sum_written,
    EN("Written to {0}"),
    JA("{0} に書き出しました"),
    ZH_HANS("已写入 {0}"),
    ZH_HANT("已寫入 {0}"),
    KO("{0} 에 썼습니다"),
    DE("Geschrieben nach {0}"),
    FR("Écrit dans {0}"),
    ES("Escrito en {0}"),
    PT("Gravado em {0}"),
    IT("Scritto in {0}"),
    NL("Geschreven naar {0}"),
    RU("Записано в {0}"),
    TR("{0} konumuna yazıldı"));

SS_MSG(result_ok,
    EN("RESULT: OK -- {0}% of the images registered, {1} px mean reprojection"),
    JA("結果: 良好 -- 画像の {0}% を登録、再投影誤差の平均 {1} px"),
    ZH_HANS("结果: 良好 -- 配准了 {0}% 的图像，平均重投影误差 {1} px"),
    ZH_HANT("結果: 良好 -- 註冊了 {0}% 的影像，平均重投影誤差 {1} px"),
    KO("결과: 양호 -- 이미지의 {0}% 등록, 평균 재투영 오차 {1} px"),
    DE("ERGEBNIS: OK -- {0}% der Bilder registriert, {1} px mittlere Rückprojektion"),
    FR("RÉSULTAT : OK -- {0}% des images enregistrées, reprojection moyenne {1} px"),
    ES("RESULTADO: correcto -- {0}% de las imágenes registradas, reproyección media {1} px"),
    PT("RESULTADO: OK -- {0}% das imagens registradas, reprojeção média {1} px"),
    IT("RISULTATO: OK -- {0}% delle immagini registrate, riproiezione media {1} px"),
    NL("RESULTAAT: OK -- {0}% van de afbeeldingen geregistreerd, gemiddelde herprojectie {1} px"),
    RU("РЕЗУЛЬТАТ: в порядке — зарегистрировано {0}% изображений, средняя перепроекция {1} px"),
    TR("SONUÇ: iyi -- görüntülerin %{0} kadarı kaydedildi, ortalama yeniden izdüşüm {1} px"));

SS_MSG(result_partial,
    EN("RESULT: PARTIAL -- {0}% of the images registered, {1} px mean reprojection. "
       "The model is usable, but it does not describe the whole capture."),
    JA("結果: 部分的 -- 画像の {0}% を登録、再投影誤差の平均 {1} px。"
       "モデルは使えますが、撮影全体を表してはいません。"),
    ZH_HANS("结果: 部分完成 -- 配准了 {0}% 的图像，平均重投影误差 {1} px。"
            "模型可用，但没有覆盖整次拍摄。"),
    ZH_HANT("結果: 部分完成 -- 註冊了 {0}% 的影像，平均重投影誤差 {1} px。"
            "模型可用，但沒有涵蓋整次拍攝。"),
    KO("결과: 부분 -- 이미지의 {0}% 등록, 평균 재투영 오차 {1} px. "
       "모델은 쓸 수 있지만 촬영 전체를 나타내지는 않습니다."),
    DE("ERGEBNIS: TEILWEISE -- {0}% der Bilder registriert, {1} px mittlere Rückprojektion. "
       "Das Modell ist brauchbar, beschreibt aber nicht die ganze Aufnahme."),
    FR("RÉSULTAT : PARTIEL -- {0}% des images enregistrées, reprojection moyenne {1} px. "
       "Le modèle est utilisable, mais il ne décrit pas toute la prise de vue."),
    ES("RESULTADO: parcial -- {0}% de las imágenes registradas, reproyección media {1} px. "
       "El modelo sirve, pero no describe toda la captura."),
    PT("RESULTADO: parcial -- {0}% das imagens registradas, reprojeção média {1} px. "
       "O modelo é utilizável, mas não descreve a captura inteira."),
    IT("RISULTATO: parziale -- {0}% delle immagini registrate, riproiezione media {1} px. "
       "Il modello è utilizzabile, ma non descrive l'intera ripresa."),
    NL("RESULTAAT: GEDEELTELIJK -- {0}% van de afbeeldingen geregistreerd, gemiddelde "
       "herprojectie {1} px. Het model is bruikbaar, maar beschrijft niet de hele opname."),
    RU("РЕЗУЛЬТАТ: частично — зарегистрировано {0}% изображений, средняя перепроекция {1} px. "
       "Модель пригодна, но описывает не всю съёмку."),
    TR("SONUÇ: kısmi -- görüntülerin %{0} kadarı kaydedildi, ortalama yeniden izdüşüm {1} px. "
       "Model kullanılabilir, ama çekimin tamamını anlatmıyor."));

SS_MSG(result_failed,
    EN("RESULT: FAILED -- nothing was reconstructed."),
    JA("結果: 失敗 -- 何も復元できませんでした。"),
    ZH_HANS("结果: 失败 -- 什么也没能重建出来。"),
    ZH_HANT("結果: 失敗 -- 什麼也沒能重建出來。"),
    KO("결과: 실패 -- 아무것도 복원하지 못했습니다."),
    DE("ERGEBNIS: FEHLGESCHLAGEN -- es wurde nichts rekonstruiert."),
    FR("RÉSULTAT : ÉCHEC -- rien n'a été reconstruit."),
    ES("RESULTADO: fallido -- no se reconstruyó nada."),
    PT("RESULTADO: falhou -- nada foi reconstruído."),
    IT("RISULTATO: fallito -- non è stato ricostruito nulla."),
    NL("RESULTAAT: MISLUKT -- er is niets gereconstrueerd."),
    RU("РЕЗУЛЬТАТ: неудача — ничего не восстановлено."),
    TR("SONUÇ: başarısız -- hiçbir şey yeniden oluşturulamadı."));

// How cameras were grouped. The VALUE is a flag spelling and stays as it is
// (`--camera-mode folder`); what is translated is the sentence that says what
// it means, since that is the part somebody reads to check the choice.
SS_MSG(camera_mode_folder,
    EN("folder (one camera per sub-folder, split by resolution)"),
    JA("folder（サブフォルダごとに1台、解像度でさらに分割）"),
    ZH_HANS("folder（每个子文件夹一台相机，再按分辨率拆分）"),
    ZH_HANT("folder（每個子資料夾一台相機，再依解析度拆分）"),
    KO("folder(하위 폴더마다 카메라 하나, 해상도로 다시 분할)"),
    DE("folder (eine Kamera je Unterordner, nach Auflösung getrennt)"),
    FR("folder (une caméra par sous-dossier, séparées par résolution)"),
    ES("folder (una cámara por subcarpeta, separadas por resolución)"),
    PT("folder (uma câmera por subpasta, separadas por resolução)"),
    IT("folder (una fotocamera per sottocartella, divise per risoluzione)"),
    NL("folder (één camera per submap, gesplitst op resolutie)"),
    RU("folder (по одной камере на подпапку, с разделением по разрешению)"),
    TR("folder (her alt klasör için bir kamera, çözünürlüğe göre ayrılmış)"));

SS_MSG(camera_mode_image,
    EN("image (one camera per image)"),
    JA("image（画像ごとに1台）"),
    ZH_HANS("image（每张图像一台相机）"),
    ZH_HANT("image（每張影像一台相機）"),
    KO("image(이미지마다 카메라 하나)"),
    DE("image (eine Kamera je Bild)"),
    FR("image (une caméra par image)"),
    ES("image (una cámara por imagen)"),
    PT("image (uma câmera por imagem)"),
    IT("image (una fotocamera per immagine)"),
    NL("image (één camera per afbeelding)"),
    RU("image (по одной камере на изображение)"),
    TR("image (her görüntü için bir kamera)"));

SS_MSG(camera_mode_single,
    EN("single (one camera per distinct resolution, 2% tolerance)"),
    JA("single（解像度ごとに1台、許容差2%）"),
    ZH_HANS("single（每种分辨率一台相机，容差 2%）"),
    ZH_HANT("single（每種解析度一台相機，容差 2%）"),
    KO("single(해상도마다 카메라 하나, 허용 오차 2%)"),
    DE("single (eine Kamera je Auflösung, 2% Toleranz)"),
    FR("single (une caméra par résolution distincte, tolérance 2%)"),
    ES("single (una cámara por resolución distinta, tolerancia del 2%)"),
    PT("single (uma câmera por resolução distinta, tolerância de 2%)"),
    IT("single (una fotocamera per risoluzione distinta, tolleranza del 2%)"),
    NL("single (één camera per afzonderlijke resolutie, 2% tolerantie)"),
    RU("single (по одной камере на каждое разрешение, допуск 2%)"),
    TR("single (her ayrı çözünürlük için bir kamera, %2 tolerans)"));

// The detector's own per-image counts. Short, because there is one set of them
// per image and they sit under the extraction progress line.
SS_MSG(sift_raw,
    EN("Octaves: {0}   Raw keypoints: {1}"),
    JA("オクターブ: {0}   生の特徴点: {1}"),
    ZH_HANS("八度: {0}   原始关键点: {1}"),
    ZH_HANT("八度: {0}   原始關鍵點: {1}"),
    KO("옥타브: {0}   원시 키포인트: {1}"),
    DE("Oktaven: {0}   Rohe Merkmalspunkte: {1}"),
    FR("Octaves : {0}   Points bruts : {1}"),
    ES("Octavas: {0}   Puntos en bruto: {1}"),
    PT("Oitavas: {0}   Pontos brutos: {1}"),
    IT("Ottave: {0}   Punti grezzi: {1}"),
    NL("Octaven: {0}   Ruwe kenmerkpunten: {1}"),
    RU("Октав: {0}   Исходных точек: {1}"),
    TR("Oktav: {0}   Ham anahtar nokta: {1}"));

SS_MSG(sift_selected,
    EN("Oriented: {0}   Selected: {1} (scale at least {2})"),
    JA("方向付け: {0}   採用: {1}（スケール {2} 以上）"),
    ZH_HANS("已定向: {0}   选中: {1}（尺度不小于 {2}）"),
    ZH_HANT("已定向: {0}   選中: {1}（尺度不小於 {2}）"),
    KO("방향 지정: {0}   선택: {1}(스케일 {2} 이상)"),
    DE("Orientiert: {0}   Ausgewählt: {1} (Skala mindestens {2})"),
    FR("Orientés : {0}   Retenus : {1} (échelle au moins {2})"),
    ES("Orientados: {0}   Seleccionados: {1} (escala mínima {2})"),
    PT("Orientados: {0}   Selecionados: {1} (escala mínima {2})"),
    IT("Orientati: {0}   Selezionati: {1} (scala almeno {2})"),
    NL("Georiënteerd: {0}   Gekozen: {1} (schaal minstens {2})"),
    RU("Ориентировано: {0}   Отобрано: {1} (масштаб не меньше {2})"),
    TR("Yönlendirilen: {0}   Seçilen: {1} (ölçek en az {2})"));

SS_MSG(sift_features,
    EN("Features: {0}"),
    JA("特徴点: {0}"),
    ZH_HANS("特征点: {0}"),
    ZH_HANT("特徵點: {0}"),
    KO("특징점: {0}"),
    DE("Merkmale: {0}"),
    FR("Points : {0}"),
    ES("Puntos: {0}"),
    PT("Pontos: {0}"),
    IT("Punti: {0}"),
    NL("Kenmerken: {0}"),
    RU("Точек: {0}"),
    TR("Öznitelik: {0}"));

SS_MSG(sift_saturated_raw,
    EN("The raw keypoint list filled up ({0} found, room for {1}); raise max_raw_keypoints."),
    JA("生の特徴点リストが上限に達しました（{0} 検出、容量 {1}）。max_raw_keypoints を増やしてください。"),
    ZH_HANS("原始关键点列表已满（检出 {0}，容量 {1}）; 请调大 max_raw_keypoints。"),
    ZH_HANT("原始關鍵點清單已滿（偵測 {0}，容量 {1}）; 請調大 max_raw_keypoints。"),
    KO("원시 키포인트 목록이 가득 찼습니다({0} 개 검출, 용량 {1}). max_raw_keypoints 를 늘리세요."),
    DE("Die Liste roher Merkmalspunkte war voll ({0} gefunden, Platz für {1}); "
       "max_raw_keypoints erhöhen."),
    FR("La liste de points bruts est pleine ({0} trouvés, place pour {1}) ; "
       "augmentez max_raw_keypoints."),
    ES("La lista de puntos en bruto se llenó ({0} encontrados, cabida para {1}); "
       "aumente max_raw_keypoints."),
    PT("A lista de pontos brutos encheu ({0} encontrados, espaço para {1}); "
       "aumente max_raw_keypoints."),
    IT("L'elenco dei punti grezzi si è riempito ({0} trovati, spazio per {1}); "
       "aumenti max_raw_keypoints."),
    NL("De lijst met ruwe kenmerkpunten liep vol ({0} gevonden, plaats voor {1}); "
       "verhoog max_raw_keypoints."),
    RU("Список исходных точек переполнен (найдено {0}, место на {1}); "
       "увеличьте max_raw_keypoints."),
    TR("Ham anahtar nokta listesi doldu ({0} bulundu, {1} yer var); "
       "max_raw_keypoints değerini artırın."));

SS_MSG(sift_saturated_oriented,
    EN("The oriented keypoint list filled up ({0} found, room for {1})."),
    JA("方向付けした特徴点リストが上限に達しました（{0} 検出、容量 {1}）。"),
    ZH_HANS("已定向的关键点列表已满（检出 {0}，容量 {1}）。"),
    ZH_HANT("已定向的關鍵點清單已滿（偵測 {0}，容量 {1}）。"),
    KO("방향을 지정한 키포인트 목록이 가득 찼습니다({0} 개 검출, 용량 {1})."),
    DE("Die Liste orientierter Merkmalspunkte war voll ({0} gefunden, Platz für {1})."),
    FR("La liste de points orientés est pleine ({0} trouvés, place pour {1})."),
    ES("La lista de puntos orientados se llenó ({0} encontrados, cabida para {1})."),
    PT("A lista de pontos orientados encheu ({0} encontrados, espaço para {1})."),
    IT("L'elenco dei punti orientati si è riempito ({0} trovati, spazio per {1})."),
    NL("De lijst met georiënteerde kenmerkpunten liep vol ({0} gevonden, plaats voor {1})."),
    RU("Список ориентированных точек переполнен (найдено {0}, место на {1})."),
    TR("Yönlendirilmiş anahtar nokta listesi doldu ({0} bulundu, {1} yer var)."));


// ===========================================================================
// The rest of what a run prints
// ===========================================================================
// These were the last lines still writing their own printf. They come from the
// stages `auto` runs itself (feature reading, pair selection, verification) and
// from the standalone subcommands, which a person bisecting a failed capture
// runs one at a time.

SS_MSG(match_pairs_scored,
    EN("pairs scored: {0}/{1}"),
    JA("採点したペア: {0}/{1}"),
    ZH_HANS("已评分的像对：{0}/{1}"),
    ZH_HANT("已評分的影像對：{0}/{1}"),
    KO("점수를 매긴 쌍: {0}/{1}"),
    DE("bewertete Paare: {0}/{1}"),
    FR("paires notées : {0}/{1}"),
    ES("pares puntuados: {0}/{1}"),
    PT("pares pontuados: {0}/{1}"),
    IT("coppie valutate: {0}/{1}"),
    NL("beoordeelde paren: {0}/{1}"),
    RU("оценено пар: {0}/{1}"),
    TR("puanlanan çift: {0}/{1}"));

SS_MSG(match_prefilter_kept,
    EN("pair selection kept: {0}/{1}; top features: {2}, neighbours: {3} ({4})"),
    JA("ペア選択で残した数: {0}/{1}、上位特徴点: {2}、近傍: {3}（{4}）"),
    ZH_HANS("像对筛选保留：{0}/{1}；取前 {2} 个特征，近邻 {3}（{4}）"),
    ZH_HANT("影像對篩選保留：{0}/{1}；取前 {2} 個特徵，近鄰 {3}（{4}）"),
    KO("쌍 선택으로 남긴 수: {0}/{1}; 상위 특징점: {2}, 이웃: {3}({4})"),
    DE("Paarauswahl behielt: {0}/{1}; beste Merkmale: {2}, Nachbarn: {3} ({4})"),
    FR("la sélection de paires a gardé : {0}/{1} ; meilleurs points : {2}, "
       "voisins : {3} ({4})"),
    ES("la selección de pares conservó: {0}/{1}; mejores rasgos: {2}, "
       "vecinos: {3} ({4})"),
    PT("a seleção de pares manteve: {0}/{1}; melhores traços: {2}, "
       "vizinhos: {3} ({4})"),
    IT("la selezione delle coppie ha tenuto: {0}/{1}; migliori punti: {2}, "
       "vicini: {3} ({4})"),
    NL("paarselectie hield: {0}/{1}; beste kenmerken: {2}, buren: {3} ({4})"),
    RU("отбор пар оставил: {0}/{1}; лучших признаков: {2}, соседей: {3} ({4})"),
    TR("çift seçimi tuttu: {0}/{1}; en iyi öznitelik: {2}, komşu: {3} ({4})"));

SS_MSG(match_rig_pairs_added,
    EN("rig-mates of verified pairs kept: {0}/{1} (from {2} pairs with enough "
       "inliers). --no-rig-pairs turns this off."),
    JA("検証済みペアのリグ仲間で残ったペア: {0}/{1}（十分なインライアを持つ {2} ペア"
       "から）。--no-rig-pairs で無効にできます。"),
    ZH_HANS("已验证像对的装置同伴保留：{0}/{1}（来自 {2} 个内点足够的像对）。"
            "用 --no-rig-pairs 可关闭。"),
    ZH_HANT("已驗證影像對的裝置同伴保留：{0}/{1}（來自 {2} 個內點足夠的影像對）。"
            "用 --no-rig-pairs 可關閉。"),
    KO("검증된 쌍의 리그 짝 유지: {0}/{1}(내부점이 충분한 {2} 쌍에서). "
       "--no-rig-pairs 로 끌 수 있습니다."),
    DE("Rig-Partner geprüfter Paare behalten: {0}/{1} (aus {2} Paaren mit "
       "genug Inliern). --no-rig-pairs schaltet das ab."),
    FR("partenaires de rig des paires vérifiées gardés : {0}/{1} (issus de {2} "
       "paires ayant assez d'inliers). --no-rig-pairs désactive cela."),
    ES("compañeros de rig de pares verificados conservados: {0}/{1} (de {2} "
       "pares con suficientes inliers). --no-rig-pairs lo desactiva."),
    PT("parceiros de rig de pares verificados mantidos: {0}/{1} (de {2} pares "
       "com inliers suficientes). --no-rig-pairs desliga isso."),
    IT("compagni di rig di coppie verificate tenuti: {0}/{1} (da {2} coppie con "
       "abbastanza inlier). --no-rig-pairs lo disattiva."),
    NL("rigpartners van geverifieerde paren behouden: {0}/{1} (uit {2} paren met "
       "genoeg inliers). --no-rig-pairs zet dit uit."),
    RU("напарников по ригу у проверенных пар оставлено: {0}/{1} (из {2} пар с "
       "достаточным числом инлайеров). --no-rig-pairs это отключает."),
    TR("doğrulanmış çiftlerin düzenek eşlerinden tutulan: {0}/{1} (yeterli "
       "içleyeni olan {2} çiftten). --no-rig-pairs bunu kapatır."));

SS_MSG(match_loop_closure_added,
    EN("loop closure added pairs: {0}, on top of sequential pairs: {1} "
       "(selected: {2}, {3}). --no-loop-closure turns this off."),
    JA("ループ閉じ込みで追加したペア: {0}、逐次ペア: {1}（選択: {2}、{3}）。"
       "--no-loop-closure で無効にできます。"),
    ZH_HANS("回环闭合新增的像对：{0}，此外还有顺序像对：{1}（选出：{2}，{3}）。"
            "用 --no-loop-closure 可关闭。"),
    ZH_HANT("迴環閉合新增的影像對：{0}，此外還有順序影像對：{1}（選出：{2}，{3}）。"
            "用 --no-loop-closure 可關閉。"),
    KO("루프 클로저로 더한 쌍: {0}, 순차 쌍: {1}(선택: {2}, {3}). "
       "--no-loop-closure 로 끌 수 있습니다."),
    DE("Schleifenschluss ergänzte Paare: {0}, zu sequenziellen Paaren: {1} "
       "(ausgewählt: {2}, {3}). --no-loop-closure schaltet das ab."),
    FR("la fermeture de boucle a ajouté des paires : {0}, en plus des paires "
       "séquentielles : {1} (sélectionnées : {2}, {3}). --no-loop-closure "
       "désactive cela."),
    ES("el cierre de bucle añadió pares: {0}, además de los pares "
       "secuenciales: {1} (seleccionados: {2}, {3}). --no-loop-closure lo "
       "desactiva."),
    PT("o fechamento de laço acrescentou pares: {0}, além dos pares "
       "sequenciais: {1} (selecionados: {2}, {3}). --no-loop-closure desliga "
       "isso."),
    IT("la chiusura d'anello ha aggiunto coppie: {0}, oltre alle coppie "
       "sequenziali: {1} (selezionate: {2}, {3}). --no-loop-closure lo "
       "disattiva."),
    NL("lussluiting voegde paren toe: {0}, boven op sequentiële paren: {1} "
       "(geselecteerd: {2}, {3}). --no-loop-closure zet dit uit."),
    RU("замыкание петли добавило пар: {0}, к последовательным парам: {1} "
       "(отобрано: {2}, {3}). --no-loop-closure это отключает."),
    TR("döngü kapatma eklenen çift: {0}, sıralı çiftlere ek olarak: {1} "
       "(seçilen: {2}, {3}). --no-loop-closure bunu kapatır."));

SS_MSG(match_prefilter_params,
    EN("pair selection -- top features: {0}, neighbours: {1}"),
    JA("ペア選択 -- 上位特徴点: {0}、近傍: {1}"),
    ZH_HANS("像对筛选 —— 取前 {0} 个特征，近邻 {1}"),
    ZH_HANT("影像對篩選 —— 取前 {0} 個特徵，近鄰 {1}"),
    KO("쌍 선택 -- 상위 특징점: {0}, 이웃: {1}"),
    DE("Paarauswahl -- beste Merkmale: {0}, Nachbarn: {1}"),
    FR("sélection de paires -- meilleurs points : {0}, voisins : {1}"),
    ES("selección de pares: mejores rasgos: {0}, vecinos: {1}"),
    PT("seleção de pares -- melhores traços: {0}, vizinhos: {1}"),
    IT("selezione delle coppie -- migliori punti: {0}, vicini: {1}"),
    NL("paarselectie -- beste kenmerken: {0}, buren: {1}"),
    RU("отбор пар -- лучших признаков: {0}, соседей: {1}"),
    TR("çift seçimi -- en iyi öznitelik: {0}, komşu: {1}"));

// The matcher's name is an identifier (`lightglue`), so it stays as it is.
SS_MSG(match_flexglue_no_image,
    EN("FlexGlue reads the images while it matches, and {0} has none under {1}."),
    JA("FlexGlue はマッチング中に画像を読みますが、{1} に {0} の画像がありません。"),
    ZH_HANS("FlexGlue 在匹配时读取图像，但 {1} 下没有 {0} 的图像。"),
    ZH_HANT("FlexGlue 在匹配時讀取影像，但 {1} 下沒有 {0} 的影像。"),
    KO("FlexGlue 는 매칭하면서 이미지를 읽는데, {1} 아래에 {0} 의 이미지가 없습니다."),
    DE("FlexGlue liest beim Zuordnen die Bilder, und unter {1} gibt es keines für {0}."),
    FR("FlexGlue lit les images pendant l'appariement, et {1} n'en contient aucune pour {0}."),
    ES("FlexGlue lee las imágenes mientras empareja, y en {1} no hay ninguna para {0}."),
    PT("O FlexGlue lê as imagens enquanto emparelha, e em {1} não há nenhuma para {0}."),
    IT("FlexGlue legge le immagini mentre abbina, e sotto {1} non ce n'è nessuna per {0}."),
    NL("FlexGlue leest de beelden tijdens het matchen, en onder {1} is er geen voor {0}."),
    RU("FlexGlue читает изображения при сопоставлении, а в {1} нет изображения для {0}."),
    TR("FlexGlue eşleştirirken görüntüleri okur ve {1} altında {0} için görüntü yok."));

SS_MSG(match_flexglue_summary,
    EN("FlexGlue: {0} of {1} pairs below covisibility {2}, {3} stopped early; "
       "{4} s per pair, {5} s per image described"),
    JA("FlexGlue: {1} ペア中 {0} ペアが共視性 {2} 未満、{3} ペアが早期停止。"
       "1 ペア {4} 秒、1 画像の記述 {5} 秒"),
    ZH_HANS("FlexGlue：{1} 个像对中 {0} 个共视度低于 {2}，{3} 个提前停止；"
            "每对 {4} 秒，每张图像描述 {5} 秒"),
    ZH_HANT("FlexGlue：{1} 個影像對中 {0} 個共視度低於 {2}，{3} 個提前停止；"
            "每對 {4} 秒，每張影像描述 {5} 秒"),
    KO("FlexGlue: {1}쌍 중 {0}쌍이 공시성 {2} 미만, {3}쌍 조기 중단; "
       "쌍당 {4}초, 이미지당 기술 {5}초"),
    DE("FlexGlue: {0} von {1} Paaren unter Kovisibilität {2}, {3} früh beendet; "
       "{4} s je Paar, {5} s je beschriebenem Bild"),
    FR("FlexGlue : {0} paires sur {1} sous la covisibilité {2}, {3} arrêtées tôt ; "
       "{4} s par paire, {5} s par image décrite"),
    ES("FlexGlue: {0} de {1} pares bajo la covisibilidad {2}, {3} detenidos antes; "
       "{4} s por par, {5} s por imagen descrita"),
    PT("FlexGlue: {0} de {1} pares abaixo da covisibilidade {2}, {3} parados cedo; "
       "{4} s por par, {5} s por imagem descrita"),
    IT("FlexGlue: {0} coppie su {1} sotto la covisibilità {2}, {3} fermate prima; "
       "{4} s per coppia, {5} s per immagine descritta"),
    NL("FlexGlue: {0} van {1} paren onder covisibiliteit {2}, {3} vroeg gestopt; "
       "{4} s per paar, {5} s per beschreven beeld"),
    RU("FlexGlue: {0} из {1} пар ниже совместной видимости {2}, {3} остановлены рано; "
       "{4} с на пару, {5} с на описание изображения"),
    TR("FlexGlue: {1} çiftten {0} tanesi {2} ortak görünürlüğün altında, {3} tanesi erken durdu; "
       "çift başına {4} sn, betimlenen görüntü başına {5} sn"));

SS_MSG(match_matcher_name,
    EN("matcher: {0}"),
    JA("マッチャー: {0}"),
    ZH_HANS("匹配器：{0}"),
    ZH_HANT("匹配器：{0}"),
    KO("매처: {0}"),
    DE("Matcher: {0}"),
    FR("apparieur : {0}"),
    ES("emparejador: {0}"),
    PT("emparelhador: {0}"),
    IT("abbinatore: {0}"),
    NL("matcher: {0}"),
    RU("сопоставитель: {0}"),
    TR("eşleştirici: {0}"));

SS_MSG(focal_epipolar_search,
    EN("epipolar focal search: {0}"),
    JA("エピポーラによる焦点距離探索: {0}"),
    ZH_HANS("对极几何焦距搜索：{0}"),
    ZH_HANT("對極幾何焦距搜尋：{0}"),
    KO("에피폴라 초점 거리 탐색: {0}"),
    DE("epipolare Brennweitensuche: {0}"),
    FR("recherche épipolaire de focale : {0}"),
    ES("búsqueda epipolar de la focal: {0}"),
    PT("busca epipolar da focal: {0}"),
    IT("ricerca epipolare della focale: {0}"),
    NL("epipolaire brandpuntszoektocht: {0}"),
    RU("эпиполярный поиск фокуса: {0}"),
    TR("epipolar odak arayışı: {0}"));

// {2} is a list the caller built ("cam 0: 520.4, cam 1: 519.8"): identifiers
// and numbers, so it is passed through as it is.
SS_MSG(match_bearings,
    EN("calibrated verification on bearings ({0}, {1} MB); focal lengths: {2}"),
    JA("方位ベクトルでの校正済み検証（{0}、{1} MB）、焦点距離: {2}"),
    ZH_HANS("在方向向量上做标定后验证（{0}，{1} MB）；焦距：{2}"),
    ZH_HANT("在方向向量上做標定後驗證（{0}，{1} MB）；焦距：{2}"),
    KO("방향 벡터에서 보정된 검증({0}, {1} MB); 초점 거리: {2}"),
    DE("kalibrierte Prüfung auf Richtungsvektoren ({0}, {1} MB); "
       "Brennweiten: {2}"),
    FR("vérification calibrée sur les directions ({0}, {1} Mo) ; "
       "focales : {2}"),
    ES("verificación calibrada sobre las direcciones ({0}, {1} MB); "
       "focales: {2}"),
    PT("verificação calibrada sobre as direções ({0}, {1} MB); focais: {2}"),
    IT("verifica calibrata sulle direzioni ({0}, {1} MB); focali: {2}"),
    NL("gekalibreerde verificatie op richtingen ({0}, {1} MB); "
       "brandpuntsafstanden: {2}"),
    RU("калиброванная проверка по направлениям ({0}, {1} МБ); "
       "фокусные расстояния: {2}"),
    TR("yön vektörlerinde kalibre doğrulama ({0}, {1} MB); odak "
       "uzaklıkları: {2}"));

SS_MSG(match_no_mask_for,
    EN("no mask for {0} in {1}"),
    JA("{1} に {0} のマスクがありません"),
    ZH_HANS("{1} 中没有 {0} 的掩码"),
    ZH_HANT("{1} 中沒有 {0} 的遮罩"),
    KO("{1} 에 {0} 의 마스크가 없습니다"),
    DE("keine Maske für {0} in {1}"),
    FR("aucun masque pour {0} dans {1}"),
    ES("no hay máscara de {0} en {1}"),
    PT("não há máscara de {0} em {1}"),
    IT("nessuna maschera per {0} in {1}"),
    NL("geen masker voor {0} in {1}"),
    RU("в {1} нет маски для {0}"),
    TR("{1} içinde {0} için maske yok"));

SS_MSG(extract_to_gray,
    EN("{0} -> {1}x{2} greyscale"),
    JA("{0} -> {1}x{2} のグレースケール"),
    ZH_HANS("{0} -> {1}x{2} 灰度"),
    ZH_HANT("{0} -> {1}x{2} 灰階"),
    KO("{0} -> {1}x{2} 회색조"),
    DE("{0} -> {1}x{2} Graustufen"),
    FR("{0} -> niveaux de gris {1}x{2}"),
    ES("{0} -> escala de grises de {1}x{2}"),
    PT("{0} -> tons de cinza {1}x{2}"),
    IT("{0} -> scala di grigi {1}x{2}"),
    NL("{0} -> grijswaarden {1}x{2}"),
    RU("{0} -> оттенки серого {1}x{2}"),
    TR("{0} -> {1}x{2} gri tonlama"));

SS_MSG(wrote_file,
    EN("wrote {0}"),
    JA("{0} を書き出しました"),
    ZH_HANS("已写出 {0}"),
    ZH_HANT("已寫出 {0}"),
    KO("{0} 을(를) 저장했습니다"),
    DE("{0} geschrieben"),
    FR("{0} écrit"),
    ES("se escribió {0}"),
    PT("{0} escrito"),
    IT("scritto {0}"),
    NL("{0} geschreven"),
    RU("записано {0}"),
    TR("{0} yazıldı"));

SS_MSG(extract_dir_done,
    EN("done -- images: {0}, features: {1}"),
    JA("完了 -- 画像: {0}、特徴点: {1}"),
    ZH_HANS("完成 —— 图像：{0}，特征点：{1}"),
    ZH_HANT("完成 —— 影像：{0}，特徵點：{1}"),
    KO("완료 -- 이미지: {0}, 특징점: {1}"),
    DE("fertig -- Bilder: {0}, Merkmale: {1}"),
    FR("terminé -- images : {0}, points : {1}"),
    ES("listo: imágenes: {0}, rasgos: {1}"),
    PT("pronto -- imagens: {0}, traços: {1}"),
    IT("fatto -- immagini: {0}, punti: {1}"),
    NL("klaar -- beelden: {0}, kenmerken: {1}"),
    RU("готово -- изображения: {0}, признаки: {1}"),
    TR("bitti -- görüntü: {0}, öznitelik: {1}"));

SS_MSG(extract_dir_masked,
    EN("masked out: {0}, over masked images: {1}"),
    JA("マスクで除外: {0}、マスク付き画像: {1}"),
    ZH_HANS("被掩码剔除：{0}，涉及带掩码图像：{1}"),
    ZH_HANT("被遮罩剔除：{0}，涉及帶遮罩影像：{1}"),
    KO("마스크로 걸러낸 수: {0}, 마스크가 있는 이미지: {1}"),
    DE("ausmaskiert: {0}, über maskierte Bilder: {1}"),
    FR("écartés par les masques : {0}, sur des images masquées : {1}"),
    ES("descartados por las máscaras: {0}, en imágenes enmascaradas: {1}"),
    PT("descartados pelas máscaras: {0}, em imagens mascaradas: {1}"),
    IT("scartati dalle maschere: {0}, su immagini mascherate: {1}"),
    NL("weggemaskeerd: {0}, over gemaskeerde beelden: {1}"),
    RU("отсечено масками: {0}, по замаскированным изображениям: {1}"),
    TR("maskeyle elenen: {0}, maskeli görüntüde: {1}"));

SS_MSG(extract_dir_failed,
    EN("failed to decode: {0}, unreadable headers: {1}"),
    JA("デコードに失敗: {0}、ヘッダーを読めなかった数: {1}"),
    ZH_HANS("解码失败：{0}，文件头无法读取：{1}"),
    ZH_HANT("解碼失敗：{0}，檔頭無法讀取：{1}"),
    KO("디코딩 실패: {0}, 헤더를 읽지 못한 수: {1}"),
    DE("nicht dekodierbar: {0}, unlesbare Kopfdaten: {1}"),
    FR("échecs de décodage : {0}, en-têtes illisibles : {1}"),
    ES("fallos al descodificar: {0}, cabeceras ilegibles: {1}"),
    PT("falhas ao decodificar: {0}, cabeçalhos ilegíveis: {1}"),
    IT("errori di decodifica: {0}, intestazioni illeggibili: {1}"),
    NL("mislukte decoderingen: {0}, onleesbare kopteksten: {1}"),
    RU("не удалось декодировать: {0}, нечитаемых заголовков: {1}"),
    TR("çözülemeyen: {0}, okunamayan başlık: {1}"));

SS_MSG(extract_one_done,
    EN("features: {0}, dimension: {1}, image: {2}x{3}"),
    JA("特徴点: {0}、次元: {1}、画像: {2}x{3}"),
    ZH_HANS("特征点：{0}，维度：{1}，图像：{2}x{3}"),
    ZH_HANT("特徵點：{0}，維度：{1}，影像：{2}x{3}"),
    KO("특징점: {0}, 차원: {1}, 이미지: {2}x{3}"),
    DE("Merkmale: {0}, Dimension: {1}, Bild: {2}x{3}"),
    FR("points : {0}, dimension : {1}, image : {2}x{3}"),
    ES("rasgos: {0}, dimensión: {1}, imagen: {2}x{3}"),
    PT("traços: {0}, dimensão: {1}, imagem: {2}x{3}"),
    IT("punti: {0}, dimensione: {1}, immagine: {2}x{3}"),
    NL("kenmerken: {0}, dimensie: {1}, beeld: {2}x{3}"),
    RU("признаки: {0}, размерность: {1}, изображение: {2}x{3}"),
    TR("öznitelik: {0}, boyut: {1}, görüntü: {2}x{3}"));

SS_MSG(extract_one_exif_focal,
    EN("EXIF focal length: {0} px"),
    JA("EXIF の焦点距離: {0} px"),
    ZH_HANS("EXIF 焦距：{0} px"),
    ZH_HANT("EXIF 焦距：{0} px"),
    KO("EXIF 초점 거리: {0} px"),
    DE("EXIF-Brennweite: {0} px"),
    FR("focale EXIF : {0} px"),
    ES("focal EXIF: {0} px"),
    PT("focal EXIF: {0} px"),
    IT("focale EXIF: {0} px"),
    NL("EXIF-brandpuntsafstand: {0} px"),
    RU("фокусное расстояние из EXIF: {0} px"),
    TR("EXIF odak uzaklığı: {0} px"));

SS_MSG(extract_one_mask,
    EN("mask: {0}x{1}, masked out: {2}"),
    JA("マスク: {0}x{1}、除外: {2}"),
    ZH_HANS("掩码：{0}x{1}，剔除：{2}"),
    ZH_HANT("遮罩：{0}x{1}，剔除：{2}"),
    KO("마스크: {0}x{1}, 걸러낸 수: {2}"),
    DE("Maske: {0}x{1}, ausmaskiert: {2}"),
    FR("masque : {0}x{1}, écartés : {2}"),
    ES("máscara: {0}x{1}, descartados: {2}"),
    PT("máscara: {0}x{1}, descartados: {2}"),
    IT("maschera: {0}x{1}, scartati: {2}"),
    NL("masker: {0}x{1}, weggemaskeerd: {2}"),
    RU("маска: {0}x{1}, отсечено: {2}"),
    TR("maske: {0}x{1}, elenen: {2}"));

SS_MSG(match_done_inliers,
    EN("matched pairs with at least one inlier: {0}/{1}; inlier matches: {2} of "
       "{3} putative"),
    JA("インライアが 1 つ以上あるペア: {0}/{1}、インライアの対応: 候補 {3} 件中 {2} 件"),
    ZH_HANS("至少含一个内点的像对：{0}/{1}；内点匹配：{3} 个候选中的 {2} 个"),
    ZH_HANT("至少含一個內點的影像對：{0}/{1}；內點匹配：{3} 個候選中的 {2} 個"),
    KO("내부점이 하나 이상인 쌍: {0}/{1}; 내부점 대응: 후보 {3}건 중 {2}건"),
    DE("Paare mit mindestens einem Inlier: {0}/{1}; Inlier-Zuordnungen: {2} von "
       "{3} mutmaßlichen"),
    FR("paires avec au moins un inlier : {0}/{1} ; appariements inliers : {2} "
       "sur {3} présumés"),
    ES("pares con al menos un inlier: {0}/{1}; emparejamientos inliers: {2} de "
       "{3} supuestos"),
    PT("pares com ao menos um inlier: {0}/{1}; correspondências inliers: {2} de "
       "{3} supostas"),
    IT("coppie con almeno un inlier: {0}/{1}; corrispondenze inlier: {2} su {3} "
       "presunte"),
    NL("paren met minstens één inlier: {0}/{1}; inlier-overeenkomsten: {2} van "
       "{3} vermoede"),
    RU("пар хотя бы с одним инлайером: {0}/{1}; инлайерных соответствий: {2} из "
       "{3} предполагаемых"),
    TR("en az bir içleyeni olan çift: {0}/{1}; içleyen eşleşme: {3} adaydan {2} "
       "tanesi"));

SS_MSG(match_done_raw,
    EN("matched pairs with at least one match: {0}/{1}; matches: {2}"),
    JA("対応が 1 つ以上あるペア: {0}/{1}、対応の総数: {2}"),
    ZH_HANS("至少含一个匹配的像对：{0}/{1}；匹配总数：{2}"),
    ZH_HANT("至少含一個匹配的影像對：{0}/{1}；匹配總數：{2}"),
    KO("대응이 하나 이상인 쌍: {0}/{1}; 대응 총수: {2}"),
    DE("Paare mit mindestens einer Zuordnung: {0}/{1}; Zuordnungen: {2}"),
    FR("paires avec au moins un appariement : {0}/{1} ; appariements : {2}"),
    ES("pares con al menos un emparejamiento: {0}/{1}; emparejamientos: {2}"),
    PT("pares com ao menos uma correspondência: {0}/{1}; correspondências: {2}"),
    IT("coppie con almeno una corrispondenza: {0}/{1}; corrispondenze: {2}"),
    NL("paren met minstens één overeenkomst: {0}/{1}; overeenkomsten: {2}"),
    RU("пар хотя бы с одним соответствием: {0}/{1}; соответствий: {2}"),
    TR("en az bir eşleşmesi olan çift: {0}/{1}; eşleşme: {2}"));

SS_MSG(map_read_model,
    EN("read {0} -- images: {1}, points: {2}"),
    JA("{0} を読み込みました -- 画像: {1}、点: {2}"),
    ZH_HANS("已读取 {0} —— 图像：{1}，点：{2}"),
    ZH_HANT("已讀取 {0} —— 影像：{1}，點：{2}"),
    KO("{0} 을(를) 읽었습니다 -- 이미지: {1}, 점: {2}"),
    DE("{0} gelesen -- Bilder: {1}, Punkte: {2}"),
    FR("{0} lu -- images : {1}, points : {2}"),
    ES("se leyó {0}: imágenes: {1}, puntos: {2}"),
    PT("{0} lido -- imagens: {1}, pontos: {2}"),
    IT("letto {0} -- immagini: {1}, punti: {2}"),
    NL("{0} gelezen -- beelden: {1}, punten: {2}"),
    RU("прочитано {0} -- изображения: {1}, точки: {2}"),
    TR("{0} okundu -- görüntü: {1}, nokta: {2}"));

SS_MSG(map_not_a_directory,
    EN("{0} is not a directory"),
    JA("{0} はディレクトリではありません"),
    ZH_HANS("{0} 不是目录"),
    ZH_HANT("{0} 不是目錄"),
    KO("{0} 은(는) 디렉터리가 아닙니다"),
    DE("{0} ist kein Verzeichnis"),
    FR("{0} n'est pas un dossier"),
    ES("{0} no es un directorio"),
    PT("{0} não é um diretório"),
    IT("{0} non è una cartella"),
    NL("{0} is geen map"),
    RU("{0} -- не каталог"),
    TR("{0} bir dizin değil"));

SS_MSG(map_no_model_in,
    EN("{0} holds no model: no cameras.bin and no numbered sub-model"),
    JA("{0} にモデルがありません。cameras.bin も番号付きサブモデルもありません"),
    ZH_HANS("{0} 中没有模型：既没有 cameras.bin，也没有编号的子模型"),
    ZH_HANT("{0} 中沒有模型：既沒有 cameras.bin，也沒有編號的子模型"),
    KO("{0} 에 모델이 없습니다: cameras.bin 도 번호가 붙은 하위 모델도 없습니다"),
    DE("{0} enthält kein Modell: weder cameras.bin noch ein nummeriertes "
       "Untermodell"),
    FR("{0} ne contient aucun modèle : ni cameras.bin ni sous-modèle numéroté"),
    ES("{0} no contiene ningún modelo: ni cameras.bin ni submodelo numerado"),
    PT("{0} não contém nenhum modelo: nem cameras.bin nem submodelo numerado"),
    IT("{0} non contiene alcun modello: né cameras.bin né un sottomodello "
       "numerato"),
    NL("{0} bevat geen model: geen cameras.bin en geen genummerd submodel"),
    RU("в {0} нет модели: ни cameras.bin, ни пронумерованной подмодели"),
    TR("{0} bir model içermiyor: ne cameras.bin ne de numaralı bir alt model"));

SS_MSG(map_cannot_read,
    EN("cannot read {0}: {1}"),
    JA("{0} を読めません: {1}"),
    ZH_HANS("无法读取 {0}：{1}"),
    ZH_HANT("無法讀取 {0}：{1}"),
    KO("{0} 을(를) 읽을 수 없습니다: {1}"),
    DE("{0} kann nicht gelesen werden: {1}"),
    FR("impossible de lire {0} : {1}"),
    ES("no se puede leer {0}: {1}"),
    PT("não é possível ler {0}: {1}"),
    IT("non è possibile leggere {0}: {1}"),
    NL("{0} kan niet gelezen worden: {1}"),
    RU("не удаётся прочитать {0}: {1}"),
    TR("{0} okunamıyor: {1}"));

SS_MSG(map_resumed,
    EN("resumed models: {0}, covering images: {1}/{2}"),
    JA("再開したモデル: {0}、対象画像: {1}/{2}"),
    ZH_HANS("恢复的模型：{0}，覆盖图像：{1}/{2}"),
    ZH_HANT("恢復的模型：{0}，涵蓋影像：{1}/{2}"),
    KO("이어받은 모델: {0}, 포함 이미지: {1}/{2}"),
    DE("wieder aufgenommene Modelle: {0}, erfasste Bilder: {1}/{2}"),
    FR("modèles repris : {0}, images couvertes : {1}/{2}"),
    ES("modelos retomados: {0}, imágenes cubiertas: {1}/{2}"),
    PT("modelos retomados: {0}, imagens cobertas: {1}/{2}"),
    IT("modelli ripresi: {0}, immagini coperte: {1}/{2}"),
    NL("hervatte modellen: {0}, gedekte beelden: {1}/{2}"),
    RU("возобновлено моделей: {0}, охвачено изображений: {1}/{2}"),
    TR("sürdürülen model: {0}, kapsanan görüntü: {1}/{2}"));

SS_MSG(map_global_start,
    EN("estimating the global view graph and positions"),
    JA("グローバルな視点グラフと位置を推定中"),
    ZH_HANS("正在估计全局视图图和位置"),
    ZH_HANT("正在估計全域視圖圖和位置"),
    KO("전역 뷰 그래프와 위치 추정 중"),
    DE("globaler Sichtgraph und Positionen werden geschätzt"),
    FR("estimation du graphe de vues global et des positions"),
    ES("estimando el grafo global de vistas y las posiciones"),
    PT("estimando o grafo global de vistas e as posições"),
    IT("stima del grafo globale delle viste e delle posizioni"),
    NL("globale zichtgraaf en posities worden geschat"),
    RU("оценка глобального графа видов и положений"),
    TR("genel görüş çizgesi ve konumlar hesaplanıyor"));

SS_MSG(map_global_rotation_unconverged,
    EN("global rotation averaging reached its iteration limit"),
    JA("グローバル回転平均が反復上限に達しました"),
    ZH_HANS("全局旋转平均已达到迭代次数上限"),
    ZH_HANT("全域旋轉平均已達到迭代次數上限"),
    KO("전역 회전 평균이 반복 횟수 제한에 도달했습니다"),
    DE("die globale Rotationsmittelung hat das Iterationslimit erreicht"),
    FR("la moyenne globale des rotations a atteint la limite d'itérations"),
    ES("el promedio global de rotaciones alcanzó el límite de iteraciones"),
    PT("a média global de rotações atingiu o limite de iterações"),
    IT("la media globale delle rotazioni ha raggiunto il limite di iterazioni"),
    NL("de globale rotatiemiddeling heeft de iteratielimiet bereikt"),
    RU("усреднение глобальных вращений достигло предела итераций"),
    TR("genel dönme ortalaması yineleme sınırına ulaştı"));

SS_MSG(map_global_initial,
    EN("global initialization: edges {0}, tracks {1}, conflicts {2}, models {3}"),
    JA("グローバル初期化: エッジ {0}、トラック {1}、競合 {2}、モデル {3}"),
    ZH_HANS("全局初始化：边 {0}，轨迹 {1}，冲突 {2}，模型 {3}"),
    ZH_HANT("全域初始化：邊 {0}，軌跡 {1}，衝突 {2}，模型 {3}"),
    KO("전역 초기화: 에지 {0}, 트랙 {1}, 충돌 {2}, 모델 {3}"),
    DE("globale Initialisierung: Kanten {0}, Tracks {1}, Konflikte {2}, Modelle {3}"),
    FR("initialisation globale : liens {0}, pistes {1}, conflits {2}, modèles {3}"),
    ES("inicialización global: aristas {0}, pistas {1}, conflictos {2}, modelos {3}"),
    PT("inicialização global: arestas {0}, trilhas {1}, conflitos {2}, modelos {3}"),
    IT("inizializzazione globale: archi {0}, tracce {1}, conflitti {2}, modelli {3}"),
    NL("globale initialisatie: verbindingen {0}, sporen {1}, conflicten {2}, modellen {3}"),
    RU("глобальная инициализация: рёбер {0}, треков {1}, конфликтов {2}, моделей {3}"),
    TR("genel başlatma: kenar {0}, iz {1}, çakışma {2}, model {3}"));

SS_MSG(map_global_yields,
    EN("global mapper: the rotation average contradicts the camera track along most of its path (look-alike pairs); building on the track's chunks instead"),
    JA("グローバルマッパー: 回転平均がカメラ軌跡の大部分と矛盾しています (似た見た目のペア)。軌跡の区間から構築します"),
    ZH_HANS("全局建图：旋转平均与相机轨迹的大部分路径矛盾（相似外观的像对），改为基于轨迹分段建图"),
    ZH_HANT("全域建圖：旋轉平均與相機軌跡的大部分路徑矛盾（相似外觀的影像對），改為基於軌跡分段建圖"),
    KO("전역 매퍼: 회전 평균이 카메라 궤적의 대부분과 모순됩니다(닮은 쌍). 궤적 구간을 바탕으로 구축합니다"),
    DE("Globaler Mapper: Der Rotationsmittelwert widerspricht der Kamerabahn auf dem größten Teil des Pfads (gleich aussehende Paare); es wird auf den Bahnabschnitten aufgebaut"),
    FR("mappeur global : la moyenne des rotations contredit la trajectoire sur l'essentiel du parcours (paires semblables) ; construction à partir de ses tronçons"),
    ES("mapeador global: el promedio de rotaciones contradice la trayectoria de cámara en la mayor parte del recorrido (pares parecidos); se construye sobre los tramos de la trayectoria"),
    PT("mapeador global: a média de rotações contradiz a trajetória da câmera na maior parte do percurso (pares parecidos); construindo sobre os trechos da trajetória"),
    IT("mappatore globale: la media delle rotazioni contraddice la traiettoria della camera su gran parte del percorso (coppie simili); si costruisce sui tratti della traiettoria"),
    NL("globale mapper: het rotatiegemiddelde spreekt het camerapad over het grootste deel tegen (gelijkende paren); er wordt op de stukken van het pad gebouwd"),
    RU("глобальный маппер: усреднение вращений противоречит траектории камеры на большей части пути (похожие пары); построение идёт от участков траектории"),
    TR("genel haritalayıcı: dönüş ortalaması kamera iziyle yolun çoğunda çelişiyor (benzer çiftler); izin parçaları üzerine kuruluyor"));

SS_MSG(map_global_paths,
    EN("camera track: {0} stretch(es) of the path gave {1} of {2} cameras the place the global solve starts from"),
    JA("カメラ軌跡: 経路の {0} 区間が、{2} 台中 {1} 台のカメラにグローバル解の初期位置を与えました"),
    ZH_HANS("相机轨迹：{0} 段路径为 {2} 个相机中的 {1} 个提供了全局求解的初始位置"),
    ZH_HANT("相機軌跡：{0} 段路徑為 {2} 個相機中的 {1} 個提供了全域求解的初始位置"),
    KO("카메라 궤적: 경로 {0}개 구간이 카메라 {2}대 중 {1}대에 전역 해의 시작 위치를 주었습니다"),
    DE("Kamerabahn: {0} Abschnitt(e) des Pfads gaben {1} von {2} Kameras den Startort der globalen Lösung"),
    FR("trajectoire caméra : {0} tronçon(s) du parcours ont donné à {1} caméras sur {2} leur position de départ pour la résolution globale"),
    ES("trayectoria de cámara: {0} tramo(s) del recorrido dieron a {1} de {2} cámaras su posición inicial para la solución global"),
    PT("trajetória da câmera: {0} trecho(s) do percurso deram a {1} de {2} câmeras a posição inicial da solução global"),
    IT("traiettoria della camera: {0} tratto/i del percorso hanno dato a {1} camere su {2} la posizione iniziale della soluzione globale"),
    NL("camerapad: {0} stuk(ken) van het pad gaven {1} van {2} camera's de startplaats van de globale oplossing"),
    RU("траектория камеры: {0} участок(-ов) пути дали {1} из {2} камер начальное положение для глобального решения"),
    TR("kamera izi: yolun {0} parçası, {2} kameradan {1} tanesine genel çözümün başlangıç konumunu verdi"));

SS_MSG(map_no_model_to_work_with,
    EN("there is no model to work with"),
    JA("扱えるモデルがありません"),
    ZH_HANS("没有可处理的模型"),
    ZH_HANT("沒有可處理的模型"),
    KO("다룰 모델이 없습니다"),
    DE("es gibt kein Modell, mit dem sich arbeiten ließe"),
    FR("il n'y a aucun modèle avec lequel travailler"),
    ES("no hay ningún modelo con el que trabajar"),
    PT("não há nenhum modelo com que trabalhar"),
    IT("non c'è alcun modello con cui lavorare"),
    NL("er is geen model om mee te werken"),
    RU("нет модели, с которой можно работать"),
    TR("üzerinde çalışılacak model yok"));

SS_MSG(merge_need_two,
    EN("merging needs at least two models, and there are {0}"),
    JA("統合には最低 2 つのモデルが必要ですが、{0} しかありません"),
    ZH_HANS("合并至少需要两个模型，这里只有 {0} 个"),
    ZH_HANT("合併至少需要兩個模型，這裡只有 {0} 個"),
    KO("병합에는 모델이 최소 2개 필요한데 {0}개뿐입니다"),
    DE("das Zusammenführen braucht mindestens zwei Modelle, hier sind es {0}"),
    FR("la fusion demande au moins deux modèles, et il y en a {0}"),
    ES("la fusión necesita al menos dos modelos, y hay {0}"),
    PT("a fusão precisa de pelo menos dois modelos, e há {0}"),
    IT("la fusione richiede almeno due modelli, e ce ne sono {0}"),
    NL("samenvoegen heeft minstens twee modellen nodig, en dit zijn er {0}"),
    RU("для слияния нужно не меньше двух моделей, а их {0}"),
    TR("birleştirme en az iki model ister, burada {0} tane var"));

SS_MSG(merge_metric_only,
    EN("one model: nothing to merge, fixing its gauge alone"),
    JA("モデルは 1 つ: 統合するものはなく、座標系だけを合わせます"),
    ZH_HANS("只有一个模型: 没有可合并的内容，只确定坐标系"),
    ZH_HANT("只有一個模型: 沒有可合併的內容，只確定座標系"),
    KO("모델이 1개: 병합할 것이 없어 좌표계만 맞춥니다"),
    DE("ein Modell: nichts zu vereinen, nur der Rahmen wird gesetzt"),
    FR("un seul modèle : rien à fusionner, seul le repère est fixé"),
    ES("un solo modelo: nada que fusionar, solo se fija el marco"),
    PT("um só modelo: nada a fundir, só se fixa o referencial"),
    IT("un solo modello: niente da fondere, si fissa solo il sistema di riferimento"),
    NL("één model: niets samen te voegen, alleen het stelsel wordt gezet"),
    RU("одна модель: сливать нечего, задаётся только система координат"),
    TR("tek model: birleştirilecek bir şey yok, yalnızca çerçeve belirlenir"));

SS_MSG(merge_summary,
    EN("merged {0} models into {1} in {2} (merges: {3}, refused: {4})"),
    JA("{0} 個のモデルを {1} 個に統合しました（{2}、統合: {3}、拒否: {4}）"),
    ZH_HANS("已把 {0} 个模型合并为 {1} 个（{2}，合并：{3}，拒绝：{4}）"),
    ZH_HANT("已把 {0} 個模型合併為 {1} 個（{2}，合併：{3}，拒絕：{4}）"),
    KO("모델 {0}개를 {1}개로 병합했습니다({2}, 병합: {3}, 거절: {4})"),
    DE("{0} Modelle in {1} zusammengeführt, in {2} (Zusammenführungen: {3}, "
       "abgelehnt: {4})"),
    FR("{0} modèles fusionnés en {1} en {2} (fusions : {3}, refus : {4})"),
    ES("se fusionaron {0} modelos en {1} en {2} (fusiones: {3}, "
       "rechazadas: {4})"),
    PT("{0} modelos fundidos em {1} em {2} (fusões: {3}, recusadas: {4})"),
    IT("{0} modelli fusi in {1} in {2} (fusioni: {3}, rifiutate: {4})"),
    NL("{0} modellen samengevoegd tot {1} in {2} (samenvoegingen: {3}, "
       "geweigerd: {4})"),
    RU("{0} моделей слито в {1} за {2} (слияний: {3}, отклонено: {4})"),
    TR("{0} model {1} tanesine birleştirildi, {2} (birleştirme: {3}, "
       "reddedilen: {4})"));

SS_MSG(merge_ba_seconds,
    EN("bundle adjustment: {0}"),
    JA("バンドル調整: {0}"),
    ZH_HANS("光束法平差：{0}"),
    ZH_HANT("光束法平差：{0}"),
    KO("번들 조정: {0}"),
    DE("Bündelausgleich: {0}"),
    FR("ajustement de faisceaux : {0}"),
    ES("ajuste de haces: {0}"),
    PT("ajuste de feixes: {0}"),
    IT("bundle adjustment: {0}"),
    NL("bundelaanpassing: {0}"),
    RU("уравнивание блока: {0}"),
    TR("demet dengelemesi: {0}"));

SS_MSG(merge_model_line,
    EN("model {0} -- images: {1}, points: {2}, mean error: {3} px (median {4}, "
       "observations: {5})"),
    JA("モデル {0} -- 画像: {1}、点: {2}、平均誤差: {3} px（中央値 {4}、観測: {5}）"),
    ZH_HANS("模型 {0} —— 图像：{1}，点：{2}，平均误差：{3} px（中位数 {4}，观测：{5}）"),
    ZH_HANT("模型 {0} —— 影像：{1}，點：{2}，平均誤差：{3} px（中位數 {4}，觀測：{5}）"),
    KO("모델 {0} -- 이미지: {1}, 점: {2}, 평균 오차: {3} px(중앙값 {4}, 관측: {5})"),
    DE("Modell {0} -- Bilder: {1}, Punkte: {2}, mittlerer Fehler: {3} px "
       "(Median {4}, Beobachtungen: {5})"),
    FR("modèle {0} -- images : {1}, points : {2}, erreur moyenne : {3} px "
       "(médiane {4}, observations : {5})"),
    ES("modelo {0}: imágenes: {1}, puntos: {2}, error medio: {3} px "
       "(mediana {4}, observaciones: {5})"),
    PT("modelo {0} -- imagens: {1}, pontos: {2}, erro médio: {3} px "
       "(mediana {4}, observações: {5})"),
    IT("modello {0} -- immagini: {1}, punti: {2}, errore medio: {3} px "
       "(mediana {4}, osservazioni: {5})"),
    NL("model {0} -- beelden: {1}, punten: {2}, gemiddelde fout: {3} px "
       "(mediaan {4}, waarnemingen: {5})"),
    RU("модель {0} -- изображения: {1}, точки: {2}, средняя ошибка: {3} px "
       "(медиана {4}, наблюдений: {5})"),
    TR("model {0} -- görüntü: {1}, nokta: {2}, ortalama hata: {3} px "
       "(ortanca {4}, gözlem: {5})"));

SS_MSG(merge_survived,
    EN("distinct images that survived the merge: {0}/{1}"),
    JA("統合後に残った異なる画像: {0}/{1}"),
    ZH_HANS("合并后留下的不同图像：{0}/{1}"),
    ZH_HANT("合併後留下的不同影像：{0}/{1}"),
    KO("병합 후 남은 서로 다른 이미지: {0}/{1}"),
    DE("verschiedene Bilder, die das Zusammenführen überstanden haben: {0}/{1}"),
    FR("images distinctes ayant survécu à la fusion : {0}/{1}"),
    ES("imágenes distintas que sobrevivieron a la fusión: {0}/{1}"),
    PT("imagens distintas que sobreviveram à fusão: {0}/{1}"),
    IT("immagini distinte sopravvissute alla fusione: {0}/{1}"),
    NL("verschillende beelden die de samenvoeging overleefden: {0}/{1}"),
    RU("различных изображений, переживших слияние: {0}/{1}"),
    TR("birleştirmeden sağ çıkan farklı görüntü: {0}/{1}"));

SS_MSG(merge_removed_absorbed,
    EN("removed {0}, which was absorbed"),
    JA("吸収された {0} を取り除きました"),
    ZH_HANS("已移除被吸收的 {0}"),
    ZH_HANT("已移除被吸收的 {0}"),
    KO("흡수된 {0} 을(를) 없앴습니다"),
    DE("{0} entfernt, es wurde aufgenommen"),
    FR("{0} supprimé, il a été absorbé"),
    ES("se eliminó {0}, que quedó absorbido"),
    PT("{0} removido, pois foi absorvido"),
    IT("rimosso {0}, che è stato assorbito"),
    NL("{0} verwijderd, het is opgenomen"),
    RU("удалён {0}: он был поглощён"),
    TR("emilen {0} kaldırıldı"));

SS_MSG(map_camera_setup_from_db,
    EN("camera setup taken from {0}, as verification recorded it"),
    JA("カメラ構成は {0} から、検証が記録したとおりに読み込みました"),
    ZH_HANS("相机配置取自 {0}，与验证记录的一致"),
    ZH_HANT("相機組態取自 {0}，與驗證記錄的一致"),
    KO("카메라 구성은 검증이 기록한 대로 {0} 에서 가져왔습니다"),
    DE("Kameraaufbau aus {0} übernommen, so wie die Prüfung ihn festhielt"),
    FR("configuration des caméras reprise de {0}, telle que la vérification "
       "l'a notée"),
    ES("configuración de cámaras tomada de {0}, tal como la anotó la "
       "verificación"),
    PT("configuração de câmeras tirada de {0}, tal como a verificação anotou"),
    IT("configurazione delle camere presa da {0}, come l'ha annotata la "
       "verifica"),
    NL("camera-opzet overgenomen uit {0}, zoals de verificatie die noteerde"),
    RU("настройка камер взята из {0} в том виде, в каком её записала проверка"),
    TR("kamera düzeni, doğrulamanın kaydettiği haliyle {0} dosyasından alındı"));

SS_MSG(map_camera_setup_rebuilt,
    EN("camera setup rebuilt from the command line, ignoring the one in {0}"),
    JA("カメラ構成をコマンドラインから作り直しました（{0} のものは無視します）"),
    ZH_HANS("相机配置按命令行重建，忽略 {0} 中的那份"),
    ZH_HANT("相機組態按命令列重建，忽略 {0} 中的那份"),
    KO("카메라 구성을 명령줄에서 다시 만들었습니다({0} 의 것은 무시)"),
    DE("Kameraaufbau von der Kommandozeile neu erstellt; der in {0} bleibt "
       "unberücksichtigt"),
    FR("configuration des caméras reconstruite depuis la ligne de commande, en "
       "ignorant celle de {0}"),
    ES("configuración de cámaras rehecha desde la línea de órdenes, sin tener "
       "en cuenta la de {0}"),
    PT("configuração de câmeras refeita a partir da linha de comando, ignorando "
       "a de {0}"),
    IT("configurazione delle camere ricostruita dalla riga di comando, "
       "ignorando quella in {0}"),
    NL("camera-opzet opnieuw opgebouwd vanaf de opdrachtregel; die in {0} "
       "blijft buiten beschouwing"),
    RU("настройка камер собрана заново из командной строки; та, что в {0}, не "
       "учитывается"),
    TR("kamera düzeni komut satırından yeniden kuruldu; {0} içindeki yok "
       "sayıldı"));

SS_MSG(map_reconstruction_summary,
    EN("reconstruction -- registered images: {0}/{1}, 3D points: {2}, mean "
       "reprojection: {3} px (median {4}, observations: {5})"),
    JA("再構成 -- 登録された画像: {0}/{1}、3D 点: {2}、平均再投影: {3} px"
       "（中央値 {4}、観測: {5}）"),
    ZH_HANS("重建 —— 已注册图像：{0}/{1}，三维点：{2}，平均重投影：{3} px"
            "（中位数 {4}，观测：{5}）"),
    ZH_HANT("重建 —— 已註冊影像：{0}/{1}，三維點：{2}，平均重投影：{3} px"
            "（中位數 {4}，觀測：{5}）"),
    KO("재구성 -- 등록된 이미지: {0}/{1}, 3D 점: {2}, 평균 재투영: {3} px"
       "(중앙값 {4}, 관측: {5})"),
    DE("Rekonstruktion -- registrierte Bilder: {0}/{1}, 3D-Punkte: {2}, "
       "mittlere Rückprojektion: {3} px (Median {4}, Beobachtungen: {5})"),
    FR("reconstruction -- images enregistrées : {0}/{1}, points 3D : {2}, "
       "reprojection moyenne : {3} px (médiane {4}, observations : {5})"),
    ES("reconstrucción: imágenes registradas: {0}/{1}, puntos 3D: {2}, "
       "reproyección media: {3} px (mediana {4}, observaciones: {5})"),
    PT("reconstrução -- imagens registradas: {0}/{1}, pontos 3D: {2}, "
       "reprojeção média: {3} px (mediana {4}, observações: {5})"),
    IT("ricostruzione -- immagini registrate: {0}/{1}, punti 3D: {2}, "
       "riproiezione media: {3} px (mediana {4}, osservazioni: {5})"),
    NL("reconstructie -- geregistreerde beelden: {0}/{1}, 3D-punten: {2}, "
       "gemiddelde herprojectie: {3} px (mediaan {4}, waarnemingen: {5})"),
    RU("реконструкция -- зарегистрировано изображений: {0}/{1}, точек 3D: {2}, "
       "средняя репроекция: {3} px (медиана {4}, наблюдений: {5})"),
    TR("yeniden oluşturma -- kayıtlı görüntü: {0}/{1}, 3B nokta: {2}, ortalama "
       "yeniden izdüşüm: {3} px (ortanca {4}, gözlem: {5})"));

SS_MSG(map_models_covering,
    EN("models: {0}, covering distinct images: {1}/{2}"),
    JA("モデル: {0}、対象となる異なる画像: {1}/{2}"),
    ZH_HANS("模型：{0}，覆盖的不同图像：{1}/{2}"),
    ZH_HANT("模型：{0}，涵蓋的不同影像：{1}/{2}"),
    KO("모델: {0}, 포함하는 서로 다른 이미지: {1}/{2}"),
    DE("Modelle: {0}, erfasste verschiedene Bilder: {1}/{2}"),
    FR("modèles : {0}, images distinctes couvertes : {1}/{2}"),
    ES("modelos: {0}, imágenes distintas cubiertas: {1}/{2}"),
    PT("modelos: {0}, imagens distintas cobertas: {1}/{2}"),
    IT("modelli: {0}, immagini distinte coperte: {1}/{2}"),
    NL("modellen: {0}, gedekte verschillende beelden: {1}/{2}"),
    RU("моделей: {0}, охвачено различных изображений: {1}/{2}"),
    TR("model: {0}, kapsanan farklı görüntü: {1}/{2}"));

SS_MSG(merge_rebundled,
    EN("model {0} re-bundled (cost {1}); filtered observations: {2}, points: "
       "{3}; points remaining: {4}"),
    JA("モデル {0} を再バンドル調整しました（コスト {1}）。除いた観測: {2}、"
       "点: {3}、残った点: {4}"),
    ZH_HANS("模型 {0} 已重新平差（代价 {1}）；滤除观测：{2}，点：{3}；剩余点：{4}"),
    ZH_HANT("模型 {0} 已重新平差（代價 {1}）；濾除觀測：{2}，點：{3}；剩餘點：{4}"),
    KO("모델 {0} 을(를) 다시 번들 조정했습니다(비용 {1}). 걸러낸 관측: {2}, "
       "점: {3}; 남은 점: {4}"),
    DE("Modell {0} neu ausgeglichen (Kosten {1}); gefilterte Beobachtungen: "
       "{2}, Punkte: {3}; verbleibende Punkte: {4}"),
    FR("modèle {0} réajusté (coût {1}) ; observations filtrées : {2}, "
       "points : {3} ; points restants : {4}"),
    ES("modelo {0} reajustado (coste {1}); observaciones filtradas: {2}, "
       "puntos: {3}; puntos restantes: {4}"),
    PT("modelo {0} reajustado (custo {1}); observações filtradas: {2}, "
       "pontos: {3}; pontos restantes: {4}"),
    IT("modello {0} riaggiustato (costo {1}); osservazioni filtrate: {2}, "
       "punti: {3}; punti rimasti: {4}"),
    NL("model {0} opnieuw aangepast (kosten {1}); gefilterde waarnemingen: {2}, "
       "punten: {3}; resterende punten: {4}"),
    RU("модель {0} переуравнена (стоимость {1}); отфильтровано наблюдений: {2}, "
       "точек: {3}; осталось точек: {4}"),
    TR("model {0} yeniden dengelendi (maliyet {1}); elenen gözlem: {2}, "
       "nokta: {3}; kalan nokta: {4}"));

SS_MSG(metric_source_gps,
    EN("EXIF GPS"),        JA("EXIF の GPS"),  ZH_HANS("EXIF GPS"), ZH_HANT("EXIF GPS"),
    KO("EXIF GPS"),        DE("EXIF-GPS"),     FR("le GPS EXIF"),   ES("el GPS EXIF"),
    PT("o GPS EXIF"),      IT("il GPS EXIF"),  NL("de EXIF-GPS"),   RU("GPS из EXIF"),
    TR("EXIF GPS"));

SS_MSG(metric_source_gps_flat,
    EN("EXIF GPS (latitude and longitude only)"),
    JA("EXIF の GPS (緯度と経度のみ)"),
    ZH_HANS("EXIF GPS (只用经纬度)"),
    ZH_HANT("EXIF GPS (只用經緯度)"),
    KO("EXIF GPS (위도와 경도만)"),
    DE("EXIF-GPS (nur Breite und Länge)"),
    FR("le GPS EXIF (latitude et longitude seules)"),
    ES("el GPS EXIF (solo latitud y longitud)"),
    PT("o GPS EXIF (só latitude e longitude)"),
    IT("il GPS EXIF (solo latitudine e longitudine)"),
    NL("de EXIF-GPS (alleen breedte en lengte)"),
    RU("GPS из EXIF (только широта и долгота)"),
    TR("EXIF GPS (yalnızca enlem ve boylam)"));

SS_MSG(metric_source_positions,
    EN("the positions file"), JA("位置ファイル"), ZH_HANS("位置文件"), ZH_HANT("位置檔"),
    KO("위치 파일"),          DE("die Positionsdatei"), FR("le fichier de positions"),
    ES("el archivo de posiciones"), PT("o ficheiro de posições"),
    IT("il file di posizioni"), NL("het positiebestand"), RU("файл позиций"),
    TR("konum dosyası"));

SS_MSG(metric_done,
    EN("Model {0}: metric frame from {1}.\n- Scale {2}. Within {3} m: {4}/{5} cameras. RMS {6} m.\n- Lower-bound uncertainty with uncorrelated reference errors: scale {7}%, orientation {8} deg."),
    JA("モデル {0}: {1} によるメートル座標系 -- 縮尺 {2}、{3} m 以内のカメラ: {4}/{5}、RMS {6} m。\n基準の誤差が無相関という下限の仮定で、縮尺の不確かさ {7}%、向きの不確かさ {8} 度"),
    ZH_HANS("模型 {0}: 由{1}确定的米制坐标系 -- 缩放 {2}，{3} m 以内的相机: {4}/{5}，RMS {6} m;\n按参考误差互不相关这一下限假设，缩放不确定度 {7}%、朝向不确定度 {8} 度"),
    ZH_HANT("模型 {0}: 由{1}確定的公尺座標系 -- 縮放 {2}，{3} m 以內的相機: {4}/{5}，RMS {6} m;\n按參考誤差互不相關這一下限假設，縮放不確定度 {7}%、朝向不確定度 {8} 度"),
    KO("모델 {0}: {1} 기준 미터 좌표계 -- 배율 {2}, {3} m 이내 카메라: {4}/{5}, RMS {6} m;\n기준 오차가 무상관이라는 하한 가정에서 배율 불확실도 {7}%, 방향 불확실도 {8} 도"),
    DE("Modell {0}: metrischer Rahmen aus {1} -- Maßstab {2}, Kameras innerhalb {3} m: {4}/{5}, RMS {6} m;\nunter der Untergrenzannahme unkorrelierter Referenzfehler Maßstabsunsicherheit {7}% und Orientierungsunsicherheit {8} Grad"),
    FR("Modèle {0} : repère métrique d'après {1} -- échelle {2}, caméras à moins de {3} m : {4}/{5}, RMS {6} m ;\nen supposant une erreur de référence non corrélée, ce qui est une borne inférieure, incertitude d'échelle {7}% et d'orientation {8} degrés"),
    ES("Modelo {0}: marco métrico a partir de {1} -- escala {2}, cámaras dentro de {3} m: {4}/{5}, RMS {6} m;\nsuponiendo error de referencia no correlacionado, que es una cota inferior, incertidumbre de escala {7}% y de orientación {8} grados"),
    PT("Modelo {0}: referencial métrico a partir de {1} -- escala {2}, câmeras dentro de {3} m: {4}/{5}, RMS {6} m;\nsupondo erro de referência não correlacionado, que é um limite inferior, incerteza de escala {7}% e de orientação {8} graus"),
    IT("Modello {0}: sistema metrico da {1} -- scala {2}, camere entro {3} m: {4}/{5}, RMS {6} m;\nassumendo errore di riferimento non correlato, che è un limite inferiore, incertezza di scala {7}% e di orientamento {8} gradi"),
    NL("Model {0}: metrisch stelsel uit {1} -- schaal {2}, camera's binnen {3} m: {4}/{5}, RMS {6} m;\nuitgaande van ongecorreleerde referentiefout, wat een ondergrens is, schaalonzekerheid {7}% en oriëntatieonzekerheid {8} graden"),
    RU("Модель {0}: метрическая система по источнику {1} -- масштаб {2}, камер в пределах {3} м: {4}/{5}, СКО {6} м;\nв предположении некоррелированной ошибки эталона, что даёт нижнюю границу, неопределённость масштаба {7}% и ориентации {8} градусов"),
    TR("Model {0}: {1} kaynaklı metrik çerçeve -- ölçek {2}, {3} m içindeki kameralar: {4}/{5}, RMS {6} m;\nilişkisiz referans hatası varsayımıyla, ki bu bir alt sınırdır, ölçek belirsizliği {7}% ve yönelim belirsizliği {8} derece"));

SS_MSG(metric_failed,
    EN("Model {0}: metric frame NOT applied, written in the normalized frame instead -- {1}"),
    JA("モデル {0}: メートル座標系は適用せず、正規化座標系で書き出しました -- {1}"),
    ZH_HANS("模型 {0}: 未应用米制坐标系，改为按归一化坐标系写出 -- {1}"),
    ZH_HANT("模型 {0}: 未套用公尺座標系，改為按正規化座標系寫出 -- {1}"),
    KO("모델 {0}: 미터 좌표계를 적용하지 않고 정규화 좌표계로 썼습니다 -- {1}"),
    DE("Modell {0}: metrischer Rahmen NICHT angewandt, stattdessen im normalisierten "
       "Rahmen geschrieben -- {1}"),
    FR("Modèle {0} : repère métrique NON appliqué, écrit dans le repère normalisé -- {1}"),
    ES("Modelo {0}: marco métrico NO aplicado, escrito en el marco normalizado -- {1}"),
    PT("Modelo {0}: referencial métrico NÃO aplicado, escrito no referencial normalizado -- {1}"),
    IT("Modello {0}: sistema metrico NON applicato, scritto nel sistema normalizzato -- {1}"),
    NL("Model {0}: metrisch stelsel NIET toegepast, in het genormaliseerde stelsel "
       "geschreven -- {1}"),
    RU("Модель {0}: метрическая система НЕ применена, записано в нормализованной "
       "системе -- {1}"),
    TR("Model {0}: metrik çerçeve UYGULANMADI, normalize çerçevede yazıldı -- {1}"));

SS_MSG(metric_failed_odometry,
    EN("Model {0}: metric frame NOT applied, the odometry's scale is kept -- {1}"),
    JA("モデル {0}: メートル座標系は適用せず、オドメトリの縮尺のままにしました -- {1}"),
    ZH_HANS("模型 {0}: 未应用米制坐标系，保留里程计的缩放 -- {1}"),
    ZH_HANT("模型 {0}: 未套用公尺座標系，保留里程計的縮放 -- {1}"),
    KO("모델 {0}: 미터 좌표계를 적용하지 않고 오도메트리 축척을 유지했습니다 -- {1}"),
    DE("Modell {0}: metrischer Rahmen NICHT angewandt, der Odometrie-Maßstab bleibt -- {1}"),
    FR("Modèle {0} : repère métrique NON appliqué, l'échelle de l'odométrie est gardée -- {1}"),
    ES("Modelo {0}: marco métrico NO aplicado, se mantiene la escala de la odometría -- {1}"),
    PT("Modelo {0}: referencial métrico NÃO aplicado, mantém-se a escala da odometria -- {1}"),
    IT("Modello {0}: sistema metrico NON applicato, resta la scala dell'odometria -- {1}"),
    NL("Model {0}: metrisch stelsel NIET toegepast, de odometrieschaal blijft -- {1}"),
    RU("Модель {0}: метрическая система НЕ применена, оставлен масштаб по одометрии -- {1}"),
    TR("Model {0}: metrik çerçeve UYGULANMADI, odometri ölçeği korundu -- {1}"));

SS_MSG(metric_mapped,
    EN("Model {0}: metric frame kept from the GPS factors the reconstruction was solved with "
       "-- scale {1}, radius {2} m"),
    JA("モデル {0}: 再構築で使った GPS 因子のメートル座標系を保持しました -- 縮尺 {1}、半径 {2} m"),
    ZH_HANS("模型 {0}: 沿用重建时 GPS 因子所用的米制坐标系 -- 缩放 {1}，半径 {2} m"),
    ZH_HANT("模型 {0}: 沿用重建時 GPS 因子所用的公尺座標系 -- 縮放 {1}，半徑 {2} m"),
    KO("모델 {0}: 재구성에 쓰인 GPS 인자의 미터 좌표계를 유지합니다 -- 배율 {1}, 반지름 {2} m"),
    DE("Modell {0}: metrischer Rahmen der GPS-Faktoren beibehalten, mit denen die "
       "Rekonstruktion gelöst wurde -- Maßstab {1}, Radius {2} m"),
    FR("Modèle {0} : repère métrique des facteurs GPS de la reconstruction conservé -- "
       "échelle {1}, rayon {2} m"),
    ES("Modelo {0}: se conserva el marco métrico de los factores GPS con que se resolvió la "
       "reconstrucción -- escala {1}, radio {2} m"),
    PT("Modelo {0}: mantido o referencial métrico dos fatores GPS com que a reconstrução foi "
       "resolvida -- escala {1}, raio {2} m"),
    IT("Modello {0}: mantenuto il sistema metrico dei fattori GPS con cui è stata risolta la "
       "ricostruzione -- scala {1}, raggio {2} m"),
    NL("Model {0}: metrisch stelsel behouden van de GPS-factoren waarmee de reconstructie is "
       "opgelost -- schaal {1}, straal {2} m"),
    RU("Модель {0}: сохранена метрическая система GPS-факторов, с которыми решалась "
       "реконструкция -- масштаб {1}, радиус {2} м"),
    TR("Model {0}: yeniden yapılandırmanın çözüldüğü GPS faktörlerinin metrik çerçevesi "
       "korundu -- ölçek {1}, yarıçap {2} m"));

SS_MSG(metric_tracked,
    EN("Model {0}: metres from the camera track over {1} frames -- scale {2} (the sensor "
       "frame's own: {3})"),
    JA("モデル {0}: {1} フレームのカメラ軌跡からメートル単位を決定 -- 縮尺 {2}（センサー座標系の値: {3}）"),
    ZH_HANS("模型 {0}: 由 {1} 帧的相机轨迹确定米制 -- 缩放 {2}（传感器坐标系自身的值: {3}）"),
    ZH_HANT("模型 {0}: 由 {1} 幀的相機軌跡決定公尺制 -- 縮放 {2}（感測器座標系自身的值: {3}）"),
    KO("모델 {0}: {1} 프레임의 카메라 궤적에서 미터 단위 결정 -- 배율 {2} (센서 좌표계 자체 값: {3})"),
    DE("Modell {0}: Meter aus der Kamerabahn über {1} Bilder -- Maßstab {2} (der des "
       "Sensorrahmens selbst: {3})"),
    FR("Modèle {0} : mètres tirés de la trajectoire caméra sur {1} images -- échelle {2} "
       "(celle du repère capteur : {3})"),
    ES("Modelo {0}: metros a partir de la trayectoria de cámara sobre {1} fotogramas -- escala "
       "{2} (la del marco de sensores: {3})"),
    PT("Modelo {0}: metros a partir da trajetória da câmara em {1} fotogramas -- escala {2} (a "
       "do referencial dos sensores: {3})"),
    IT("Modello {0}: metri dalla traiettoria della camera su {1} fotogrammi -- scala {2} "
       "(quella del sistema dei sensori: {3})"),
    NL("Model {0}: meters uit het camerapad over {1} frames -- schaal {2} (die van het "
       "sensorstelsel zelf: {3})"),
    RU("Модель {0}: метры по траектории камеры за {1} кадров -- масштаб {2} (собственный "
       "масштаб системы датчиков: {3})"),
    TR("Model {0}: {1} karelik kamera izinden metre -- ölçek {2} (sensör çerçevesinin kendi "
       "değeri: {3})"));

SS_MSG(metric_fail_pairs,
    EN("cameras with a metric position: {0}, need 3"),
    JA("メートル位置を持つカメラ: {0}、3 台必要です"),
    ZH_HANS("有米制位置的相机: {0}，需要 3 台"),
    ZH_HANT("有公尺位置的相機: {0}，需要 3 台"),
    KO("미터 위치가 있는 카메라: {0}, 3대가 필요합니다"),
    DE("Kameras mit metrischer Position: {0}, benötigt werden 3"),
    FR("caméras avec une position métrique : {0}, il en faut 3"),
    ES("cámaras con posición métrica: {0}, hacen falta 3"),
    PT("câmeras com posição métrica: {0}, são precisas 3"),
    IT("camere con una posizione metrica: {0}, ne servono 3"),
    NL("camera's met een metrische positie: {0}, er zijn er 3 nodig"),
    RU("камер с метрической позицией: {0}, нужно 3"),
    TR("metrik konumu olan kamera: {0}, 3 gerekli"));

SS_MSG(metric_fail_distinct,
    EN("distinct metric positions among those cameras: {0} of {1}, need {2}"),
    JA("それらのカメラのうち異なるメートル位置: {1} 台中 {0}、{2} 必要です"),
    ZH_HANS("这些相机中不同的米制位置: {1} 台中 {0} 个，需要 {2} 个"),
    ZH_HANT("這些相機中不同的公尺位置: {1} 台中 {0} 個，需要 {2} 個"),
    KO("그 카메라들 중 서로 다른 미터 위치: {1} 대 중 {0}, {2} 개가 필요합니다"),
    DE("verschiedene metrische Positionen unter diesen Kameras: {0} von {1}, benötigt werden {2}"),
    FR("positions métriques distinctes parmi ces caméras : {0} sur {1}, il en faut {2}"),
    ES("posiciones métricas distintas entre esas cámaras: {0} de {1}, hacen falta {2}"),
    PT("posições métricas distintas entre essas câmeras: {0} de {1}, são precisas {2}"),
    IT("posizioni metriche distinte tra quelle camere: {0} su {1}, ne servono {2}"),
    NL("verschillende metrische posities onder die camera's: {0} van {1}, er zijn er {2} nodig"),
    RU("различных метрических позиций среди этих камер: {0} из {1}, нужно {2}"),
    TR("bu kameralar arasında farklı metrik konum: {1} içinde {0}, {2} gerekli"));

SS_MSG(metric_fail_spread,
    EN("the metric positions do not spread out (radius {0} m); nothing to fit a scale to"),
    JA("メートル位置に広がりがありません (半径 {0} m)。縮尺を合わせる手がかりがありません"),
    ZH_HANS("米制位置没有展开 (半径 {0} m)，无从拟合缩放"),
    ZH_HANT("公尺位置沒有展開 (半徑 {0} m)，無從擬合縮放"),
    KO("미터 위치가 퍼져 있지 않습니다 (반지름 {0} m). 배율을 맞출 근거가 없습니다"),
    DE("die metrischen Positionen streuen nicht (Radius {0} m); nichts, woran ein "
       "Maßstab passt"),
    FR("les positions métriques ne s'étalent pas (rayon {0} m) ; rien pour ajuster une échelle"),
    ES("las posiciones métricas no se dispersan (radio {0} m); nada a lo que ajustar una escala"),
    PT("as posições métricas não se espalham (raio {0} m); nada a que ajustar uma escala"),
    IT("le posizioni metriche non si distribuiscono (raggio {0} m); niente su cui "
       "stimare una scala"),
    NL("de metrische posities spreiden niet (straal {0} m); niets om een schaal op te passen"),
    RU("метрические позиции не разнесены (радиус {0} м); не к чему подгонять масштаб"),
    TR("metrik konumlar yayılmıyor (yarıçap {0} m); ölçeği oturtacak bir şey yok"));

SS_MSG(metric_fail_inliers,
    EN("cameras within {0} m of the fit: {1}/{2}, need half"),
    JA("当てはめから {0} m 以内のカメラ: {1}/{2}、半数必要です"),
    ZH_HANS("与拟合相差 {0} m 以内的相机: {1}/{2}，需要半数"),
    ZH_HANT("與擬合相差 {0} m 以內的相機: {1}/{2}，需要半數"),
    KO("맞춤에서 {0} m 이내인 카메라: {1}/{2}, 절반이 필요합니다"),
    DE("Kameras innerhalb {0} m der Anpassung: {1}/{2}, nötig ist die Hälfte"),
    FR("caméras à moins de {0} m de l'ajustement : {1}/{2}, il en faut la moitié"),
    ES("cámaras dentro de {0} m del ajuste: {1}/{2}, hace falta la mitad"),
    PT("câmeras dentro de {0} m do ajuste: {1}/{2}, é precisa metade"),
    IT("camere entro {0} m dalla stima: {1}/{2}, ne serve la metà"),
    NL("camera's binnen {0} m van de fit: {1}/{2}, de helft is nodig"),
    RU("камер в пределах {0} м от подгонки: {1}/{2}, нужна половина"),
    TR("uyuma {0} m içinde olan kamera: {1}/{2}, yarısı gerekli"));

SS_MSG(metric_fail_collinear,
    EN("the cameras lie too close to a line: the spread across it is {0}% of the whole and {1}% is the minimum, so this reference amplifies orientation error {2}x"),
    JA("カメラがほぼ一直線に並んでいます。直線を横切る広がりは全体の {0}% で、最小は {1}% です。この基準では向きの誤差が {2} 倍に拡大します"),
    ZH_HANS("相机太接近一条直线: 横向展开只占整体的 {0}%，最小需要 {1}%，这样的参考会把朝向误差放大 {2} 倍"),
    ZH_HANT("相機太接近一條直線: 橫向展開只占整體的 {0}%，最小需要 {1}%，這樣的參考會把朝向誤差放大 {2} 倍"),
    KO("카메라가 거의 일직선에 놓여 있습니다. 직선을 가로지르는 퍼짐이 전체의 {0}% 이고 최소는 {1}% 입니다. 이런 기준은 방향 오차를 {2} 배로 키웁니다"),
    DE("Kameras fast auf einer Linie: Querstreuung {0}%, Minimum {1}%. Diese Referenz verstärkt den Orientierungsfehler {2}-fach."),
    FR("les caméras sont trop proches d'une ligne : l'étalement en travers vaut {0}% du total et le minimum est {1}%, donc cette référence amplifie l'erreur d'orientation {2} fois"),
    ES("Cámaras casi en línea: dispersión transversal {0}%, mínimo {1}%. Esta referencia amplifica el error de orientación {2} veces."),
    PT("as câmeras estão demasiado perto de uma linha: a dispersão transversal é {0}% do total e o mínimo é {1}%, portanto esta referência amplifica o erro de orientação {2} vezes"),
    IT("Camere quasi in linea: dispersione trasversale {0}%, minimo {1}%. Il riferimento amplifica l’errore di orientamento {2} volte."),
    NL("de camera's liggen te dicht bij een lijn: de spreiding dwars erop is {0}% van het geheel en {1}% is het minimum, dus deze referentie versterkt de oriëntatiefout {2} keer"),
    RU("камеры лежат слишком близко к прямой: разброс поперёк неё составляет {0}% от общего при минимуме {1}%, поэтому такой эталон усиливает ошибку ориентации в {2} раз"),
    TR("kameralar bir doğruya fazla yakın: enine yayılım bütünün {0}% kadarı ve en az {1}% olmalı, yani bu referans yönelim hatasını {2} kat büyütür"));

SS_MSG(metric_fail_tilted,
    EN("the level fit's scale {0} is {1}x the {2} the 3D distances give: the up it was levelled about tips the camera path"),
    JA("水平の当てはめの縮尺 {0} は 3D 距離から得た {2} の {1} 倍です。水平を取った上方向がカメラの軌跡を傾けています"),
    ZH_HANS("水平拟合的缩放 {0} 是三维距离给出的 {2} 的 {1} 倍: 用来摆正的向上方向让相机轨迹倾斜了"),
    ZH_HANT("水平擬合的縮放 {0} 是三維距離給出的 {2} 的 {1} 倍: 用來擺正的向上方向讓相機軌跡傾斜了"),
    KO("수평 맞춤의 축척 {0} 이(가) 3D 거리로 얻은 {2} 의 {1} 배입니다. 수평을 잡은 위쪽 방향이 카메라 경로를 기울이고 있습니다"),
    DE("Waagrechte Skalierung {0} ist {1}× der {2} aus 3D-Abständen: Die zum Nivellieren genutzte Oben-Richtung kippt den Kamerapfad."),
    FR("l'échelle de l'ajustement horizontal, {0}, vaut {1} fois les {2} des distances 3D : le haut qui l'a mis d'aplomb incline la trajectoire des caméras"),
    ES("la escala del ajuste horizontal, {0}, es {1} veces la de {2} que dan las distancias 3D: el arriba con que se niveló inclina la trayectoria de las cámaras"),
    PT("a escala do ajuste horizontal, {0}, é {1} vezes a de {2} que as distâncias 3D dão: o cima com que foi nivelado inclina a trajetória das câmeras"),
    IT("la scala della stima orizzontale, {0}, è {1} volte quella di {2} data dalle distanze 3D: l'alto con cui è stata raddrizzata inclina il percorso delle fotocamere"),
    NL("de schaal van de waterpas-fit, {0}, is {1}x de {2} die de 3D-afstanden geven: de omhoog-richting waarlangs hij is genivelleerd kantelt het camerapad"),
    RU("масштаб горизонтальной подгонки {0} в {1} раз больше {2}, который дают 3D-расстояния: направление вверх, по которому её выровняли, наклоняет путь камер"),
    TR("yatay uyumun ölçeği {0}, 3B uzaklıkların verdiği {2} değerinin {1} katı: hizalamada kullanılan yukarı yönü kamera yolunu eğiyor"));

SS_MSG(metric_matched,
    EN("Positions file: matched {0}/{1} cameras (names not in the model: {2})"),
    JA("位置ファイル: {0}/{1} 台のカメラと対応しました (モデルにない名前: {2})"),
    ZH_HANS("位置文件: 匹配了 {0}/{1} 台相机 (模型中没有的名字: {2})"),
    ZH_HANT("位置檔: 對應了 {0}/{1} 台相機 (模型中沒有的名稱: {2})"),
    KO("위치 파일: 카메라 {0}/{1} 대와 대응했습니다 (모델에 없는 이름: {2})"),
    DE("Positionsdatei: {0}/{1} Kameras zugeordnet (Namen, die das Modell nicht hat: {2})"),
    FR("Fichier de positions : {0}/{1} caméras appariées (noms absents du modèle : {2})"),
    ES("Archivo de posiciones: {0}/{1} cámaras emparejadas (nombres que no están en el "
       "modelo: {2})"),
    PT("Ficheiro de posições: {0}/{1} câmeras emparelhadas (nomes que o modelo não tem: {2})"),
    IT("File di posizioni: {0}/{1} camere abbinate (nomi assenti dal modello: {2})"),
    NL("Positiebestand: {0}/{1} camera's gekoppeld (namen die het model niet heeft: {2})"),
    RU("Файл позиций: сопоставлено камер {0}/{1} (имён нет в модели: {2})"),
    TR("Konum dosyası: {0}/{1} kamera eşleşti (modelde olmayan adlar: {2})"));

SS_MSG(metric_gps_read,
    EN("EXIF GPS: {0}/{1} cameras carry a fix ({2} of them without an altitude)"),
    JA("EXIF の GPS: {0}/{1} 台のカメラに測位があります (うち高度なし: {2})"),
    ZH_HANS("EXIF GPS: {0}/{1} 台相机带有定位 (其中没有高度的: {2})"),
    ZH_HANT("EXIF GPS: {0}/{1} 台相機帶有定位 (其中沒有高度的: {2})"),
    KO("EXIF GPS: 카메라 {0}/{1} 대에 측위가 있습니다 (그중 고도 없음: {2})"),
    DE("EXIF-GPS: {0}/{1} Kameras haben eine Position ({2} davon ohne Höhe)"),
    FR("GPS EXIF : {0}/{1} caméras ont un point ({2} d'entre elles sans altitude)"),
    ES("GPS EXIF: {0}/{1} cámaras traen una posición ({2} de ellas sin altitud)"),
    PT("GPS EXIF: {0}/{1} câmeras trazem uma posição ({2} delas sem altitude)"),
    IT("GPS EXIF: {0}/{1} camere hanno un punto ({2} di esse senza quota)"),
    NL("EXIF-GPS: {0}/{1} camera's hebben een fix ({2} daarvan zonder hoogte)"),
    RU("GPS из EXIF: у {0}/{1} камер есть отсчёт ({2} из них без высоты)"),
    TR("EXIF GPS: {0}/{1} kamerada konum var ({2} tanesi yükseklik olmadan)"));

SS_MSG(metric_gps_auto_dji,
    EN("--metric-gps auto: `full` (DJI telemetry GPS, barometric altitude; tracks: {0})"),
    JA("--metric-gps auto: `full` (DJI テレメトリの GPS、高度は気圧計; トラック数: {0})"),
    ZH_HANS("--metric-gps auto: `full` (DJI 遥测 GPS，高度来自气压计; 轨迹数: {0})"),
    ZH_HANT("--metric-gps auto: `full` (DJI 遙測 GPS，高度來自氣壓計; 軌跡數: {0})"),
    KO("--metric-gps auto: `full` (DJI 텔레메트리 GPS, 고도는 기압계; 트랙 수: {0})"),
    DE("--metric-gps auto: `full` (DJI-Telemetrie-GPS, barometrische Höhe; Spuren: {0})"),
    FR("--metric-gps auto : `full` (GPS de télémétrie DJI, altitude barométrique ; pistes : "
       "{0})"),
    ES("--metric-gps auto: `full` (GPS de telemetría DJI, altitud barométrica; pistas: {0})"),
    PT("--metric-gps auto: `full` (GPS de telemetria DJI, altitude barométrica; faixas: "
       "{0})"),
    IT("--metric-gps auto: `full` (GPS della telemetria DJI, quota barometrica; tracce: "
       "{0})"),
    NL("--metric-gps auto: `full` (DJI-telemetrie-gps, barometrische hoogte; sporen: {0})"),
    RU("--metric-gps auto: `full` (GPS из телеметрии DJI, барометрическая высота; треков: "
       "{0})"),
    TR("--metric-gps auto: `full` (DJI telemetri GPS'i, barometrik yükseklik; iz sayısı: "
       "{0})"));

SS_MSG(metric_gps_auto_telemetry,
    EN("--metric-gps auto: `horizontal` (telemetry GPS whose altitude is not trusted; "
       "tracks not from DJI: {0}/{1})"),
    JA("--metric-gps auto: `horizontal` (高度を信頼できないテレメトリ GPS; DJI 以外のトラック: {0}/{1})"),
    ZH_HANS("--metric-gps auto: `horizontal` (遥测 GPS 的高度不可信; 非 DJI 轨迹: {0}/{1})"),
    ZH_HANT("--metric-gps auto: `horizontal` (遙測 GPS 的高度不可信; 非 DJI 軌跡: {0}/{1})"),
    KO("--metric-gps auto: `horizontal` (고도를 믿을 수 없는 텔레메트리 GPS; DJI 가 아닌 트랙: {0}/{1})"),
    DE("--metric-gps auto: `horizontal` (Telemetrie-GPS mit unzuverlässiger Höhe; Spuren "
       "nicht von DJI: {0}/{1})"),
    FR("--metric-gps auto : `horizontal` (GPS de télémétrie à l'altitude peu fiable ; "
       "pistes hors DJI : {0}/{1})"),
    ES("--metric-gps auto: `horizontal` (GPS de telemetría con altitud poco fiable; pistas "
       "que no son de DJI: {0}/{1})"),
    PT("--metric-gps auto: `horizontal` (GPS de telemetria com altitude pouco confiável; "
       "faixas que não são da DJI: {0}/{1})"),
    IT("--metric-gps auto: `horizontal` (GPS della telemetria con quota inaffidabile; "
       "tracce non DJI: {0}/{1})"),
    NL("--metric-gps auto: `horizontal` (telemetrie-gps met onbetrouwbare hoogte; sporen "
       "niet van DJI: {0}/{1})"),
    RU("--metric-gps auto: `horizontal` (GPS из телеметрии с ненадёжной высотой; треков не "
       "от DJI: {0}/{1})"),
    TR("--metric-gps auto: `horizontal` (yüksekliği güvenilmez telemetri GPS'i; DJI olmayan "
       "izler: {0}/{1})"));

SS_MSG(metric_gps_auto_exif_alt,
    EN("--metric-gps auto: `full` (EXIF GPS with altitude; images: {0})"),
    JA("--metric-gps auto: `full` (高度付きの EXIF GPS; 画像数: {0})"),
    ZH_HANS("--metric-gps auto: `full` (带高度的 EXIF GPS; 图像数: {0})"),
    ZH_HANT("--metric-gps auto: `full` (帶高度的 EXIF GPS; 影像數: {0})"),
    KO("--metric-gps auto: `full` (고도가 있는 EXIF GPS; 이미지 수: {0})"),
    DE("--metric-gps auto: `full` (EXIF-GPS mit Höhe; Bilder: {0})"),
    FR("--metric-gps auto : `full` (GPS EXIF avec altitude ; images : {0})"),
    ES("--metric-gps auto: `full` (GPS EXIF con altitud; imágenes: {0})"),
    PT("--metric-gps auto: `full` (GPS EXIF com altitude; imagens: {0})"),
    IT("--metric-gps auto: `full` (GPS EXIF con quota; immagini: {0})"),
    NL("--metric-gps auto: `full` (EXIF-gps met hoogte; beelden: {0})"),
    RU("--metric-gps auto: `full` (GPS из EXIF с высотой; изображений: {0})"),
    TR("--metric-gps auto: `full` (yükseklikli EXIF GPS; görüntü sayısı: {0})"));

SS_MSG(metric_gps_auto_exif_noalt,
    EN("--metric-gps auto: `horizontal` (EXIF GPS missing an altitude; images without one: "
       "{0}/{1})"),
    JA("--metric-gps auto: `horizontal` (高度のない EXIF GPS; 高度なしの画像: {0}/{1})"),
    ZH_HANS("--metric-gps auto: `horizontal` (EXIF GPS 缺少高度; 没有高度的图像: {0}/{1})"),
    ZH_HANT("--metric-gps auto: `horizontal` (EXIF GPS 缺少高度; 沒有高度的影像: {0}/{1})"),
    KO("--metric-gps auto: `horizontal` (고도가 없는 EXIF GPS; 고도 없는 이미지: {0}/{1})"),
    DE("--metric-gps auto: `horizontal` (EXIF-GPS ohne Höhe; Bilder ohne Höhe: {0}/{1})"),
    FR("--metric-gps auto : `horizontal` (GPS EXIF sans altitude ; images sans altitude : "
       "{0}/{1})"),
    ES("--metric-gps auto: `horizontal` (GPS EXIF sin altitud; imágenes sin altitud: "
       "{0}/{1})"),
    PT("--metric-gps auto: `horizontal` (GPS EXIF sem altitude; imagens sem altitude: "
       "{0}/{1})"),
    IT("--metric-gps auto: `horizontal` (GPS EXIF senza quota; immagini senza quota: "
       "{0}/{1})"),
    NL("--metric-gps auto: `horizontal` (EXIF-gps zonder hoogte; beelden zonder hoogte: "
       "{0}/{1})"),
    RU("--metric-gps auto: `horizontal` (GPS из EXIF без высоты; изображений без высоты: "
       "{0}/{1})"),
    TR("--metric-gps auto: `horizontal` (yüksekliksiz EXIF GPS; yüksekliği olmayan "
       "görüntüler: {0}/{1})"));

SS_MSG(metric_gps_auto_exif_phone,
    EN("--metric-gps auto: `horizontal` (a phone's EXIF GPS, whose altitude is poor; images "
       "from {2}: {0}/{1})"),
    JA("--metric-gps auto: `horizontal` (スマートフォンの EXIF GPS で高度の精度が低い; {2} の画像: {0}/{1})"),
    ZH_HANS("--metric-gps auto: `horizontal` (手机的 EXIF GPS，高度不准; 来自 {2} 的图像: {0}/{1})"),
    ZH_HANT("--metric-gps auto: `horizontal` (手機的 EXIF GPS，高度不準; 來自 {2} 的影像: {0}/{1})"),
    KO("--metric-gps auto: `horizontal` (고도가 부정확한 휴대폰의 EXIF GPS; {2} 의 이미지: {0}/{1})"),
    DE("--metric-gps auto: `horizontal` (EXIF-GPS eines Telefons mit schlechter Höhe; "
       "Bilder von {2}: {0}/{1})"),
    FR("--metric-gps auto : `horizontal` (GPS EXIF d'un téléphone, à l'altitude médiocre ; "
       "images de {2} : {0}/{1})"),
    ES("--metric-gps auto: `horizontal` (GPS EXIF de un teléfono, con altitud pobre; "
       "imágenes de {2}: {0}/{1})"),
    PT("--metric-gps auto: `horizontal` (GPS EXIF de um telefone, com altitude ruim; "
       "imagens de {2}: {0}/{1})"),
    IT("--metric-gps auto: `horizontal` (GPS EXIF di un telefono, con quota scadente; "
       "immagini di {2}: {0}/{1})"),
    NL("--metric-gps auto: `horizontal` (EXIF-gps van een telefoon, met slechte hoogte; "
       "beelden van {2}: {0}/{1})"),
    RU("--metric-gps auto: `horizontal` (GPS из EXIF телефона с плохой высотой; изображений "
       "от {2}: {0}/{1})"),
    TR("--metric-gps auto: `horizontal` (yüksekliği zayıf bir telefonun EXIF GPS'i; {2} "
       "görüntüleri: {0}/{1})"));

SS_MSG(metric_gps_auto_positions,
    EN("--metric-gps auto: `none` (--metric-positions is the metric reference)"),
    JA("--metric-gps auto: `none` (--metric-positions をメートル基準にします)"),
    ZH_HANS("--metric-gps auto: `none` (以 --metric-positions 为米制基准)"),
    ZH_HANT("--metric-gps auto: `none` (以 --metric-positions 為公制基準)"),
    KO("--metric-gps auto: `none` (--metric-positions 를 미터 기준으로 씁니다)"),
    DE("--metric-gps auto: `none` (--metric-positions ist die metrische Referenz)"),
    FR("--metric-gps auto : `none` (--metric-positions est la référence métrique)"),
    ES("--metric-gps auto: `none` (--metric-positions es la referencia métrica)"),
    PT("--metric-gps auto: `none` (--metric-positions é a referência métrica)"),
    IT("--metric-gps auto: `none` (--metric-positions è il riferimento metrico)"),
    NL("--metric-gps auto: `none` (--metric-positions is de metrische referentie)"),
    RU("--metric-gps auto: `none` (метрическая опора -- --metric-positions)"),
    TR("--metric-gps auto: `none` (metrik referans --metric-positions)"));

SS_MSG(metric_gps_auto_none,
    EN("--metric-gps auto: `none` (no image or telemetry carries GPS)"),
    JA("--metric-gps auto: `none` (GPS を持つ画像もテレメトリもありません)"),
    ZH_HANS("--metric-gps auto: `none` (没有带 GPS 的图像或遥测)"),
    ZH_HANT("--metric-gps auto: `none` (沒有帶 GPS 的影像或遙測)"),
    KO("--metric-gps auto: `none` (GPS 가 있는 이미지도 텔레메트리도 없습니다)"),
    DE("--metric-gps auto: `none` (weder Bilder noch Telemetrie tragen GPS)"),
    FR("--metric-gps auto : `none` (ni les images ni la télémétrie ne portent de GPS)"),
    ES("--metric-gps auto: `none` (ninguna imagen ni telemetría trae GPS)"),
    PT("--metric-gps auto: `none` (nenhuma imagem nem telemetria traz GPS)"),
    IT("--metric-gps auto: `none` (né le immagini né la telemetria hanno GPS)"),
    NL("--metric-gps auto: `none` (geen beeld of telemetrie heeft gps)"),
    RU("--metric-gps auto: `none` (ни у изображений, ни в телеметрии нет GPS)"),
    TR("--metric-gps auto: `none` (ne görüntülerde ne telemetride GPS var)"));

SS_MSG(metric_axes,
    EN("Residual RMS per reference axis: {0}/{1}/{2} m; fitted up axis vs the "
       "cameras' mean up: {3} deg"),
    JA("基準軸ごとの残差 RMS: {0}/{1}/{2} m。当てはめた上方向とカメラの平均上方向の差: {3} 度"),
    ZH_HANS("按参考轴的残差 RMS: {0}/{1}/{2} m; 拟合的上方向与相机平均上方向相差 {3} 度"),
    ZH_HANT("按參考軸的殘差 RMS: {0}/{1}/{2} m; 擬合的上方向與相機平均上方向相差 {3} 度"),
    KO("기준 축별 잔차 RMS: {0}/{1}/{2} m; 맞춘 상 방향과 카메라 평균 상 방향 차이: {3} 도"),
    DE("Residuen-RMS je Referenzachse: {0}/{1}/{2} m; angepasste Hochachse gegen die "
       "mittlere Hochachse der Kameras: {3} Grad"),
    FR("RMS des résidus par axe de référence : {0}/{1}/{2} m ; axe vertical ajusté "
       "contre le haut moyen des caméras : {3} degrés"),
    ES("RMS de residuos por eje de referencia: {0}/{1}/{2} m; eje vertical ajustado "
       "frente al arriba medio de las cámaras: {3} grados"),
    PT("RMS dos resíduos por eixo de referência: {0}/{1}/{2} m; eixo vertical ajustado "
       "contra o cima médio das câmeras: {3} graus"),
    IT("RMS dei residui per asse di riferimento: {0}/{1}/{2} m; asse verticale stimato "
       "rispetto all'alto medio delle camere: {3} gradi"),
    NL("Residu-RMS per referentie-as: {0}/{1}/{2} m; gefitte omhoog-as tegen de "
       "gemiddelde omhoog van de camera's: {3} graden"),
    RU("СКО остатков по каждой оси эталона: {0}/{1}/{2} м; подогнанная вертикаль против "
       "средней вертикали камер: {3} градусов"),
    TR("Referans ekseni başına artık RMS: {0}/{1}/{2} m; oturtulan yukarı ekseni "
       "kameraların ortalama yukarısına karşı: {3} derece"));

SS_MSG(metric_positions_bad,
    EN("Positions file {0} cannot be read: {1}"),
    JA("位置ファイル {0} を読み取れません: {1}"),
    ZH_HANS("无法读取位置文件 {0}: {1}"),
    ZH_HANT("無法讀取位置檔 {0}: {1}"),
    KO("위치 파일 {0} 을 읽을 수 없습니다: {1}"),
    DE("Positionsdatei {0} lässt sich nicht lesen: {1}"),
    FR("Le fichier de positions {0} est illisible : {1}"),
    ES("No se puede leer el archivo de posiciones {0}: {1}"),
    PT("Não é possível ler o ficheiro de posições {0}: {1}"),
    IT("Impossibile leggere il file di posizioni {0}: {1}"),
    NL("Positiebestand {0} kan niet gelezen worden: {1}"),
    RU("Не удаётся прочитать файл позиций {0}: {1}"),
    TR("Konum dosyası {0} okunamıyor: {1}"));

// ===========================================================================
// The sensor gauge (map/SensorGauge.h)
// ===========================================================================

SS_MSG(sensor_file,
    EN("Telemetry from {0} ({1}): gyro {2} Hz, accelerometer {3} Hz, attitude {4} Hz, "
       "GPS {5} distinct positions over {6} m"),
    JA("{0} のテレメトリ ({1}): ジャイロ {2} Hz、加速度計 {3} Hz、姿勢 {4} Hz、"
       "GPS の異なる位置 {5} 点、経路 {6} m"),
    ZH_HANS("来自 {0} 的遥测 ({1}): 陀螺仪 {2} Hz、加速度计 {3} Hz、姿态 {4} Hz、"
            "GPS 不同位置 {5} 个，路径 {6} m"),
    ZH_HANT("來自 {0} 的遙測 ({1}): 陀螺儀 {2} Hz、加速度計 {3} Hz、姿態 {4} Hz、"
            "GPS 不同位置 {5} 個，路徑 {6} m"),
    KO("{0} 의 텔레메트리 ({1}): 자이로 {2} Hz, 가속도계 {3} Hz, 자세 {4} Hz, "
       "GPS 서로 다른 위치 {5} 개, 경로 {6} m"),
    DE("Telemetrie aus {0} ({1}): Gyro {2} Hz, Beschleunigungssensor {3} Hz, Lage {4} Hz, "
       "GPS {5} verschiedene Positionen über {6} m"),
    FR("Télémétrie de {0} ({1}) : gyro {2} Hz, accéléromètre {3} Hz, attitude {4} Hz, "
       "GPS {5} positions distinctes sur {6} m"),
    ES("Telemetría de {0} ({1}): giroscopio {2} Hz, acelerómetro {3} Hz, actitud {4} Hz, "
       "GPS {5} posiciones distintas en {6} m"),
    PT("Telemetria de {0} ({1}): giroscópio {2} Hz, acelerómetro {3} Hz, atitude {4} Hz, "
       "GPS {5} posições distintas em {6} m"),
    IT("Telemetria da {0} ({1}): giroscopio {2} Hz, accelerometro {3} Hz, assetto {4} Hz, "
       "GPS {5} posizioni distinte su {6} m"),
    NL("Telemetrie uit {0} ({1}): gyro {2} Hz, versnellingsmeter {3} Hz, stand {4} Hz, "
       "GPS {5} verschillende posities over {6} m"),
    RU("Телеметрия из {0} ({1}): гироскоп {2} Гц, акселерометр {3} Гц, ориентация {4} Гц, "
       "GPS {5} различных позиций на {6} м"),
    TR("{0} telemetrisi ({1}): jiroskop {2} Hz, ivmeölçer {3} Hz, duruş {4} Hz, "
       "GPS {5} farklı konum, {6} m yol"));

SS_MSG(track_file_bad,
    EN("Camera track: cannot read {0} -- {1}"),
    JA("カメラ軌跡: {0} を読み取れません -- {1}"),
    ZH_HANS("相机轨迹: 无法读取 {0} -- {1}"),
    ZH_HANT("相機軌跡: 無法讀取 {0} -- {1}"),
    KO("카메라 궤적: {0} 을 읽을 수 없습니다 -- {1}"),
    DE("Kamerabahn: {0} lässt sich nicht lesen -- {1}"),
    FR("Trajectoire de caméra : {0} est illisible -- {1}"),
    ES("Trayectoria de cámara: no se puede leer {0} -- {1}"),
    PT("Trajetória da câmera: não é possível ler {0} -- {1}"),
    IT("Traiettoria della camera: impossibile leggere {0} -- {1}"),
    NL("Camerapad: {0} kan niet gelezen worden -- {1}"),
    RU("Траектория камеры: не удаётся прочитать {0} -- {1}"),
    TR("Kamera izi: {0} okunamıyor -- {1}"));

SS_MSG(track_lens_unclear,
    EN("The camera track for {0} covers several photo folders that do not name their lens. In the manifest, set its prefix to the folder holding cam0 and cam1."),
    JA("{0} のカメラ軌跡は、レンズ名のない複数の画像フォルダーにまたがっています。マニフェストの prefix に cam0 と cam1 を含むフォルダーを指定してください。"),
    ZH_HANS("{0} 的相机轨迹涵盖多个未标明镜头的图像文件夹。请在清单中将 prefix 设为包含 cam0 和 cam1 的文件夹。"),
    ZH_HANT("{0} 的相機軌跡涵蓋多個未標明鏡頭的影像資料夾。請在清單中將 prefix 設為包含 cam0 和 cam1 的資料夾。"),
    KO("{0}의 카메라 궤적이 렌즈를 알 수 없는 여러 이미지 폴더에 걸쳐 있습니다. 매니페스트의 prefix를 cam0과 cam1이 있는 폴더로 지정하세요."),
    DE("Die Kamerabahn für {0} umfasst mehrere Bildordner ohne Objektivangabe. Im Manifest prefix auf den Ordner mit cam0 und cam1 setzen."),
    FR("La trajectoire de {0} couvre plusieurs dossiers sans nom d'objectif. Dans le manifeste, réglez prefix sur le dossier contenant cam0 et cam1."),
    ES("La trayectoria de {0} abarca varias carpetas que no indican su lente. En el manifiesto, ponga en prefix la carpeta con cam0 y cam1."),
    PT("A trajetória de {0} abrange várias pastas que não indicam a lente. No manifesto, defina prefix como a pasta com cam0 e cam1."),
    IT("La traiettoria di {0} copre più cartelle che non indicano l'obiettivo. Nel manifesto, imposta prefix sulla cartella con cam0 e cam1."),
    NL("Het camerapad van {0} beslaat meerdere mappen zonder lensnaam. Zet prefix in het manifest op de map met cam0 en cam1."),
    RU("Траектория для {0} охватывает несколько папок без указания объектива. В манифесте задайте в prefix папку с cam0 и cam1."),
    TR("{0} için kamera izi, lensi belirtilmeyen birden çok klasörü kapsıyor. Bildirimde prefix değerini cam0 ve cam1 içeren klasöre ayarlayın."));

SS_MSG(path_jumps,
    EN("Camera path jumps: {0}. First: {1} to {2}. Photos there may be in the wrong place; check the model before training."),
    JA("カメラ経路の飛び: {0}。最初: {1} から {2}。この付近の画像は位置が誤っている可能性があります。学習前にモデルを確認してください。"),
    ZH_HANS("相机路径跳跃: {0}。首处: {1} 到 {2}。该处图像的位置可能有误；训练前请检查模型。"),
    ZH_HANT("相機路徑跳躍: {0}。首處: {1} 到 {2}。該處影像的位置可能有誤；訓練前請檢查模型。"),
    KO("카메라 경로 끊김: {0}. 첫 위치: {1} → {2}. 이 부근 이미지의 위치가 잘못되었을 수 있으니 학습 전에 모델을 확인하세요."),
    DE("Sprünge im Kameraweg: {0}. Erster: {1} bis {2}. Bilder dort liegen evtl. falsch; Modell vor dem Training prüfen."),
    FR("Sauts du trajet de caméra : {0}. Premier : {1} à {2}. Des images y sont peut-être mal placées ; vérifiez le modèle avant l'entraînement."),
    ES("Saltos en la trayectoria de cámara: {0}. Primero: {1} a {2}. Puede haber imágenes mal situadas; revise el modelo antes de entrenar."),
    PT("Saltos na trajetória da câmera: {0}. Primeiro: {1} a {2}. Pode haver imagens mal posicionadas; verifique o modelo antes de treinar."),
    IT("Salti nel percorso della camera: {0}. Primo: {1} - {2}. Lì le immagini possono essere mal posizionate; controlla il modello prima dell'addestramento."),
    NL("Sprongen in het camerapad: {0}. Eerste: {1} tot {2}. Beelden daar staan mogelijk verkeerd; controleer het model vóór de training."),
    RU("Скачки пути камеры: {0}. Первый: {1} — {2}. Снимки там могут стоять неверно; проверьте модель перед обучением."),
    TR("Kamera yolundaki sıçramalar: {0}. İlki: {1} - {2}. Oradaki görüntüler yanlış yerde olabilir; eğitimden önce modeli denetleyin."));

SS_MSG(track_loaded,
    EN("Camera track: {0} of {1} images posed, in {2} chunk(s)."),
    JA("カメラ軌跡: {1} 枚中 {0} 枚に姿勢あり（{2} 区間）。"),
    ZH_HANS("相机轨迹: {1} 张图像中有 {0} 张带位姿，分为 {2} 段。"),
    ZH_HANT("相機軌跡: {1} 張影像中有 {0} 張帶位姿，分為 {2} 段。"),
    KO("카메라 궤적: 이미지 {1}장 중 {0}장에 자세가 있습니다({2}개 구간)."),
    DE("Kamerabahn: {0} von {1} Bildern verortet, in {2} Abschnitt(en)."),
    FR("Trajectoire de caméra : {0} images sur {1} positionnées, en {2} segment(s)."),
    ES("Trayectoria de cámara: {0} de {1} imágenes con pose, en {2} tramo(s)."),
    PT("Trajetória da câmera: {0} de {1} imagens com pose, em {2} trecho(s)."),
    IT("Traiettoria della camera: {0} immagini su {1} con posa, in {2} tratto/i."),
    NL("Camerapad: {0} van {1} beelden geplaatst, in {2} stuk(ken)."),
    RU("Траектория камеры: позы у {0} из {1} снимков, участков: {2}."),
    TR("Kamera izi: {1} görüntüden {0} tanesi konumlu, {2} parçada."));

SS_MSG(track_use_summary,
    EN("Camera track {0}: {1} of {2} chunk(s) used (--track-use {3})."),
    JA("カメラ軌跡 {0}: {2} 区間中 {1} 区間を使用（--track-use {3}）。"),
    ZH_HANS("相机轨迹 {0}: {2} 段中使用 {1} 段（--track-use {3}）。"),
    ZH_HANT("相機軌跡 {0}: {2} 段中使用 {1} 段（--track-use {3}）。"),
    KO("카메라 궤적 {0}: {2}개 구간 중 {1}개 사용(--track-use {3})."),
    DE("Kamerabahn {0}: {1} von {2} Abschnitt(en) genutzt (--track-use {3})."),
    FR("Trajectoire de caméra {0} : {1} segment(s) sur {2} utilisé(s) (--track-use {3})."),
    ES("Trayectoria de cámara {0}: {1} de {2} tramo(s) en uso (--track-use {3})."),
    PT("Trajetória da câmera {0}: {1} de {2} trecho(s) em uso (--track-use {3})."),
    IT("Traiettoria della camera {0}: {1} tratto/i su {2} in uso (--track-use {3})."),
    NL("Camerapad {0}: {1} van {2} stuk(ken) gebruikt (--track-use {3})."),
    RU("Траектория камеры {0}: используется участков: {1} из {2} (--track-use {3})."),
    TR("Kamera izi {0}: {2} parçadan {1} tanesi kullanılıyor (--track-use {3})."));

SS_MSG(track_pairs_added,
    EN("Camera track added {0} pairs ({1} along the path and where it returned)."),
    JA("カメラ軌跡により {0} ペアを追加しました（経路沿いと再訪箇所で {1} ペア）。"),
    ZH_HANS("相机轨迹补充了 {0} 个像对（沿路径及回访处共 {1} 个）。"),
    ZH_HANT("相機軌跡補充了 {0} 個影像對（沿路徑及回訪處共 {1} 個）。"),
    KO("카메라 궤적으로 {0} 쌍을 추가했습니다(경로와 재방문 지점에서 {1} 쌍)."),
    DE("Kamerabahn ergänzte {0} Paare ({1} entlang des Wegs und an Rückkehrstellen)."),
    FR("La trajectoire a ajouté {0} paires ({1} le long du parcours et aux retours)."),
    ES("La trayectoria añadió {0} pares ({1} a lo largo del recorrido y en los regresos)."),
    PT("A trajetória acrescentou {0} pares ({1} ao longo do percurso e nos retornos)."),
    IT("La traiettoria ha aggiunto {0} coppie ({1} lungo il percorso e nei ritorni)."),
    NL("Camerapad voegde {0} paren toe ({1} langs het pad en waar het terugkwam)."),
    RU("Траектория добавила пар: {0} ({1} вдоль пути и в местах возврата)."),
    TR("Kamera izi {0} çift ekledi (yol boyunca ve dönülen yerlerde {1})."));

SS_MSG(track_verify_summary,
    EN("Checked {0} pairs against the camera track's positions; dropped {1} matched to another place."),
    JA("カメラ軌跡の位置と {0} ペアを照合し、別の場所に一致した {1} ペアを除外しました。"),
    ZH_HANS("按相机轨迹的位置核对了 {0} 个像对；丢弃了 {1} 个匹配到别处的像对。"),
    ZH_HANT("按相機軌跡的位置核對了 {0} 個影像對；丟棄了 {1} 個匹配到別處的影像對。"),
    KO("카메라 궤적의 위치로 {0} 쌍을 확인했고, 다른 장소에 매칭된 {1} 쌍을 제외했습니다."),
    DE("{0} Paare gegen die Positionen der Kamerabahn geprüft; {1} an anderem Ort zugeordnete verworfen."),
    FR("{0} paires vérifiées avec les positions de la trajectoire ; {1} appariées à un autre lieu écartées."),
    ES("{0} pares comprobados con las posiciones de la trayectoria; {1} emparejados con otro lugar descartados."),
    PT("{0} pares conferidos com as posições da trajetória; {1} casados com outro lugar descartados."),
    IT("{0} coppie controllate con le posizioni della traiettoria; {1} abbinate a un altro luogo scartate."),
    NL("{0} paren getoetst aan de posities van het camerapad; {1} met een andere plek gematcht verworpen."),
    RU("Пар сверено с положениями траектории: {0}; отброшено сопоставленных с другим местом: {1}."),
    TR("{0} çift kamera izinin konumlarıyla sınandı; başka bir yerle eşleşen {1} çift atıldı."));

SS_MSG(track_seeded,
    EN("Camera track chunk {0}: {1} of {2} images placed from tracked poses, {3} points, {4}."),
    JA("カメラ軌跡の区間 {0}: {2} 枚中 {1} 枚を追跡姿勢から配置、{3} 点、{4}。"),
    ZH_HANS("相机轨迹第 {0} 段: {2} 张图像中有 {1} 张按跟踪位姿放置，{3} 个点，{4}。"),
    ZH_HANT("相機軌跡第 {0} 段: {2} 張影像中有 {1} 張按追蹤位姿放置，{3} 個點，{4}。"),
    KO("카메라 궤적 구간 {0}: 이미지 {2}장 중 {1}장을 추적 자세로 배치, 점 {3}개, {4}."),
    DE("Kamerabahn-Abschnitt {0}: {1} von {2} Bildern aus verfolgten Posen gesetzt, {3} Punkte, {4}."),
    FR("Segment de trajectoire {0} : {1} images sur {2} placées d’après les poses suivies, {3} points, {4}."),
    ES("Tramo de trayectoria {0}: {1} de {2} imágenes colocadas con las poses seguidas, {3} puntos, {4}."),
    PT("Trecho da trajetória {0}: {1} de {2} imagens posicionadas pelas poses rastreadas, {3} pontos, {4}."),
    IT("Tratto di traiettoria {0}: {1} immagini su {2} collocate dalle pose tracciate, {3} punti, {4}."),
    NL("Camerapad-stuk {0}: {1} van {2} beelden geplaatst uit gevolgde poses, {3} punten, {4}."),
    RU("Участок траектории {0}: размещено по отслеженным позам {1} из {2} снимков, точек: {3}, {4}."),
    TR("Kamera izi parçası {0}: {2} görüntüden {1} tanesi izlenen pozlarla yerleştirildi, {3} nokta, {4}."));

SS_MSG(track_seed_refused,
    EN("Camera track chunk {0}: its poses did not fit the matches; mapping it without them."),
    JA("カメラ軌跡の区間 {0}: 姿勢が対応点と合わないため、姿勢を使わずにマッピングします。"),
    ZH_HANS("相机轨迹第 {0} 段: 位姿与匹配不符，改为不用位姿建图。"),
    ZH_HANT("相機軌跡第 {0} 段: 位姿與匹配不符，改為不用位姿建圖。"),
    KO("카메라 궤적 구간 {0}: 자세가 매칭과 맞지 않아 자세 없이 매핑합니다."),
    DE("Kamerabahn-Abschnitt {0}: Posen passen nicht zu den Zuordnungen; Kartierung ohne sie."),
    FR("Segment de trajectoire {0} : poses incompatibles avec les appariements ; cartographie sans elles."),
    ES("Tramo de trayectoria {0}: las poses no encajan con las correspondencias; se mapea sin ellas."),
    PT("Trecho da trajetória {0}: as poses não condizem com as correspondências; mapeado sem elas."),
    IT("Tratto di traiettoria {0}: le pose non concordano con le corrispondenze; mappato senza di esse."),
    NL("Camerapad-stuk {0}: poses passen niet bij de matches; gemapt zonder."),
    RU("Участок траектории {0}: позы не согласуются с сопоставлениями; строится без них."),
    TR("Kamera izi parçası {0}: pozlar eşleşmelerle uyuşmuyor; pozsuz haritalanıyor."));

SS_MSG(track_joined,
    EN("Camera track: {0} tracked stretches joined on shared points; {1} model(s) start the reconstruction."),
    JA("カメラ軌跡: 追跡した {0} 区間を共有点で結合しました。{1} 個のモデルから再構成を開始します。"),
    ZH_HANS("相机轨迹: 已按共有点拼接 {0} 段跟踪路径；重建从 {1} 个模型开始。"),
    ZH_HANT("相機軌跡: 已依共有點拼接 {0} 段追蹤路徑；重建從 {1} 個模型開始。"),
    KO("카메라 궤적: 추적 구간 {0}개를 공유 점으로 이었습니다. 모델 {1}개에서 재구성을 시작합니다."),
    DE("Kamerabahn: {0} verfolgte Abschnitte über gemeinsame Punkte verbunden; {1} Modell(e) beginnen die Rekonstruktion."),
    FR("Trajectoire de caméra : {0} segments suivis réunis par des points communs ; {1} modèle(s) amorcent la reconstruction."),
    ES("Trayectoria de cámara: {0} tramos seguidos unidos por puntos comunes; {1} modelo(s) inician la reconstrucción."),
    PT("Trajetória da câmera: {0} trechos rastreados unidos por pontos em comum; {1} modelo(s) iniciam a reconstrução."),
    IT("Traiettoria della camera: {0} tratti tracciati uniti su punti comuni; {1} modello/i avviano la ricostruzione."),
    NL("Camerapad: {0} gevolgde stukken verbonden via gedeelde punten; {1} model(len) starten de reconstructie."),
    RU("Траектория камеры: отслеженных участков соединено по общим точкам: {0}; моделей в начале реконструкции: {1}."),
    TR("Kamera izi: izlenen {0} parça ortak noktalarla birleştirildi; yeniden yapılandırma {1} modelle başlıyor."));

SS_MSG(track_seed_parts,
    EN("Camera track chunk {0}: the matches hold its poses together in {1} parts; each starts a model."),
    JA("カメラ軌跡の区間 {0}: 対応点が姿勢を {1} つの部分にまとめました。それぞれがモデルの起点になります。"),
    ZH_HANS("相机轨迹第 {0} 段: 匹配将其位姿连成 {1} 个部分，各自作为一个模型的起点。"),
    ZH_HANT("相機軌跡第 {0} 段: 匹配將其位姿連成 {1} 個部分，各自作為一個模型的起點。"),
    KO("카메라 궤적 구간 {0}: 매칭이 자세를 {1}개 부분으로 묶었습니다. 각 부분이 모델의 시작점이 됩니다."),
    DE("Kamerabahn-Abschnitt {0}: Die Zuordnungen halten die Posen in {1} Teilen zusammen; jeder beginnt ein Modell."),
    FR("Segment de trajectoire {0} : les appariements tiennent ses poses en {1} parties ; chacune amorce un modèle."),
    ES("Tramo de trayectoria {0}: las correspondencias mantienen sus poses en {1} partes; cada una inicia un modelo."),
    PT("Trecho da trajetória {0}: as correspondências mantêm as poses em {1} partes; cada uma inicia um modelo."),
    IT("Tratto di traiettoria {0}: le corrispondenze tengono le pose in {1} parti; ognuna avvia un modello."),
    NL("Camerapad-stuk {0}: de matches houden de poses in {1} delen bijeen; elk deel start een model."),
    RU("Участок траектории {0}: сопоставления удерживают позы в {1} частях; каждая начинает модель."),
    TR("Kamera izi parçası {0}: eşleşmeler pozları {1} parçada bir arada tutuyor; her biri bir model başlatır."));

SS_MSG(sensor_file_bad,
    EN("Telemetry: cannot read {0} -- {1}"),
    JA("テレメトリ: {0} を読み取れません -- {1}"),
    ZH_HANS("遥测: 无法读取 {0} -- {1}"),
    ZH_HANT("遙測: 無法讀取 {0} -- {1}"),
    KO("텔레메트리: {0} 을 읽을 수 없습니다 -- {1}"),
    DE("Telemetrie: {0} lässt sich nicht lesen -- {1}"),
    FR("Télémétrie : {0} est illisible -- {1}"),
    ES("Telemetría: no se puede leer {0} -- {1}"),
    PT("Telemetria: não é possível ler {0} -- {1}"),
    IT("Telemetria: impossibile leggere {0} -- {1}"),
    NL("Telemetrie: {0} kan niet gelezen worden -- {1}"),
    RU("Телеметрия: не удаётся прочитать {0} -- {1}"),
    TR("Telemetri: {0} okunamıyor -- {1}"));

SS_MSG(sensor_file_no_fps,
    EN("Telemetry: {0} states no frame rate, so its frames cannot be timed; give `fps` in the manifest"),
    JA("テレメトリ: {0} にフレームレートがなく、フレームに時刻を付けられません。マニフェストで `fps` を指定してください"),
    ZH_HANS("遥测: {0} 没有帧率，无法给帧标定时间; 请在清单中给出 `fps`"),
    ZH_HANT("遙測: {0} 沒有幀率，無法給幀標定時間; 請在清單中給出 `fps`"),
    KO("텔레메트리: {0} 에 프레임 속도가 없어 프레임에 시각을 붙일 수 없습니다. 매니페스트에 `fps` 를 적어 주십시오"),
    DE("Telemetrie: {0} nennt keine Bildrate, die Frames lassen sich nicht zeitlich einordnen; `fps` im Manifest angeben"),
    FR("Télémétrie : {0} n'indique pas de cadence, ses images ne peuvent pas être datées ; indiquez `fps` dans le manifeste"),
    ES("Telemetría: {0} no indica la cadencia, así que sus fotogramas no se pueden fechar; indique `fps` en el manifiesto"),
    PT("Telemetria: {0} não indica a cadência, por isso as suas imagens não podem ser datadas; indique `fps` no manifesto"),
    IT("Telemetria: {0} non indica la cadenza, quindi i suoi fotogrammi non si possono datare; indicare `fps` nel manifesto"),
    NL("Telemetrie: {0} noemt geen beeldfrequentie, dus de frames krijgen geen tijd; geef `fps` op in het manifest"),
    RU("Телеметрия: {0} не указывает частоту кадров, кадры нельзя привязать ко времени; задайте `fps` в манифесте"),
    TR("Telemetri: {0} kare hızı belirtmiyor, kareler zamanlanamaz; manifestte `fps` verin"));

SS_MSG(sensor_time_offset,
    EN("{0}: IMU clock {1} ms off the video, from {2} frame pairs"),
    JA("{0}: IMU の時計は映像に対して {1} ms ずれています ({2} 組のフレームから)"),
    ZH_HANS("{0}: IMU 时钟与视频相差 {1} ms (由 {2} 对帧得出)"),
    ZH_HANT("{0}: IMU 時鐘與影片相差 {1} ms (由 {2} 對幀得出)"),
    KO("{0}: IMU 시계가 영상과 {1} ms 어긋납니다 ({2} 개 프레임 쌍에서)"),
    DE("{0}: IMU-Uhr {1} ms gegen das Video versetzt, aus {2} Bildpaaren"),
    FR("{0} : horloge IMU décalée de {1} ms par rapport à la vidéo, d'après {2} paires d'images"),
    ES("{0}: reloj IMU desfasado {1} ms respecto al vídeo, según {2} pares de fotogramas"),
    PT("{0}: relógio IMU desfasado {1} ms do vídeo, segundo {2} pares de imagens"),
    IT("{0}: orologio IMU sfasato di {1} ms rispetto al video, da {2} coppie di fotogrammi"),
    NL("{0}: IMU-klok {1} ms verschoven ten opzichte van de video, uit {2} frameparen"),
    RU("{0}: часы IMU смещены на {1} мс относительно видео, по {2} парам кадров"),
    TR("{0}: IMU saati videoya göre {1} ms kaymış, {2} kare çiftinden"));

SS_MSG(sensor_calib,
    EN("Camera {0}: IMU-to-lens rotation from {1} frames; gyro pairs agree to {2} deg, "
       "gravity votes to {3} deg"),
    JA("カメラ {0}: {1} フレームから IMU とレンズ間の回転を求めました。ジャイロ対の一致 {2} 度、"
       "重力票の一致 {3} 度"),
    ZH_HANS("相机 {0}: 由 {1} 帧求得 IMU 到镜头的旋转; 陀螺仪对一致到 {2} 度，重力投票一致到 {3} 度"),
    ZH_HANT("相機 {0}: 由 {1} 幀求得 IMU 到鏡頭的旋轉; 陀螺儀對一致到 {2} 度，重力投票一致到 {3} 度"),
    KO("카메라 {0}: {1} 개 프레임에서 IMU-렌즈 회전을 구했습니다. 자이로 쌍 일치 {2} 도, "
       "중력 투표 일치 {3} 도"),
    DE("Kamera {0}: Rotation IMU zu Objektiv aus {1} Frames; Gyro-Paare stimmen auf {2} Grad, "
       "Schwerkraftstimmen auf {3} Grad überein"),
    FR("Caméra {0} : rotation IMU vers objectif d'après {1} images ; paires gyro cohérentes à {2} "
       "degrés, votes de gravité à {3} degrés"),
    ES("Cámara {0}: rotación IMU a objetivo de {1} fotogramas; pares de giroscopio coherentes "
       "hasta {2} grados, votos de gravedad hasta {3} grados"),
    PT("Câmera {0}: rotação IMU para objetiva de {1} imagens; pares de giroscópio coerentes até "
       "{2} graus, votos de gravidade até {3} graus"),
    IT("Camera {0}: rotazione IMU-obiettivo da {1} fotogrammi; coppie giroscopio coerenti a {2} "
       "gradi, voti di gravità a {3} gradi"),
    NL("Camera {0}: rotatie IMU naar lens uit {1} frames; gyroparen komen tot {2} graden overeen, "
       "zwaartekrachtstemmen tot {3} graden"),
    RU("Камера {0}: поворот IMU к объективу по {1} кадрам; пары гироскопа сходятся до {2} град., "
       "голоса гравитации до {3} град."),
    TR("Kamera {0}: {1} kareden IMU-lens dönüşü; jiroskop çiftleri {2} dereceye, yerçekimi "
       "oyları {3} dereceye kadar uyuşuyor"));

SS_MSG(sensor_calib_scale,
    EN("Camera {0}: accelerometer scale on its own {1} (uncertainty {2}%) over {3} intervals; "
       "gravity {4} m/s^2, {5} deg from up"),
    JA("カメラ {0}: 単独での加速度計による縮尺 {1} (不確かさ {2}%)、{3} 区間。重力 {4} m/s^2、"
       "上方向から {5} 度"),
    ZH_HANS("相机 {0}: 单独的加速度计缩放 {1} (不确定度 {2}%)，共 {3} 段; 重力 {4} m/s^2，"
            "与上方向夹角 {5} 度"),
    ZH_HANT("相機 {0}: 單獨的加速度計縮放 {1} (不確定度 {2}%)，共 {3} 段; 重力 {4} m/s^2，"
            "與上方向夾角 {5} 度"),
    KO("카메라 {0}: 단독 가속도계 축척 {1} (불확실도 {2}%), {3} 개 구간. 중력 {4} m/s^2, "
       "위 방향에서 {5} 도"),
    DE("Kamera {0}: Beschleunigungssensor-Maßstab für sich {1} (Unsicherheit {2}%) über {3} "
       "Intervalle; Schwerkraft {4} m/s^2, {5} Grad von oben"),
    FR("Caméra {0} : échelle de l'accéléromètre seule {1} (incertitude {2}%) sur {3} "
       "intervalles ; gravité {4} m/s^2, à {5} degrés de la verticale"),
    ES("Cámara {0}: escala del acelerómetro por sí sola {1} (incertidumbre {2}%) en {3} "
       "intervalos; gravedad {4} m/s^2, a {5} grados de la vertical"),
    PT("Câmera {0}: escala do acelerómetro por si só {1} (incerteza {2}%) em {3} intervalos; "
       "gravidade {4} m/s^2, a {5} graus da vertical"),
    IT("Camera {0}: scala dell'accelerometro da sola {1} (incertezza {2}%) su {3} intervalli; "
       "gravità {4} m/s^2, a {5} gradi dalla verticale"),
    NL("Camera {0}: versnellingsmeterschaal op zichzelf {1} (onzekerheid {2}%) over {3} "
       "intervallen; zwaartekracht {4} m/s^2, {5} graden van omhoog"),
    RU("Камера {0}: масштаб по акселерометру сам по себе {1} (неопределённость {2}%) на {3} "
       "интервалах; гравитация {4} м/с^2, {5} град. от вертикали"),
    TR("Kamera {0}: tek başına ivmeölçer ölçeği {1} (belirsizlik %{2}), {3} aralık; yerçekimi "
       "{4} m/s^2, yukarıdan {5} derece"));

SS_MSG(sensor_calib_mirrored,
    EN("Camera {0}: the IMU axes are left-handed with respect to the lens"),
    JA("カメラ {0}: IMU の軸はレンズに対して左手系です"),
    ZH_HANS("相机 {0}: IMU 坐标轴相对镜头是左手系"),
    ZH_HANT("相機 {0}: IMU 座標軸相對鏡頭是左手系"),
    KO("카메라 {0}: IMU 축이 렌즈에 대해 왼손 좌표계입니다"),
    DE("Kamera {0}: die IMU-Achsen sind gegenüber dem Objektiv linkshändig"),
    FR("Caméra {0} : les axes de l'IMU sont indirects par rapport à l'objectif"),
    ES("Cámara {0}: los ejes de la IMU son levógiros respecto al objetivo"),
    PT("Câmera {0}: os eixos da IMU são levógiros em relação à objetiva"),
    IT("Camera {0}: gli assi dell'IMU sono levogiri rispetto all'obiettivo"),
    NL("Camera {0}: de IMU-assen zijn linkshandig ten opzichte van de lens"),
    RU("Камера {0}: оси IMU левосторонние относительно объектива"),
    TR("Kamera {0}: IMU eksenleri lense göre sol elli"));

SS_MSG(sensor_calib_yaw_free,
    EN("Camera {0}: the capture turned about one axis only, so the IMU-to-lens rotation is known up to a turn about it: up is used, the accelerometer scale is not"),
    JA("カメラ {0}: 撮影中の回転が一軸のみで、IMU とレンズ間の回転はその軸まわりを除いてしか決まりません。上方向は使い、加速度計の縮尺は使いません"),
    ZH_HANS("相机 {0}: 拍摄只绕一个轴转动，IMU 到镜头的旋转只确定到绕该轴的转角: 使用上方向，不使用加速度计缩放"),
    ZH_HANT("相機 {0}: 拍攝只繞一個軸轉動，IMU 到鏡頭的旋轉只確定到繞該軸的轉角: 使用上方向，不使用加速度計縮放"),
    KO("카메라 {0}: 촬영이 한 축으로만 돌아 IMU-렌즈 회전이 그 축 둘레의 회전만큼 미정입니다. 위 방향은 쓰고 가속도계 축척은 쓰지 않습니다"),
    DE("Kamera {0}: nur Drehung um eine Achse. IMU-Objektiv-Rotation bleibt darum unbestimmt; Oben wird genutzt, Beschleunigungsskala nicht."),
    FR("Caméra {0} : rotation sur un seul axe. Rotation IMU-objectif indéterminée autour de cet axe ; verticale utilisée, pas l’échelle accélérométrique."),
    ES("Cámara {0}: la toma solo giró en torno a un eje, así que la rotación IMU a objetivo se conoce salvo un giro en torno a él: se usa la vertical, no la escala del acelerómetro"),
    PT("Câmara {0}: rotação num só eixo. Rotação IMU-objetiva indeterminada nesse eixo; usa-se vertical, não escala do acelerómetro."),
    IT("Camera {0}: rotazione su un solo asse. Rotazione IMU-obiettivo indeterminata attorno ad esso; usa verticale, non scala accelerometrica."),
    NL("Camera {0}: de opname draaide alleen om één as, dus de rotatie IMU naar lens is tot op een draai daarom bekend: omhoog wordt gebruikt, de versnellingsmeterschaal niet"),
    RU("Камера {0}: вращение лишь вокруг одной оси. Поворот IMU к объективу вокруг неё не определён; верх используется, масштаб акселерометра — нет."),
    TR("Kamera {0}: çekim yalnızca bir eksen etrafında döndü, IMU-lens dönüşü o eksen etrafındaki bir dönüşe kadar bilinir: yukarı kullanılır, ivmeölçer ölçeği kullanılmaz"));

SS_MSG(sensor_calib_failed,
    EN("Camera {0}: IMU-to-lens rotation not calibrated -- {1}"),
    JA("カメラ {0}: IMU とレンズ間の回転を較正できません -- {1}"),
    ZH_HANS("相机 {0}: 未能标定 IMU 到镜头的旋转 -- {1}"),
    ZH_HANT("相機 {0}: 未能標定 IMU 到鏡頭的旋轉 -- {1}"),
    KO("카메라 {0}: IMU-렌즈 회전을 보정하지 못했습니다 -- {1}"),
    DE("Kamera {0}: Rotation IMU zu Objektiv nicht kalibriert -- {1}"),
    FR("Caméra {0} : rotation IMU vers objectif non calibrée -- {1}"),
    ES("Cámara {0}: rotación IMU a objetivo sin calibrar -- {1}"),
    PT("Câmera {0}: rotação IMU para objetiva não calibrada -- {1}"),
    IT("Camera {0}: rotazione IMU-obiettivo non calibrata -- {1}"),
    NL("Camera {0}: rotatie IMU naar lens niet gekalibreerd -- {1}"),
    RU("Камера {0}: поворот IMU к объективу не откалиброван -- {1}"),
    TR("Kamera {0}: IMU-lens dönüşü kalibre edilemedi -- {1}"));

SS_MSG(sensor_calib_fail_frames,
    EN("fewer than 3 frames"), JA("フレームが 3 未満"), ZH_HANS("帧数少于 3"), ZH_HANT("幀數少於 3"),
    KO("프레임이 3 개 미만"), DE("weniger als 3 Frames"), FR("moins de 3 images"),
    ES("menos de 3 fotogramas"), PT("menos de 3 imagens"), IT("meno di 3 fotogrammi"),
    NL("minder dan 3 frames"), RU("меньше 3 кадров"), TR("3 kareden az"));

SS_MSG(sensor_calib_fail_pairs,
    EN("too few frame pairs with sensor coverage"),
    JA("センサーが記録しているフレーム対が少なすぎます"),
    ZH_HANS("有传感器覆盖的帧对太少"), ZH_HANT("有感測器覆蓋的幀對太少"),
    KO("센서가 기록된 프레임 쌍이 너무 적습니다"),
    DE("zu wenige Bildpaare mit Sensordaten"), FR("trop peu de paires d'images couvertes par les capteurs"),
    ES("muy pocos pares de fotogramas con datos de sensores"),
    PT("poucos pares de imagens com dados dos sensores"),
    IT("troppo poche coppie di fotogrammi coperte dai sensori"),
    NL("te weinig frameparen met sensordekking"), RU("слишком мало пар кадров с данными датчиков"),
    TR("sensör verisi olan kare çifti çok az"));

SS_MSG(sensor_calib_fail_disagree,
    EN("the gyro and the poses disagree"), JA("ジャイロと姿勢が一致しません"),
    ZH_HANS("陀螺仪与位姿不一致"), ZH_HANT("陀螺儀與位姿不一致"), KO("자이로와 포즈가 맞지 않습니다"),
    DE("Gyro und Posen widersprechen sich"), FR("le gyro et les poses ne concordent pas"),
    ES("el giroscopio y las poses no concuerdan"), PT("o giroscópio e as poses não concordam"),
    IT("il giroscopio e le pose non concordano"), NL("gyro en poses spreken elkaar tegen"),
    RU("гироскоп и позы не согласуются"), TR("jiroskop ile pozlar uyuşmuyor"));

SS_MSG(sensor_calib_fail_nostream,
    EN("no rotation or accelerometer stream"), JA("回転も加速度計のストリームもありません"),
    ZH_HANS("没有旋转或加速度计数据流"), ZH_HANT("沒有旋轉或加速度計資料流"),
    KO("회전이나 가속도계 스트림이 없습니다"), DE("kein Rotations- oder Beschleunigungsstrom"),
    FR("pas de flux de rotation ni d'accéléromètre"), ES("sin flujo de rotación ni de acelerómetro"),
    PT("sem fluxo de rotação nem de acelerómetro"), IT("nessun flusso di rotazione o accelerometro"),
    NL("geen rotatie- of versnellingsstroom"), RU("нет потока вращения или акселерометра"),
    TR("dönüş ya da ivmeölçer akışı yok"));

SS_MSG(sensor_calib_fail_degenerate,
    EN("the camera did not turn enough"), JA("カメラの回転が足りません"),
    ZH_HANS("相机转动得不够"), ZH_HANT("相機轉動得不夠"), KO("카메라가 충분히 돌지 않았습니다"),
    DE("die Kamera hat sich zu wenig gedreht"), FR("la caméra n'a pas assez tourné"),
    ES("la cámara no giró lo suficiente"), PT("a câmera não girou o suficiente"),
    IT("la camera non ha ruotato abbastanza"), NL("de camera draaide te weinig"),
    RU("камера недостаточно поворачивалась"), TR("kamera yeterince dönmedi"));

SS_MSG(sensor_up,
    EN("Model {0}: up from the IMU over {1} frames; votes agree to {2} deg, {3} outliers"),
    JA("モデル {0}: {1} フレームの IMU から上方向を決定。票の一致 {2} 度、外れ値 {3}"),
    ZH_HANS("模型 {0}: 由 {1} 帧的 IMU 确定上方向; 投票一致到 {2} 度，外点 {3} 个"),
    ZH_HANT("模型 {0}: 由 {1} 幀的 IMU 確定上方向; 投票一致到 {2} 度，外點 {3} 個"),
    KO("모델 {0}: {1} 개 프레임의 IMU 로 위 방향을 정했습니다. 투표 일치 {2} 도, 이상치 {3} 개"),
    DE("Modell {0}: oben aus der IMU über {1} Frames; Stimmen stimmen auf {2} Grad überein, {3} Ausreißer"),
    FR("Modèle {0} : verticale depuis l'IMU sur {1} images ; votes cohérents à {2} degrés, {3} aberrants"),
    ES("Modelo {0}: vertical desde la IMU en {1} fotogramas; votos coherentes hasta {2} grados, {3} atípicos"),
    PT("Modelo {0}: vertical a partir da IMU em {1} imagens; votos coerentes até {2} graus, {3} atípicos"),
    IT("Modello {0}: verticale dall'IMU su {1} fotogrammi; voti coerenti a {2} gradi, {3} anomali"),
    NL("Model {0}: omhoog uit de IMU over {1} frames; stemmen komen tot {2} graden overeen, {3} uitschieters"),
    RU("Модель {0}: верх по IMU на {1} кадрах; голоса сходятся до {2} град., выбросов {3}"),
    TR("Model {0}: {1} karede IMU'dan yukarı; oylar {2} dereceye kadar uyuşuyor, {3} aykırı"));

SS_MSG(sensor_scale_imu,
    EN("Model {0}: accelerometer scale {1} (uncertainty {2}%) over {3} intervals; gravity came "
       "out at {4} m/s^2, {5} deg from up"),
    JA("モデル {0}: 加速度計による縮尺 {1} (不確かさ {2}%)、{3} 区間。重力は {4} m/s^2、"
       "上方向から {5} 度"),
    ZH_HANS("模型 {0}: 加速度计缩放 {1} (不确定度 {2}%)，共 {3} 段; 解出的重力 {4} m/s^2，"
            "与上方向夹角 {5} 度"),
    ZH_HANT("模型 {0}: 加速度計縮放 {1} (不確定度 {2}%)，共 {3} 段; 解出的重力 {4} m/s^2，"
            "與上方向夾角 {5} 度"),
    KO("모델 {0}: 가속도계 축척 {1} (불확실도 {2}%), {3} 개 구간. 중력은 {4} m/s^2, "
       "위 방향에서 {5} 도"),
    DE("Modell {0}: Beschleunigungssensor-Maßstab {1} (Unsicherheit {2}%) über {3} Intervalle; "
       "Schwerkraft ergab {4} m/s^2, {5} Grad von oben"),
    FR("Modèle {0} : échelle de l'accéléromètre {1} (incertitude {2}%) sur {3} intervalles ; "
       "gravité obtenue {4} m/s^2, à {5} degrés de la verticale"),
    ES("Modelo {0}: escala del acelerómetro {1} (incertidumbre {2}%) en {3} intervalos; gravedad "
       "obtenida {4} m/s^2, a {5} grados de la vertical"),
    PT("Modelo {0}: escala do acelerómetro {1} (incerteza {2}%) em {3} intervalos; gravidade "
       "obtida {4} m/s^2, a {5} graus da vertical"),
    IT("Modello {0}: scala dell'accelerometro {1} (incertezza {2}%) su {3} intervalli; gravità "
       "ottenuta {4} m/s^2, a {5} gradi dalla verticale"),
    NL("Model {0}: versnellingsmeterschaal {1} (onzekerheid {2}%) over {3} intervallen; "
       "zwaartekracht kwam uit op {4} m/s^2, {5} graden van omhoog"),
    RU("Модель {0}: масштаб по акселерометру {1} (неопределённость {2}%) на {3} интервалах; "
       "гравитация получилась {4} м/с^2, {5} град. от вертикали"),
    TR("Model {0}: ivmeölçer ölçeği {1} (belirsizlik %{2}), {3} aralık; yerçekimi {4} m/s^2, "
       "yukarıdan {5} derece çıktı"));

SS_MSG(sensor_scale_imu_weak,
    EN("Model {0}: accelerometer scale not usable (uncertainty {1}% over {2} intervals): the "
       "camera moved too smoothly, or too little"),
    JA("モデル {0}: 加速度計による縮尺は使えません ({2} 区間で不確かさ {1}%)。カメラの動きが"
       "滑らかすぎるか小さすぎます"),
    ZH_HANS("模型 {0}: 加速度计缩放不可用 ({2} 段的不确定度 {1}%): 相机动得太平稳，或太少"),
    ZH_HANT("模型 {0}: 加速度計縮放不可用 ({2} 段的不確定度 {1}%): 相機動得太平穩，或太少"),
    KO("모델 {0}: 가속도계 축척을 쓸 수 없습니다 ({2} 개 구간에서 불확실도 {1}%). 카메라가 너무 "
       "부드럽게, 또는 너무 적게 움직였습니다"),
    DE("Modell {0}: Beschleunigungssensor-Maßstab nicht brauchbar (Unsicherheit {1}% über {2} "
       "Intervalle): die Kamera bewegte sich zu gleichmäßig oder zu wenig"),
    FR("Modèle {0} : échelle de l'accéléromètre inutilisable (incertitude {1}% sur {2} "
       "intervalles) : la caméra a bougé trop régulièrement, ou trop peu"),
    ES("Modelo {0}: escala del acelerómetro no utilizable (incertidumbre {1}% en {2} intervalos): "
       "la cámara se movió demasiado suave, o demasiado poco"),
    PT("Modelo {0}: escala do acelerómetro não utilizável (incerteza {1}% em {2} intervalos): "
       "a câmera moveu-se de forma demasiado suave, ou pouco"),
    IT("Modello {0}: scala dell'accelerometro non utilizzabile (incertezza {1}% su {2} "
       "intervalli): la camera si è mossa troppo dolcemente, o troppo poco"),
    NL("Model {0}: versnellingsmeterschaal onbruikbaar (onzekerheid {1}% over {2} intervallen): "
       "de camera bewoog te gelijkmatig, of te weinig"),
    RU("Модель {0}: масштаб по акселерометру непригоден (неопределённость {1}% на {2} "
       "интервалах): камера двигалась слишком плавно или слишком мало"),
    TR("Model {0}: ivmeölçer ölçeği kullanılamaz ({2} aralıkta belirsizlik %{1}): kamera çok "
       "düzgün ya da çok az hareket etti"));

SS_MSG(sensor_scale_gps,
    EN("Model {0}: GPS scale {1} (uncertainty {2}%) over {3} frames; cameras within {4} m: "
       "{5}/{6}, RMS {7} m"),
    JA("モデル {0}: GPS による縮尺 {1} (不確かさ {2}%)、{3} フレーム。{4} m 以内のカメラ: "
       "{5}/{6}、RMS {7} m"),
    ZH_HANS("模型 {0}: GPS 缩放 {1} (不确定度 {2}%)，共 {3} 帧; {4} m 以内的相机: {5}/{6}，RMS {7} m"),
    ZH_HANT("模型 {0}: GPS 縮放 {1} (不確定度 {2}%)，共 {3} 幀; {4} m 以內的相機: {5}/{6}，RMS {7} m"),
    KO("모델 {0}: GPS 축척 {1} (불확실도 {2}%), {3} 개 프레임. {4} m 이내 카메라: {5}/{6}, RMS {7} m"),
    DE("Modell {0}: GPS-Maßstab {1} (Unsicherheit {2}%) über {3} Frames; Kameras innerhalb {4} m: "
       "{5}/{6}, RMS {7} m"),
    FR("Modèle {0} : échelle GPS {1} (incertitude {2}%) sur {3} images ; caméras à moins de {4} m : "
       "{5}/{6}, RMS {7} m"),
    ES("Modelo {0}: escala GPS {1} (incertidumbre {2}%) en {3} fotogramas; cámaras a menos de {4} m: "
       "{5}/{6}, RMS {7} m"),
    PT("Modelo {0}: escala GPS {1} (incerteza {2}%) em {3} imagens; câmeras a menos de {4} m: "
       "{5}/{6}, RMS {7} m"),
    IT("Modello {0}: scala GPS {1} (incertezza {2}%) su {3} fotogrammi; camere entro {4} m: "
       "{5}/{6}, RMS {7} m"),
    NL("Model {0}: GPS-schaal {1} (onzekerheid {2}%) over {3} frames; camera's binnen {4} m: "
       "{5}/{6}, RMS {7} m"),
    RU("Модель {0}: масштаб по GPS {1} (неопределённость {2}%) на {3} кадрах; камер в пределах "
       "{4} м: {5}/{6}, RMS {7} м"),
    TR("Model {0}: GPS ölçeği {1} (belirsizlik %{2}), {3} kare; {4} m içindeki kameralar: "
       "{5}/{6}, RMS {7} m"));

SS_MSG(sensor_gps_track_altitude,
    EN("GPS altitude correction for {0}: {1} m"),
    JA("{0} の GPS 高度補正: {1} m"),
    ZH_HANS("{0} 的 GPS 高度校正: {1} m"),
    ZH_HANT("{0} 的 GPS 高度校正: {1} m"),
    KO("{0}의 GPS 고도 보정: {1} m"),
    DE("GPS-Höhenkorrektur für {0}: {1} m"),
    FR("Correction d'altitude GPS pour {0} : {1} m"),
    ES("Corrección de altitud GPS para {0}: {1} m"),
    PT("Correção de altitude GPS para {0}: {1} m"),
    IT("Correzione dell'altitudine GPS per {0}: {1} m"),
    NL("GPS-hoogtecorrectie voor {0}: {1} m"),
    RU("Поправка высоты GPS для {0}: {1} м"),
    TR("{0} için GPS irtifa düzeltmesi: {1} m"));

SS_MSG(sensor_scale_gps_failed,
    EN("Model {0}: GPS log not usable for scale -- {1}"),
    JA("モデル {0}: GPS ログは縮尺に使えません -- {1}"),
    ZH_HANS("模型 {0}: GPS 记录不能用于缩放 -- {1}"),
    ZH_HANT("模型 {0}: GPS 記錄不能用於縮放 -- {1}"),
    KO("모델 {0}: GPS 로그를 축척에 쓸 수 없습니다 -- {1}"),
    DE("Modell {0}: GPS-Log für den Maßstab nicht brauchbar -- {1}"),
    FR("Modèle {0} : journal GPS inutilisable pour l'échelle -- {1}"),
    ES("Modelo {0}: registro GPS no utilizable para la escala -- {1}"),
    PT("Modelo {0}: registo GPS não utilizável para a escala -- {1}"),
    IT("Modello {0}: log GPS non utilizzabile per la scala -- {1}"),
    NL("Model {0}: GPS-log onbruikbaar voor de schaal -- {1}"),
    RU("Модель {0}: журнал GPS непригоден для масштаба -- {1}"),
    TR("Model {0}: GPS kaydı ölçek için kullanılamaz -- {1}"));

SS_MSG(sensor_scale_odom,
    EN("Model {0}: odometry scale {1} (uncertainty {2}%) from {3} of {4} intervals, which "
       "spread {5}%"),
    JA("モデル {0}: オドメトリによる縮尺 {1} (不確かさ {2}%)、{4} 区間中 {3} 区間。ばらつき {5}%"),
    ZH_HANS("模型 {0}: 里程计缩放 {1} (不确定度 {2}%)，取 {4} 段中的 {3} 段; 离散 {5}%"),
    ZH_HANT("模型 {0}: 里程計縮放 {1} (不確定度 {2}%)，取 {4} 段中的 {3} 段; 離散 {5}%"),
    KO("모델 {0}: 오도메트리 축척 {1} (불확실도 {2}%), {4} 개 구간 중 {3} 개. 편차 {5}%"),
    DE("Modell {0}: Odometrie-Maßstab {1} (Unsicherheit {2}%) aus {3} von {4} Intervallen, "
       "Streuung {5}%"),
    FR("Modèle {0} : échelle de l'odométrie {1} (incertitude {2}%) sur {3} de {4} intervalles, "
       "dispersion {5}%"),
    ES("Modelo {0}: escala de la odometría {1} (incertidumbre {2}%) en {3} de {4} intervalos, "
       "dispersión {5}%"),
    PT("Modelo {0}: escala da odometria {1} (incerteza {2}%) em {3} de {4} intervalos, "
       "dispersão {5}%"),
    IT("Modello {0}: scala dell'odometria {1} (incertezza {2}%) su {3} di {4} intervalli, "
       "dispersione {5}%"),
    NL("Model {0}: odometrieschaal {1} (onzekerheid {2}%) uit {3} van {4} intervallen, "
       "spreiding {5}%"),
    RU("Модель {0}: масштаб по одометрии {1} (неопределённость {2}%) по {3} из {4} интервалов, "
       "разброс {5}%"),
    TR("Model {0}: odometri ölçeği {1} (belirsizlik %{2}), {4} aralığın {3} tanesinden, "
       "dağılım %{5}"));

SS_MSG(sensor_scale_odom_weak,
    EN("Model {0}: odometry scale not usable ({1} of {2} intervals kept, which spread {3}%): "
       "the odometry slipped, or the camera moved too little"),
    JA("モデル {0}: オドメトリによる縮尺は使えません ({2} 区間中 {1} 区間、ばらつき {3}%)。"
       "オドメトリがずれたか、カメラの動きが小さすぎます"),
    ZH_HANS("模型 {0}: 里程计缩放不可用 (取 {2} 段中的 {1} 段，离散 {3}%): 里程计跑偏了，或相机动得太少"),
    ZH_HANT("模型 {0}: 里程計縮放不可用 (取 {2} 段中的 {1} 段，離散 {3}%): 里程計跑偏了，或相機動得太少"),
    KO("모델 {0}: 오도메트리 축척을 쓸 수 없습니다 ({2} 개 구간 중 {1} 개, 편차 {3}%). "
       "오도메트리가 어긋났거나 카메라가 너무 적게 움직였습니다"),
    DE("Modell {0}: Odometrie-Maßstab nicht brauchbar ({1} von {2} Intervallen, Streuung {3}%): "
       "die Odometrie ist verrutscht oder die Kamera bewegte sich zu wenig"),
    FR("Modèle {0} : échelle de l'odométrie inutilisable ({1} de {2} intervalles, dispersion "
       "{3}%) : l'odométrie a dérivé, ou la caméra a trop peu bougé"),
    ES("Modelo {0}: escala de la odometría no utilizable ({1} de {2} intervalos, dispersión "
       "{3}%): la odometría derivó, o la cámara se movió demasiado poco"),
    PT("Modelo {0}: escala da odometria não utilizável ({1} de {2} intervalos, dispersão {3}%): "
       "a odometria derivou, ou a câmera moveu-se pouco"),
    IT("Modello {0}: scala dell'odometria non utilizzabile ({1} di {2} intervalli, dispersione "
       "{3}%): l'odometria è slittata, o la camera si è mossa troppo poco"),
    NL("Model {0}: odometrieschaal onbruikbaar ({1} van {2} intervallen, spreiding {3}%): de "
       "odometrie gleed weg, of de camera bewoog te weinig"),
    RU("Модель {0}: масштаб по одометрии непригоден ({1} из {2} интервалов, разброс {3}%): "
       "одометрия сбилась или камера двигалась слишком мало"),
    TR("Model {0}: odometri ölçeği kullanılamaz ({2} aralıktan {1} tanesi, dağılım %{3}): "
       "odometri kaydı ya da kamera çok az hareket etti"));

SS_MSG(sensor_disagree,
    EN("Model {0}: accelerometer scale {1} and GPS scale {2} disagree; keeping the more certain one"),
    JA("モデル {0}: 加速度計の縮尺 {1} と GPS の縮尺 {2} が食い違います。確かなほうを採用します"),
    ZH_HANS("模型 {0}: 加速度计缩放 {1} 与 GPS 缩放 {2} 不一致; 保留更可靠的一个"),
    ZH_HANT("模型 {0}: 加速度計縮放 {1} 與 GPS 縮放 {2} 不一致; 保留更可靠的一個"),
    KO("모델 {0}: 가속도계 축척 {1} 과 GPS 축척 {2} 가 맞지 않습니다. 더 확실한 쪽을 씁니다"),
    DE("Modell {0}: Beschleunigungssensor-Maßstab {1} und GPS-Maßstab {2} widersprechen sich; "
       "der sicherere bleibt"),
    FR("Modèle {0} : l'échelle de l'accéléromètre {1} et l'échelle GPS {2} divergent ; la plus "
       "sûre est conservée"),
    ES("Modelo {0}: la escala del acelerómetro {1} y la escala GPS {2} discrepan; se conserva la "
       "más segura"),
    PT("Modelo {0}: a escala do acelerómetro {1} e a escala GPS {2} divergem; fica a mais segura"),
    IT("Modello {0}: la scala dell'accelerometro {1} e la scala GPS {2} discordano; si tiene la "
       "più sicura"),
    NL("Model {0}: versnellingsmeterschaal {1} en GPS-schaal {2} verschillen; de zekerste blijft"),
    RU("Модель {0}: масштаб по акселерометру {1} и по GPS {2} расходятся; остаётся более надёжный"),
    TR("Model {0}: ivmeölçer ölçeği {1} ile GPS ölçeği {2} uyuşmuyor; daha kesin olan tutuluyor"));

SS_MSG(sensor_src_imu,
    EN("the IMU"), JA("IMU"), ZH_HANS("IMU"), ZH_HANT("IMU"), KO("IMU"), DE("der IMU"),
    FR("l'IMU"), ES("la IMU"), PT("a IMU"), IT("l'IMU"), NL("de IMU"), RU("IMU"), TR("IMU"));

SS_MSG(sensor_src_gps,
    EN("the GPS log"), JA("GPS ログ"), ZH_HANS("GPS 记录"), ZH_HANT("GPS 記錄"), KO("GPS 로그"),
    DE("dem GPS-Log"), FR("le journal GPS"), ES("el registro GPS"), PT("o registo GPS"),
    IT("il log GPS"), NL("de GPS-log"), RU("журнала GPS"), TR("GPS kaydı"));

SS_MSG(sensor_src_both,
    EN("the IMU and the GPS log"), JA("IMU と GPS ログ"), ZH_HANS("IMU 和 GPS 记录"),
    ZH_HANT("IMU 和 GPS 記錄"), KO("IMU 와 GPS 로그"), DE("der IMU und dem GPS-Log"),
    FR("l'IMU et le journal GPS"), ES("la IMU y el registro GPS"), PT("a IMU e o registo GPS"),
    IT("l'IMU e il log GPS"), NL("de IMU en de GPS-log"), RU("IMU и журнала GPS"),
    TR("IMU ve GPS kaydı"));

SS_MSG(sensor_src_odom,
    EN("the odometry"), JA("オドメトリ"), ZH_HANS("里程计"), ZH_HANT("里程計"), KO("오도메트리"),
    DE("der Odometrie"), FR("l'odométrie"), ES("la odometría"), PT("a odometria"),
    IT("l'odometria"), NL("de odometrie"), RU("одометрии"), TR("odometri"));

SS_MSG(sensor_done,
    EN("Model {0}: sensor frame from {1} -- scale {2}, uncertainty {3}%, tilt uncertainty {4} deg"),
    JA("モデル {0}: {1} によるセンサー座標系 -- 縮尺 {2}、不確かさ {3}%、傾きの不確かさ {4} 度"),
    ZH_HANS("模型 {0}: 由{1}确定的传感器坐标系 -- 缩放 {2}，不确定度 {3}%，倾斜不确定度 {4} 度"),
    ZH_HANT("模型 {0}: 由{1}確定的感測器座標系 -- 縮放 {2}，不確定度 {3}%，傾斜不確定度 {4} 度"),
    KO("모델 {0}: {1} 로 정한 센서 좌표계 -- 축척 {2}, 불확실도 {3}%, 기울기 불확실도 {4} 도"),
    DE("Modell {0}: Sensorrahmen aus {1} -- Maßstab {2}, Unsicherheit {3}%, Neigungsunsicherheit {4} Grad"),
    FR("Modèle {0} : repère capteurs d'après {1} -- échelle {2}, incertitude {3}%, incertitude "
       "d'inclinaison {4} degrés"),
    ES("Modelo {0}: marco de sensores según {1} -- escala {2}, incertidumbre {3}%, incertidumbre "
       "de inclinación {4} grados"),
    PT("Modelo {0}: referencial dos sensores segundo {1} -- escala {2}, incerteza {3}%, incerteza "
       "de inclinação {4} graus"),
    IT("Modello {0}: sistema dei sensori da {1} -- scala {2}, incertezza {3}%, incertezza di "
       "inclinazione {4} gradi"),
    NL("Model {0}: sensorstelsel uit {1} -- schaal {2}, onzekerheid {3}%, kantelonzekerheid {4} graden"),
    RU("Модель {0}: система по данным {1} -- масштаб {2}, неопределённость {3}%, неопределённость "
       "наклона {4} град."),
    TR("Model {0}: {1} ile sensör çerçevesi -- ölçek {2}, belirsizlik %{3}, eğim belirsizliği {4} derece"));

SS_MSG(sensor_up_only,
    EN("Model {0}: levelled from the IMU and centred on the cameras, scaled by {1}; no metric "
       "scale -- {2}"),
    JA("モデル {0}: IMU で水平を取りカメラに中心を合わせ、{1} 倍に縮尺しました。メートル縮尺なし -- {2}"),
    ZH_HANS("模型 {0}: 按 IMU 摆正并按相机居中，缩放 {1} 倍; 没有米制缩放 -- {2}"),
    ZH_HANT("模型 {0}: 依 IMU 擺正並依相機置中，縮放 {1} 倍; 沒有公尺縮放 -- {2}"),
    KO("모델 {0}: IMU 로 수평을 잡고 카메라에 중심을 맞춰 {1} 배로 조정했습니다. 미터 축척 없음 -- {2}"),
    DE("Modell {0}: nach der IMU ausgerichtet und auf die Kameras zentriert, um {1} skaliert; kein "
       "metrischer Maßstab -- {2}"),
    FR("Modèle {0} : mis d'aplomb par l'IMU et centré sur les caméras, mis à l'échelle de {1} ; "
       "pas d'échelle métrique -- {2}"),
    ES("Modelo {0}: nivelado por la IMU y centrado en las cámaras, escalado por {1}; sin escala "
       "métrica -- {2}"),
    PT("Modelo {0}: nivelado pela IMU e centrado nas câmeras, escalado por {1}; sem escala "
       "métrica -- {2}"),
    IT("Modello {0}: raddrizzato dall'IMU e centrato sulle fotocamere, scalato di {1}; nessuna "
       "scala metrica -- {2}"),
    NL("Model {0}: waterpas gezet met de IMU en op de camera's gecentreerd, geschaald met {1}; "
       "geen metrische schaal -- {2}"),
    RU("Модель {0}: выровнена по IMU и центрирована по камерам, масштаб {1}; метрического "
       "масштаба нет -- {2}"),
    TR("Model {0}: IMU ile düzlendi ve kameralara göre ortalandı, {1} ile ölçeklendi; metrik "
       "ölçek yok -- {2}"));

SS_MSG(sensor_no_scale_not_asked,
    EN("only the orientation was asked for"), JA("向きだけが求められました"),
    ZH_HANS("只要求了朝向"), ZH_HANT("只要求了朝向"), KO("방향만 요청되었습니다"),
    DE("nur die Ausrichtung war verlangt"), FR("seule l'orientation était demandée"),
    ES("solo se pidió la orientación"), PT("só a orientação foi pedida"),
    IT("era richiesto solo l'orientamento"), NL("alleen de oriëntatie was gevraagd"),
    RU("запрашивалась только ориентация"), TR("yalnızca yön istenmişti"));

SS_MSG(sensor_no_scale_no_source,
    EN("no scale source"), JA("縮尺の情報源がありません"), ZH_HANS("没有缩放来源"),
    ZH_HANT("沒有縮放來源"), KO("축척 정보원이 없습니다"), DE("keine Maßstabsquelle"),
    FR("aucune source d'échelle"), ES("sin fuente de escala"), PT("sem fonte de escala"),
    IT("nessuna fonte di scala"), NL("geen schaalbron"), RU("нет источника масштаба"),
    TR("ölçek kaynağı yok"));

SS_MSG(sensor_no_scale_imu_weak,
    EN("the accelerometer scale is too uncertain"), JA("加速度計の縮尺が不確かすぎます"),
    ZH_HANS("加速度计缩放太不确定"), ZH_HANT("加速度計縮放太不確定"),
    KO("가속도계 축척이 너무 불확실합니다"), DE("der Beschleunigungssensor-Maßstab ist zu unsicher"),
    FR("l'échelle de l'accéléromètre est trop incertaine"),
    ES("la escala del acelerómetro es demasiado incierta"),
    PT("a escala do acelerómetro é demasiado incerta"),
    IT("la scala dell'accelerometro è troppo incerta"),
    NL("de versnellingsmeterschaal is te onzeker"), RU("масштаб по акселерометру слишком неопределён"),
    TR("ivmeölçer ölçeği fazla belirsiz"));

SS_MSG(sensor_no_scale_gps_refused,
    EN("the GPS fit was refused"), JA("GPS の当てはめが拒否されました"), ZH_HANS("GPS 拟合被拒绝"),
    ZH_HANT("GPS 擬合被拒絕"), KO("GPS 맞춤이 거부되었습니다"), DE("die GPS-Anpassung wurde verworfen"),
    FR("l'ajustement GPS a été refusé"), ES("el ajuste GPS fue rechazado"),
    PT("o ajuste GPS foi recusado"), IT("la stima GPS è stata rifiutata"),
    NL("de GPS-fit is geweigerd"), RU("подгонка по GPS отклонена"), TR("GPS uyumu reddedildi"));

SS_MSG(sensor_no_scale_odom_weak,
    EN("the odometry scale is too uncertain"), JA("オドメトリの縮尺が不確かすぎます"),
    ZH_HANS("里程计缩放太不确定"), ZH_HANT("里程計縮放太不確定"),
    KO("오도메트리 축척이 너무 불확실합니다"), DE("der Odometrie-Maßstab ist zu unsicher"),
    FR("l'échelle de l'odométrie est trop incertaine"),
    ES("la escala de la odometría es demasiado incierta"),
    PT("a escala da odometria é demasiado incerta"), IT("la scala dell'odometria è troppo incerta"),
    NL("de odometrieschaal is te onzeker"), RU("масштаб по одометрии слишком неопределён"),
    TR("odometri ölçeği fazla belirsiz"));

SS_MSG(sensor_no_scale_disagree,
    EN("the scale sources disagree"), JA("縮尺の情報源が食い違います"), ZH_HANS("缩放来源不一致"),
    ZH_HANT("縮放來源不一致"), KO("축척 정보원들이 맞지 않습니다"), DE("die Maßstabsquellen widersprechen sich"),
    FR("les sources d'échelle divergent"), ES("las fuentes de escala discrepan"),
    PT("as fontes de escala divergem"), IT("le fonti di scala discordano"),
    NL("de schaalbronnen verschillen"), RU("источники масштаба расходятся"),
    TR("ölçek kaynakları uyuşmuyor"));

SS_MSG(sensor_declined,
    EN("Model {0}: sensors not used -- {1}"),
    JA("モデル {0}: センサーは使いませんでした -- {1}"),
    ZH_HANS("模型 {0}: 未使用传感器 -- {1}"), ZH_HANT("模型 {0}: 未使用感測器 -- {1}"),
    KO("모델 {0}: 센서를 쓰지 않았습니다 -- {1}"), DE("Modell {0}: Sensoren nicht verwendet -- {1}"),
    FR("Modèle {0} : capteurs non utilisés -- {1}"), ES("Modelo {0}: sensores no utilizados -- {1}"),
    PT("Modelo {0}: sensores não utilizados -- {1}"), IT("Modello {0}: sensori non utilizzati -- {1}"),
    NL("Model {0}: sensoren niet gebruikt -- {1}"), RU("Модель {0}: датчики не использованы -- {1}"),
    TR("Model {0}: sensörler kullanılmadı -- {1}"));

SS_MSG(sensor_fail_frames,
    EN("no registered image has a sensor time (frame stems must carry the source frame index)"),
    JA("センサー時刻を持つ登録済み画像がありません (フレーム名に元のフレーム番号が必要です)"),
    ZH_HANS("没有已注册图像带有传感器时间 (帧文件名须含源帧序号)"),
    ZH_HANT("沒有已註冊影像帶有感測器時間 (幀檔名須含來源幀序號)"),
    KO("센서 시각이 있는 등록 이미지가 없습니다 (프레임 이름에 원본 프레임 번호가 있어야 합니다)"),
    DE("kein registriertes Bild hat eine Sensorzeit (Frame-Namen müssen den Quell-Frameindex tragen)"),
    FR("aucune image enregistrée n'a de temps capteur (les noms d'images doivent porter l'index de la "
       "trame source)"),
    ES("ninguna imagen registrada tiene tiempo de sensor (los nombres deben llevar el índice del "
       "fotograma de origen)"),
    PT("nenhuma imagem registada tem tempo de sensor (os nomes têm de trazer o índice da imagem "
       "de origem)"),
    IT("nessuna immagine registrata ha un tempo sensore (i nomi devono portare l'indice del "
       "fotogramma sorgente)"),
    NL("geen geregistreerd beeld heeft een sensortijd (framenamen moeten de bronframe-index dragen)"),
    RU("ни один зарегистрированный кадр не имеет времени датчиков (имена кадров должны нести "
       "индекс исходного кадра)"),
    TR("kayıtlı hiçbir görüntünün sensör zamanı yok (kare adları kaynak kare indeksini taşımalı)"));

SS_MSG(sensor_fail_noup,
    EN("the IMU up votes do not agree and no scale source passed"),
    JA("IMU の上方向の票が一致せず、縮尺の情報源も通りませんでした"),
    ZH_HANS("IMU 的上方向投票不一致，且没有通过的缩放来源"),
    ZH_HANT("IMU 的上方向投票不一致，且沒有通過的縮放來源"),
    KO("IMU 위 방향 투표가 맞지 않고 통과한 축척 정보원도 없습니다"),
    DE("die IMU-Stimmen für oben stimmen nicht überein und keine Maßstabsquelle hielt"),
    FR("les votes de verticale de l'IMU ne concordent pas et aucune source d'échelle n'a tenu"),
    ES("los votos de vertical de la IMU no concuerdan y ninguna fuente de escala pasó"),
    PT("os votos de vertical da IMU não concordam e nenhuma fonte de escala passou"),
    IT("i voti di verticale dell'IMU non concordano e nessuna fonte di scala ha retto"),
    NL("de IMU-stemmen voor omhoog komen niet overeen en geen schaalbron hield stand"),
    RU("голоса IMU за вертикаль не сходятся, и ни один источник масштаба не прошёл"),
    TR("IMU yukarı oyları uyuşmuyor ve hiçbir ölçek kaynağı geçmedi"));

SS_MSG(sensor_fail_noup_noimu,
    EN("no IMU measured which way is up and no scale source passed"),
    JA("上方向を測った IMU がなく、縮尺の情報源も通りませんでした"),
    ZH_HANS("没有 IMU 测得上方向，且没有通过的缩放来源"),
    ZH_HANT("沒有 IMU 測得上方向，且沒有通過的縮放來源"),
    KO("위 방향을 잰 IMU 가 없고 통과한 축척 정보원도 없습니다"),
    DE("keine IMU hat gemessen, wo oben ist, und keine Maßstabsquelle hielt"),
    FR("aucune IMU n'a mesuré la verticale et aucune source d'échelle n'a tenu"),
    ES("ninguna IMU midió la vertical y ninguna fuente de escala pasó"),
    PT("nenhuma IMU mediu a vertical e nenhuma fonte de escala passou"),
    IT("nessuna IMU ha misurato la verticale e nessuna fonte di scala ha retto"),
    NL("geen IMU heeft gemeten waar boven is en geen schaalbron hield stand"),
    RU("ни одна IMU не измерила вертикаль, и ни один источник масштаба не прошёл"),
    TR("hiçbir IMU yukarı yönü ölçmedi ve hiçbir ölçek kaynağı geçmedi"));

SS_MSG(sensor_untimed,
    EN("Model {0}: {1} of {2} registered images matched no telemetry"),
    JA("モデル {0}: 登録済み {2} 枚のうち {1} 枚はテレメトリに対応しません"),
    ZH_HANS("模型 {0}: {2} 张已注册图像中有 {1} 张没有对应的遥测"),
    ZH_HANT("模型 {0}: {2} 張已註冊影像中有 {1} 張沒有對應的遙測"),
    KO("모델 {0}: 등록 이미지 {2} 장 중 {1} 장에 맞는 텔레메트리가 없습니다"),
    DE("Modell {0}: {1} von {2} registrierten Bildern passten zu keiner Telemetrie"),
    FR("Modèle {0} : {1} des {2} images enregistrées ne correspondent à aucune télémétrie"),
    ES("Modelo {0}: {1} de {2} imágenes registradas no coinciden con ninguna telemetría"),
    PT("Modelo {0}: {1} de {2} imagens registadas não correspondem a nenhuma telemetria"),
    IT("Modello {0}: {1} di {2} immagini registrate non corrispondono a nessuna telemetria"),
    NL("Model {0}: {1} van de {2} geregistreerde beelden pasten bij geen telemetrie"),
    RU("Модель {0}: {1} из {2} зарегистрированных кадров не сопоставились ни с какой телеметрией"),
    TR("Model {0}: kayıtlı {2} görüntüden {1} tanesi hiçbir telemetriyle eşleşmedi"));

// ===========================================================================
// The recorded camera attitude (map/AttitudeGauge.h)
// ===========================================================================

SS_MSG(attitude_up,
    EN("Model {0}: up from the camera attitude {1}/{2} images record; they agree to {3} deg, {4} outliers;\nthe cameras' mean up axis was {5} deg off"),
    JA("モデル {0}: {1}/{2} 枚の画像が記録したカメラ姿勢から上方向を決定。 一致 {3} 度、外れ値 {4}。\nカメラの平均上方向は {5} 度ずれていました"),
    ZH_HANS("模型 {0}: 由 {1}/{2} 张图像记录的相机姿态确定上方向; 一致到 {3} 度，外点 {4} 个; 相机平均上方向偏了 {5} 度"),
    ZH_HANT("模型 {0}: 由 {1}/{2} 張影像記錄的相機姿態確定上方向; 一致到 {3} 度，外點 {4} 個; 相機平均上方向偏了 {5} 度"),
    KO("모델 {0}: 이미지 {1}/{2} 장이 기록한 카메라 자세로 위 방향을 정했습니다. 일치 {3} 도, 이상치 {4} 개.\n카메라 평균 위 방향은 {5} 도 어긋나 있었습니다"),
    DE("Modell {0}: oben aus der Kameralage, die {1}/{2} Bilder aufzeichnen;\nsie stimmen auf {3} Grad überein, {4} Ausreißer; die mittlere Hochachse der Kameras lag {5} Grad daneben"),
    FR("Modèle {0} : verticale d'après l'attitude de caméra enregistrée par {1}/{2} images ;\ncohérentes à {3} degrés, {4} aberrantes ; l'axe vertical moyen des caméras était décalé de {5} degrés"),
    ES("Modelo {0}: vertical a partir de la actitud de cámara que registran {1}/{2} imágenes;\ncoherentes hasta {3} grados, {4} atípicas; el eje vertical medio de las cámaras se desviaba {5} grados"),
    PT("Modelo {0}: vertical a partir da atitude de câmera que {1}/{2} imagens registam;\ncoerentes até {3} graus, {4} atípicas; o eixo vertical médio das câmeras desviava {5} graus"),
    IT("Modello {0}: verticale dall'assetto della fotocamera registrato da {1}/{2} immagini;\ncoerenti a {3} gradi, {4} anomale; l'asse verticale medio delle fotocamere era fuori di {5} gradi"),
    NL("Model {0}: omhoog uit de camerastand die {1}/{2} beelden vastleggen;\n- ze komen tot {3} graden overeen, {4} uitschieters;\n- de gemiddelde omhoog-as van de camera's zat er {5} graden naast"),
    RU("Модель {0}: верх по ориентации камеры, записанной в {1}/{2} снимках; сходятся до {3} град., выбросов {4};\nсредняя ось верха камер отклонялась на {5} град."),
    TR("Model {0}: {1}/{2} görüntünün kaydettiği kamera duruşundan yukarı; {3} dereceye kadar uyuşuyor, {4} aykırı;\nkameraların ortalama yukarı ekseni {5} derece sapmıştı"));

SS_MSG(attitude_north,
    EN("Model {0}: north from the recorded heading; {1} images agree to {2} deg, {3} outliers"),
    JA("モデル {0}: 記録された方位から北を決定。{1} 枚の一致 {2} 度、外れ値 {3}"),
    ZH_HANS("模型 {0}: 由记录的航向确定北向; {1} 张图像一致到 {2} 度，外点 {3} 个"),
    ZH_HANT("模型 {0}: 由記錄的航向確定北向; {1} 張影像一致到 {2} 度，外點 {3} 個"),
    KO("모델 {0}: 기록된 방위로 북쪽을 정했습니다. 이미지 {1} 장 일치 {2} 도, 이상치 {3} 개"),
    DE("Modell {0}: Norden aus der aufgezeichneten Richtung; {1} Bilder stimmen auf {2} Grad "
       "überein, {3} Ausreißer"),
    FR("Modèle {0} : nord d'après le cap enregistré ; {1} images cohérentes à {2} degrés, {3} "
       "aberrantes"),
    ES("Modelo {0}: norte a partir del rumbo registrado; {1} imágenes coherentes hasta {2} "
       "grados, {3} atípicas"),
    PT("Modelo {0}: norte a partir do rumo registado; {1} imagens coerentes até {2} graus, {3} "
       "atípicas"),
    IT("Modello {0}: nord dalla direzione registrata; {1} immagini coerenti a {2} gradi, {3} "
       "anomale"),
    NL("Model {0}: noord uit de vastgelegde koers; {1} beelden komen tot {2} graden overeen, {3} "
       "uitschieters"),
    RU("Модель {0}: север по записанному курсу; {1} снимков сходятся до {2} град., выбросов {3}"),
    TR("Model {0}: kaydedilen yönden kuzey; {1} görüntü {2} dereceye kadar uyuşuyor, {3} aykırı"));

SS_MSG(attitude_declined,
    EN("Model {0}: the recorded camera attitude disagrees with the reconstruction ({1} of {2} "
       "images more than 10 deg off) and was not used"),
    JA("モデル {0}: 記録されたカメラ姿勢が再構成と食い違うため使いませんでした ({2} 枚中 {1} "
       "枚が 10 度超ずれ)"),
    ZH_HANS("模型 {0}: 记录的相机姿态与重建不符 ({2} 张中 {1} 张偏差超过 10 度)，未使用"),
    ZH_HANT("模型 {0}: 記錄的相機姿態與重建不符 ({2} 張中 {1} 張偏差超過 10 度)，未使用"),
    KO("모델 {0}: 기록된 카메라 자세가 재구성과 맞지 않아 쓰지 않았습니다 ({2} 장 중 {1} 장이 "
       "10 도 넘게 어긋남)"),
    DE("Modell {0}: die aufgezeichnete Kameralage widerspricht der Rekonstruktion ({1} von {2} "
       "Bildern mehr als 10 Grad daneben) und wurde nicht verwendet"),
    FR("Modèle {0} : l'attitude de caméra enregistrée contredit la reconstruction ({1} images "
       "sur {2} à plus de 10 degrés) et n'a pas été utilisée"),
    ES("Modelo {0}: la actitud de cámara registrada contradice la reconstrucción ({1} de {2} "
       "imágenes a más de 10 grados) y no se usó"),
    PT("Modelo {0}: a atitude de câmera registada contradiz a reconstrução ({1} de {2} imagens "
       "a mais de 10 graus) e não foi usada"),
    IT("Modello {0}: l'assetto della fotocamera registrato contraddice la ricostruzione ({1} "
       "immagini su {2} oltre 10 gradi) e non è stato usato"),
    NL("Model {0}: de vastgelegde camerastand spreekt de reconstructie tegen ({1} van {2} "
       "beelden meer dan 10 graden ernaast) en is niet gebruikt"),
    RU("Модель {0}: записанная ориентация камеры противоречит реконструкции ({1} из {2} "
       "снимков отклоняются больше чем на 10 град.) и не использована"),
    TR("Model {0}: kaydedilen kamera duruşu yeniden yapılandırmayla çelişiyor ({2} görüntünün "
       "{1} tanesi 10 dereceden fazla sapıyor) ve kullanılmadı"));

SS_MSG(attitude_north_declined,
    EN("Model {0}: the recorded headings disagree ({1} of {2} images more than 10 deg off); "
       "north not set"),
    JA("モデル {0}: 記録された方位が食い違うため北は決めませんでした ({2} 枚中 {1} 枚が 10 度超"
       "ずれ)"),
    ZH_HANS("模型 {0}: 记录的航向互相不符 ({2} 张中 {1} 张偏差超过 10 度)，未确定北向"),
    ZH_HANT("模型 {0}: 記錄的航向互相不符 ({2} 張中 {1} 張偏差超過 10 度)，未確定北向"),
    KO("모델 {0}: 기록된 방위가 서로 맞지 않아 북쪽은 정하지 않았습니다 ({2} 장 중 {1} 장이 "
       "10 도 넘게 어긋남)"),
    DE("Modell {0}: die aufgezeichneten Richtungen widersprechen sich ({1} von {2} Bildern mehr "
       "als 10 Grad daneben); Norden nicht gesetzt"),
    FR("Modèle {0} : les caps enregistrés se contredisent ({1} images sur {2} à plus de 10 "
       "degrés) ; nord non fixé"),
    ES("Modelo {0}: los rumbos registrados no concuerdan ({1} de {2} imágenes a más de 10 "
       "grados); norte sin fijar"),
    PT("Modelo {0}: os rumos registados não concordam ({1} de {2} imagens a mais de 10 graus); "
       "norte não fixado"),
    IT("Modello {0}: le direzioni registrate non concordano ({1} immagini su {2} oltre 10 "
       "gradi); nord non fissato"),
    NL("Model {0}: de vastgelegde koersen spreken elkaar tegen ({1} van {2} beelden meer dan 10 "
       "graden ernaast); noord niet vastgelegd"),
    RU("Модель {0}: записанные курсы не согласуются ({1} из {2} снимков отклоняются больше чем "
       "на 10 град.); север не задан"),
    TR("Model {0}: kaydedilen yönler uyuşmuyor ({2} görüntünün {1} tanesi 10 dereceden fazla "
       "sapıyor); kuzey belirlenmedi"));

SS_MSG(attitude_vs_gps,
    EN("GPS north against the recorded heading: {0} deg"),
    JA("GPS の北と記録された方位の差: {0} 度"),
    ZH_HANS("GPS 北向与记录航向相差: {0} 度"),
    ZH_HANT("GPS 北向與記錄航向相差: {0} 度"),
    KO("GPS 북쪽과 기록된 방위의 차이: {0} 도"),
    DE("GPS-Norden gegen die aufgezeichnete Richtung: {0} Grad"),
    FR("Nord GPS contre le cap enregistré : {0} degrés"),
    ES("Norte GPS frente al rumbo registrado: {0} grados"),
    PT("Norte GPS contra o rumo registado: {0} graus"),
    IT("Nord GPS contro la direzione registrata: {0} gradi"),
    NL("GPS-noord tegen de vastgelegde koers: {0} graden"),
    RU("Север по GPS против записанного курса: {0} град."),
    TR("GPS kuzeyi ile kaydedilen yön arasındaki fark: {0} derece"));

SS_MSG(result_not_metric,
    EN("RESULT: NOT METRIC -- the model is sound but the metric frame could not be fitted; "
       "see the line above"),
    JA("結果: メートル座標系なし -- モデル自体は健全ですが、メートル座標系を当てはめられません"
       "でした。上の行を参照してください"),
    ZH_HANS("结果: 非米制 -- 模型本身没问题，但无法拟合米制坐标系; 见上一行"),
    ZH_HANT("結果: 非公尺 -- 模型本身沒問題，但無法擬合公尺座標系; 見上一行"),
    KO("결과: 미터 좌표계 아님 -- 모델 자체는 온전하지만 미터 좌표계를 맞추지 못했습니다. "
       "위 줄을 보십시오"),
    DE("ERGEBNIS: NICHT METRISCH -- das Modell ist in Ordnung, aber der metrische Rahmen "
       "ließ sich nicht anpassen; siehe die Zeile darüber"),
    FR("RÉSULTAT : NON MÉTRIQUE -- le modèle est sain mais le repère métrique n'a pas pu "
       "être ajusté ; voir la ligne ci-dessus"),
    ES("RESULTADO: NO MÉTRICO -- el modelo está bien pero no se pudo ajustar el marco "
       "métrico; vea la línea anterior"),
    PT("RESULTADO: NÃO MÉTRICO -- o modelo está bem mas o referencial métrico não pôde ser "
       "ajustado; veja a linha acima"),
    IT("RISULTATO: NON METRICO -- il modello è valido ma il sistema metrico non si è potuto "
       "stimare; vedere la riga sopra"),
    NL("RESULTAAT: NIET METRISCH -- het model deugt, maar het metrische stelsel kon niet "
       "gefit worden; zie de regel hierboven"),
    RU("РЕЗУЛЬТАТ: НЕ МЕТРИЧЕСКИЙ -- модель исправна, но метрическую систему подогнать не "
       "удалось; см. строку выше"),
    TR("SONUÇ: METRİK DEĞİL -- model sağlam ama metrik çerçeve oturtulamadı; üstteki "
       "satıra bakın"));

SS_MSG(run_cancelled,
    EN("Cancelled; the workspace holds whatever the run had finished"),
    JA("中止しました。ワークスペースには完了済みの成果だけが残っています"),
    ZH_HANS("已取消; 工作区中保留着已完成的部分"),
    ZH_HANT("已取消; 工作區中保留著已完成的部分"),
    KO("취소했습니다. 작업 공간에는 완료된 부분만 남아 있습니다"),
    DE("Abgebrochen; im Arbeitsverzeichnis liegt, was der Lauf fertig hatte"),
    FR("Annulé ; l'espace de travail contient ce que l'exécution avait terminé"),
    ES("Cancelado; el espacio de trabajo conserva lo que la ejecución había terminado"),
    PT("Cancelado; o espaço de trabalho mantém o que a execução tinha terminado"),
    IT("Annullato; nello spazio di lavoro resta ciò che l'esecuzione aveva completato"),
    NL("Afgebroken; de werkmap bevat wat de run af had"),
    RU("Отменено; в рабочем каталоге осталось то, что успел закончить запуск"),
    TR("İptal edildi; çalışma klasöründe çalışmanın bitirdiği kadarı duruyor"));


SS_MSG(sequence_table,
    EN("Sequence {0}: members {1}; images {2} over {3} positions; neighbours within {4}"),
    JA("シーケンス {0}: メンバー {1}、画像 {2} 枚、位置 {3} 個、近傍は {4} 以内"),
    ZH_HANS("序列 {0}: 成员 {1}; 图像 {2} 张，位置 {3} 个; 相邻范围 {4}"),
    ZH_HANT("序列 {0}: 成員 {1}; 影像 {2} 張，位置 {3} 個; 相鄰範圍 {4}"),
    KO("시퀀스 {0}: 멤버 {1}, 이미지 {2}개, 위치 {3}개, 이웃 범위 {4}"),
    DE("Sequenz {0}: Mitglieder {1}; {2} Bilder über {3} Positionen; Nachbarn innerhalb {4}"),
    FR("Séquence {0} : membres {1} ; {2} images sur {3} positions ; voisines à {4} au plus"),
    ES("Secuencia {0}: miembros {1}; {2} imágenes en {3} posiciones; vecinas hasta {4}"),
    PT("Sequência {0}: membros {1}; {2} imagens em {3} posições; vizinhas até {4}"),
    IT("Sequenza {0}: membri {1}; {2} immagini su {3} posizioni; vicine entro {4}"),
    NL("Reeks {0}: leden {1}; {2} beelden over {3} posities; buren binnen {4}"),
    RU("Последовательность {0}: элементы {1}; изображений {2} на {3} позициях; соседи в пределах {4}"),
    TR("Dizi {0}: üyeler {1}; {3} konumda {2} görüntü; {4} içindeki komşular"));

SS_MSG(map_prior_summary,
    EN("- Sensor priors: {0} registrations re-solved with the gyro's rotation, {1} refused;\n- the last solve held {2} rotation, {3} gravity and {4} position factors"),
    JA("- センサー事前情報: ジャイロの回転で解き直した登録 {0}、拒否 {1}。\n- 最後の解は回転 {2}、重力 {3}、位置 {4} 個の因子を保持"),
    ZH_HANS("传感器先验: 用陀螺仪旋转重解的注册 {0} 个，拒绝 {1} 个; 最后一次求解含旋转 {2}、重力 {3}、位置 {4} 个因子"),
    ZH_HANT("感測器先驗: 用陀螺儀旋轉重解的註冊 {0} 個，拒絕 {1} 個; 最後一次求解含旋轉 {2}、重力 {3}、位置 {4} 個因子"),
    KO("- 센서 사전 정보: 자이로 회전으로 다시 푼 등록 {0}, 거부 {1}.\n- 마지막 풀이는 회전 {2}, 중력 {3}, 위치 {4} 개 인자를 유지"),
    DE("- Sensorpriors: {0} Registrierungen mit der Gyroskop-Drehung neu gelöst, {1} abgelehnt;\n- der letzte Ausgleich hielt {2} Dreh-, {3} Schwerkraft- und {4} Positionsfaktoren"),
    FR("- A priori des capteurs : {0} enregistrements résolus à nouveau avec la rotation du gyroscope, {1} refusés ;\n- le dernier ajustement tenait {2} facteurs de rotation, {3} de gravité et {4} de position"),
    ES("- Previos de sensores: {0} registros resueltos de nuevo con la rotación del giroscopio, {1} rechazados;\n- el último ajuste sujetó {2} factores de rotación, {3} de gravedad y {4} de posición"),
    PT("- Priors dos sensores: {0} registos resolvidos de novo com a rotação do giroscópio, {1} recusados;\n- o último ajuste prendeu {2} fatores de rotação, {3} de gravidade e {4} de posição"),
    IT("- Prior dei sensori: {0} registrazioni risolte di nuovo con la rotazione del giroscopio, {1} rifiutate;\n- l'ultimo aggiustamento teneva {2} fattori di rotazione, {3} di gravità e {4} di posizione"),
    NL("- Sensorpriors: {0} registraties opnieuw opgelost met de gyroscooprotatie, {1} geweigerd;\n- de laatste oplossing hield {2} rotatie-, {3} zwaartekracht- en {4} positiefactoren"),
    RU("- Априорные данные датчиков: {0} регистраций пересчитано с поворотом гироскопа, {1} отклонено;\n- последнее уравнивание держало факторов: поворота {2}, силы тяжести {3}, положения {4}"),
    TR("- Sensör önselleri: {0} kayıt jiroskop dönüşüyle yeniden çözüldü, {1} reddedildi;\n- son çözüm {2} dönüş, {3} yerçekimi ve {4} konum çarpanı tuttu"));

SS_MSG(sensor_prior_calib,
    EN("Sensor priors: {0} calibrated against the gyro from {1} pairs; rotations agree to {2} deg"),
    JA("センサー事前情報: {0} を {1} ペアからジャイロに較正。回転の一致 {2} 度"),
    ZH_HANS("传感器先验: {0} 已由 {1} 个像对对陀螺仪标定; 旋转一致到 {2} 度"),
    ZH_HANT("感測器先驗: {0} 已由 {1} 個影像對對陀螺儀標定; 旋轉一致到 {2} 度"),
    KO("센서 사전 정보: {0} 을 {1} 쌍으로 자이로에 보정했습니다. 회전 일치 {2} 도"),
    DE("Sensorpriors: {0} aus {1} Paaren gegen das Gyroskop kalibriert; Drehungen stimmen auf {2} "
       "Grad überein"),
    FR("A priori des capteurs : {0} calibré sur le gyroscope à partir de {1} paires ; rotations "
       "cohérentes à {2} degrés"),
    ES("Previos de sensores: {0} calibrado contra el giroscopio con {1} pares; las rotaciones "
       "coinciden hasta {2} grados"),
    PT("Priors dos sensores: {0} calibrado contra o giroscópio com {1} pares; as rotações "
       "coincidem até {2} graus"),
    IT("Prior dei sensori: {0} calibrato sul giroscopio da {1} coppie; le rotazioni concordano a "
       "{2} gradi"),
    NL("Sensorpriors: {0} gekalibreerd tegen de gyroscoop uit {1} paren; rotaties komen tot {2} "
       "graden overeen"),
    RU("Априорные данные датчиков: {0} откалибровано по гироскопу на {1} парах; повороты "
       "сходятся до {2} град."),
    TR("Sensör önselleri: {0} {1} çiftten jiroskopa göre kalibre edildi; dönüşler {2} dereceye "
       "kadar uyuşuyor"));

SS_MSG(sensor_prior_calib_failed,
    EN("Sensor priors: {0} not calibrated ({1} pairs): {2}"),
    JA("センサー事前情報: {0} は較正できません ({1} ペア): {2}"),
    ZH_HANS("传感器先验: {0} 未能标定 ({1} 个像对): {2}"),
    ZH_HANT("感測器先驗: {0} 未能標定 ({1} 個影像對): {2}"),
    KO("센서 사전 정보: {0} 을 보정하지 못했습니다 ({1} 쌍): {2}"),
    DE("Sensorpriors: {0} nicht kalibriert ({1} Paare): {2}"),
    FR("A priori des capteurs : {0} non calibré ({1} paires) : {2}"),
    ES("Previos de sensores: {0} sin calibrar ({1} pares): {2}"),
    PT("Priors dos sensores: {0} não calibrado ({1} pares): {2}"),
    IT("Prior dei sensori: {0} non calibrato ({1} coppie): {2}"),
    NL("Sensorpriors: {0} niet gekalibreerd ({1} paren): {2}"),
    RU("Априорные данные датчиков: {0} не откалибровано ({1} пар): {2}"),
    TR("Sensör önselleri: {0} kalibre edilmedi ({1} çift): {2}"));

SS_MSG(sensor_verify_summary,
    EN("Verified {0} pairs with gyro rotation fixed.\n- {1} kept gyro inliers, with {2} matches rejected and {3} pairs verified only by gyro.\n- {4} disagreed with gyro. {5} dropped for turning the wrong way."),
    JA("ジャイロの回転を固定して {0} ペアを検証:\n{1} ペアがそのインライアを採用 ({2} マッチを除外、{3} ペアはそれでのみ検証可能)、{4} ペアは不一致、{5} ペアは回転方向が違うため除外"),
    ZH_HANS("固定陀螺仪旋转验证了 {0} 个像对:\n{1} 个采用其内点 (剔除 {2} 个匹配，{3} 个像对只有它能验证)，{4} 个与之不符，{5} 个因转向不符而丢弃"),
    ZH_HANT("固定陀螺儀旋轉驗證了 {0} 個影像對:\n{1} 個採用其內點 (剔除 {2} 個匹配，{3} 個影像對只有它能驗證)，{4} 個與之不符，{5} 個因轉向不符而丟棄"),
    KO("자이로 회전을 고정해 {0} 쌍을 검증:\n{1} 쌍이 그 인라이어를 채택 ({2} 매칭 제외, {3} 쌍은 그것으로만 검증 가능), {4} 쌍은 불일치, {5} 쌍은 회전 방향이 달라 제외"),
    DE("{0} Paare mit festgehaltener Gyroskop-Drehung geprüft:\n{1} behielten deren Inlier ({2} Zuordnungen verworfen, {3} Paare nur so prüfbar), {4} widersprachen ihr, {5} wegen falscher Drehrichtung verworfen"),
    FR("{0} paires vérifiées avec la rotation du gyroscope fixée :\n{1} ont gardé ses inliers ({2} correspondances rejetées, {3} paires vérifiables par elle seule), {4} en désaccord, {5} écartées pour avoir tourné dans le mauvais sens"),
    ES("{0} pares verificados con la rotación del giroscopio fija:\n{1} conservaron sus inliers ({2} correspondencias rechazadas, {3} pares que solo ella verificó), {4} en desacuerdo, {5} descartados por girar en sentido erróneo"),
    PT("{0} pares verificados com a rotação do giroscópio fixa:\n{1} mantiveram os seus inliers ({2} correspondências rejeitadas, {3} pares que só ela verificou), {4} em desacordo, {5} descartados por rodar no sentido errado"),
    IT("{0} coppie verificate con la rotazione del giroscopio fissa:\n{1} ne hanno tenuto gli inlier ({2} corrispondenze rifiutate, {3} coppie verificabili solo da essa), {4} in disaccordo, {5} scartate per aver girato nel verso sbagliato"),
    NL("{0} paren geverifieerd met de gyroscooprotatie vast:\n{1} hielden zijn inliers ({2} matches verworpen, {3} paren alleen zo verifieerbaar), {4} weken ervan af, {5} verworpen om de verkeerde kant op te draaien"),
    RU("Проверено {0} пар с зафиксированным поворотом гироскопа:\n{1} взяли его инлайеры (отброшено соответствий {2}, только им проверено пар {3}), {4} с ним разошлись, {5} отброшено за поворот не в ту сторону"),
    TR("{0} çift jiroskop dönüşü sabit tutularak doğrulandı:\n{1} onun iç noktalarını tuttu ({2} eşleşme reddedildi, {3} çifti yalnızca o doğrulayabildi), {4} onunla uyuşmadı, {5} yanlış yöne döndüğü için atıldı"));

SS_MSG(sensor_gps_pairs_added,
    EN("GPS added {0} pairs of images within {1} m of each other ({2} images positioned). "
       "--no-sensor-pairs turns this off."),
    JA("GPS で互いに {1} m 以内の画像ペアを {0} 組追加 (位置付きの画像 {2} 枚)。"
       "--no-sensor-pairs で無効にできます。"),
    ZH_HANS("GPS 新增了 {0} 个相距 {1} m 以内的像对 (有位置的图像 {2} 幅)。用 --no-sensor-pairs 可关闭。"),
    ZH_HANT("GPS 新增了 {0} 個相距 {1} m 以內的影像對 (有位置的影像 {2} 幅)。用 --no-sensor-pairs 可關閉。"),
    KO("GPS 로 서로 {1} m 이내인 이미지 쌍 {0} 개를 더했습니다 (위치가 있는 이미지 {2} 장). "
       "--no-sensor-pairs 로 끌 수 있습니다."),
    DE("GPS ergänzte {0} Paare von Bildern innerhalb von {1} m zueinander ({2} Bilder "
       "positioniert). --no-sensor-pairs schaltet das ab."),
    FR("Le GPS a ajouté {0} paires d'images à moins de {1} m l'une de l'autre ({2} images "
       "positionnées). --no-sensor-pairs désactive cela."),
    ES("El GPS añadió {0} pares de imágenes a menos de {1} m entre sí ({2} imágenes "
       "posicionadas). --no-sensor-pairs lo desactiva."),
    PT("O GPS acrescentou {0} pares de imagens a menos de {1} m uma da outra ({2} imagens "
       "posicionadas). --no-sensor-pairs desliga isso."),
    IT("Il GPS ha aggiunto {0} coppie di immagini entro {1} m l'una dall'altra ({2} immagini "
       "posizionate). --no-sensor-pairs lo disattiva."),
    NL("GPS voegde {0} paren beelden binnen {1} m van elkaar toe ({2} beelden gepositioneerd). "
       "--no-sensor-pairs zet dit uit."),
    RU("GPS добавил {0} пар снимков ближе {1} м друг к другу (с позицией: {2} снимков). "
       "--no-sensor-pairs это отключает."),
    TR("GPS birbirine {1} m içinde {0} görüntü çifti ekledi ({2} görüntü konumlandı). "
       "--no-sensor-pairs bunu kapatır."));

SS_MSG(map_sequence_summary,
    EN("Poses the sequence neighbours settled against the rest of the model: {0}; "
       "registrations they carried past the inlier ratio: {1}"),
    JA("モデルの他の部分に対してシーケンスの近傍が確定した姿勢: {0}、"
       "近傍がインライア率の門を通した登録: {1}"),
    ZH_HANS("由序列相邻帧而非模型其余部分决定的位姿: {0}; 由相邻帧担保通过内点率门槛的注册: {1}"),
    ZH_HANT("由序列相鄰影格而非模型其餘部分決定的姿態: {0}; 由相鄰影格擔保通過內點率門檻的註冊: {1}"),
    KO("모델의 나머지가 아닌 시퀀스 이웃이 정한 자세: {0}, 이웃이 인라이어 비율 문턱을 넘겨 준 등록: {1}"),
    DE("Posen, die die Sequenznachbarn gegen den Rest des Modells entschieden: {0}; "
       "Registrierungen, die sie über die Inlier-Quote trugen: {1}"),
    FR("Poses tranchées par les voisines de séquence contre le reste du modèle : {0} ; "
       "enregistrements qu'elles ont fait passer le taux d'inliers : {1}"),
    ES("Poses decididas por las vecinas de la secuencia frente al resto del modelo: {0}; "
       "registros que hicieron pasar la proporción de inliers: {1}"),
    PT("Poses decididas pelas vizinhas da sequência contra o resto do modelo: {0}; "
       "registos que elas levaram além da proporção de inliers: {1}"),
    IT("Pose decise dalle vicine di sequenza contro il resto del modello: {0}; "
       "registrazioni che hanno fatto passare la quota di inlier: {1}"),
    NL("Poses die de reeksburen tegen de rest van het model beslisten: {0}; "
       "registraties die zij voorbij de inlier-verhouding droegen: {1}"),
    RU("Поз, решённых соседями по последовательности вопреки остальной модели: {0}; "
       "регистраций, проведённых ими мимо порога доли инлайеров: {1}"),
    TR("Dizi komşularının modelin geri kalanına karşı belirlediği pozlar: {0}; "
       "iç nokta oranını aşmalarını sağladıkları kayıtlar: {1}"));

SS_MSG(match_sequence_added,
    EN("sequence windows added pairs: {0}, on top of chosen pairs: {1} (window pairs: {2})"),
    JA("シーケンスのウィンドウで追加したペア: {0}、選択済みペア: {1}（ウィンドウのペア: {2}）"),
    ZH_HANS("序列窗口新增的像对：{0}，此外已选像对：{1}（窗口像对：{2}）"),
    ZH_HANT("序列視窗新增的影像對：{0}，此外已選影像對：{1}（視窗影像對：{2}）"),
    KO("시퀀스 창으로 더한 쌍: {0}, 선택된 쌍: {1}(창 쌍: {2})"),
    DE("Sequenzfenster ergänzten Paare: {0}, zu gewählten Paaren: {1} (Fensterpaare: {2})"),
    FR("les fenêtres de séquence ont ajouté des paires : {0}, en plus des paires "
       "choisies : {1} (paires de fenêtre : {2})"),
    ES("las ventanas de secuencia añadieron pares: {0}, además de los pares elegidos: {1} "
       "(pares de ventana: {2})"),
    PT("as janelas de sequência acrescentaram pares: {0}, além dos pares escolhidos: {1} "
       "(pares de janela: {2})"),
    IT("le finestre di sequenza hanno aggiunto coppie: {0}, oltre alle coppie scelte: {1} "
       "(coppie di finestra: {2})"),
    NL("reeksvensters voegden paren toe: {0}, bovenop gekozen paren: {1} (vensterparen: {2})"),
    RU("окна последовательностей добавили пар: {0}, к выбранным парам: {1} (пар в окнах: {2})"),
    TR("dizi pencereleri çift ekledi: {0}, seçilmiş çiftlere ek olarak: {1} (pencere çifti: {2})"));

}  // namespace sfm
}  // namespace msg
}  // namespace i18n
}  // namespace spirula

#include "i18n/EndCatalog.h"
