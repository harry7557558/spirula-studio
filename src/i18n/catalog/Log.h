#pragma once

// What the progress line and the log panel say while a job runs.
//
// Two kinds of text end up in that panel and only one of them is here:
//
//   OURS -- the stage names, the notes, the "here is what I did with your
//   folder" lines. They are written for the person watching, so they are
//   translated, and the stage names doubly so: the same string is the caption
//   above the progress bar.
//
//   THE CHILD PROCESS'S -- every line COLMAP or ffmpeg prints. Passed through
//   verbatim. They are English, they are what a bug report is pasted from, and
//   they are not ours to rewrite.
//
// So a log in Japanese is Japanese around English, which is honest: the
// English parts are the ones that came from somewhere else.
//
// `spirula sfm` is the exception that proves the rule -- it is a child process
// but it is OURS, so it translates itself, out of i18n/catalog/Sfm.h and
// through src/sfm/core/Log.h.

#include "i18n/BeginCatalog.h"

namespace spirula {
namespace i18n {
namespace msg {
namespace log {

// ===========================================================================
// Stages -- also the caption above the progress bar
// ===========================================================================

SS_MSG(stage_collecting_photos,
    EN("Collecting photos"),
    JA("写真を集めています"),
    ZH_HANS("正在收集照片"),
    ZH_HANT("正在收集照片"),
    KO("사진을 모으는 중"),
    DE("Fotos werden zusammengetragen"),
    FR("Collecte des photos"),
    ES("Recopilando las fotos"),
    PT("Reunindo as fotos"),
    IT("Raccolta delle foto"),
    NL("Foto's verzamelen"),
    RU("Сбор фотографий"),
    TR("Fotoğraflar toplanıyor"));

SS_MSG(stage_extract_gpu,
    EN("Extracting frames (GPU decode)"),
    JA("フレームを取り出しています（GPUデコード）"),
    ZH_HANS("正在提取帧（GPU 解码）"),
    ZH_HANT("正在擷取影格（GPU 解碼）"),
    KO("프레임을 뽑는 중(GPU 디코딩)"),
    DE("Einzelbilder werden entnommen (GPU-Dekodierung)"),
    FR("Extraction des images (décodage GPU)"),
    ES("Extrayendo fotogramas (decodificación por GPU)"),
    PT("Extraindo quadros (decodificação na GPU)"),
    IT("Estrazione dei fotogrammi (decodifica GPU)"),
    NL("Beelden uitpakken (GPU-decodering)"),
    RU("Извлечение кадров (декодирование на GPU)"),
    TR("Kareler çıkarılıyor (GPU çözümü)"));

SS_MSG(stage_extract_mask_gpu,
    EN("Extracting frames and masking (GPU)"),
    JA("フレームの取り出しとマスク作成をしています（GPU）"),
    ZH_HANS("正在提取帧并生成蒙版（GPU）"),
    ZH_HANT("正在擷取影格並產生遮罩（GPU）"),
    KO("프레임을 뽑고 마스크를 만드는 중(GPU)"),
    DE("Einzelbilder entnehmen und maskieren (GPU)"),
    FR("Extraction des images et masquage (GPU)"),
    ES("Extrayendo fotogramas y enmascarando (GPU)"),
    PT("Extraindo quadros e mascarando (GPU)"),
    IT("Estrazione dei fotogrammi e mascheratura (GPU)"),
    NL("Beelden uitpakken en maskeren (GPU)"),
    RU("Извлечение кадров и маскирование (GPU)"),
    TR("Kareler çıkarılıyor ve maskeleniyor (GPU)"));

SS_MSG(stage_extract_candidates,
    EN("Extracting candidate frames (FFmpeg)"),
    JA("候補となるフレームを取り出しています（FFmpeg）"),
    ZH_HANS("正在提取候选帧（FFmpeg）"),
    ZH_HANT("正在擷取候選影格（FFmpeg）"),
    KO("후보 프레임을 뽑는 중(FFmpeg)"),
    DE("Kandidatenbilder werden entnommen (FFmpeg)"),
    FR("Extraction des images candidates (FFmpeg)"),
    ES("Extrayendo fotogramas candidatos (FFmpeg)"),
    PT("Extraindo quadros candidatos (FFmpeg)"),
    IT("Estrazione dei fotogrammi candidati (FFmpeg)"),
    NL("Kandidaatbeelden uitpakken (FFmpeg)"),
    RU("Извлечение кадров-кандидатов (FFmpeg)"),
    TR("Aday kareler çıkarılıyor (FFmpeg)"));

SS_MSG(stage_extract_ffmpeg,
    EN("Extracting frames (FFmpeg)"),
    JA("フレームを取り出しています（FFmpeg）"),
    ZH_HANS("正在提取帧（FFmpeg）"),
    ZH_HANT("正在擷取影格（FFmpeg）"),
    KO("프레임을 뽑는 중(FFmpeg)"),
    DE("Einzelbilder werden entnommen (FFmpeg)"),
    FR("Extraction des images (FFmpeg)"),
    ES("Extrayendo fotogramas (FFmpeg)"),
    PT("Extraindo quadros (FFmpeg)"),
    IT("Estrazione dei fotogrammi (FFmpeg)"),
    NL("Beelden uitpakken (FFmpeg)"),
    RU("Извлечение кадров (FFmpeg)"),
    TR("Kareler çıkarılıyor (FFmpeg)"));

// {0} is the track number inside a multi-track file (an Insta360 .insv holds
// one per lens).
SS_MSG(stage_split_track,
    EN("Splitting video track {0}"),
    JA("動画のトラック {0} を分けています"),
    ZH_HANS("正在拆分视频轨道 {0}"),
    ZH_HANT("正在拆分影片軌道 {0}"),
    KO("영상 트랙 {0} 분리 중"),
    DE("Videospur {0} wird aufgeteilt"),
    FR("Séparation de la piste vidéo {0}"),
    ES("Separando la pista de vídeo {0}"),
    PT("Separando a trilha de vídeo {0}"),
    IT("Separazione della traccia video {0}"),
    NL("Videospoor {0} splitsen"),
    RU("Разделение видеодорожки {0}"),
    TR("{0} numaralı video izi ayrılıyor"));

SS_MSG(stage_select_sharpest,
    EN("Selecting sharpest frames (multithreaded)"),
    JA("いちばん鮮明なフレームを選んでいます（マルチスレッド）"),
    ZH_HANS("正在挑选最清晰的帧（多线程）"),
    ZH_HANT("正在挑選最清晰的影格（多執行緒）"),
    KO("가장 선명한 프레임을 고르는 중(멀티스레드)"),
    DE("Schärfste Einzelbilder werden ausgewählt (mehrere Threads)"),
    FR("Sélection des images les plus nettes (multithread)"),
    ES("Seleccionando los fotogramas más nítidos (multihilo)"),
    PT("Selecionando os quadros mais nítidos (multithread)"),
    IT("Selezione dei fotogrammi più nitidi (multithread)"),
    NL("Scherpste beelden kiezen (meerdere threads)"),
    RU("Выбор самых резких кадров (в несколько потоков)"),
    TR("En net kareler seçiliyor (çok iş parçacıklı)"));

SS_MSG(stage_masks_builtin,
    EN("Generating masks (segmentation)"),
    JA("マスクを作成しています（セグメンテーション）"),
    ZH_HANS("正在生成蒙版（分割）"),
    ZH_HANT("正在產生遮罩（分割）"),
    KO("마스크를 만드는 중(분할)"),
    DE("Masken werden erzeugt (Segmentierung)"),
    FR("Génération des masques (segmentation)"),
    ES("Generando las máscaras (segmentación)"),
    PT("Gerando as máscaras (segmentação)"),
    IT("Generazione delle maschere (segmentazione)"),
    NL("Maskers maken (segmentatie)"),
    RU("Создание масок (сегментация)"),
    TR("Maskeler oluşturuluyor (bölütleme)"));

SS_MSG(stage_frame_mask,
    EN("Masking the fixed areas of the frame"),
    JA("画面の決まった位置を隠しています"),
    ZH_HANS("正在遮住画面中固定的区域"),
    ZH_HANT("正在遮住畫面中固定的區域"),
    KO("화면에서 늘 같은 자리를 가리는 중"),
    DE("Die festen Bereiche des Bildes werden maskiert"),
    FR("Masquage des zones fixes de l'image"),
    ES("Enmascarando las zonas fijas del fotograma"),
    PT("Mascarando as áreas fixas do quadro"),
    IT("Mascheratura delle zone fisse del fotogramma"),
    NL("De vaste gebieden van het beeld maskeren"),
    RU("Маскирование постоянных участков кадра"),
    TR("Karenin sabit alanları maskeleniyor"));

SS_MSG(frame_mask_border,
    EN("{0}: border found -- {1}% of the frame is kept"),
    JA("{0}: 枠が見つかりました -- 画面の {1}% を残します"),
    ZH_HANS("{0}：找到边框 —— 保留画面的 {1}%"),
    ZH_HANT("{0}：找到邊框 —— 保留畫面的 {1}%"),
    KO("{0}: 테두리를 찾았습니다 -- 화면의 {1}% 를 남깁니다"),
    DE("{0}: Rand gefunden -- {1} % des Bildes bleiben"),
    FR("{0} : bord trouvé -- {1} % de l'image est conservé"),
    ES("{0}: borde encontrado; se conserva el {1} % del fotograma"),
    PT("{0}: borda encontrada -- {1}% do quadro fica"),
    IT("{0}: bordo trovato -- resta il {1}% del fotogramma"),
    NL("{0}: rand gevonden -- {1}% van het beeld blijft"),
    RU("{0}: край найден -- остаётся {1} % кадра"),
    TR("{0}: kenar bulundu -- karenin %{1} kadarı kalıyor"));

SS_MSG(frame_mask_no_border,
    EN("{0}: no border found, so none was cut"),
    JA("{0}: 枠が見つからなかったので、何も切り取っていません"),
    ZH_HANS("{0}：没找到边框，因此没有裁掉任何东西"),
    ZH_HANT("{0}：沒找到邊框，因此沒有裁掉任何東西"),
    KO("{0}: 테두리를 찾지 못해 아무것도 잘라내지 않았습니다"),
    DE("{0}: kein Rand gefunden, also wurde keiner weggenommen"),
    FR("{0} : aucun bord trouvé, donc rien n'a été retiré"),
    ES("{0}: no se encontró borde, así que no se quitó ninguno"),
    PT("{0}: nenhuma borda encontrada, então nada foi tirado"),
    IT("{0}: nessun bordo trovato, quindi non ne è stato tolto alcuno"),
    NL("{0}: geen rand gevonden, dus er is er geen weggehaald"),
    RU("{0}: край не найден, поэтому ничего не срезано"),
    TR("{0}: kenar bulunamadı, bu yüzden hiçbiri kesilmedi"));

SS_MSG(masks_combined_in_place,
    EN("The masks in {0} are replaced by their combination with the frame mask"),
    JA("{0} のマスクは、フレームマスクと合成したもので置き換わります"),
    ZH_HANS("{0} 里的蒙版将被它与画面蒙版合并后的结果替换"),
    ZH_HANT("{0} 裡的遮罩將被它與畫面遮罩合併後的結果取代"),
    KO("{0} 의 마스크는 프레임 마스크와 합친 결과로 바뀝니다"),
    DE("Die Masken in {0} werden durch ihre Verbindung mit der Bildmaske ersetzt"),
    FR("Les masques de {0} sont remplacés par leur combinaison avec le masque d'image"),
    ES("Las máscaras de {0} se sustituyen por su combinación con la máscara de imagen"),
    PT("As máscaras em {0} são substituídas pela combinação com a máscara de imagem"),
    IT("Le maschere in {0} sono sostituite dalla loro unione con la maschera di inquadratura"),
    NL("De maskers in {0} worden vervangen door hun combinatie met het beeldmasker"),
    RU("Маски в {0} заменяются их сочетанием с маской кадра"),
    TR("{0} içindeki maskeler, kare maskesiyle birleştirilmiş hâlleriyle değiştirilir"));

SS_MSG(stage_finding_features,
    EN("Finding features"),
    JA("特徴点を探しています"),
    ZH_HANS("正在寻找特征点"),
    ZH_HANT("正在尋找特徵點"),
    KO("특징점을 찾는 중"),
    DE("Merkmale werden gesucht"),
    FR("Recherche des points caractéristiques"),
    ES("Buscando puntos característicos"),
    PT("Procurando pontos característicos"),
    IT("Ricerca dei punti caratteristici"),
    NL("Kenmerken zoeken"),
    RU("Поиск особых точек"),
    TR("Öznitelikler aranıyor"));

SS_MSG(stage_matching_images,
    EN("Matching images"),
    JA("画像どうしを照合しています"),
    ZH_HANS("正在匹配图像"),
    ZH_HANT("正在比對影像"),
    KO("이미지끼리 맞춰 보는 중"),
    DE("Bilder werden einander zugeordnet"),
    FR("Mise en correspondance des images"),
    ES("Emparejando las imágenes"),
    PT("Correspondendo as imagens"),
    IT("Corrispondenza tra le immagini"),
    NL("Beelden aan elkaar koppelen"),
    RU("Сопоставление снимков"),
    TR("Görüntüler eşleştiriliyor"));

SS_MSG(stage_reading_features,
    EN("Reading the features"),
    JA("特徴点を読み込んでいます"),
    ZH_HANS("正在读取特征点"),
    ZH_HANT("正在讀取特徵點"),
    KO("특징점을 읽는 중"),
    DE("Merkmale werden gelesen"),
    FR("Lecture des points caractéristiques"),
    ES("Leyendo los rasgos"),
    PT("Lendo os pontos característicos"),
    IT("Lettura dei punti caratteristici"),
    NL("Kenmerken inlezen"),
    RU("Чтение признаков"),
    TR("Öznitelikler okunuyor"));

SS_MSG(stage_selecting_pairs,
    EN("Choosing which images to compare"),
    JA("比べる画像の組を選んでいます"),
    ZH_HANS("正在挑选要比对的图像组合"),
    ZH_HANT("正在挑選要比對的影像組合"),
    KO("비교할 이미지 짝을 고르는 중"),
    DE("Es wird ausgewählt, welche Bilder verglichen werden"),
    FR("Choix des images à comparer"),
    ES("Eligiendo qué imágenes comparar"),
    PT("Escolhendo quais imagens comparar"),
    IT("Scelta delle immagini da confrontare"),
    NL("Kiezen welke beelden vergeleken worden"),
    RU("Выбор снимков для сравнения"),
    TR("Hangi görüntülerin karşılaştırılacağı seçiliyor"));

SS_MSG(stage_measuring_focals,
    EN("Measuring each camera's focal length"),
    JA("各カメラの焦点距離を測っています"),
    ZH_HANS("正在测量每台相机的焦距"),
    ZH_HANT("正在測量每台相機的焦距"),
    KO("각 카메라의 초점 거리를 재는 중"),
    DE("Die Brennweite jeder Kamera wird gemessen"),
    FR("Mesure de la focale de chaque caméra"),
    ES("Midiendo la distancia focal de cada cámara"),
    PT("Medindo a distância focal de cada câmera"),
    IT("Misura della focale di ogni fotocamera"),
    NL("De brandpuntsafstand van elke camera wordt gemeten"),
    RU("Измерение фокусного расстояния каждой камеры"),
    TR("Her kameranın odak uzaklığı ölçülüyor"));

SS_MSG(stage_seeding,
    EN("Choosing the lens and a starting pair"),
    JA("レンズと最初のペアを決めています"),
    ZH_HANS("正在确定镜头和起始像对"),
    ZH_HANT("正在確定鏡頭和起始影像對"),
    KO("렌즈와 시작 쌍을 고르는 중"),
    DE("Objektiv und Startpaar werden gewählt"),
    FR("Choix de l'objectif et d'une paire de départ"),
    ES("Eligiendo el objetivo y un par inicial"),
    PT("Escolhendo a lente e um par inicial"),
    IT("Scelta dell'obiettivo e di una coppia iniziale"),
    NL("Lens en startpaar kiezen"),
    RU("Выбор объектива и стартовой пары"),
    TR("Objektif ve bir başlangıç çifti seçiliyor"));

SS_MSG(stage_refining,
    EN("Refining the finished model"),
    JA("完成したモデルを調整しています"),
    ZH_HANS("正在精修完成的模型"),
    ZH_HANT("正在精修完成的模型"),
    KO("완성된 모델을 다듬는 중"),
    DE("Das fertige Modell wird verfeinert"),
    FR("Affinage du modèle terminé"),
    ES("Afinando el modelo terminado"),
    PT("Refinando o modelo pronto"),
    IT("Rifinitura del modello finito"),
    NL("Het voltooide model verfijnen"),
    RU("Уточнение готовой модели"),
    TR("Biten model iyileştiriliyor"));

SS_MSG(stage_reconstructing,
    EN("Reconstructing cameras"),
    JA("カメラ位置を復元しています"),
    ZH_HANS("正在恢复相机位姿"),
    ZH_HANT("正在還原相機位姿"),
    KO("카메라 위치를 복원하는 중"),
    DE("Kamerastandpunkte werden rekonstruiert"),
    FR("Reconstruction des caméras"),
    ES("Reconstruyendo las cámaras"),
    PT("Reconstruindo as câmeras"),
    IT("Ricostruzione delle fotocamere"),
    NL("Camerastandpunten reconstrueren"),
    RU("Восстановление положений камер"),
    TR("Kamera konumları yeniden kuruluyor"));

SS_MSG(stage_reconstructing_features,
    EN("Reconstructing (finding features)"),
    JA("復元しています（特徴点の抽出）"),
    ZH_HANS("正在重建（寻找特征点）"),
    ZH_HANT("正在重建（尋找特徵點）"),
    KO("복원하는 중(특징점 찾기)"),
    DE("Rekonstruktion (Merkmalssuche)"),
    FR("Reconstruction (recherche des points caractéristiques)"),
    ES("Reconstruyendo (buscando puntos característicos)"),
    PT("Reconstruindo (procurando pontos característicos)"),
    IT("Ricostruzione (ricerca dei punti caratteristici)"),
    NL("Reconstructie (kenmerken zoeken)"),
    RU("Восстановление (поиск особых точек)"),
    TR("Yeniden kuruluyor (öznitelik arama)"));

SS_MSG(stage_cleaning_up,
    EN("Cleaning up"),
    JA("後片付けをしています"),
    ZH_HANS("正在清理"),
    ZH_HANT("正在清理"),
    KO("정리하는 중"),
    DE("Aufräumen"),
    FR("Nettoyage"),
    ES("Limpiando"),
    PT("Limpando"),
    IT("Pulizia"),
    NL("Opruimen"),
    RU("Очистка"),
    TR("Temizleniyor"));

SS_MSG(stage_done,
    EN("Done"),
    JA("完了"),
    ZH_HANS("完成"),
    ZH_HANT("完成"),
    KO("완료"),
    DE("Fertig"),
    FR("Terminé"),
    ES("Listo"),
    PT("Concluído"),
    IT("Fatto"),
    NL("Klaar"),
    RU("Готово"),
    TR("Bitti"));

// ---- COLMAP's stages ------------------------------------------------------

SS_MSG(stage_vocab_download,
    EN("Downloading vocabulary tree (one-time, ~150 MB)"),
    JA("ボキャブラリツリーをダウンロードしています（初回のみ、約150 MB）"),
    ZH_HANS("正在下载词汇树（仅一次，约 150 MB）"),
    ZH_HANT("正在下載詞彙樹（僅一次，約 150 MB）"),
    KO("어휘 트리를 내려받는 중(최초 1회, 약 150 MB)"),
    DE("Vokabelbaum wird heruntergeladen (einmalig, ca. 150 MB)"),
    FR("Téléchargement de l'arbre de vocabulaire (une seule fois, ~150 Mo)"),
    ES("Descargando el árbol de vocabulario (una sola vez, ~150 MB)"),
    PT("Baixando a árvore de vocabulário (uma única vez, ~150 MB)"),
    IT("Download dell'albero di vocabolario (una sola volta, ~150 MB)"),
    NL("Vocabulaireboom downloaden (eenmalig, ~150 MB)"),
    RU("Загрузка словарного дерева (один раз, ~150 МБ)"),
    TR("Sözcük ağacı indiriliyor (tek seferlik, ~150 MB)"));

SS_MSG(stage_colmap_features,
    EN("Extracting features (colmap)"),
    JA("特徴点を抽出しています（colmap）"),
    ZH_HANS("正在提取特征点（colmap）"),
    ZH_HANT("正在擷取特徵點（colmap）"),
    KO("특징점을 뽑는 중(colmap)"),
    DE("Merkmale werden extrahiert (colmap)"),
    FR("Extraction des points caractéristiques (colmap)"),
    ES("Extrayendo puntos característicos (colmap)"),
    PT("Extraindo pontos característicos (colmap)"),
    IT("Estrazione dei punti caratteristici (colmap)"),
    NL("Kenmerken extraheren (colmap)"),
    RU("Извлечение особых точек (colmap)"),
    TR("Öznitelikler çıkarılıyor (colmap)"));

SS_MSG(stage_colmap_features_aliked,
    EN("Extracting features (colmap, ALIKED)"),
    JA("特徴点を抽出しています（colmap、ALIKED）"),
    ZH_HANS("正在提取特征点（colmap、ALIKED）"),
    ZH_HANT("正在擷取特徵點（colmap、ALIKED）"),
    KO("특징점을 뽑는 중(colmap, ALIKED)"),
    DE("Merkmale werden extrahiert (colmap, ALIKED)"),
    FR("Extraction des points caractéristiques (colmap, ALIKED)"),
    ES("Extrayendo puntos característicos (colmap, ALIKED)"),
    PT("Extraindo pontos característicos (colmap, ALIKED)"),
    IT("Estrazione dei punti caratteristici (colmap, ALIKED)"),
    NL("Kenmerken extraheren (colmap, ALIKED)"),
    RU("Извлечение особых точек (colmap, ALIKED)"),
    TR("Öznitelikler çıkarılıyor (colmap, ALIKED)"));

SS_MSG(stage_match_vocab,
    EN("Matching features (vocabulary tree)"),
    JA("特徴点を照合しています（ボキャブラリツリー）"),
    ZH_HANS("正在匹配特征点（词汇树）"),
    ZH_HANT("正在比對特徵點（詞彙樹）"),
    KO("특징점을 맞춰 보는 중(어휘 트리)"),
    DE("Merkmale werden zugeordnet (Vokabelbaum)"),
    FR("Mise en correspondance (arbre de vocabulaire)"),
    ES("Emparejando puntos característicos (árbol de vocabulario)"),
    PT("Correspondendo pontos característicos (árvore de vocabulário)"),
    IT("Corrispondenza dei punti caratteristici (albero di vocabolario)"),
    NL("Kenmerken koppelen (vocabulaireboom)"),
    RU("Сопоставление особых точек (словарное дерево)"),
    TR("Öznitelikler eşleştiriliyor (sözcük ağacı)"));

SS_MSG(stage_match_sequential,
    EN("Matching features (sequential)"),
    JA("特徴点を照合しています（連続フレーム）"),
    ZH_HANS("正在匹配特征点（顺序）"),
    ZH_HANT("正在比對特徵點（順序）"),
    KO("특징점을 맞춰 보는 중(순차)"),
    DE("Merkmale werden zugeordnet (fortlaufend)"),
    FR("Mise en correspondance (séquentielle)"),
    ES("Emparejando puntos característicos (secuencial)"),
    PT("Correspondendo pontos característicos (sequencial)"),
    IT("Corrispondenza dei punti caratteristici (sequenziale)"),
    NL("Kenmerken koppelen (opeenvolgend)"),
    RU("Сопоставление особых точек (последовательное)"),
    TR("Öznitelikler eşleştiriliyor (ardışık)"));

SS_MSG(stage_match_exhaustive,
    EN("Matching features (exhaustive)"),
    JA("特徴点を照合しています（総当たり）"),
    ZH_HANS("正在匹配特征点（穷举）"),
    ZH_HANT("正在比對特徵點（窮舉）"),
    KO("특징점을 맞춰 보는 중(전수 비교)"),
    DE("Merkmale werden zugeordnet (vollständig)"),
    FR("Mise en correspondance (exhaustive)"),
    ES("Emparejando puntos característicos (exhaustivo)"),
    PT("Correspondendo pontos característicos (exaustivo)"),
    IT("Corrispondenza dei punti caratteristici (esaustiva)"),
    NL("Kenmerken koppelen (uitputtend)"),
    RU("Сопоставление особых точек (полный перебор)"),
    TR("Öznitelikler eşleştiriliyor (tam karşılaştırma)"));

SS_MSG(stage_colmap_mapper,
    EN("Reconstructing cameras (mapper)"),
    JA("カメラ位置を復元しています（mapper）"),
    ZH_HANS("正在恢复相机位姿（mapper）"),
    ZH_HANT("正在還原相機位姿（mapper）"),
    KO("카메라 위치를 복원하는 중(mapper)"),
    DE("Kamerastandpunkte werden rekonstruiert (mapper)"),
    FR("Reconstruction des caméras (mapper)"),
    ES("Reconstruyendo las cámaras (mapper)"),
    PT("Reconstruindo as câmeras (mapper)"),
    IT("Ricostruzione delle fotocamere (mapper)"),
    NL("Camerastandpunten reconstrueren (mapper)"),
    RU("Восстановление положений камер (mapper)"),
    TR("Kamera konumları yeniden kuruluyor (mapper)"));

SS_MSG(stage_merge_models,
    EN("Merging partial models"),
    JA("部分的なモデルをつなぎ合わせています"),
    ZH_HANS("正在合并零散的模型"),
    ZH_HANT("正在合併零散的模型"),
    KO("조각난 모델을 합치는 중"),
    DE("Teilmodelle werden zusammengeführt"),
    FR("Fusion des modèles partiels"),
    ES("Uniendo los modelos parciales"),
    PT("Juntando os modelos parciais"),
    IT("Unione dei modelli parziali"),
    NL("Deelmodellen samenvoegen"),
    RU("Объединение частичных моделей"),
    TR("Parçalı modeller birleştiriliyor"));

SS_MSG(stage_bundle_adjust,
    EN("Refining cameras (bundle adjustment)"),
    JA("カメラ位置を微調整しています（バンドル調整）"),
    ZH_HANS("正在微调相机位姿（光束法平差）"),
    ZH_HANT("正在微調相機位姿（光束法平差）"),
    KO("카메라 위치를 다듬는 중(번들 조정)"),
    DE("Kamerastandpunkte werden verfeinert (Bündelblockausgleichung)"),
    FR("Affinement des caméras (ajustement de faisceaux)"),
    ES("Afinando las cámaras (ajuste de haces)"),
    PT("Refinando as câmeras (ajuste de feixes)"),
    IT("Affinamento delle fotocamere (bundle adjustment)"),
    NL("Camerastandpunten verfijnen (bundeladjustering)"),
    RU("Уточнение положений камер (уравнивание связок)"),
    TR("Kamera konumları iyileştiriliyor (demet dengelemesi)"));

// ===========================================================================
// Notes -- what happened to the user's folder, and what to do about it
// ===========================================================================

// {0} the folder, {1} how many images.
SS_MSG(found_images,
    EN("Found {0} images in {1}"),
    JA("{1} に画像が {0} 枚見つかりました"),
    ZH_HANS("在 {1} 中找到 {0} 张图像"),
    ZH_HANT("在 {1} 中找到 {0} 張影像"),
    KO("{1}에서 이미지 {0}장을 찾았습니다"),
    DE("{0} Bilder in {1} gefunden"),
    FR("{0} images trouvées dans {1}"),
    ES("Se encontraron {0} imágenes en {1}"),
    PT("Encontradas {0} imagens em {1}"),
    IT("Trovate {0} immagini in {1}"),
    NL("{0} beelden gevonden in {1}"),
    RU("Найдено изображений: {0} (в {1})"),
    TR("{1} içinde {0} görüntü bulundu"));

SS_MSG(using_bundled_masks,
    EN("Using the masks that came with the photos: {0}"),
    JA("写真に付いていたマスクを使います: {0}"),
    ZH_HANS("使用随照片一起提供的蒙版：{0}"),
    ZH_HANT("使用隨照片一起提供的遮罩：{0}"),
    KO("사진에 딸려 온 마스크를 사용합니다: {0}"),
    DE("Die mitgelieferten Masken werden verwendet: {0}"),
    FR("Utilisation des masques fournis avec les photos : {0}"),
    ES("Se usan las máscaras que venían con las fotos: {0}"),
    PT("Usando as máscaras que vieram com as fotos: {0}"),
    IT("Si usano le maschere fornite con le foto: {0}"),
    NL("De meegeleverde maskers worden gebruikt: {0}"),
    RU("Используются маски, приложенные к фотографиям: {0}"),
    TR("Fotoğraflarla birlikte gelen maskeler kullanılıyor: {0}"));

// {0} is a whole number of degrees.
SS_MSG(scanning_motion,
    EN("Looking at the motion: {0} of {1} frames of {2}"),
    JA("動きを調べています: {2} の {1} フレーム中 {0} フレーム"),
    ZH_HANS("正在分析运动：{2} 的 {1} 帧中已看 {0} 帧"),
    ZH_HANT("正在分析運動：{2} 的 {1} 影格中已看 {0} 影格"),
    KO("움직임을 살펴보는 중: {2}의 {1}개 프레임 중 {0}개"),
    DE("Die Bewegung wird angesehen: {0} von {1} Einzelbildern von {2}"),
    FR("Lecture du mouvement : {0} images sur {1} de {2}"),
    ES("Mirando el movimiento: {0} de {1} fotogramas de {2}"),
    PT("A ver o movimento: {0} de {1} quadros de {2}"),
    IT("Si guarda il movimento: {0} di {1} fotogrammi di {2}"),
    NL("De beweging wordt bekeken: {0} van {1} beelden van {2}"),
    RU("Изучается движение: {0} из {1} кадров файла {2}"),
    TR("Hareket inceleniyor: {2} dosyasının {1} karesinden {0} tanesi"));

SS_MSG(track_summary,
    EN("Camera tracking: {0} of {1} frames posed in {2} chunk(s), {3} s."),
    JA("カメラ追跡: {1} フレーム中 {0} フレームの姿勢を {2} 区間で求めました（{3} 秒）。"),
    ZH_HANS("相机跟踪：{1} 帧中有 {0} 帧得到位姿，分为 {2} 段，用时 {3} 秒。"),
    ZH_HANT("相機追蹤：{1} 影格中有 {0} 影格得到位姿，分為 {2} 段，用時 {3} 秒。"),
    KO("카메라 추적: {1}개 프레임 중 {0}개의 자세를 {2}개 구간으로 구했습니다({3}초)."),
    DE("Kameraverfolgung: {0} von {1} Bildern in {2} Abschnitt(en) verortet, {3} s."),
    FR("Suivi de caméra : {0} images sur {1} positionnées en {2} segment(s), {3} s."),
    ES("Seguimiento de cámara: {0} de {1} fotogramas con pose en {2} tramo(s), {3} s."),
    PT("Rastreio da câmera: {0} de {1} quadros com pose em {2} trecho(s), {3} s."),
    IT("Tracciamento camera: {0} fotogrammi su {1} con posa in {2} tratto/i, {3} s."),
    NL("Camera volgen: {0} van {1} beelden geplaatst in {2} stuk(ken), {3} s."),
    RU("Отслеживание камеры: позы для {0} из {1} кадров, участков: {2}, {3} с."),
    TR("Kamera izleme: {1} kareden {0} tanesi {2} parçada konumlandı, {3} sn."));

SS_MSG(track_poses,
    EN("Camera track: {0} of {1} posed frames are in metres through the file's lens calibration; their poses start the reconstruction."),
    JA("カメラ軌跡: 姿勢のある {1} フレーム中 {0} フレームは、ファイルのレンズ校正によりメートル単位です。その姿勢から再構成を始めます。"),
    ZH_HANS("相机轨迹：{1} 个有位姿的帧中有 {0} 帧通过文件的镜头标定得到米制尺度；重建从这些位姿开始。"),
    ZH_HANT("相機軌跡：{1} 個有位姿的影格中有 {0} 個透過檔案的鏡頭校正得到公尺尺度；重建從這些位姿開始。"),
    KO("카메라 궤적: 자세가 있는 {1}개 프레임 중 {0}개가 파일의 렌즈 보정으로 미터 단위입니다. 이 자세에서 재구성을 시작합니다."),
    DE("Kamerabahn: {0} von {1} verorteten Bildern liegen über die Linsenkalibrierung der Datei in Metern vor; ihre Posen starten die Rekonstruktion."),
    FR("Trajectoire de caméra : {0} des {1} images positionnées sont en mètres grâce à l’étalonnage d’objectif du fichier ; leurs poses lancent la reconstruction."),
    ES("Trayectoria de cámara: {0} de {1} fotogramas con pose están en metros gracias a la calibración de lente del archivo; sus poses inician la reconstrucción."),
    PT("Trajetória da câmera: {0} de {1} quadros com pose estão em metros pela calibração de lente do arquivo; suas poses iniciam a reconstrução."),
    IT("Traiettoria camera: {0} dei {1} fotogrammi con posa sono in metri grazie alla calibrazione dell’obiettivo nel file; le loro pose avviano la ricostruzione."),
    NL("Camerabaan: {0} van {1} geplaatste beelden staan in meters via de lenskalibratie van het bestand; hun poses starten de reconstructie."),
    RU("Траектория камеры: {0} из {1} кадров с позой заданы в метрах по калибровке объектива из файла; с их поз начинается реконструкция."),
    TR("Kamera izi: konumu olan {1} kareden {0} tanesi dosyanın mercek kalibrasyonu sayesinde metre cinsinden; yeniden yapılandırma bu konumlardan başlar."));

SS_MSG(track_poses_unscaled,
    EN("Camera track: {0} posed frames with no scale in metres; their poses start the reconstruction where the matches agree."),
    JA("カメラ軌跡: 姿勢のある {0} フレームにメートル単位のスケールはありません。対応点と合う範囲で、その姿勢から再構成を始めます。"),
    ZH_HANS("相机轨迹：{0} 个带位姿的帧没有米制尺度；在与匹配一致的地方，重建从这些位姿开始。"),
    ZH_HANT("相機軌跡：{0} 個帶位姿的影格沒有公尺尺度；在與比對一致的地方，重建從這些位姿開始。"),
    KO("카메라 궤적: 자세가 있는 {0} 프레임에 미터 단위 스케일이 없습니다. 매칭과 맞는 곳에서 그 자세로 재구성을 시작합니다."),
    DE("Kamerabahn: {0} verortete Bilder ohne Maßstab in Metern; ihre Posen starten die Rekonstruktion, wo die Zuordnungen dazu passen."),
    FR("Trajectoire de caméra : {0} images positionnées sans échelle en mètres ; leurs poses amorcent la reconstruction là où les appariements concordent."),
    ES("Trayectoria de cámara: {0} fotogramas con pose sin escala en metros; sus poses inician la reconstrucción donde las correspondencias concuerdan."),
    PT("Trajetória da câmera: {0} quadros com pose sem escala em metros; suas poses iniciam a reconstrução onde as correspondências concordam."),
    IT("Traiettoria camera: {0} fotogrammi con posa senza scala in metri; le loro pose avviano la ricostruzione dove le corrispondenze concordano."),
    NL("Camerabaan: {0} geplaatste beelden zonder schaal in meters; hun poses starten de reconstructie waar de matches ermee kloppen."),
    RU("Траектория камеры: {0} кадров с позой без масштаба в метрах; с их поз начинается реконструкция там, где сопоставления с ними согласны."),
    TR("Kamera izi: konumu olan {0} karenin metre cinsinden ölçeği yok; yeniden yapılandırma, eşleşmelerin uyduğu yerde bu konumlardan başlar."));

SS_MSG(tracking_camera,
    EN("Following the camera: {0} of {1} frames of {2}"),
    JA("カメラを追跡中: {2} の {1} フレーム中 {0} フレーム"),
    ZH_HANS("正在跟踪相机：{2} 的 {1} 帧中的第 {0} 帧"),
    ZH_HANT("正在追蹤相機：{2} 的 {1} 個影格中的第 {0} 個"),
    KO("카메라 추적 중: {2}의 {1}개 프레임 중 {0}개"),
    DE("Kamera wird verfolgt: {0} von {1} Bildern von {2}"),
    FR("Suivi de la caméra : {0} images sur {1} de {2}"),
    ES("Siguiendo la cámara: {0} de {1} fotogramas de {2}"),
    PT("Seguindo a câmera: {0} de {1} quadros de {2}"),
    IT("Tracciamento della camera: {0} fotogrammi su {1} di {2}"),
    NL("Camera volgen: {0} van {1} beelden van {2}"),
    RU("Отслеживание камеры: {0} из {1} кадров файла {2}"),
    TR("Kamera izleniyor: {2} dosyasının {1} karesinden {0} tanesi"));

SS_MSG(track_unwritable,
    EN("The camera track could not be written to {0}; reconstruction will start without it."),
    JA("カメラ軌跡を {0} に書き込めませんでした。復元は軌跡なしで開始します。"),
    ZH_HANS("无法将相机轨迹写入 {0}；重建将在没有轨迹的情况下开始。"),
    ZH_HANT("無法將相機軌跡寫入 {0}；重建將在沒有軌跡的情況下開始。"),
    KO("카메라 궤적을 {0}에 쓸 수 없습니다. 궤적 없이 복원을 시작합니다."),
    DE("Die Kamerabahn konnte nicht nach {0} geschrieben werden; die Rekonstruktion startet ohne sie."),
    FR("La trajectoire de caméra n’a pas pu être écrite dans {0} ; la reconstruction démarrera sans elle."),
    ES("No se pudo escribir la trayectoria de cámara en {0}; la reconstrucción empezará sin ella."),
    PT("Não foi possível gravar a trajetória da câmera em {0}; a reconstrução começará sem ela."),
    IT("Impossibile scrivere la traiettoria della camera in {0}; la ricostruzione partirà senza."),
    NL("Het camerapad kon niet naar {0} worden geschreven; de reconstructie start zonder."),
    RU("Не удалось записать траекторию камеры в {0}; реконструкция начнётся без неё."),
    TR("Kamera izi {0} konumuna yazılamadı; yeniden yapılandırma onsuz başlayacak."));

SS_MSG(track_plan,
    EN("Frame plan from the camera track: {0} frames, between {1} and {2} per second."),
    JA("カメラ軌跡によるフレーム計画: {0} フレーム（毎秒 {1}〜{2} フレーム）。"),
    ZH_HANS("按相机轨迹的取帧计划：{0} 帧，每秒 {1} 到 {2} 帧。"),
    ZH_HANT("按相機軌跡的取影格計畫：{0} 影格，每秒 {1} 到 {2} 影格。"),
    KO("카메라 궤적에 따른 프레임 계획: {0}개 프레임, 초당 {1}~{2}장."),
    DE("Bildplan aus der Kamerabahn: {0} Einzelbilder, zwischen {1} und {2} pro Sekunde."),
    FR("Plan d’images d’après la trajectoire : {0} images, entre {1} et {2} par seconde."),
    ES("Plan de fotogramas según la trayectoria: {0} fotogramas, entre {1} y {2} por segundo."),
    PT("Plano de quadros pela trajetória da câmera: {0} quadros, entre {1} e {2} por segundo."),
    IT("Piano dei fotogrammi dalla traiettoria: {0} fotogrammi, tra {1} e {2} al secondo."),
    NL("Beeldplan uit de camerabaan: {0} beelden, tussen {1} en {2} per seconde."),
    RU("План кадров по траектории камеры: {0} кадров, от {1} до {2} в секунду."),
    TR("Kamera izine göre kare planı: {0} kare, saniyede {1} ile {2} arasında."));

SS_MSG(motion_plan,
    EN("Motion analysis: {0} frames planned, between {1} and {2} per second."),
    JA("動き解析: {0} フレームを予定しました（毎秒 {1}〜{2} フレーム）。"),
    ZH_HANS("运动分析：计划取 {0} 帧，每秒 {1} 到 {2} 帧。"),
    ZH_HANT("運動分析：計畫取 {0} 影格，每秒 {1} 到 {2} 影格。"),
    KO("움직임 분석: {0}개 프레임을 계획했습니다(초당 {1}~{2}장)."),
    DE("Bewegungsanalyse: {0} Einzelbilder geplant, zwischen {1} und {2} pro Sekunde."),
    FR("Analyse du mouvement : {0} images prévues, entre {1} et {2} par seconde."),
    ES("Análisis de movimiento: {0} fotogramas previstos, entre {1} y {2} por segundo."),
    PT("Análise de movimento: {0} quadros previstos, entre {1} e {2} por segundo."),
    IT("Analisi del movimento: {0} fotogrammi previsti, tra {1} e {2} al secondo."),
    NL("Bewegingsanalyse: {0} beelden gepland, tussen {1} en {2} per seconde."),
    RU("Анализ движения: запланировано {0} кадров, от {1} до {2} в секунду."),
    TR("Hareket incelemesi: {0} kare planlandı, saniyede {1} ile {2} arasında."));

SS_MSG(video_lut_applied,
    EN("Applying the colour LUT {0} to every extracted frame."),
    JA("抽出する全フレームにカラー LUT {0} を適用します。"),
    ZH_HANS("对每一帧导出画面套用颜色 LUT {0}。"),
    ZH_HANT("對每一幀輸出畫面套用色彩 LUT {0}。"),
    KO("추출하는 모든 프레임에 색상 LUT {0}을(를) 적용합니다."),
    DE("Die Farb-LUT {0} wird auf jedes extrahierte Einzelbild angewendet."),
    FR("La LUT couleur {0} est appliquée à chaque image extraite."),
    ES("Se aplica la LUT de color {0} a cada fotograma extraído."),
    PT("A LUT de cor {0} é aplicada a cada fotograma extraído."),
    IT("La LUT colore {0} viene applicata a ogni fotogramma estratto."),
    NL("De kleur-LUT {0} wordt op elk geëxtraheerd beeld toegepast."),
    RU("Цветовая LUT {0} применяется к каждому извлечённому кадру."),
    TR("{0} renk LUT'u çıkarılan her kareye uygulanıyor."));

SS_MSG(video_exposure_exif,
    EN("Each frame's EXIF records the exposure the camera logged for it."),
    JA("各フレームの EXIF に、カメラが記録した露出を書き込みます。"),
    ZH_HANS("每帧的 EXIF 写入相机记录的曝光。"),
    ZH_HANT("每幀的 EXIF 寫入相機記錄的曝光。"),
    KO("각 프레임의 EXIF에 카메라가 기록한 노출을 기록합니다."),
    DE("Die EXIF-Daten jedes Einzelbilds erhalten die von der Kamera aufgezeichnete Belichtung."),
    FR("L'EXIF de chaque image reçoit l'exposition enregistrée par la caméra."),
    ES("El EXIF de cada fotograma recoge la exposición registrada por la cámara."),
    PT("O EXIF de cada fotograma regista a exposição gravada pela câmara."),
    IT("L'EXIF di ogni fotogramma riporta l'esposizione registrata dalla fotocamera."),
    NL("De EXIF van elk beeld krijgt de belichting die de camera heeft vastgelegd."),
    RU("В EXIF каждого кадра записывается экспозиция, зафиксированная камерой."),
    TR("Her karenin EXIF verisine kameranın kaydettiği pozlama yazılıyor."));

SS_MSG(video_autorotate,
    EN("The capture asks to be turned {0} degrees; the frames are written already turned."),
    JA("この撮影は {0} 度回転して表示するよう指定されています。フレームは回転済みで書き出されます。"),
    ZH_HANS("该素材要求旋转 {0} 度显示；导出的帧已经旋转好。"),
    ZH_HANT("此素材要求旋轉 {0} 度顯示；輸出的影格已經旋轉完成。"),
    KO("이 촬영본은 {0}도 회전해 표시하도록 지정되어 있습니다. 프레임은 회전된 상태로 저장됩니다."),
    DE("Die Aufnahme verlangt eine Drehung um {0} Grad; die Einzelbilder werden bereits gedreht geschrieben."),
    FR("La capture demande une rotation de {0} degrés ; les images sont écrites déjà tournées."),
    ES("La captura pide un giro de {0} grados; los fotogramas se escriben ya girados."),
    PT("A captura pede uma rotação de {0} graus; os fotogramas são gravados já girados."),
    IT("La ripresa chiede una rotazione di {0} gradi; i fotogrammi vengono scritti già ruotati."),
    NL("De opname vraagt om een draaiing van {0} graden; de beelden worden al gedraaid weggeschreven."),
    RU("Съёмка требует поворота на {0} градусов; кадры записываются уже повёрнутыми."),
    TR("Bu çekim {0} derece döndürülmeyi istiyor; kareler döndürülmüş olarak yazılıyor."));

SS_MSG(video_autorotate_mixed,
    EN("The tracks of this file ask for different rotations; all of them are "
       "turned the same way."),
    JA("このファイルのトラックごとに回転指定が異なります。すべて同じ向きに回転します。"),
    ZH_HANS("该文件各轨道要求的旋转角度不同；全部按同一方向旋转。"),
    ZH_HANT("此檔案各軌道要求的旋轉角度不同；全部按同一方向旋轉。"),
    KO("이 파일의 트랙마다 회전 지정이 다릅니다. 모두 같은 방향으로 회전합니다."),
    DE("Die Spuren dieser Datei verlangen unterschiedliche Drehungen; alle werden gleich gedreht."),
    FR("Les pistes de ce fichier demandent des rotations différentes ; toutes sont tournées de la même façon."),
    ES("Las pistas de este archivo piden giros distintos; todas se giran igual."),
    PT("As faixas deste ficheiro pedem rotações diferentes; todas são giradas da mesma forma."),
    IT("Le tracce di questo file chiedono rotazioni diverse; vengono ruotate tutte allo stesso modo."),
    NL("De sporen in dit bestand vragen om verschillende draaiingen; ze worden allemaal gelijk gedraaid."),
    RU("Дорожки этого файла требуют разного поворота; все поворачиваются одинаково."),
    TR("Bu dosyanın izleri farklı dönüşler istiyor; hepsi aynı yöne döndürülüyor."));

SS_MSG(video_autorotate_mirror,
    EN("The capture also asks to be mirrored. That is left alone: a mirrored "
       "picture has no camera pose that fits it."),
    JA("この撮影は左右反転も指定していますが、適用しません。反転した画像に合うカメラ姿勢は存在しません。"),
    ZH_HANS("该素材还要求左右镜像，但不会应用：镜像后的画面没有与之相符的相机位姿。"),
    ZH_HANT("此素材還要求左右鏡像，但不會套用：鏡像後的畫面沒有與之相符的相機姿態。"),
    KO("이 촬영본은 좌우 반전도 요구하지만 적용하지 않습니다. 반전된 그림에 맞는 카메라 자세는 없습니다."),
    DE("Die Aufnahme verlangt außerdem eine Spiegelung. Sie bleibt aus: zu einem gespiegelten Bild passt keine Kamerapose."),
    FR("La capture demande aussi un miroir. Il n'est pas appliqué : aucune pose de caméra ne correspond à une image miroir."),
    ES("La captura también pide un espejado. No se aplica: ninguna pose de cámara encaja con una imagen espejada."),
    PT("A captura também pede um espelhamento. Não é aplicado: nenhuma pose de câmara corresponde a uma imagem espelhada."),
    IT("La ripresa chiede anche una specchiatura. Non viene applicata: nessuna posa di camera corrisponde a un'immagine specchiata."),
    NL("De opname vraagt ook om spiegeling. Die blijft achterwege: bij een gespiegeld beeld past geen camerapositie."),
    RU("Съёмка также требует зеркального отражения. Оно не применяется: зеркальному изображению не соответствует ни одна поза камеры."),
    TR("Bu çekim ayrıca aynalanmayı istiyor. Uygulanmıyor: aynalanmış bir görüntüye uyan kamera duruşu yoktur."));

SS_MSG(video_input,
    EN("Video: {0}"),
    JA("動画: {0}"),
    ZH_HANS("视频：{0}"),
    ZH_HANT("影片：{0}"),
    KO("영상: {0}"),
    DE("Video: {0}"),
    FR("Vidéo : {0}"),
    ES("Vídeo: {0}"),
    PT("Vídeo: {0}"),
    IT("Video: {0}"),
    NL("Video: {0}"),
    RU("Видео: {0}"),
    TR("Video: {0}"));

// {0} how many, {1} the folder.
SS_MSG(resume_keep_frames,
    EN("Resume: keeping {0} extracted frames in {1} (delete the folder to "
       "re-extract)"),
    JA("再開: {1} にある取り出し済みのフレーム {0} 枚をそのまま使います"
       "（取り直すにはフォルダーを削除してください）"),
    ZH_HANS("继续：保留 {1} 中已提取的 {0} 帧（想重新提取请删除该文件夹）"),
    ZH_HANT("繼續：保留 {1} 中已擷取的 {0} 個影格（想重新擷取請刪除該資料夾）"),
    KO("이어서 진행: {1}에 이미 뽑아 둔 프레임 {0}장을 그대로 씁니다(다시 "
       "뽑으려면 폴더를 지우세요)"),
    DE("Fortsetzen: die {0} bereits entnommenen Einzelbilder in {1} bleiben "
       "(zum erneuten Entnehmen den Ordner löschen)"),
    FR("Reprise : les {0} images déjà extraites dans {1} sont conservées "
       "(supprimez le dossier pour les réextraire)"),
    ES("Reanudar: se conservan los {0} fotogramas ya extraídos en {1} (borre "
       "la carpeta para volver a extraerlos)"),
    PT("Retomar: mantendo os {0} quadros já extraídos em {1} (apague a pasta "
       "para extrair de novo)"),
    IT("Ripresa: si tengono i {0} fotogrammi già estratti in {1} (cancelli la "
       "cartella per riestrarli)"),
    NL("Hervatten: de {0} al uitgepakte beelden in {1} blijven staan (verwijder "
       "de map om opnieuw uit te pakken)"),
    RU("Продолжение: оставляем {0} уже извлечённых кадров в {1} (чтобы извлечь "
       "заново, удалите папку)"),
    TR("Sürdürme: {1} içindeki {0} çıkarılmış kare korunuyor (yeniden çıkarmak "
       "için klasörü silin)"));

SS_MSG(resume_keep_masks,
    EN("Resume: keeping the masks in {0}"),
    JA("再開: {0} にあるマスクをそのまま使います"),
    ZH_HANS("继续：保留 {0} 中的蒙版"),
    ZH_HANT("繼續：保留 {0} 中的遮罩"),
    KO("이어서 진행: {0}에 있는 마스크를 그대로 씁니다"),
    DE("Fortsetzen: die Masken in {0} bleiben"),
    FR("Reprise : les masques dans {0} sont conservés"),
    ES("Reanudar: se conservan las máscaras en {0}"),
    PT("Retomar: mantendo as máscaras em {0}"),
    IT("Ripresa: si tengono le maschere in {0}"),
    NL("Hervatten: de maskers in {0} blijven staan"),
    RU("Продолжение: маски в {0} остаются"),
    TR("Sürdürme: {0} içindeki maskeler korunuyor"));

SS_MSG(resume_keep_frames_dir,
    EN("Resume: keeping the frames already in {0}"),
    JA("再開: すでに {0} にあるフレームをそのまま使います"),
    ZH_HANS("继续：保留 {0} 中已有的帧"),
    ZH_HANT("繼續：保留 {0} 中已有的影格"),
    KO("이어서 진행: {0}에 이미 있는 프레임을 그대로 씁니다"),
    DE("Fortsetzen: die Einzelbilder in {0} bleiben"),
    FR("Reprise : les images déjà présentes dans {0} sont conservées"),
    ES("Reanudar: se conservan los fotogramas que ya hay en {0}"),
    PT("Retomar: mantendo os quadros que já estão em {0}"),
    IT("Ripresa: si tengono i fotogrammi già presenti in {0}"),
    NL("Hervatten: de beelden die al in {0} staan blijven staan"),
    RU("Продолжение: кадры, уже лежащие в {0}, остаются"),
    TR("Sürdürme: {0} içinde zaten bulunan kareler korunuyor"));

// {0} the decoder's own message, English.
SS_MSG(decode_fallback_ffmpeg,
    EN("Built-in decoding could not handle this file ({0}); falling back to "
       "FFmpeg"),
    JA("内蔵のデコーダではこのファイルを扱えませんでした（{0}）。FFmpeg に"
       "切り替えます"),
    ZH_HANS("内置解码无法处理这个文件（{0}），改用 FFmpeg"),
    ZH_HANT("內建解碼無法處理這個檔案（{0}），改用 FFmpeg"),
    KO("내장 디코더로는 이 파일을 다룰 수 없었습니다({0}). FFmpeg으로 "
       "넘어갑니다"),
    DE("Die eingebaute Dekodierung kam mit dieser Datei nicht zurecht ({0}); es "
       "wird auf FFmpeg zurückgegriffen"),
    FR("Le décodage intégré n'a pas su traiter ce fichier ({0}) ; repli sur "
       "FFmpeg"),
    ES("La decodificación integrada no pudo con este archivo ({0}); se recurre "
       "a FFmpeg"),
    PT("A decodificação integrada não deu conta deste arquivo ({0}); recorrendo "
       "ao FFmpeg"),
    IT("La decodifica integrata non ha gestito questo file ({0}); si ripiega su "
       "FFmpeg"),
    NL("De ingebouwde decodering kon dit bestand niet aan ({0}); er wordt "
       "teruggevallen op FFmpeg"),
    RU("Встроенный декодер не справился с этим файлом ({0}); переходим на "
       "FFmpeg"),
    TR("Yerleşik çözücü bu dosyayla baş edemedi ({0}); FFmpeg'e geçiliyor"));

// {0} ffmpeg's own message, English.
SS_MSG(video_select_refused,
    EN("FFmpeg would not take the list of frames to read ({0}); reading every "
       "frame instead, which is slower"),
    JA("FFmpeg が読み込むフレームの一覧を受け付けませんでした（{0}）。代わりに"
       "すべてのフレームを読み込むため、遅くなります"),
    ZH_HANS("FFmpeg 没有接受要读取的帧列表（{0}），改为读取每一帧，速度较慢"),
    ZH_HANT("FFmpeg 沒有接受要讀取的影格清單（{0}），改為讀取每一個影格，速度較慢"),
    KO("FFmpeg이 읽을 프레임 목록을 받아들이지 않았습니다({0}). 대신 모든 "
       "프레임을 읽으므로 더 느립니다"),
    DE("FFmpeg hat die Liste der zu lesenden Einzelbilder nicht angenommen "
       "({0}); stattdessen wird jedes Einzelbild gelesen, was langsamer ist"),
    FR("FFmpeg n'a pas accepté la liste des images à lire ({0}) ; toutes les "
       "images sont lues à la place, ce qui est plus lent"),
    ES("FFmpeg no aceptó la lista de fotogramas que leer ({0}); se leen todos "
       "los fotogramas, lo que es más lento"),
    PT("O FFmpeg não aceitou a lista de quadros a ler ({0}); todos os quadros "
       "são lidos, o que é mais lento"),
    IT("FFmpeg non ha accettato l'elenco dei fotogrammi da leggere ({0}); "
       "vengono letti tutti i fotogrammi, il che è più lento"),
    NL("FFmpeg nam de lijst met te lezen beelden niet aan ({0}); in plaats "
       "daarvan wordt elk beeld gelezen, wat langzamer is"),
    RU("FFmpeg не принял список кадров для чтения ({0}); вместо этого читается "
       "каждый кадр, что медленнее"),
    TR("FFmpeg okunacak karelerin listesini kabul etmedi ({0}); bunun yerine "
       "her kare okunuyor, bu daha yavaş"));

SS_MSG(kept_frames,
    EN("Kept {0} frames -> {1}"),
    JA("フレームを {0} 枚残しました -> {1}"),
    ZH_HANS("保留了 {0} 帧 -> {1}"),
    ZH_HANT("保留了 {0} 個影格 -> {1}"),
    KO("프레임 {0}장을 남겼습니다 -> {1}"),
    DE("{0} Einzelbilder behalten -> {1}"),
    FR("{0} images conservées -> {1}"),
    ES("Se conservaron {0} fotogramas -> {1}"),
    PT("Mantidos {0} quadros -> {1}"),
    IT("Tenuti {0} fotogrammi -> {1}"),
    NL("{0} beelden bewaard -> {1}"),
    RU("Оставлено кадров: {0} -> {1}"),
    TR("{0} kare tutuldu -> {1}"));

SS_MSG(blurry_skipped,
    EN("Blurry frames skipped: {0}"),
    JA("ぶれのため除外したフレーム: {0}"),
    ZH_HANS("跳过的模糊帧：{0}"),
    ZH_HANT("略過的模糊影格：{0}"),
    KO("건너뛴 흐린 프레임: {0}"),
    DE("Unscharfe Bilder übersprungen: {0}"),
    FR("Images floues ignorées : {0}"),
    ES("Fotogramas borrosos omitidos: {0}"),
    PT("Quadros borrados ignorados: {0}"),
    IT("Fotogrammi sfocati saltati: {0}"),
    NL("Onscherpe beelden overgeslagen: {0}"),
    RU("Пропущено размытых кадров: {0}"),
    TR("Atlanan bulanık kareler: {0}"));

SS_MSG(similar_skipped,
    EN("Frames skipped as too similar: {0}"),
    JA("似すぎのため除外したフレーム: {0}"),
    ZH_HANS("因过于相似而跳过的帧：{0}"),
    ZH_HANT("因過於相似而略過的影格：{0}"),
    KO("너무 비슷해서 건너뛴 프레임: {0}"),
    DE("Als zu ähnlich übersprungene Bilder: {0}"),
    FR("Images ignorées car trop semblables : {0}"),
    ES("Fotogramas omitidos por demasiado parecidos: {0}"),
    PT("Quadros ignorados por serem parecidos demais: {0}"),
    IT("Fotogrammi saltati perché troppo simili: {0}"),
    NL("Als te gelijkend overgeslagen beelden: {0}"),
    RU("Пропущено слишком похожих кадров: {0}"),
    TR("Fazla benzer olduğu için atlanan kareler: {0}"));

SS_MSG(stage_review_frames,
    EN("Waiting for the frames to be reviewed"),
    JA("フレームの確認を待っています"),
    ZH_HANS("正在等待检查帧"),
    ZH_HANT("正在等待檢查影格"),
    KO("프레임 확인을 기다리는 중"),
    DE("Warten auf die Durchsicht der Bilder"),
    FR("En attente de la vérification des images"),
    ES("Esperando la revisión de los fotogramas"),
    PT("Aguardando a revisão dos quadros"),
    IT("In attesa della revisione dei fotogrammi"),
    NL("Wachten op de controle van de beelden"),
    RU("Ожидание проверки кадров"),
    TR("Karelerin gözden geçirilmesi bekleniyor"));

SS_MSG(stage_judging_photos,
    EN("Measuring how sharp the frames are"),
    JA("フレームのシャープさを測っています"),
    ZH_HANS("正在测量帧的清晰度"),
    ZH_HANT("正在測量影格的清晰度"),
    KO("프레임의 선명도를 측정하는 중"),
    DE("Schärfe der Bilder wird gemessen"),
    FR("Mesure de la netteté des images"),
    ES("Midiendo la nitidez de los fotogramas"),
    PT("Medindo a nitidez dos quadros"),
    IT("Misura della nitidezza dei fotogrammi"),
    NL("Scherpte van de beelden meten"),
    RU("Измерение резкости кадров"),
    TR("Karelerin keskinliği ölçülüyor"));

SS_MSG(skipped_discarded,
    EN("Skipped frames not kept, deleted: {0}"),
    JA("除外したフレームは残しません。削除: {0}"),
    ZH_HANS("未保留被跳过的帧，已删除：{0}"),
    ZH_HANT("未保留被略過的影格，已刪除：{0}"),
    KO("건너뛴 프레임을 보관하지 않음, 삭제: {0}"),
    DE("Übersprungene Bilder nicht aufbewahrt, gelöscht: {0}"),
    FR("Images ignorées non conservées, supprimées : {0}"),
    ES("Fotogramas omitidos no conservados, eliminados: {0}"),
    PT("Quadros ignorados não guardados, apagados: {0}"),
    IT("Fotogrammi saltati non conservati, eliminati: {0}"),
    NL("Overgeslagen beelden niet bewaard, verwijderd: {0}"),
    RU("Пропущенные кадры не сохранены, удалено: {0}"),
    TR("Atlanan kareler saklanmadı, silinen: {0}"));

SS_MSG(plan_frames_sorted,
    EN("the blur rule is applied to the frames already there: the ones "
       "left out move to images_skipped, and what was made from them is "
       "kept"),
    JA("すでにあるフレームにぶれの判定を適用します。外したものは images_"
       "skipped に移し、そこから作ったものは残します"),
    ZH_HANS("模糊规则应用于已有的帧：被剔除的移到 images_skipped，由它"
            "们生成的内容保留"),
    ZH_HANT("模糊規則套用到已有的影格：被剔除的移到 images_skipped，由"
            "它們建立的內容保留"),
    KO("이미 있는 프레임에 흐림 규칙을 적용합니다. 빠진 프레임은 ima"
       "ges_skipped로 옮기고, 그것으로 만든 결과는 유지합니다"),
    DE("die Unschärferegel wird auf die vorhandenen Bilder angewendet: die"
       " ausgelassenen wandern nach images_skipped, und was aus ihnen "
       "erstellt wurde, bleibt"),
    FR("la règle de flou est appliquée aux images déjà présentes : celles "
       "écartées vont dans images_skipped, et ce qui en a été tiré est "
       "conservé"),
    ES("la regla de desenfoque se aplica a los fotogramas que ya hay: los "
       "apartados pasan a images_skipped y lo que se hizo con ellos se "
       "conserva"),
    PT("a regra de borrão é aplicada aos quadros que já existem: os "
       "deixados de fora vão para images_skipped e o que foi feito a "
       "partir deles é mantido"),
    IT("la regola di sfocatura si applica ai fotogrammi già presenti: "
       "quelli scartati vanno in images_skipped e ciò che ne è stato "
       "ricavato resta"),
    NL("de onscherpteregel wordt toegepast op de aanwezige beelden: de "
       "weggelaten beelden gaan naar images_skipped, en wat ervan gemaakt "
       "is blijft"),
    RU("правило размытия применяется к уже имеющимся кадрам: исключённые "
       "переносятся в images_skipped, а сделанное из них остаётся"),
    TR("bulanıklık kuralı mevcut karelere uygulanıyor: dışarıda "
       "bırakılanlar images_skipped klasörüne taşınır, onlardan "
       "üretilenler korunur"));

SS_MSG(frames_resorted,
    EN("Frames that changed sides after the review: {0}"),
    JA("確認後に振り分けが変わったフレーム: {0}"),
    ZH_HANS("检查后改变去留的帧：{0}"),
    ZH_HANT("檢查後改變去留的影格：{0}"),
    KO("확인 후 분류가 바뀐 프레임: {0}"),
    DE("Bilder, die nach der Durchsicht die Seite gewechselt haben: {0}"),
    FR("Images ayant changé de côté après la vérification : {0}"),
    ES("Fotogramas que cambiaron de lado tras la revisión: {0}"),
    PT("Quadros que mudaram de lado após a revisão: {0}"),
    IT("Fotogrammi che hanno cambiato lato dopo la revisione: {0}"),
    NL("Beelden die na de controle van kant wisselden: {0}"),
    RU("Кадров, сменивших сторону после проверки: {0}"),
    TR("Gözden geçirmeden sonra taraf değiştiren kareler: {0}"));

SS_MSG(frames_settled,
    EN("Frames that changed sides once the whole capture was measured: {0}"),
    JA("撮影全体を測定した後に振り分けが変わったフレーム: {0}"),
    ZH_HANS("测量完整个拍摄后改变去留的帧：{0}"),
    ZH_HANT("測量完整個拍攝後改變去留的影格：{0}"),
    KO("촬영 전체를 측정한 뒤 분류가 바뀐 프레임: {0}"),
    DE("Bilder, die die Seite wechselten, nachdem die ganze Aufnahme gemessen war: {0}"),
    FR("Images ayant changé de côté une fois toute la prise mesurée : {0}"),
    ES("Fotogramas que cambiaron de lado al medir toda la toma: {0}"),
    PT("Quadros que mudaram de lado depois de medida toda a captura: {0}"),
    IT("Fotogrammi che hanno cambiato lato una volta misurata tutta la ripresa: {0}"),
    NL("Beelden die van kant wisselden toen de hele opname gemeten was: {0}"),
    RU("Кадров, сменивших сторону после замера всей съёмки: {0}"),
    TR("Çekimin tamamı ölçüldükten sonra taraf değiştiren kareler: {0}"));

SS_MSG(review_not_movable,
    EN("No pause for the threshold: some frames (of a rig, of a 360 video, or not kept aside) cannot change sides afterwards, so it is applied as set"),
    JA("しきい値のための一時停止はしません。一部のフレーム（リグ、360度動画、または退避していないもの）は後から振り分けを変えられないため、設定どおりに適用します"),
    ZH_HANS("不为阈值暂停：部分帧（装置、360 视频或未另行保留的帧）之后无法改变去留，因此按当前设置应用"),
    ZH_HANT("不為閾值暫停：部分影格（裝置、360 影片或未另行保留的影格）之後無法改變去留，因此依目前設定套用"),
    KO("임계값을 위해 멈추지 않습니다. 일부 프레임(리그, 360 동영상, 따로 보관하지 않은 프레임)은 나중에 분류를 바꿀 수 없어 설정대로 적용합니다"),
    DE("Keine Schwellenpause: Rig-/360-Bilder oder nicht beiseitegelegte Frames lassen sich später nicht verschieben. Die eingestellte Schwelle gilt."),
    FR("Pas de pause pour le seuil : certaines images (d’un rig, d’une vidéo 360 ou non mises de côté) ne peuvent plus changer de côté, il est donc appliqué tel quel"),
    ES("Sin pausa para el umbral: algunos fotogramas (de un rig, de un vídeo 360 o no apartados) no pueden cambiar de lado después, así que se aplica tal cual"),
    PT("Sem pausa para o limiar: alguns quadros (de um rig, de um vídeo 360 ou não guardados à parte) não podem mudar de lado depois, por isso é aplicado como está"),
    IT("Nessuna pausa per la soglia: alcuni fotogrammi (di un rig, di un video 360 o non messi da parte) non possono più cambiare lato, quindi si applica così com’è"),
    NL("Geen pauze voor de drempel: sommige beelden (van een rig, van een 360-video of niet apart gezet) kunnen achteraf niet van kant wisselen, dus hij geldt zoals ingesteld"),
    RU("Без паузы для порога: некоторые кадры (рига, видео 360 или не отложенные) уже не могут сменить сторону, поэтому он применяется как задан"),
    TR("Eşik için duraklatılmıyor: bazı kareler (bir düzeneğin, bir 360 videonun ya da ayrı tutulmayanlar) sonradan taraf değiştiremez, bu yüzden ayarlandığı gibi uygulanır"));

SS_MSG(photos_in_place_unsorted,
    EN("Photos read where they are stay unsorted: nothing of theirs is "
       "moved"),
    JA("元の場所で読み込む写真は仕分けしません。写真は一切移動しません"),
    ZH_HANS("原地读取的照片不做整理：不会移动其中任何文件"),
    ZH_HANT("原地讀取的照片不做整理：不會移動其中任何檔案"),
    KO("제자리에서 읽는 사진은 정리하지 않습니다. 사진은 하나도 옮기지 "
       "않습니다"),
    DE("Fotos, die an ihrem Ort gelesen werden, bleiben unsortiert: nichts"
       " davon wird verschoben"),
    FR("Les photos lues sur place ne sont pas triées : rien n’est déplacé"),
    ES("Las fotos leídas en su sitio no se ordenan: no se mueve ninguna"),
    PT("As fotos lidas no lugar não são organizadas: nada é movido"),
    IT("Le foto lette dove si trovano non vengono riordinate: nulla viene "
       "spostato"),
    NL("Foto’s die ter plekke worden gelezen blijven ongesorteerd: er "
       "wordt niets verplaatst"),
    RU("Фотографии, читаемые на месте, не сортируются: ничего не "
       "перемещается"),
    TR("Yerinde okunan fotoğraflar ayıklanmaz: hiçbiri taşınmaz"));

SS_MSG(stage_warp_360,
    EN("Warping 360 frames into views"),
    JA("360 フレームを各ビューに変換しています"),
    ZH_HANS("正在把 360 帧展开为各视角"),
    ZH_HANT("正在把 360 影格展開為各視角"),
    KO("360 프레임을 각 뷰로 변환하는 중"),
    DE("360-Einzelbilder werden in Ansichten entzerrt"),
    FR("Transformation des images 360 en vues"),
    ES("Transformando los fotogramas 360 en vistas"),
    PT("Transformando os quadros 360 em vistas"),
    IT("Trasformazione dei fotogrammi 360 in viste"),
    NL("360-beelden worden omgezet naar aanzichten"),
    RU("Преобразование кадров 360 в виды"),
    TR("360 kareler görünümlere dönüştürülüyor"));

SS_MSG(pano360_plan,
    EN("360 capture: {0} view(s) of {1}x{2}"),
    JA("360 撮影: {1}x{2} のビュー {0} 個"),
    ZH_HANS("360 拍摄：{0} 个 {1}x{2} 的视角"),
    ZH_HANT("360 拍攝：{0} 個 {1}x{2} 的視角"),
    KO("360 촬영: {1}x{2} 뷰 {0}개"),
    DE("360-Aufnahme: {0} Ansicht(en) zu {1}x{2}"),
    FR("Prise de vue 360 : {0} vue(s) de {1}x{2}"),
    ES("Captura 360: {0} vista(s) de {1}x{2}"),
    PT("Captura 360: {0} vista(s) de {1}x{2}"),
    IT("Ripresa 360: {0} vista/e da {1}x{2}"),
    NL("360-opname: {0} aanzicht(en) van {1}x{2}"),
    RU("Съёмка 360: видов — {0}, размер {1}x{2}"),
    TR("360 çekim: {1}x{2} boyutunda {0} görünüm"));

SS_MSG(err_360_frame_read,
    EN("Could not read the extracted 360 frame {0}"),
    JA("抽出した 360 フレーム {0} を読み込めませんでした"),
    ZH_HANS("无法读取已提取的 360 帧 {0}"),
    ZH_HANT("無法讀取已擷取的 360 影格 {0}"),
    KO("추출된 360 프레임 {0}을(를) 읽을 수 없습니다"),
    DE("Das extrahierte 360-Einzelbild {0} konnte nicht gelesen werden"),
    FR("Impossible de lire l'image 360 extraite {0}"),
    ES("No se pudo leer el fotograma 360 extraído {0}"),
    PT("Não foi possível ler o quadro 360 extraído {0}"),
    IT("Impossibile leggere il fotogramma 360 estratto {0}"),
    NL("Het uitgepakte 360-beeld {0} kon niet worden gelezen"),
    RU("Не удалось прочитать извлечённый кадр 360 {0}"),
    TR("Çıkarılan 360 karesi {0} okunamadı"));

SS_MSG(err_360_frame_write,
    EN("Could not write the warped frame {0}"),
    JA("変換したフレーム {0} を書き出せませんでした"),
    ZH_HANS("无法写出展开后的帧 {0}"),
    ZH_HANT("無法寫出展開後的影格 {0}"),
    KO("변환한 프레임 {0}을(를) 쓸 수 없습니다"),
    DE("Das entzerrte Einzelbild {0} konnte nicht geschrieben werden"),
    FR("Impossible d'écrire l'image transformée {0}"),
    ES("No se pudo escribir el fotograma transformado {0}"),
    PT("Não foi possível gravar o quadro transformado {0}"),
    IT("Impossibile scrivere il fotogramma trasformato {0}"),
    NL("Het omgezette beeld {0} kon niet worden weggeschreven"),
    RU("Не удалось записать преобразованный кадр {0}"),
    TR("Dönüştürülen kare {0} yazılamadı"));

SS_MSG(linked_copied_kept,
    EN("  {0} linked, {1} copied, {2} already there"),
    JA("  リンク {0} 件、コピー {1} 件、既存 {2} 件"),
    ZH_HANS("  链接 {0} 个，复制 {1} 个，已有 {2} 个"),
    ZH_HANT("  連結 {0} 個，複製 {1} 個，已有 {2} 個"),
    KO("  링크 {0}개, 복사 {1}개, 이미 있던 것 {2}개"),
    DE("  {0} verknüpft, {1} kopiert, {2} schon vorhanden"),
    FR("  {0} liées, {1} copiées, {2} déjà présentes"),
    ES("  {0} enlazadas, {1} copiadas, {2} ya estaban"),
    PT("  {0} vinculadas, {1} copiadas, {2} já estavam lá"),
    IT("  {0} collegate, {1} copiate, {2} già presenti"),
    NL("  {0} gekoppeld, {1} gekopieerd, {2} stonden er al"),
    RU("  связано: {0}, скопировано: {1}, уже было: {2}"),
    TR("  {0} bağlandı, {1} kopyalandı, {2} zaten vardı"));

SS_MSG(converted_copied_kept,
    EN("  {0} re-encoded, {1} copied, {2} already there"),
    JA("  再エンコード {0} 件、コピー {1} 件、既存 {2} 件"),
    ZH_HANS("  重新编码 {0} 个，复制 {1} 个，已有 {2} 个"),
    ZH_HANT("  重新編碼 {0} 個，複製 {1} 個，已有 {2} 個"),
    KO("  다시 인코딩 {0}개, 복사 {1}개, 이미 있던 것 {2}개"),
    DE("  {0} neu kodiert, {1} kopiert, {2} schon vorhanden"),
    FR("  {0} réencodées, {1} copiées, {2} déjà présentes"),
    ES("  {0} recodificadas, {1} copiadas, {2} ya estaban"),
    PT("  {0} recodificadas, {1} copiadas, {2} já estavam lá"),
    IT("  {0} ricodificate, {1} copiate, {2} già presenti"),
    NL("  {0} opnieuw gecodeerd, {1} gekopieerd, {2} stonden er al"),
    RU("  перекодировано: {0}, скопировано: {1}, уже было: {2}"),
    TR("  {0} yeniden kodlandı, {1} kopyalandı, {2} zaten vardı"));

SS_MSG(moved_kept,
    EN("  {0} moved, {1} already there"),
    JA("  移動 {0} 件、既存 {1} 件"),
    ZH_HANS("  移动 {0} 个，已有 {1} 个"),
    ZH_HANT("  移動 {0} 個，已有 {1} 個"),
    KO("  옮김 {0}개, 이미 있던 것 {1}개"),
    DE("  {0} verschoben, {1} schon vorhanden"),
    FR("  {0} déplacées, {1} déjà présentes"),
    ES("  {0} movidas, {1} ya estaban"),
    PT("  {0} movidas, {1} já estavam lá"),
    IT("  {0} spostate, {1} già presenti"),
    NL("  {0} verplaatst, {1} stonden er al"),
    RU("  перемещено: {0}, уже было: {1}"),
    TR("  {0} taşındı, {1} zaten vardı"));

SS_MSG(masks_from_alpha,
    EN("  {0} masks taken from the photos' alpha channel -> {1}"),
    JA("  写真のアルファチャンネルから取ったマスク {0} 件 -> {1}"),
    ZH_HANS("  从照片的 alpha 通道取得掩码 {0} 个 -> {1}"),
    ZH_HANT("  從照片的 alpha 通道取得遮罩 {0} 個 -> {1}"),
    KO("  사진의 알파 채널에서 얻은 마스크 {0}개 -> {1}"),
    DE("  {0} Masken aus dem Alphakanal der Fotos -> {1}"),
    FR("  {0} masques tirés du canal alpha des photos -> {1}"),
    ES("  {0} máscaras tomadas del canal alfa de las fotos -> {1}"),
    PT("  {0} máscaras tiradas do canal alfa das fotos -> {1}"),
    IT("  {0} maschere ricavate dal canale alfa delle foto -> {1}"),
    NL("  {0} maskers uit het alfakanaal van de foto's -> {1}"),
    RU("  масок из альфа-канала фотографий: {0} -> {1}"),
    TR("  fotoğrafların alfa kanalından alınan {0} maske -> {1}"));

SS_MSG(photos_already_in_dataset,
    EN("{0} is already the dataset's own folder; its files stay as they are."),
    JA("{0} はすでにこのデータセット自身のフォルダーで、中のファイルはそのままです。"),
    ZH_HANS("{0} 已经是这个数据集自己的文件夹，里面的文件保持原样。"),
    ZH_HANT("{0} 已經是這個資料集自己的資料夾，裡面的檔案保持原樣。"),
    KO("{0} 은(는) 이미 이 데이터셋 자신의 폴더이고, 안의 파일은 그대로 둡니다."),
    DE("{0} ist bereits der eigene Ordner des Datensatzes; seine Dateien "
       "bleiben, wie sie sind."),
    FR("{0} est déjà le dossier propre au jeu de données : ses fichiers restent "
       "tels quels."),
    ES("{0} ya es la carpeta propia del conjunto de datos; sus archivos se "
       "quedan como están."),
    PT("{0} já é a pasta do próprio conjunto de dados; os seus ficheiros ficam "
       "como estão."),
    IT("{0} è già la cartella del set di dati; i suoi file restano come sono."),
    NL("{0} is al de eigen map van de dataset; de bestanden erin blijven zoals "
       "ze zijn."),
    RU("{0} — уже собственная папка набора данных; файлы в ней остаются как "
       "есть."),
    TR("{0} zaten veri kümesinin kendi klasörü; içindeki dosyalar olduğu gibi "
       "kalıyor."));

SS_MSG(photo_kept_unconverted,
    EN("{0} was copied unchanged rather than re-encoded."),
    JA("{0} は再エンコードせず、そのままコピーしました。"),
    ZH_HANS("{0} 未重新编码，原样复制。"),
    ZH_HANT("{0} 未重新編碼，原樣複製。"),
    KO("{0} 은(는) 다시 인코딩하지 않고 그대로 복사했습니다."),
    DE("{0} wurde unverändert kopiert statt neu kodiert."),
    FR("{0} a été copiée telle quelle plutôt que réencodée."),
    ES("{0} se copió sin cambios en vez de recodificarse."),
    PT("{0} foi copiada sem mudanças em vez de recodificada."),
    IT("{0} è stata copiata invariata invece che ricodificata."),
    NL("{0} is onveranderd gekopieerd in plaats van opnieuw gecodeerd."),
    RU("{0} скопирован без изменений, а не перекодирован."),
    TR("{0} yeniden kodlanmak yerine olduğu gibi kopyalandı."));

SS_MSG(heif_exif_left_behind,
    EN("HEIC photos converted by FFmpeg: {0}. FFmpeg leaves their EXIF behind, "
       "so the reconstruction has no focal length or GPS from them."),
    JA("FFmpeg で変換した HEIC 写真: {0}。FFmpeg は EXIF を引き継がないため、"
       "再構成にはそれらの焦点距離も GPS もありません。"),
    ZH_HANS("用 FFmpeg 转换的 HEIC 照片：{0}。FFmpeg 不会保留它们的 EXIF，"
            "因此重建时没有这些照片的焦距和 GPS。"),
    ZH_HANT("用 FFmpeg 轉換的 HEIC 照片：{0}。FFmpeg 不會保留它們的 EXIF，"
            "因此重建時沒有這些照片的焦距和 GPS。"),
    KO("FFmpeg 으로 변환한 HEIC 사진: {0}. FFmpeg 은 EXIF 를 옮기지 않으므로 "
       "재구성에는 이 사진들의 초점 거리와 GPS 가 없습니다."),
    DE("Mit FFmpeg umgewandelte HEIC-Fotos: {0}. FFmpeg übernimmt ihre "
       "EXIF-Daten nicht, der Rekonstruktion fehlen daher ihre Brennweite und "
       "ihr GPS."),
    FR("Photos HEIC converties par FFmpeg : {0}. FFmpeg ne reprend pas leurs "
       "EXIF : la reconstruction n'a ni leur focale ni leur GPS."),
    ES("Fotos HEIC convertidas con FFmpeg: {0}. FFmpeg no conserva su EXIF, así "
       "que la reconstrucción no tiene su distancia focal ni su GPS."),
    PT("Fotos HEIC convertidas pelo FFmpeg: {0}. O FFmpeg não conserva o EXIF "
       "delas, por isso a reconstrução fica sem a distância focal e o GPS."),
    IT("Foto HEIC convertite con FFmpeg: {0}. FFmpeg non ne conserva l'EXIF, "
       "quindi la ricostruzione non ha la loro focale né il GPS."),
    NL("HEIC-foto's omgezet door FFmpeg: {0}. FFmpeg neemt hun EXIF niet mee, "
       "dus de reconstructie heeft hun brandpuntsafstand en GPS niet."),
    RU("Фото HEIC, преобразованные FFmpeg: {0}. FFmpeg не переносит их EXIF, "
       "поэтому у реконструкции нет их фокусного расстояния и GPS."),
    TR("FFmpeg ile dönüştürülen HEIC fotoğraflar: {0}. FFmpeg EXIF bilgilerini "
       "taşımıyor; bu yüzden yeniden yapılandırmada odak uzaklıkları ve GPS "
       "yok."));

// {1} the reason, English: ffmpeg's last line or the decoder's message.
SS_MSG(err_heif_convert_failed,
    EN("{0} could not be converted to JPEG: {1}"),
    JA("{0} を JPEG に変換できませんでした: {1}"),
    ZH_HANS("无法把 {0} 转换为 JPEG：{1}"),
    ZH_HANT("無法把 {0} 轉換為 JPEG：{1}"),
    KO("{0} 을(를) JPEG 로 변환하지 못했습니다: {1}"),
    DE("{0} konnte nicht in JPEG umgewandelt werden: {1}"),
    FR("{0} n'a pas pu être convertie en JPEG : {1}"),
    ES("{0} no se pudo convertir a JPEG: {1}"),
    PT("{0} não pôde ser convertida em JPEG: {1}"),
    IT("Impossibile convertire {0} in JPEG: {1}"),
    NL("{0} kon niet naar JPEG worden omgezet: {1}"),
    RU("Не удалось преобразовать {0} в JPEG: {1}"),
    TR("{0} JPEG'e dönüştürülemedi: {1}"));

SS_MSG(err_heif_in_dataset_folder,
    EN("{0} holds HEIC photos and is also this dataset's own images folder, so "
       "their JPEGs have nowhere to go. Choose another output folder."),
    JA("{0} には HEIC 写真があり、このデータセット自身の画像フォルダーでもある"
       "ため、変換した JPEG の置き場所がありません。別の出力フォルダーを選んで"
       "ください。"),
    ZH_HANS("{0} 里有 HEIC 照片，同时它又是这个数据集自己的图像文件夹，转换出的 "
            "JPEG 无处存放。请选择另一个输出文件夹。"),
    ZH_HANT("{0} 裡有 HEIC 照片，同時它又是這個資料集自己的影像資料夾，轉換出的 "
            "JPEG 無處存放。請選擇另一個輸出資料夾。"),
    KO("{0} 에는 HEIC 사진이 있고 이 데이터셋 자신의 이미지 폴더이기도 해서, "
       "변환한 JPEG 를 둘 곳이 없습니다. 다른 출력 폴더를 고르세요."),
    DE("{0} enthält HEIC-Fotos und ist zugleich der eigene Bildordner dieses "
       "Datensatzes, daher gibt es keinen Platz für ihre JPEGs. Wählen Sie einen "
       "anderen Ausgabeordner."),
    FR("{0} contient des photos HEIC et est aussi le dossier d'images propre à "
       "ce jeu de données : leurs JPEG n'ont nulle part où aller. Choisissez un "
       "autre dossier de sortie."),
    ES("{0} contiene fotos HEIC y es también la carpeta de imágenes propia de "
       "este conjunto de datos, así que sus JPEG no tienen dónde ir. Elige otra "
       "carpeta de salida."),
    PT("{0} contém fotos HEIC e é também a pasta de imagens do próprio conjunto "
       "de dados, por isso os JPEG delas não têm para onde ir. Escolha outra "
       "pasta de saída."),
    IT("{0} contiene foto HEIC ed è anche la cartella delle immagini di questo "
       "set di dati, quindi i loro JPEG non hanno dove andare. Scelga un'altra "
       "cartella di destinazione."),
    NL("{0} bevat HEIC-foto's en is ook de eigen beeldenmap van deze dataset, "
       "dus hun JPEG's kunnen nergens heen. Kies een andere uitvoermap."),
    RU("В {0} есть фото HEIC, и это же собственная папка изображений набора "
       "данных, так что их JPEG некуда положить. Выберите другую выходную "
       "папку."),
    TR("{0} HEIC fotoğraflar içeriyor ve aynı zamanda bu veri kümesinin kendi "
       "görüntü klasörü; bu yüzden JPEG'lerinin gidecek yeri yok. Başka bir "
       "çıktı klasörü seçin."));

SS_MSG(err_ffmpeg_heif_too_old,
    EN("FFmpeg '{0}' is version {1}, which cannot put a HEIC photo together from "
       "its tiles. Version 7.0 or newer can."),
    JA("FFmpeg '{0}' のバージョンは {1} で、HEIC 写真をタイルから組み立てられ"
       "ません。7.0 以降なら可能です。"),
    ZH_HANS("FFmpeg '{0}' 的版本为 {1}，无法把 HEIC 照片的图块拼合起来。"
            "7.0 或更新的版本可以。"),
    ZH_HANT("FFmpeg '{0}' 的版本為 {1}，無法把 HEIC 照片的圖塊拼合起來。"
            "7.0 或更新的版本可以。"),
    KO("FFmpeg '{0}' 은(는) 버전 {1} 이라 HEIC 사진을 타일에서 조립하지 "
       "못합니다. 7.0 이상은 가능합니다."),
    DE("FFmpeg '{0}' hat die Version {1} und kann ein HEIC-Foto nicht aus seinen "
       "Kacheln zusammensetzen. Ab Version 7.0 geht das."),
    FR("FFmpeg '{0}' est en version {1}, qui ne sait pas assembler une photo HEIC "
       "à partir de ses tuiles. La version 7.0 ou plus récente le sait."),
    ES("FFmpeg '{0}' es la versión {1}, que no sabe montar una foto HEIC a partir "
       "de sus mosaicos. La 7.0 o posterior sí sabe."),
    PT("O FFmpeg '{0}' é a versão {1}, que não consegue montar uma foto HEIC a "
       "partir dos seus blocos. A 7.0 ou mais recente consegue."),
    IT("FFmpeg '{0}' è alla versione {1}, che non sa ricomporre una foto HEIC "
       "dai suoi riquadri. La 7.0 o successiva lo sa fare."),
    NL("FFmpeg '{0}' is versie {1}, die een HEIC-foto niet uit zijn tegels kan "
       "samenstellen. Versie 7.0 of nieuwer kan dat wel."),
    RU("FFmpeg '{0}' версии {1} не умеет собирать фото HEIC из плиток. Версия "
       "7.0 или новее умеет."),
    TR("FFmpeg '{0}' {1} sürümünde ve bir HEIC fotoğrafını karolarından "
       "birleştiremiyor. 7.0 veya daha yeni bir sürüm bunu yapabiliyor."));

SS_MSG(packed_shape_as_dual,
    EN("{0} is {1}x{2}, neither 2:1 nor 1:1; it is read as two fisheye images "
       "side by side."),
    JA("{0} は {1}x{2} で、2:1 でも 1:1 でもありません。左右に並んだ 2 枚の"
       "魚眼画像として読みます。"),
    ZH_HANS("{0} 为 {1}x{2}，既不是 2:1 也不是 1:1；按左右并排的两张鱼眼图像读取。"),
    ZH_HANT("{0} 為 {1}x{2}，既不是 2:1 也不是 1:1；按左右並排的兩張魚眼影像讀取。"),
    KO("{0} 은(는) {1}x{2} 로 2:1 도 1:1 도 아닙니다. 좌우로 나란한 어안 이미지 "
       "두 장으로 읽습니다."),
    DE("{0} ist {1}x{2}, weder 2:1 noch 1:1; es wird als zwei nebeneinander "
       "liegende Fischaugenbilder gelesen."),
    FR("{0} fait {1}x{2}, ni 2:1 ni 1:1 ; elle est lue comme deux images "
       "fisheye côte à côte."),
    ES("{0} mide {1}x{2}, ni 2:1 ni 1:1; se lee como dos imágenes de ojo de pez "
       "una al lado de la otra."),
    PT("{0} tem {1}x{2}, nem 2:1 nem 1:1; é lida como duas imagens olho de "
       "peixe lado a lado."),
    IT("{0} è {1}x{2}, né 2:1 né 1:1; viene letta come due immagini fisheye "
       "affiancate."),
    NL("{0} is {1}x{2}, noch 2:1 noch 1:1; het wordt gelezen als twee "
       "fisheyebeelden naast elkaar."),
    RU("{0}: {1}x{2}, не 2:1 и не 1:1; читается как два изображения «рыбий "
       "глаз» рядом."),
    TR("{0} {1}x{2} boyutunda, ne 2:1 ne 1:1; yan yana iki balıkgözü görüntü "
       "olarak okunuyor."));

SS_MSG(packed_shape_as_single,
    EN("{0} is {1}x{2}, neither 2:1 nor 1:1; it is read as one fisheye image."),
    JA("{0} は {1}x{2} で、2:1 でも 1:1 でもありません。1 枚の魚眼画像として"
       "読みます。"),
    ZH_HANS("{0} 为 {1}x{2}，既不是 2:1 也不是 1:1；按一张鱼眼图像读取。"),
    ZH_HANT("{0} 為 {1}x{2}，既不是 2:1 也不是 1:1；按一張魚眼影像讀取。"),
    KO("{0} 은(는) {1}x{2} 로 2:1 도 1:1 도 아닙니다. 어안 이미지 한 장으로 "
       "읽습니다."),
    DE("{0} ist {1}x{2}, weder 2:1 noch 1:1; es wird als ein Fischaugenbild "
       "gelesen."),
    FR("{0} fait {1}x{2}, ni 2:1 ni 1:1 ; elle est lue comme une seule image "
       "fisheye."),
    ES("{0} mide {1}x{2}, ni 2:1 ni 1:1; se lee como una sola imagen de ojo de "
       "pez."),
    PT("{0} tem {1}x{2}, nem 2:1 nem 1:1; é lida como uma única imagem olho de "
       "peixe."),
    IT("{0} è {1}x{2}, né 2:1 né 1:1; viene letta come un'unica immagine "
       "fisheye."),
    NL("{0} is {1}x{2}, noch 2:1 noch 1:1; het wordt gelezen als één "
       "fisheyebeeld."),
    RU("{0}: {1}x{2}, не 2:1 и не 1:1; читается как одно изображение «рыбий "
       "глаз»."),
    TR("{0} {1}x{2} boyutunda, ne 2:1 ne 1:1; tek bir balıkgözü görüntü olarak "
       "okunuyor."));

SS_MSG(packed_frames_split,
    EN("Each frame cut into its two fisheye images under {0}"),
    JA("各フレームを 2 枚の魚眼画像に分けました: {0}"),
    ZH_HANS("每帧已拆分为两张鱼眼图像：{0}"),
    ZH_HANT("每幀已拆分為兩張魚眼影像：{0}"),
    KO("각 프레임을 어안 이미지 두 장으로 나눴습니다: {0}"),
    DE("Jedes Bild in seine zwei Fischaugenbilder zerlegt: {0}"),
    FR("Chaque image découpée en ses deux images fisheye : {0}"),
    ES("Cada fotograma dividido en sus dos imágenes de ojo de pez: {0}"),
    PT("Cada quadro dividido nas suas duas imagens olho de peixe: {0}"),
    IT("Ogni fotogramma diviso nelle sue due immagini fisheye: {0}"),
    NL("Elk beeld opgesplitst in zijn twee fisheyebeelden: {0}"),
    RU("Каждый кадр разрезан на два изображения «рыбий глаз»: {0}"),
    TR("Her kare iki balıkgözü görüntüsüne ayrıldı: {0}"));

SS_MSG(err_packed_split_failed,
    EN("{0} could not be cut into its fisheye images."),
    JA("{0} を魚眼画像に分けられませんでした。"),
    ZH_HANS("无法把 {0} 拆分为鱼眼图像。"),
    ZH_HANT("無法把 {0} 拆分為魚眼影像。"),
    KO("{0} 을(를) 어안 이미지로 나눌 수 없었습니다."),
    DE("{0} konnte nicht in seine Fischaugenbilder zerlegt werden."),
    FR("{0} n'a pas pu être découpée en ses images fisheye."),
    ES("{0} no se pudo dividir en sus imágenes de ojo de pez."),
    PT("{0} não pôde ser dividida nas suas imagens olho de peixe."),
    IT("Impossibile dividere {0} nelle sue immagini fisheye."),
    NL("{0} kon niet in zijn fisheyebeelden worden opgesplitst."),
    RU("Не удалось разрезать {0} на изображения «рыбий глаз»."),
    TR("{0} balıkgözü görüntülerine ayrılamadı."));

SS_MSG(err_packed_stitch_failed,
    EN("{0} could not be stitched: its own lens calibration does not fit its size."),
    JA("{0} をスティッチできませんでした。自身のレンズ校正がサイズに合いません。"),
    ZH_HANS("无法拼接 {0}：它自带的镜头标定与其尺寸不符。"),
    ZH_HANT("無法拼接 {0}：它自帶的鏡頭校準與其尺寸不符。"),
    KO("{0} 을(를) 스티칭할 수 없었습니다. 자체 렌즈 보정이 크기에 맞지 않습니다."),
    DE("{0} konnte nicht zusammengefügt werden: die eigene Objektivkalibrierung passt nicht zur Größe."),
    FR("{0} n'a pas pu être assemblée : sa calibration d'objectif ne correspond pas à sa taille."),
    ES("{0} no se pudo unir: su propia calibración de objetivo no encaja con su tamaño."),
    PT("{0} não pôde ser unida: a sua calibração de lente não corresponde ao tamanho."),
    IT("Impossibile unire {0}: la sua calibrazione dell'obiettivo non corrisponde alle dimensioni."),
    NL("{0} kon niet worden samengevoegd: de eigen lenskalibratie past niet bij de grootte."),
    RU("Не удалось сшить {0}: его калибровка объективов не подходит к размеру."),
    TR("{0} birleştirilemedi: kendi lens kalibrasyonu boyutuna uymuyor."));

SS_MSG(err_inputs_without_prompt,
    EN("Nothing to mask by for {0}. A clicked object prompts only the input it was drawn on, so either click the object on every input, or add a text prompt."),
    JA("{0} をマスクする手がかりがありません。クリックした対象はそれを描いた入力にしか効かないため、すべての入力で対象をクリックするか、文字のプロンプトを追加してください。"),
    ZH_HANS("没有可用来给 {0} 生成蒙版的提示。点选的对象只对标注它的那个输入有效，请在每个输入上都点选一次对象，或者加上文字提示。"),
    ZH_HANT("沒有可用來給 {0} 產生遮罩的提示。點選的對象只對標註它的那個輸入有效，請在每個輸入上都點選一次對象，或者加上文字提示。"),
    KO("{0}을(를) 마스킹할 근거가 없습니다. 클릭한 대상은 그것을 그린 입력에만 적용되므로, 모든 입력에서 대상을 클릭하거나 텍스트 프롬프트를 추가하세요."),
    DE("Keine Maskenvorgabe für {0}. Klicks gelten nur für ihre Eingabe: Objekt auf jeder Eingabe anklicken oder Textprompt ergänzen."),
    FR("Rien pour masquer {0}. Un objet cliqué ne vaut que pour l'entrée sur laquelle il a été tracé : cliquez-le sur chaque entrée, ou ajoutez une invite textuelle."),
    ES("No hay con qué enmascarar {0}. Un objeto marcado solo vale para la entrada en la que se marcó: márquelo en cada entrada, o añada una indicación de texto."),
    PT("Não há com que mascarar {0}. Um objeto clicado só vale para a entrada em que foi marcado: marque-o em cada entrada, ou acrescente um comando de texto."),
    IT("Non c'è nulla con cui mascherare {0}. Un oggetto cliccato vale solo per l'ingresso su cui è stato tracciato: lo clicchi su ogni ingresso, oppure aggiunga un testo."),
    NL("Er is niets om {0} mee te maskeren. Een aangeklikt object geldt alleen voor de invoer waarop het is gezet: klik het op elke invoer aan, of voeg een tekstprompt toe."),
    RU("Нечем маскировать {0}. Отмеченный объект действует только на том входе, где его указали: отметьте его на каждом входе или добавьте текстовый запрос."),
    TR("{0} için maskeleyecek bir şey yok. Tıklanan nesne yalnızca işaretlendiği girdi için geçerlidir: nesneyi her girdide tıklayın ya da bir metin istemi ekleyin."));

SS_MSG(warn_unreadable_skipped,
    EN("warning: could not read {0}; skipped"),
    JA("警告: {0} を読み込めませんでした。とばします"),
    ZH_HANS("警告：无法读取 {0}，已跳过"),
    ZH_HANT("警告：無法讀取 {0}，已略過"),
    KO("경고: {0}을(를) 읽지 못해 건너뜁니다"),
    DE("Warnung: {0} konnte nicht gelesen werden; übersprungen"),
    FR("Avertissement : {0} n'a pas pu être lu ; ignoré"),
    ES("Aviso: no se pudo leer {0}; omitido"),
    PT("Aviso: não foi possível ler {0}; ignorado"),
    IT("Avviso: non è stato possibile leggere {0}; saltato"),
    NL("Waarschuwing: {0} kon niet worden gelezen; overgeslagen"),
    RU("Предупреждение: не удалось прочитать {0}; пропущено"),
    TR("Uyarı: {0} okunamadı; atlandı"));

// ---- the built-in reconstruction's notes ----------------------------------

SS_MSG(sync_needs_builtin,
    EN("note: synchronized lenses need the built-in decoder; FFmpeg picks each "
       "track's frames on its own"),
    JA("注記: レンズの同期には内蔵デコーダが必要です。FFmpeg は各トラックのフレームを"
       "個別に選びます"),
    ZH_HANS("注意：同步镜头需要内置解码器；FFmpeg 会各自挑选每条轨道的帧"),
    ZH_HANT("注意：同步鏡頭需要內建解碼器；FFmpeg 會各自挑選每條軌道的幀"),
    KO("참고: 렌즈 동기화에는 내장 디코더가 필요합니다. FFmpeg 는 트랙마다 프레임을 따로 고릅니다"),
    DE("Hinweis: synchronisierte Objektive brauchen den eingebauten Decoder; FFmpeg "
       "wählt die Bilder jeder Spur für sich"),
    FR("note : la synchronisation des objectifs demande le décodeur intégré ; FFmpeg "
       "choisit les images de chaque piste séparément"),
    ES("nota: sincronizar las lentes requiere el decodificador integrado; FFmpeg "
       "elige los fotogramas de cada pista por separado"),
    PT("nota: sincronizar as lentes exige o descodificador integrado; o FFmpeg "
       "escolhe os quadros de cada pista separadamente"),
    IT("nota: sincronizzare gli obiettivi richiede il decoder integrato; FFmpeg "
       "sceglie i fotogrammi di ogni traccia per conto suo"),
    NL("opmerking: gesynchroniseerde lenzen hebben de ingebouwde decoder nodig; "
       "FFmpeg kiest de frames van elk spoor apart"),
    RU("примечание: синхронизация объективов требует встроенного декодера; FFmpeg "
       "выбирает кадры каждой дорожки по отдельности"),
    TR("not: eşzamanlı lensler yerleşik çözücüyü gerektirir; FFmpeg her izin karelerini "
       "kendi başına seçer"));

SS_MSG(sfm_focal_unreadable,
    EN("warning: could not read an image in {0}; leaving its focal length to "
       "be guessed"),
    JA("警告: {0} の画像を読み込めませんでした。焦点距離は推測に任せます"),
    ZH_HANS("警告：无法读取 {0} 里的图像，焦距交给自动推测"),
    ZH_HANT("警告：無法讀取 {0} 裡的影像，焦距交給自動推測"),
    KO("경고: {0}의 이미지를 읽지 못했습니다. 초점 거리는 추정에 맡깁니다"),
    DE("Warnung: In {0} konnte kein Bild gelesen werden; die Brennweite wird "
       "geschätzt"),
    FR("Avertissement : aucune image lisible dans {0} ; la focale sera devinée"),
    ES("Aviso: no se pudo leer ninguna imagen en {0}; la focal se dejará "
       "adivinar"),
    PT("Aviso: não foi possível ler nenhuma imagem em {0}; a distância focal "
       "será adivinhada"),
    IT("Avviso: non è stato possibile leggere alcuna immagine in {0}; la "
       "focale sarà indovinata"),
    NL("Waarschuwing: geen leesbaar beeld in {0}; de brandpuntsafstand wordt "
       "geraden"),
    RU("Предупреждение: не удалось прочитать ни одного изображения в {0}; "
       "фокусное расстояние будет угадано"),
    TR("Uyarı: {0} içinde okunabilir görüntü yok; odak uzaklığı tahmin "
       "edilecek"));

// {0} which input, {1} the focal in px, {2} the factor, {3} the image width.
SS_MSG(sfm_initial_focal,
    EN("Initial focal length for {0}: {1} px ({2} x {3} px wide)"),
    JA("{0} の初期焦点距離: {1} px（横幅 {3} px の {2} 倍）"),
    ZH_HANS("{0} 的初始焦距：{1} px（宽 {3} px 的 {2} 倍）"),
    ZH_HANT("{0} 的初始焦距：{1} px（寬 {3} px 的 {2} 倍）"),
    KO("{0}의 초기 초점 거리: {1} px(가로 {3} px의 {2}배)"),
    DE("Anfangsbrennweite für {0}: {1} px ({2} x {3} px Breite)"),
    FR("Focale initiale pour {0} : {1} px ({2} x {3} px de large)"),
    ES("Distancia focal inicial de {0}: {1} px ({2} x {3} px de ancho)"),
    PT("Distância focal inicial de {0}: {1} px ({2} x {3} px de largura)"),
    IT("Focale iniziale per {0}: {1} px ({2} x {3} px di larghezza)"),
    NL("Beginbrandpuntsafstand voor {0}: {1} px ({2} x {3} px breed)"),
    RU("Начальное фокусное расстояние для {0}: {1} px ({2} x {3} px ширины)"),
    TR("{0} için başlangıç odak uzaklığı: {1} px ({2} x {3} px genişlik)"));

// {0} the lens folder, {1} why its box cannot be used (a whole sentence).
SS_MSG(sfm_lens_ignored,
    EN("Lens {0}: {1} That box is left out of the run."),
    JA("レンズ {0}: {1} この欄は実行に使いません。"),
    ZH_HANS("镜头 {0}：{1} 此栏不用于本次运行。"),
    ZH_HANT("鏡頭 {0}：{1} 此欄不用於本次執行。"),
    KO("렌즈 {0}: {1} 이 칸은 실행에 쓰지 않습니다."),
    DE("Objektiv {0}: {1} Dieses Feld bleibt beim Lauf außen vor."),
    FR("Objectif {0} : {1} Cette case n'est pas utilisée."),
    ES("Objetivo {0}: {1} Esa casilla no se usa en la ejecución."),
    PT("Lente {0}: {1} Essa caixa não é usada na execução."),
    IT("Obiettivo {0}: {1} Quella casella non viene usata."),
    NL("Lens {0}: {1} Dat vak wordt niet gebruikt."),
    RU("Объектив {0}: {1} Это поле в запуске не используется."),
    TR("Mercek {0}: {1} Bu kutu çalıştırmada kullanılmaz."));

// {0} the lens folder, {1} the camera model, {2} the refit's worst error in px.
SS_MSG(sfm_lens_factory,
    EN("Lens {0} starts from its factory calibration, fitted to {1} (worst {2} px)"),
    JA("レンズ {0} は工場キャリブレーションから始めます。{1} に当てはめ済み（最大 {2} px）"),
    ZH_HANS("镜头 {0} 从出厂标定开始，已拟合为 {1}（最大 {2} px）"),
    ZH_HANT("鏡頭 {0} 從出廠校正開始，已擬合為 {1}（最大 {2} px）"),
    KO("렌즈 {0}은 공장 보정값에서 시작합니다. {1}에 맞춤(최대 {2} px)"),
    DE("Objektiv {0} startet von seiner Werkskalibrierung, angepasst an {1} (höchstens {2} px)"),
    FR("L'objectif {0} part de son étalonnage d'usine, ajusté à {1} (au pire {2} px)"),
    ES("El objetivo {0} parte de su calibración de fábrica, ajustada a {1} (como mucho {2} px)"),
    PT("A lente {0} parte da calibração de fábrica, ajustada a {1} (no máximo {2} px)"),
    IT("L'obiettivo {0} parte dalla calibrazione di fabbrica, adattata a {1} (al massimo {2} px)"),
    NL("Lens {0} begint bij zijn fabriekskalibratie, gepast op {1} (hoogstens {2} px)"),
    RU("Объектив {0} начинает с заводской калибровки, подогнанной под {1} (до {2} px)"),
    TR("Mercek {0} fabrika kalibrasyonundan başlar, {1} modeline uyduruldu (en çok {2} px)"));

// {0} the lens folder, {1} the camera model, {2} the refit's worst error in px.
SS_MSG(sfm_lens_misfit,
    EN("Lens {0}: its factory calibration does not fit {1} (worst {2} px), so it is not used"),
    JA("レンズ {0}: 工場キャリブレーションが {1} に合わないため（最大 {2} px）使いません"),
    ZH_HANS("镜头 {0}：出厂标定与 {1} 不符（最大 {2} px），因此不使用"),
    ZH_HANT("鏡頭 {0}：出廠校正與 {1} 不符（最大 {2} px），因此不使用"),
    KO("렌즈 {0}: 공장 보정값이 {1}에 맞지 않아(최대 {2} px) 쓰지 않습니다"),
    DE("Objektiv {0}: Die Werkskalibrierung passt nicht zu {1} (höchstens {2} px) und wird nicht verwendet"),
    FR("Objectif {0} : son étalonnage d'usine ne convient pas à {1} (au pire {2} px), il n'est pas utilisé"),
    ES("Objetivo {0}: su calibración de fábrica no encaja con {1} (como mucho {2} px), así que no se usa"),
    PT("Lente {0}: a calibração de fábrica não se ajusta a {1} (no máximo {2} px), por isso não é usada"),
    IT("Obiettivo {0}: la calibrazione di fabbrica non si adatta a {1} (al massimo {2} px), quindi non viene usata"),
    NL("Lens {0}: de fabriekskalibratie past niet bij {1} (hoogstens {2} px) en wordt niet gebruikt"),
    RU("Объектив {0}: заводская калибровка не подходит {1} (до {2} px), поэтому не используется"),
    TR("Mercek {0}: fabrika kalibrasyonu {1} modeline uymuyor (en çok {2} px), bu yüzden kullanılmaz"));

SS_MSG(sfm_the_capture,
    EN("the capture"),
    JA("この撮影"),
    ZH_HANS("本次拍摄"),
    ZH_HANT("本次拍攝"),
    KO("이번 촬영"),
    DE("die Aufnahme"),
    FR("la prise de vue"),
    ES("la captura"),
    PT("a captura"),
    IT("la ripresa"),
    NL("de opname"),
    RU("эта съёмка"),
    TR("bu çekim"));

SS_MSG(sfm_resuming,
    EN("Resuming the previous run in {0}"),
    JA("{0} にある前回の実行を再開します"),
    ZH_HANS("从 {0} 中上一次的运行继续"),
    ZH_HANT("從 {0} 中上一次的執行繼續"),
    KO("{0}에 있는 지난번 실행을 이어서 진행합니다"),
    DE("Der vorherige Lauf in {0} wird fortgesetzt"),
    FR("Reprise de l'exécution précédente dans {0}"),
    ES("Se reanuda la ejecución anterior en {0}"),
    PT("Retomando a execução anterior em {0}"),
    IT("Si riprende l'esecuzione precedente in {0}"),
    NL("De vorige uitvoering in {0} wordt hervat"),
    RU("Продолжаем предыдущий запуск в {0}"),
    TR("{0} içindeki önceki çalıştırma sürdürülüyor"));

SS_MSG(one_camera_per_folder,
    EN("images/ holds one folder per camera: switching to one camera per "
       "folder"),
    JA("images/ はカメラごとに1つのフォルダーになっています。フォルダーごとに"
       "1台のカメラとして扱います"),
    ZH_HANS("images/ 里每台相机一个文件夹：改为每个文件夹一台相机"),
    ZH_HANT("images/ 裡每台相機一個資料夾：改為每個資料夾一台相機"),
    KO("images/ 안에 카메라별로 폴더가 하나씩 있습니다: 폴더당 카메라 하나로 "
       "바꿉니다"),
    DE("images/ enthält einen Ordner je Kamera: es wird auf eine Kamera pro "
       "Ordner umgestellt"),
    FR("images/ contient un dossier par appareil : passage à un appareil par "
       "dossier"),
    ES("images/ tiene una carpeta por cámara: se cambia a una cámara por "
       "carpeta"),
    PT("images/ tem uma pasta por câmera: mudando para uma câmera por pasta"),
    IT("images/ ha una cartella per fotocamera: si passa a una fotocamera per "
       "cartella"),
    NL("images/ bevat één map per camera: er wordt overgeschakeld op één camera "
       "per map"),
    RU("В images/ по одной папке на камеру: переходим к режиму «одна камера на "
       "папку»"),
    TR("images/ her kamera için bir klasör içeriyor: klasör başına bir kameraya "
       "geçiliyor"));

SS_MSG(colmap_split_frame_sizes,
    EN("Images of several frame sizes share a camera group, which COLMAP cannot "
       "do -- extracting one camera per size instead. Camera groups: {0}"),
    JA("1つのカメラのまとまりに複数の画像サイズが混ざっています。COLMAP はこれを"
       "扱えないため、サイズごとに1台のカメラとして特徴点を抽出します。"
       "カメラのまとまり: {0}"),
    ZH_HANS("同一相机分组里混有多种画幅尺寸，COLMAP 无法处理：改为每种尺寸一台相机"
            "提取特征。相机分组: {0}"),
    ZH_HANT("同一相機分組裡混有多種畫幅尺寸，COLMAP 無法處理：改為每種尺寸一台相機"
            "擷取特徵。相機分組: {0}"),
    KO("한 카메라 묶음에 여러 이미지 크기가 섞여 있습니다. COLMAP은 이렇게 하지 "
       "못하므로 크기마다 카메라를 하나씩 두고 특징점을 추출합니다. 카메라 묶음: {0}"),
    DE("In einer Kameragruppe stecken mehrere Bildgrößen, was COLMAP nicht kann "
       "-- es wird stattdessen je Größe eine Kamera extrahiert. Kameragruppen: {0}"),
    FR("Plusieurs tailles d'image se trouvent dans un même groupe de caméras, ce "
       "que COLMAP ne sait pas faire : extraction avec une caméra par taille. "
       "Groupes de caméras : {0}"),
    ES("En un mismo grupo de cámaras hay varios tamaños de imagen, algo que "
       "COLMAP no admite: se extrae con una cámara por tamaño. "
       "Grupos de cámaras: {0}"),
    PT("Um mesmo grupo de câmeras tem vários tamanhos de imagem, o que o COLMAP "
       "não aceita: a extração usa uma câmera por tamanho. Grupos de câmeras: {0}"),
    IT("In uno stesso gruppo di fotocamere ci sono più dimensioni di immagine, "
       "cosa che COLMAP non ammette: l'estrazione usa una fotocamera per "
       "dimensione. Gruppi di fotocamere: {0}"),
    NL("Eén cameragroep bevat meerdere beeldformaten, wat COLMAP niet kan -- er "
       "wordt per formaat één camera uitgelezen. Cameragroepen: {0}"),
    RU("В одной группе камер оказались изображения разных размеров, чего COLMAP "
       "не допускает: извлечение идёт по одной камере на размер. Групп камер: {0}"),
    TR("Aynı kamera grubunda birden çok görüntü boyutu var; COLMAP bunu yapamaz, "
       "bu yüzden her boyut için ayrı kamera ile çıkarım yapılıyor. "
       "Kamera grubu sayısı: {0}"));

SS_MSG(sfm_not_metric,
    EN("Note: the GPS scale could not be fitted. The model is written in its "
       "own units, not metres."),
    JA("メモ: GPS による寸法を当てはめられませんでした。モデルはメートルではなく"
       "独自の単位で書き出されます。"),
    ZH_HANS("提示：没能拟合出 GPS 尺度。模型按自身单位写出，而不是米。"),
    ZH_HANT("提示：沒能擬合出 GPS 尺度。模型按自身單位寫出，而不是公尺。"),
    KO("참고: GPS 로 크기를 맞추지 못했습니다. 모델은 미터가 아니라 자체 단위로 "
       "기록됩니다."),
    DE("Hinweis: Der GPS-Maßstab ließ sich nicht anpassen. Das Modell wird in "
       "eigenen Einheiten geschrieben, nicht in Metern."),
    FR("Note : l'échelle GPS n'a pas pu être ajustée. Le modèle est écrit dans "
       "ses propres unités, pas en mètres."),
    ES("Nota: no se pudo ajustar la escala por GPS. El modelo se escribe en sus "
       "propias unidades, no en metros."),
    PT("Nota: não foi possível ajustar a escala por GPS. O modelo é escrito nas "
       "suas próprias unidades, não em metros."),
    IT("Nota: la scala da GPS non si è potuta stimare. Il modello viene scritto "
       "nelle sue unità, non in metri."),
    NL("Let op: de GPS-schaal kon niet worden gefit. Het model wordt in eigen "
       "eenheden geschreven, niet in meters."),
    RU("Примечание: масштаб по GPS подобрать не удалось. Модель записывается в "
       "своих единицах, а не в метрах."),
    TR("Not: GPS ölçeği oturtulamadı. Model metre yerine kendi biriminde "
       "yazılıyor."));

SS_MSG(sfm_partial,
    EN("Note: only part of the capture reconstructed. It will still train, but "
       "expect gaps."),
    JA("メモ: 撮影の一部しか復元できませんでした。学習はできますが、"
       "欠けが出ます。"),
    ZH_HANS("提示：只重建出了拍摄内容的一部分。仍然可以训练，但会有缺口。"),
    ZH_HANT("提示：只重建出了拍攝內容的一部分。仍然可以訓練，但會有缺口。"),
    KO("참고: 촬영분의 일부만 복원되었습니다. 학습은 되지만 빈 곳이 생깁니다."),
    DE("Hinweis: Nur ein Teil der Aufnahme wurde rekonstruiert. Das Training "
       "läuft trotzdem, aber mit Lücken."),
    FR("Note : seule une partie de la prise de vue a été reconstruite. "
       "L'entraînement fonctionnera, mais avec des trous."),
    ES("Nota: solo se reconstruyó parte de la captura. Se puede entrenar igual, "
       "pero habrá huecos."),
    PT("Nota: só parte da captura foi reconstruída. Ainda dá para treinar, mas "
       "haverá lacunas."),
    IT("Nota: è stata ricostruita solo una parte della ripresa. Si può "
       "addestrare lo stesso, ma con dei buchi."),
    NL("Let op: slechts een deel van de opname is gereconstrueerd. Trainen kan "
       "nog steeds, maar met gaten."),
    RU("Примечание: восстановлена лишь часть съёмки. Обучение пойдёт, но с "
       "пробелами."),
    TR("Not: çekimin yalnızca bir bölümü yeniden kuruldu. Yine de eğitilebilir, "
       "ama boşluklar olacak."));

SS_MSG(photos_referenced_in_place,
    EN("Note: the photos are referenced where they are ({0})."),
    JA("メモ: 写真は元の場所を参照しています（{0}）。"),
    ZH_HANS("提示：照片是就地引用的（{0}）。"),
    ZH_HANT("提示：照片是就地引用的（{0}）。"),
    KO("참고: 사진은 원래 자리를 참조합니다({0})."),
    DE("Hinweis: Die Fotos werden dort referenziert, wo sie liegen ({0})."),
    FR("Note : les photos sont référencées là où elles sont ({0})."),
    ES("Nota: las fotos se referencian donde están ({0})."),
    PT("Nota: as fotos são referenciadas onde estão ({0})."),
    IT("Nota: le foto sono referenziate dove si trovano ({0})."),
    NL("Let op: de foto's worden op hun eigen plek aangehaald ({0})."),
    RU("Примечание: фотографии используются там, где лежат ({0})."),
    TR("Not: fotoğraflar bulundukları yerden kullanılıyor ({0})."));

// {0} the port.
SS_MSG(web_viewer_at,
    EN("Web viewer at http://localhost:{0}/"),
    JA("ウェブビューア: http://localhost:{0}/"),
    ZH_HANS("网页查看器：http://localhost:{0}/"),
    ZH_HANT("網頁檢視器：http://localhost:{0}/"),
    KO("웹 뷰어: http://localhost:{0}/"),
    DE("Web-Betrachter unter http://localhost:{0}/"),
    FR("Visionneuse web sur http://localhost:{0}/"),
    ES("Visor web en http://localhost:{0}/"),
    PT("Visualizador web em http://localhost:{0}/"),
    IT("Visualizzatore web su http://localhost:{0}/"),
    NL("Webviewer op http://localhost:{0}/"),
    RU("Веб-просмотрщик: http://localhost:{0}/"),
    TR("Web görüntüleyici: http://localhost:{0}/"));

// ---- training ------------------------------------------------------------
//
// Only the lines that report progress to whoever is watching. The warnings
// about unported flags next to these in TrainerCore.cpp stay English on
// purpose: they name command-line flags and files under docs/notes/, so they
// are addressed to someone working on this program rather than using it.

SS_MSG(batch_from_count,
    EN("Images per step: {0}, from the image count ({1})"),
    JA("1 ステップの画像数: {0}（画像の枚数 {1} から）"),
    ZH_HANS("每步图像数：{0}，按图像总数（{1}）选择"),
    ZH_HANT("每步影像數：{0}，按影像總數（{1}）選擇"),
    KO("스텝당 이미지 수: {0}, 이미지 개수({1}) 기준"),
    DE("Bilder pro Schritt: {0}, nach der Bildanzahl ({1})"),
    FR("Images par étape : {0}, selon le nombre d'images ({1})"),
    ES("Imágenes por paso: {0}, según el número de imágenes ({1})"),
    PT("Imagens por passo: {0}, pelo número de imagens ({1})"),
    IT("Immagini per passo: {0}, dal numero di immagini ({1})"),
    NL("Beelden per stap: {0}, naar het aantal beelden ({1})"),
    RU("Изображений на шаг: {0}, по числу снимков ({1})"),
    TR("Adım başına görüntü: {0}, görüntü sayısına ({1}) göre"));
// {0} cameras seeing a splat at the render quantile, {1} and {2} the images
// per step before and after.
SS_MSG(batch_from_renders,
    EN("Images per step: {1} -> {2}, so a splat seen by {0} cameras is "
       "rendered min_renders_per_refine times between rounds"),
    JA("1 ステップの画像数: {1} -> {2}（{0} 台のカメラに見えるスプラットが、ラ"
       "ウンドの間に min_renders_per_refine 回描画されるように）"),
    ZH_HANS("每步图像数：{1} -> {2}，使被 {0} 台相机看到的泼溅在两轮之间渲染 "
            "min_renders_per_refine 次"),
    ZH_HANT("每步影像數：{1} -> {2}，使被 {0} 台相機看到的潑濺在兩輪之間算圖 "
            "min_renders_per_refine 次"),
    KO("스텝당 이미지 수: {1} -> {2}, 카메라 {0}대에 보이는 스플랫이 회차 사이"
       "에 min_renders_per_refine번 렌더되도록 함"),
    DE("Bilder pro Schritt: {1} -> {2}, damit ein von {0} Kameras gesehener "
       "Splat zwischen den Runden min_renders_per_refine-mal gerendert wird"),
    FR("Images par étape : {1} -> {2}, pour qu'un splat vu par {0} caméras "
       "soit rendu min_renders_per_refine fois entre les cycles"),
    ES("Imágenes por paso: {1} -> {2}, para que un splat visto por {0} "
       "cámaras se renderice min_renders_per_refine veces entre rondas"),
    PT("Imagens por passo: {1} -> {2}, para que um splat visto por {0} "
       "câmeras seja renderizado min_renders_per_refine vezes entre rodadas"),
    IT("Immagini per passo: {1} -> {2}, così uno splat visto da {0} "
       "fotocamere viene renderizzato min_renders_per_refine volte tra un "
       "ciclo e l'altro"),
    NL("Beelden per stap: {1} -> {2}, zodat een splat die door {0} camera's "
       "wordt gezien tussen rondes min_renders_per_refine keer wordt gerenderd"),
    RU("Изображений на шаг: {1} -> {2}, чтобы сплат (видящих его камер: {0}) "
       "отрисовывался min_renders_per_refine раз между раундами"),
    TR("Adım başına görüntü: {1} -> {2}; böylece {0} kameranın gördüğü bir "
       "splat turlar arasında min_renders_per_refine kez işlenir"));

// {0} cameras parsed, {1} after splitting panoramas, {2} seed points,
// {3} the frame scale.
SS_MSG(parsed_dataset,
    EN("Cameras: {0} ({1} after splitting), seed points: {2} "
       "(train_frame_scale={3})"),
    JA("カメラ: {0}（分割後 {1}）、初期点: {2}（train_frame_scale={3}）"),
    ZH_HANS("相机：{0}（拆分后 {1}），初始点：{2}（train_frame_scale={3}）"),
    ZH_HANT("相機：{0}（拆分後 {1}），初始點：{2}（train_frame_scale={3}）"),
    KO("카메라: {0}(분할 후 {1}), 초기 점: {2}(train_frame_scale={3})"),
    DE("Kameras: {0} ({1} nach dem Aufteilen), Startpunkte: {2} "
       "(train_frame_scale={3})"),
    FR("Caméras : {0} ({1} après découpage), points initiaux : {2} "
       "(train_frame_scale={3})"),
    ES("Cámaras: {0} ({1} tras dividir), puntos iniciales: {2} "
       "(train_frame_scale={3})"),
    PT("Câmeras: {0} ({1} após dividir), pontos iniciais: {2} "
       "(train_frame_scale={3})"),
    IT("Fotocamere: {0} ({1} dopo la divisione), punti iniziali: {2} "
       "(train_frame_scale={3})"),
    NL("Camera's: {0} ({1} na het splitsen), startpunten: {2} "
       "(train_frame_scale={3})"),
    RU("Камер: {0} ({1} после разделения), начальных точек: {2} "
       "(train_frame_scale={3})"),
    TR("Kamera: {0} (bölmeden sonra {1}), başlangıç noktası: {2} "
       "(train_frame_scale={3})"));

// {0} the --init-ply file, {1} its splats after the cap, {2} seeds the
// dataset's point cloud added on top (0 without --init-ply-add-points).
SS_MSG(seeded_from_ply,
    EN("Seeded from {0}: {1} splats from the PLY, {2} from the point cloud"),
    JA("{0} から初期化しました。PLY のスプラット {1}、点群から {2}"),
    ZH_HANS("已从 {0} 初始化：来自 PLY 的泼溅 {1} 个，来自点云 {2} 个"),
    ZH_HANT("已從 {0} 初始化：來自 PLY 的潑濺 {1} 個，來自點雲 {2} 個"),
    KO("{0}에서 초기화했습니다. PLY의 스플랫 {1}개, 점 구름에서 {2}개"),
    DE("Initialisiert aus {0}: {1} Splats aus dem PLY, {2} aus der Punktwolke"),
    FR("Initialisé depuis {0} : {1} splats du PLY, {2} du nuage de points"),
    ES("Inicializado desde {0}: {1} splats del PLY, {2} de la nube de puntos"),
    PT("Inicializado a partir de {0}: {1} splats do PLY, {2} da nuvem de pontos"),
    IT("Inizializzato da {0}: {1} splat dal PLY, {2} dalla nuvola di punti"),
    NL("Geïnitialiseerd vanuit {0}: {1} splats uit het PLY, {2} uit de puntenwolk"),
    RU("Инициализировано из {0}: сплатов из PLY {1}, из облака точек {2}"),
    TR("{0} dosyasından başlatıldı: PLY'den {1} splat, nokta bulutundan {2}"));

// {1} is "x, y, z" in the dataset's frame; the shift lives on in
// scene_transform.json, so this line is what a reader of the log sees first.
SS_MSG(scene_centered,
    EN("Scene origin ({0}): {1} in the dataset's own frame"),
    JA("シーンの原点（{0}）: データセット自身の座標系で {1}"),
    ZH_HANS("场景原点（{0}）：数据集自身坐标系中的 {1}"),
    ZH_HANT("場景原點（{0}）：資料集自身座標系中的 {1}"),
    KO("장면 원점({0}): 데이터셋 자체 좌표계에서 {1}"),
    DE("Szenenursprung ({0}): {1} im eigenen Bezugssystem des Datensatzes"),
    FR("Origine de la scène ({0}) : {1} dans le repère propre du jeu de données"),
    ES("Origen de la escena ({0}): {1} en el sistema propio del conjunto de datos"),
    PT("Origem da cena ({0}): {1} no referencial próprio do conjunto de dados"),
    IT("Origine della scena ({0}): {1} nel sistema proprio del dataset"),
    NL("Oorsprong van de scène ({0}): {1} in het eigen stelsel van de dataset"),
    RU("Начало координат сцены ({0}): {1} в собственной системе набора данных"),
    TR("Sahne başlangıcı ({0}): veri kümesinin kendi çerçevesinde {1}"));

// Printed only when --input-depth-is-ray-depth was left unset and there are
// depth maps to read; {0} is the convention the lens picked.
SS_MSG(ray_depth_resolved,
    EN("Depth maps read as {0} (--input-depth-is-ray-depth)"),
    JA("深度マップを{0}として読み込みます（--input-depth-is-ray-depth）"),
    ZH_HANS("深度图按{0}读取（--input-depth-is-ray-depth）"),
    ZH_HANT("深度圖依{0}讀取（--input-depth-is-ray-depth）"),
    KO("깊이 맵을 {0}(으)로 읽습니다(--input-depth-is-ray-depth)"),
    DE("Tiefenkarten werden als {0} gelesen (--input-depth-is-ray-depth)"),
    FR("Cartes de profondeur lues comme {0} (--input-depth-is-ray-depth)"),
    ES("Los mapas de profundidad se leen como {0} (--input-depth-is-ray-depth)"),
    PT("Mapas de profundidade lidos como {0} (--input-depth-is-ray-depth)"),
    IT("Mappe di profondità lette come {0} (--input-depth-is-ray-depth)"),
    NL("Dieptekaarten gelezen als {0} (--input-depth-is-ray-depth)"),
    RU("Карты глубины читаются как {0} (--input-depth-is-ray-depth)"),
    TR("Derinlik haritaları {0} olarak okunuyor (--input-depth-is-ray-depth)"));

SS_MSG(ray_depth_along_ray,
    EN("distance along the ray"), JA("光線に沿った距離"),
    ZH_HANS("沿光线的距离"), ZH_HANT("沿光線的距離"),
    KO("광선을 따라 잰 거리"),
    DE("Abstand entlang des Strahls"),
    FR("distance le long du rayon"),
    ES("distancia a lo largo del rayo"),
    PT("distância ao longo do raio"),
    IT("distanza lungo il raggio"),
    NL("afstand langs de straal"),
    RU("расстояние вдоль луча"),
    TR("ışın boyunca mesafe"));

SS_MSG(ray_depth_straight_ahead,
    EN("distance straight ahead"), JA("正面方向の距離"),
    ZH_HANS("正前方的距离"), ZH_HANT("正前方的距離"),
    KO("정면 거리"),
    DE("Abstand geradeaus"),
    FR("distance droit devant"),
    ES("distancia hacia delante"),
    PT("distância em frente"),
    IT("distanza in avanti"),
    NL("afstand recht vooruit"),
    RU("расстояние прямо вперёд"),
    TR("ileri doğru mesafe"));

SS_MSG(alpha_masks_found,
    EN("Alpha channel used as the mask ({0} of {1} images)"),
    JA("アルファチャンネルをマスクとして使います（{1} 枚中 {0} 枚）"),
    ZH_HANS("使用 Alpha 通道作为蒙版（{1} 张图像中的 {0} 张）"),
    ZH_HANT("使用 Alpha 通道作為遮罩（{1} 張影像中的 {0} 張）"),
    KO("알파 채널을 마스크로 사용합니다({1}장 중 {0}장)"),
    DE("Alphakanal wird als Maske verwendet ({0} von {1} Bildern)"),
    FR("Canal alpha utilisé comme masque ({0} images sur {1})"),
    ES("Canal alfa usado como máscara ({0} de {1} imágenes)"),
    PT("Canal alfa usado como máscara ({0} de {1} imagens)"),
    IT("Canale alfa usato come maschera ({0} immagini su {1})"),
    NL("Alfakanaal gebruikt als masker ({0} van {1} beelden)"),
    RU("Альфа-канал используется как маска ({0} из {1} изображений)"),
    TR("Alfa kanalı maske olarak kullanılıyor ({1} görüntüden {0})"));

SS_MSG(alpha_masks_with_files,
    EN("Alpha channel used as the mask ({0} of {1} images), together with the "
       "mask files: a pixel is kept only where both keep it"),
    JA("アルファチャンネルをマスクとして使います（{1} 枚中 {0} 枚）。マスク"
       "ファイルと組み合わせ、両方が残す画素だけを残します"),
    ZH_HANS("使用 Alpha 通道作为蒙版（{1} 张图像中的 {0} 张），并与蒙版文件"
            "合并：只保留两者都保留的像素"),
    ZH_HANT("使用 Alpha 通道作為遮罩（{1} 張影像中的 {0} 張），並與遮罩檔案"
            "合併：只保留兩者都保留的像素"),
    KO("알파 채널을 마스크로 사용합니다({1}장 중 {0}장). 마스크 파일과 "
       "합쳐서 둘 다 남기는 픽셀만 남깁니다"),
    DE("Alphakanal wird als Maske verwendet ({0} von {1} Bildern), zusammen "
       "mit den Maskendateien: Ein Pixel bleibt nur, wo beide es behalten"),
    FR("Canal alpha utilisé comme masque ({0} images sur {1}), avec les "
       "fichiers de masque : un pixel n'est gardé que là où les deux le "
       "gardent"),
    ES("Canal alfa usado como máscara ({0} de {1} imágenes), junto con los "
       "archivos de máscara: un píxel se conserva solo donde ambos lo conservan"),
    PT("Canal alfa usado como máscara ({0} de {1} imagens), junto com os "
       "arquivos de máscara: um pixel só é mantido onde ambos o mantêm"),
    IT("Canale alfa usato come maschera ({0} immagini su {1}), insieme ai file "
       "di maschera: un pixel resta solo dove lo tengono entrambi"),
    NL("Alfakanaal gebruikt als masker ({0} van {1} beelden), samen met de "
       "maskerbestanden: een pixel blijft alleen waar beide hem houden"),
    RU("Альфа-канал используется как маска ({0} из {1} изображений) вместе с "
       "файлами масок: пиксель остаётся, только если его оставляют оба"),
    TR("Alfa kanalı maske olarak kullanılıyor ({1} görüntüden {0}), maske "
       "dosyalarıyla birlikte: bir piksel yalnızca ikisi de tuttuğunda kalır"));

SS_MSG(alpha_masks_cut_out,
    EN("Transparent pixels train as empty space (--apply-loss-for-mask)"),
    JA("透明な画素は空として学習します（--apply-loss-for-mask）"),
    ZH_HANS("透明像素按空白训练（--apply-loss-for-mask）"),
    ZH_HANT("透明像素按空白訓練（--apply-loss-for-mask）"),
    KO("투명한 픽셀은 빈 곳으로 학습합니다(--apply-loss-for-mask)"),
    DE("Transparente Pixel werden als leerer Raum trainiert "
       "(--apply-loss-for-mask)"),
    FR("Les pixels transparents sont entraînés comme du vide "
       "(--apply-loss-for-mask)"),
    ES("Los píxeles transparentes se entrenan como espacio vacío "
       "(--apply-loss-for-mask)"),
    PT("Os pixels transparentes são treinados como espaço vazio "
       "(--apply-loss-for-mask)"),
    IT("I pixel trasparenti vengono addestrati come spazio vuoto "
       "(--apply-loss-for-mask)"),
    NL("Transparante pixels worden als lege ruimte getraind "
       "(--apply-loss-for-mask)"),
    RU("Прозрачные пиксели обучаются как пустота (--apply-loss-for-mask)"),
    TR("Saydam pikseller boş alan olarak eğitiliyor (--apply-loss-for-mask)"));

SS_MSG(random_init_never,
    EN("The dataset has no seed point cloud, and --random-init never forbids drawing one at random.\nSet --random-init auto, or give the dataset a point cloud."),
    JA("データセットに初期点群がなく、--random-init never がランダムに作ることを禁じています。\n--random-init auto にするか、データセットに点群を用意してください。"),
    ZH_HANS("数据集没有初始点云，而 --random-init never 禁止随机生成。\n请设置 --random-init auto，或为数据集提供点云。"),
    ZH_HANT("資料集沒有初始點雲，而 --random-init never 禁止隨機產生。\n請設定 --random-init auto，或為資料集提供點雲。"),
    KO("데이터셋에 초기 점군이 없고, --random-init never 때문에 무작위로 만들 수도 없습니다.\n--random-init auto로 바꾸거나 데이터셋에 점군을 넣으세요."),
    DE("Der Datensatz hat keine Start-Punktwolke, und --random-init never verbietet, eine zufällig zu ziehen.\nSetzen Sie --random-init auto, oder geben Sie dem Datensatz eine Punktwolke."),
    FR("Le jeu de données n'a pas de nuage de points de départ, et --random-init never interdit d'en tirer un au hasard.\nPassez à --random-init auto, ou fournissez un nuage de points."),
    ES("El conjunto no tiene nube de puntos inicial, y --random-init never prohíbe sortear una.\nPonga --random-init auto o dé al conjunto una nube de puntos."),
    PT("O conjunto não tem nuvem de pontos inicial, e --random-init never proíbe sortear uma.\nUse --random-init auto ou dê ao conjunto uma nuvem de pontos."),
    IT("Il set di dati non ha una nuvola di punti iniziale, e --random-init never vieta di estrarne una a caso.\nImpostate --random-init auto, oppure fornite una nuvola di punti."),
    NL("De dataset heeft geen beginpuntenwolk, en --random-init never verbiedt er willekeurig een te trekken.\nZet --random-init auto, of geef de dataset een puntenwolk."),
    RU("В наборе нет начального облака точек, а --random-init never запрещает создать его случайно.\nЗадайте --random-init auto или добавьте в набор облако точек."),
    TR("Veri kümesinde başlangıç nokta bulutu yok ve --random-init never rastgele çekilmesini yasaklıyor.\n--random-init auto ayarlayın ya da veri kümesine bir nokta bulutu verin."));

SS_MSG(dense_seed_automatic,
    EN("Seed points: the dataset's dense cloud {0} (--seed-pointcloud sparse uses the sparse points)"),
    JA("初期点群：データセットの高密度点群 {0}（疎な点群は --seed-pointcloud sparse）"),
    ZH_HANS("初始点云：数据集的稠密点云 {0}（--seed-pointcloud sparse 改用稀疏点云）"),
    ZH_HANT("初始點雲：資料集的稠密點雲 {0}（--seed-pointcloud sparse 改用稀疏點雲）"),
    KO("초기 점: 데이터셋의 고밀도 점 구름 {0} (희소 점은 --seed-pointcloud sparse)"),
    DE("Startpunkte: dichte Punktwolke des Datensatzes {0} (--seed-pointcloud sparse nimmt die dünnen Punkte)"),
    FR("Points initiaux : nuage dense du jeu de données {0} (--seed-pointcloud sparse pour les points épars)"),
    ES("Puntos iniciales: nube densa del conjunto de datos {0} (--seed-pointcloud sparse usa los dispersos)"),
    PT("Pontos iniciais: nuvem densa do conjunto de dados {0} (--seed-pointcloud sparse usa os esparsos)"),
    IT("Punti iniziali: nuvola densa del set di dati {0} (--seed-pointcloud sparse usa quelli sparsi)"),
    NL("Startpunten: dichte puntenwolk van de dataset {0} (--seed-pointcloud sparse gebruikt de ijle punten)"),
    RU("Начальные точки: плотное облако набора данных {0} (--seed-pointcloud sparse — разреженные точки)"),
    TR("Başlangıç noktaları: veri kümesinin yoğun bulutu {0} (seyrek noktalar için --seed-pointcloud sparse)"));

SS_MSG(random_init_replaced,
    EN("Seed points from the dataset: {0}, replaced by random ones "
       "(--random-init always)"),
    JA("データセットの初期点 {0} 個をランダムな点で置き換えます（--random-ini"
       "t always）"),
    ZH_HANS("数据集的初始点：{0} 个，改用随机点（--random-init always）"),
    ZH_HANT("資料集的初始點：{0} 個，改用隨機點（--random-init always）"),
    KO("데이터셋의 초기 점: {0}개, 무작위 점으로 바꿉니다(--random-init alway"
       "s)"),
    DE("Startpunkte aus dem Datensatz: {0}, durch zufällige ersetzt "
       "(--random-init always)"),
    FR("Points de départ du jeu de données : {0}, remplacés par des points "
       "aléatoires (--random-init always)"),
    ES("Puntos iniciales del conjunto: {0}, sustituidos por aleatorios "
       "(--random-init always)"),
    PT("Pontos iniciais do conjunto: {0}, substituídos por aleatórios "
       "(--random-init always)"),
    IT("Punti iniziali del set di dati: {0}, sostituiti da punti casuali "
       "(--random-init always)"),
    NL("Beginpunten uit de dataset: {0}, vervangen door willekeurige "
       "(--random-init always)"),
    RU("Начальные точки набора: {0}, заменены случайными (--random-init always)"),
    TR("Veri kümesinden başlangıç noktaları: {0}, rastgele olanlarla "
       "değiştirildi (--random-init always)"));

SS_MSG(random_init_drawn,
    EN("Seed points drawn at random: {0} -- {1} about {2}, standard deviations "
       "{3} (--random-init {4})"),
    JA("ランダムに置いた初期点: {0} 個。{2} を中心とする {1}、標準偏差 {3}（-"
       "-random-init {4}）"),
    ZH_HANS("随机抽取的初始点：{0} 个——以 {2} 为中心的 {1}，标准差 {3}（--ran"
            "dom-init {4}）"),
    ZH_HANT("隨機抽取的初始點：{0} 個——以 {2} 為中心的 {1}，標準差 {3}（--ran"
            "dom-init {4}）"),
    KO("무작위로 뽑은 초기 점: {0}개 — {2} 중심의 {1}, 표준편차 {3}(--random-"
       "init {4})"),
    DE("Zufällig gezogene Startpunkte: {0} -- {1} um {2}, Standardabweichungen "
       "{3} (--random-init {4})"),
    FR("Points de départ tirés au hasard : {0} -- {1} autour de {2}, écarts "
       "types {3} (--random-init {4})"),
    ES("Puntos iniciales sorteados al azar: {0} -- {1} en torno a {2}, "
       "desviaciones típicas {3} (--random-init {4})"),
    PT("Pontos iniciais sorteados: {0} -- {1} em torno de {2}, desvios padrão "
       "{3} (--random-init {4})"),
    IT("Punti iniziali estratti a caso: {0} -- {1} attorno a {2}, deviazioni "
       "standard {3} (--random-init {4})"),
    NL("Willekeurig getrokken beginpunten: {0} -- {1} rond {2}, "
       "standaardafwijkingen {3} (--random-init {4})"),
    RU("Случайные начальные точки: {0} -- {1} вокруг {2}, стандартные "
       "отклонения {3} (--random-init {4})"),
    TR("Rastgele çekilen başlangıç noktaları: {0} -- {2} çevresinde {1}, "
       "standart sapmalar {3} (--random-init {4})"));

SS_MSG(stereo_init_added,
    EN("Stereo seed points added: {0} from {1} anchor(s) across {2} pinhole "
       "training view(s) ({3} s)"),
    JA("ステレオ初期点を追加: {0} 個（{2} 枚のピンホール学習画像中 {1} 基準、"
       "{3} 秒）"),
    ZH_HANS("已追加立体匹配初始点：{0} 个（{2} 张针孔训练视图中的 {1} 个基准，"
            "{3} 秒）"),
    ZH_HANT("已追加立體匹配初始點：{0} 個（{2} 張針孔訓練視圖中的 {1} 個基準，"
            "{3} 秒）"),
    KO("스테레오 초기 점 추가: {0}개 (핀홀 학습 뷰 {2}장 중 기준 {1}개, "
       "{3}초)"),
    DE("Stereo-Startpunkte hinzugefügt: {0} aus {1} Anker(n) über {2} "
       "Pinhole-Trainingsansicht(en) ({3} s)"),
    FR("Points stéréo ajoutés : {0} depuis {1} ancre(s) sur {2} vue(s) "
       "pinhole d'entraînement ({3} s)"),
    ES("Puntos estéreo añadidos: {0} de {1} ancla(s) en {2} vista(s) "
       "pinhole de entrenamiento ({3} s)"),
    PT("Pontos estéreo adicionados: {0} de {1} âncora(s) em {2} vista(s) "
       "pinhole de treino ({3} s)"),
    IT("Punti stereo aggiunti: {0} da {1} ancora/e su {2} vista/e pinhole "
       "di training ({3} s)"),
    NL("Stereobeginpunten toegevoegd: {0} uit {1} anker(s) over {2} "
       "pinhole-trainingsbeeld(en) ({3} s)"),
    RU("Добавлено стерео-точек: {0} из {1} опорных видов среди {2} "
       "pinhole-кадров обучения ({3} с)"),
    TR("Stereo başlangıç noktası eklendi: {2} pinhole eğitim görünümünden "
       "{1} çapa ile {0} nokta ({3} sn)"));

SS_MSG(ppisp_exif_exposure,
    EN("PPISP exposure initialized from EXIF ({0} of {1} photos)"),
    JA("PPISP の露出を EXIF から初期化しました（{1} 枚中 {0} 枚）"),
    ZH_HANS("已从 EXIF 初始化 PPISP 曝光（{1} 张照片中的 {0} 张）"),
    ZH_HANT("已從 EXIF 初始化 PPISP 曝光（{1} 張照片中的 {0} 張）"),
    KO("EXIF에서 PPISP 노출을 초기화했습니다({1}장 중 {0}장)"),
    DE("PPISP-Belichtung aus EXIF initialisiert ({0} von {1} Fotos)"),
    FR("Exposition PPISP initialisée depuis l'EXIF ({0} photos sur {1})"),
    ES("Exposición PPISP inicializada desde EXIF ({0} de {1} fotos)"),
    PT("Exposição PPISP inicializada a partir do EXIF ({0} de {1} fotos)"),
    IT("Esposizione PPISP inizializzata dall'EXIF ({0} foto su {1})"),
    NL("PPISP-belichting geïnitialiseerd uit EXIF ({0} van {1} foto's)"),
    RU("Экспозиция PPISP инициализирована из EXIF ({0} из {1} фото)"),
    TR("PPISP pozlaması EXIF'ten başlatıldı ({1} fotoğraftan {0})"));

// After ppisp_exif_exposure when the images split into several groups.
SS_MSG(ppisp_exif_groups,
    EN("EXIF exposure compared in {0} groups: images lacking shutter, aperture "
       "or ISO only within their own folder."),
    JA("EXIF の露出を {0} グループに分けて比較しました。シャッター、絞り、"
       "ISO のどれかがない画像は、同じフォルダー内でのみ比較します。"),
    ZH_HANS("EXIF 曝光分 {0} 组比较：缺少快门、光圈或 ISO 的图像"
            "只在所在文件夹内比较。"),
    ZH_HANT("EXIF 曝光分 {0} 組比較：缺少快門、光圈或 ISO 的影像"
            "只在所在資料夾內比較。"),
    KO("EXIF 노출을 {0}개 그룹으로 나눠 비교했습니다. 셔터·조리개·ISO 중 "
       "하나가 없는 이미지는 같은 폴더 안에서만 비교합니다."),
    DE("EXIF-Belichtung in {0} Gruppen verglichen: Bilder ohne Verschlusszeit, "
       "Blende oder ISO nur innerhalb ihres Ordners."),
    FR("Exposition EXIF comparée en {0} groupes : une image sans vitesse, "
       "ouverture ou ISO ne l'est que dans son dossier."),
    ES("Exposición EXIF comparada en {0} grupos: las imágenes sin obturación, "
       "apertura o ISO, solo dentro de su carpeta."),
    PT("Exposição EXIF comparada em {0} grupos: imagens sem obturador, "
       "abertura ou ISO, só dentro da sua pasta."),
    IT("Esposizione EXIF confrontata in {0} gruppi: immagini senza tempo, "
       "apertura o ISO solo all'interno della loro cartella."),
    NL("EXIF-belichting vergeleken in {0} groepen: beelden zonder sluitertijd, "
       "diafragma of ISO alleen binnen hun eigen map."),
    RU("Экспозиция EXIF сравнивается в {0} группах: снимки без выдержки, "
       "диафрагмы или ISO — только внутри своей папки."),
    TR("EXIF pozlaması {0} grupta karşılaştırıldı: enstantane, diyafram ya da "
       "ISO'su eksik görüntüler yalnızca kendi klasörlerinde."));

// Printed when the images declare their colour space -- an EXR's header, a
// TIFF's ICC profile -- and none was given on the command line. {0} is the
// format ("EXR", "TIFF"), {1} the gamut read out of the file.
SS_MSG(file_color_linear,
    EN("{0} input read as linear {1} (--image-color-gamut, --image-color-is-linear)"),
    JA("{0} 入力を線形 {1} として読み込みます"
       "（--image-color-gamut, --image-color-is-linear）"),
    ZH_HANS("{0} 输入按线性 {1} 读取（--image-color-gamut、--image-color-is-linear）"),
    ZH_HANT("{0} 輸入依線性 {1} 讀取（--image-color-gamut、--image-color-is-linear）"),
    KO("{0} 입력을 선형 {1}(으)로 읽습니다"
       "(--image-color-gamut, --image-color-is-linear)"),
    DE("{0}-Eingabe wird als lineares {1} gelesen "
       "(--image-color-gamut, --image-color-is-linear)"),
    FR("Entrée {0} lue comme {1} linéaire "
       "(--image-color-gamut, --image-color-is-linear)"),
    ES("Entrada {0} leída como {1} lineal "
       "(--image-color-gamut, --image-color-is-linear)"),
    PT("Entrada {0} lida como {1} linear "
       "(--image-color-gamut, --image-color-is-linear)"),
    IT("Ingresso {0} letto come {1} lineare "
       "(--image-color-gamut, --image-color-is-linear)"),
    NL("{0}-invoer gelezen als lineair {1} "
       "(--image-color-gamut, --image-color-is-linear)"),
    RU("Вход {0} читается как линейный {1} "
       "(--image-color-gamut, --image-color-is-linear)"),
    TR("{0} girdisi doğrusal {1} olarak okunuyor "
       "(--image-color-gamut, --image-color-is-linear)"));

SS_MSG(file_color_display,
    EN("{0} input read as display-encoded {1} "
       "(--image-color-gamut, --image-color-is-linear)"),
    JA("{0} 入力を表示用エンコードの {1} として読み込みます"
       "（--image-color-gamut, --image-color-is-linear）"),
    ZH_HANS("{0} 输入按显示编码的 {1} 读取"
            "（--image-color-gamut、--image-color-is-linear）"),
    ZH_HANT("{0} 輸入依顯示編碼的 {1} 讀取"
            "（--image-color-gamut、--image-color-is-linear）"),
    KO("{0} 입력을 디스플레이 인코딩된 {1}(으)로 읽습니다"
       "(--image-color-gamut, --image-color-is-linear)"),
    DE("{0}-Eingabe wird als anzeigecodiertes {1} gelesen "
       "(--image-color-gamut, --image-color-is-linear)"),
    FR("Entrée {0} lue comme {1} encodé pour l'affichage "
       "(--image-color-gamut, --image-color-is-linear)"),
    ES("Entrada {0} leída como {1} codificado para pantalla "
       "(--image-color-gamut, --image-color-is-linear)"),
    PT("Entrada {0} lida como {1} codificado para exibição "
       "(--image-color-gamut, --image-color-is-linear)"),
    IT("Ingresso {0} letto come {1} codificato per lo schermo "
       "(--image-color-gamut, --image-color-is-linear)"),
    NL("{0}-invoer gelezen als weergavegecodeerd {1} "
       "(--image-color-gamut, --image-color-is-linear)"),
    RU("Вход {0} читается как экранно закодированный {1} "
       "(--image-color-gamut, --image-color-is-linear)"),
    TR("{0} girdisi ekran kodlu {1} olarak okunuyor "
       "(--image-color-gamut, --image-color-is-linear)"));

// The same, for a run that declared the transfer itself and left only the
// primaries to the file.
SS_MSG(file_gamut_from_file,
    EN("{0} colour space {1}, from the file (--image-color-gamut)"),
    JA("{0} の色空間は {1} です（ファイルの情報、--image-color-gamut）"),
    ZH_HANS("{0} 色彩空间为 {1}（取自文件，--image-color-gamut）"),
    ZH_HANT("{0} 色彩空間為 {1}（取自檔案，--image-color-gamut）"),
    KO("{0} 색 공간은 {1}입니다(파일에서 읽음, --image-color-gamut)"),
    DE("{0}-Farbraum {1}, aus der Datei (--image-color-gamut)"),
    FR("Espace colorimétrique {0} {1}, d'après le fichier (--image-color-gamut)"),
    ES("Espacio de color {0} {1}, según el archivo (--image-color-gamut)"),
    PT("Espaço de cor {0} {1}, conforme o arquivo (--image-color-gamut)"),
    IT("Spazio colore {0} {1}, dal file (--image-color-gamut)"),
    NL("{0}-kleurruimte {1}, uit het bestand (--image-color-gamut)"),
    RU("Цветовое пространство {0} {1}, из файла (--image-color-gamut)"),
    TR("{0} renk uzayı {1}, dosyadan (--image-color-gamut)"));

SS_MSG(file_gamut_unknown,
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

SS_MSG(output_directory,
    EN("Output directory: {0}"),
    JA("出力先フォルダー: {0}"),
    ZH_HANS("输出文件夹：{0}"),
    ZH_HANT("輸出資料夾：{0}"),
    KO("출력 폴더: {0}"),
    DE("Ausgabeordner: {0}"),
    FR("Dossier de sortie : {0}"),
    ES("Carpeta de salida: {0}"),
    PT("Pasta de saída: {0}"),
    IT("Cartella di uscita: {0}"),
    NL("Uitvoermap: {0}"),
    RU("Папка вывода: {0}"),
    TR("Çıktı klasörü: {0}"));

SS_MSG(run_name_not_wildcard,
    EN("{0} in the run name is not a wildcard, so it stays as typed."),
    JA("実行名の {0} はワイルドカードではないため、そのまま使われます。"),
    ZH_HANS("运行名称中的 {0} 不是通配符，将按原样保留。"),
    ZH_HANT("執行名稱中的 {0} 不是萬用字元，將按原樣保留。"),
    KO("실행 이름의 {0}은(는) 와일드카드가 아니므로 입력한 그대로 사용됩니다."),
    DE("{0} im Laufnamen ist kein Platzhalter und bleibt wie eingegeben."),
    FR("{0} dans le nom de l’exécution n’est pas un joker ; il reste tel quel."),
    ES("{0} en el nombre de la ejecución no es un comodín, así que se mantiene tal cual."),
    PT("{0} no nome da execução não é um curinga, então fica como foi digitado."),
    IT("{0} nel nome dell’esecuzione non è un segnaposto, quindi resta com’è."),
    NL("{0} in de runnaam is geen jokerteken en blijft zoals getypt."),
    RU("{0} в имени запуска — не шаблон, поэтому остаётся как есть."),
    TR("Çalıştırma adındaki {0} bir joker karakter değil, yazıldığı gibi kalır."));

SS_MSG(run_name_not_wildcard_windows,
    EN("{0} in the run name is not a wildcard, and Windows does not allow < or > in a folder name."),
    JA("実行名の {0} はワイルドカードではなく、Windows ではフォルダー名に < や > を使えません。"),
    ZH_HANS("运行名称中的 {0} 不是通配符，而 Windows 的文件夹名不能包含 < 或 >。"),
    ZH_HANT("執行名稱中的 {0} 不是萬用字元，而 Windows 的資料夾名稱不能包含 < 或 >。"),
    KO("실행 이름의 {0}은(는) 와일드카드가 아니며, Windows 폴더 이름에는 < 또는 >를 쓸 수 없습니다."),
    DE("{0} im Laufnamen ist kein Platzhalter, und Windows erlaubt < und > nicht in Ordnernamen."),
    FR("{0} dans le nom de l’exécution n’est pas un joker, et Windows n’accepte ni < ni > dans un nom de dossier."),
    ES("{0} en el nombre de la ejecución no es un comodín, y Windows no admite < ni > en un nombre de carpeta."),
    PT("{0} no nome da execução não é um curinga, e o Windows não aceita < nem > em nomes de pasta."),
    IT("{0} nel nome dell’esecuzione non è un segnaposto, e Windows non accetta < o > nei nomi di cartella."),
    NL("{0} in de runnaam is geen jokerteken, en Windows staat < en > niet toe in een mapnaam."),
    RU("{0} в имени запуска — не шаблон, а Windows не допускает < и > в имени папки."),
    TR("Çalıştırma adındaki {0} bir joker karakter değil ve Windows klasör adlarında < veya > kabul etmez."));

SS_MSG(run_dir_exists_renamed,
    EN("{0} already exists, so this run is saved to {1}."),
    JA("{0} は既にあるため、この実行は {1} に保存されます。"),
    ZH_HANS("{0} 已存在，因此本次运行保存到 {1}。"),
    ZH_HANT("{0} 已存在，因此本次執行儲存到 {1}。"),
    KO("{0}이(가) 이미 있으므로 이번 실행은 {1}에 저장됩니다."),
    DE("{0} existiert bereits, daher wird dieser Lauf in {1} gespeichert."),
    FR("{0} existe déjà ; cette exécution est donc enregistrée dans {1}."),
    ES("{0} ya existe, así que esta ejecución se guarda en {1}."),
    PT("{0} já existe, então esta execução é salva em {1}."),
    IT("{0} esiste già, quindi questa esecuzione viene salvata in {1}."),
    NL("{0} bestaat al, dus deze run wordt opgeslagen in {1}."),
    RU("{0} уже существует, поэтому этот запуск сохраняется в {1}."),
    TR("{0} zaten var, bu yüzden bu çalıştırma {1} klasörüne kaydedilir."));

SS_MSG(ckpt_adapting,
    EN("Checkpoint layout differs from this run's; adapting on the host (no "
       "extra VRAM)..."),
    JA("チェックポイントの構成が今回の実行と違います。ホスト側で合わせます"
       "（VRAMは追加で使いません）…"),
    ZH_HANS("检查点的结构与本次运行不同，正在主机端做适配（不额外占用显存）…"),
    ZH_HANT("檢查點的結構與本次執行不同，正在主機端做調整（不額外佔用顯示記憶體）…"),
    KO("체크포인트 구성이 이번 실행과 달라 호스트에서 맞추는 중입니다"
       "(VRAM을 더 쓰지 않습니다)…"),
    DE("Der Aufbau des Checkpoints weicht von diesem Lauf ab; er wird auf dem "
       "Host angepasst (kein zusätzlicher VRAM) …"),
    FR("La structure du point de reprise diffère de celle de cette exécution ; "
       "adaptation côté hôte (sans VRAM supplémentaire)…"),
    ES("La estructura del punto de control difiere de la de esta ejecución; se "
       "adapta en el anfitrión (sin VRAM adicional)…"),
    PT("A estrutura do ponto de verificação difere da desta execução; "
       "adaptando no host (sem VRAM extra)…"),
    IT("La struttura del checkpoint è diversa da quella di questa esecuzione; "
       "adattamento sull'host (senza VRAM aggiuntiva)…"),
    NL("De opbouw van het controlepunt wijkt af van die van deze uitvoering; "
       "aanpassen op de host (zonder extra VRAM)…"),
    RU("Структура контрольной точки отличается от текущего запуска; "
       "подгоняем на хосте (без дополнительной видеопамяти)…"),
    TR("Denetim noktasının yapısı bu çalıştırmadan farklı; ana makinede "
       "uyarlanıyor (ek VRAM kullanmadan)…"));

SS_MSG(resumed_from,
    EN("Resumed from {0} at step {1}"),
    JA("{0} のステップ {1} から再開しました"),
    ZH_HANS("已从 {0} 的第 {1} 步继续"),
    ZH_HANT("已從 {0} 的第 {1} 步繼續"),
    KO("{0}의 {1}단계부터 이어서 진행합니다"),
    DE("Fortgesetzt ab {0}, Schritt {1}"),
    FR("Reprise depuis {0} à l'étape {1}"),
    ES("Reanudado desde {0} en el paso {1}"),
    PT("Retomado de {0} no passo {1}"),
    IT("Ripreso da {0} al passo {1}"),
    NL("Hervat vanaf {0} bij stap {1}"),
    RU("Продолжено с {0}, шаг {1}"),
    TR("{0} konumundan {1}. adımda sürdürüldü"));

SS_MSG(checkpoint_saved,
    EN("Checkpoint saved to: {0}"),
    JA("チェックポイントを保存しました: {0}"),
    ZH_HANS("检查点已保存到：{0}"),
    ZH_HANT("檢查點已儲存到：{0}"),
    KO("체크포인트를 저장했습니다: {0}"),
    DE("Checkpoint gespeichert unter: {0}"),
    FR("Point de reprise enregistré dans : {0}"),
    ES("Punto de control guardado en: {0}"),
    PT("Ponto de verificação salvo em: {0}"),
    IT("Checkpoint salvato in: {0}"),
    NL("Controlepunt opgeslagen in: {0}"),
    RU("Контрольная точка сохранена: {0}"),
    TR("Denetim noktası şuraya kaydedildi: {0}"));

// Labelled rather than inflected ("Steps: 3", not "3 steps") -- see
// src/i18n/README.md. Steps counts what THIS run did, so it pairs with a
// time that also excludes whatever a resumed checkpoint already had.
SS_MSG(train_finished,
    EN("Training complete. Steps: {0}   Time: {1}"),
    JA("学習が完了しました。ステップ: {0}   所要時間: {1}"),
    ZH_HANS("训练完成。步数：{0}   用时：{1}"),
    ZH_HANT("訓練完成。步數：{0}   用時：{1}"),
    KO("학습이 끝났습니다. 스텝: {0}   소요 시간: {1}"),
    DE("Training abgeschlossen. Schritte: {0}   Zeit: {1}"),
    FR("Entraînement terminé. Étapes : {0}   Durée : {1}"),
    ES("Entrenamiento terminado. Pasos: {0}   Tiempo: {1}"),
    PT("Treinamento concluído. Passos: {0}   Tempo: {1}"),
    IT("Addestramento completato. Passi: {0}   Tempo: {1}"),
    NL("Training klaar. Stappen: {0}   Tijd: {1}"),
    RU("Обучение завершено. Шагов: {0}   Время: {1}"),
    TR("Eğitim tamamlandı. Adım: {0}   Süre: {1}"));

SS_MSG(vram_forecast_warn,
    EN("Warning: training may run out of GPU memory.\n- Projected peak: {0} ± {1} GiB   free for training: {2} GiB   chance of running out: {3}%.\n- Lower --cap-max, or close other programs using the GPU."),
    JA("警告: 学習中に GPU メモリが不足する可能性があります。\n- 予測ピーク: {0} ± {1} GiB   学習に使える量: {2} GiB   不足する確率: {3}%。\n- --cap-max を下げるか、GPU を使っている他のプログラムを閉じてください。"),
    ZH_HANS("警告：训练可能会耗尽显存。\n- 预计峰值：{0} ± {1} GiB   可供训练：{2} GiB   耗尽的概率：{3}%。\n- 请调低 --cap-max，或关闭其他占用 GPU 的程序。"),
    ZH_HANT("警告：訓練可能會耗盡顯示記憶體。\n- 預計峰值：{0} ± {1} GiB   可供訓練：{2} GiB   耗盡的機率：{3}%。\n- 請調低 --cap-max，或關閉其他佔用 GPU 的程式。"),
    KO("경고: 학습 중 GPU 메모리가 부족할 수 있습니다.\n- 예상 최대치: {0} ± {1} GiB   학습에 쓸 수 있는 양: {2} GiB   부족할 확률: {3}%.\n- --cap-max를 낮추거나 GPU를 쓰는 다른 프로그램을 닫으세요."),
    DE("Warnung: Dem Training kann der Grafikspeicher ausgehen.\n- Erwartete Spitze: {0} ± {1} GiB   für das Training frei: {2} GiB   Wahrscheinlichkeit: {3} %.\n- Senken Sie --cap-max oder schließen Sie andere Programme, die die GPU nutzen."),
    FR("Avertissement : l'entraînement risque de manquer de mémoire GPU.\n- Pic prévu : {0} ± {1} Gio   disponible pour l'entraînement : {2} Gio   probabilité : {3} %.\n- Réduisez --cap-max ou fermez les autres programmes qui utilisent le GPU."),
    ES("Aviso: el entrenamiento puede quedarse sin memoria de GPU.\n- Pico previsto: {0} ± {1} GiB   libre para entrenar: {2} GiB   probabilidad: {3} %.\n- Reduzca --cap-max o cierre otros programas que usen la GPU."),
    PT("Aviso: o treinamento pode ficar sem memória de GPU.\n- Pico previsto: {0} ± {1} GiB   livre para o treinamento: {2} GiB   probabilidade: {3}%.\n- Reduza --cap-max ou feche outros programas que usam a GPU."),
    IT("Attenzione: l'addestramento potrebbe esaurire la memoria GPU.\n- Picco previsto: {0} ± {1} GiB   libera per l'addestramento: {2} GiB   probabilità: {3}%.\n- Riduci --cap-max o chiudi gli altri programmi che usano la GPU."),
    NL("Waarschuwing: de training kan zonder GPU-geheugen komen te zitten.\n- Verwachte piek: {0} ± {1} GiB   vrij voor training: {2} GiB   kans: {3}%.\n- Verlaag --cap-max of sluit andere programma's die de GPU gebruiken."),
    RU("Предупреждение: обучению может не хватить видеопамяти.\n- Ожидаемый пик: {0} ± {1} ГиБ   доступно для обучения: {2} ГиБ   вероятность нехватки: {3} %.\n- Уменьшите --cap-max или закройте другие программы, использующие GPU."),
    TR("Uyarı: eğitimin GPU belleği yetmeyebilir.\n- Beklenen tepe: {0} ± {1} GiB   eğitim için boş: {2} GiB   yetmeme olasılığı: %{3}.\n- --cap-max değerini düşürün ya da GPU kullanan diğer programları kapatın."));

SS_MSG(partition_applied,
    EN("Partition part {0}: cameras {1} (core {2}, ring {3}), seed points {4}"),
    JA("分割パート {0}: カメラ {1}（コア {2}、リング {3}）、初期点 {4}"),
    ZH_HANS("分区 {0}：相机 {1}（核心 {2}，外环 {3}），种子点 {4}"),
    ZH_HANT("分區 {0}：相機 {1}（核心 {2}，外環 {3}），種子點 {4}"),
    KO("분할 파트 {0}: 카메라 {1}(핵심 {2}, 고리 {3}), 시드 점 {4}"),
    DE("Partitionsteil {0}: Kameras {1} (Kern {2}, Ring {3}), Startpunkte {4}"),
    FR("Partie {0} de la partition : caméras {1} (cœur {2}, anneau {3}), points d'amorce {4}"),
    ES("Parte {0} de la partición: cámaras {1} (núcleo {2}, anillo {3}), puntos semilla {4}"),
    PT("Parte {0} da partição: câmaras {1} (núcleo {2}, anel {3}), pontos semente {4}"),
    IT("Parte {0} della partizione: fotocamere {1} (nucleo {2}, anello {3}), punti seme {4}"),
    NL("Partitiedeel {0}: camera's {1} (kern {2}, ring {3}), zaadpunten {4}"),
    RU("Часть разбиения {0}: камер {1} (ядро {2}, кольцо {3}), начальных точек {4}"),
    TR("Bölümleme parçası {0}: kamera {1} (çekirdek {2}, halka {3}), tohum noktası {4}"));

SS_MSG(partition_missing_frames,
    EN("Partition: frames of this part not found in the dataset: {0}"),
    JA("分割: このパートのフレームのうちデータセットに見つからないもの: {0}"),
    ZH_HANS("分区：该分区的帧中有 {0} 个不在数据集中"),
    ZH_HANT("分區：該分區的幀中有 {0} 個不在資料集中"),
    KO("분할: 이 파트의 프레임 중 데이터셋에 없는 것: {0}"),
    DE("Partition: Bilder dieses Teils, die im Datensatz fehlen: {0}"),
    FR("Partition : images de cette partie absentes du jeu de données : {0}"),
    ES("Partición: imágenes de esta parte que no están en el conjunto de datos: {0}"),
    PT("Partição: imagens desta parte que não estão no conjunto de dados: {0}"),
    IT("Partizione: immagini di questa parte assenti dal set di dati: {0}"),
    NL("Partitie: beelden van dit deel die niet in de dataset staan: {0}"),
    RU("Разбиение: кадров этой части нет в наборе данных: {0}"),
    TR("Bölümleme: bu parçanın veri kümesinde bulunmayan kareleri: {0}"));

SS_MSG(region_applied,
    EN("Region of interest: program nodes {0}; splats outside draw with weight {1}"),
    JA("関心領域: プログラムノード {0}、領域外のスプラットは重み {1} で抽選"),
    ZH_HANS("感兴趣区域：程序节点 {0}；区域外的泼溅以权重 {1} 参与抽样"),
    ZH_HANT("感興趣區域：程式節點 {0}；區域外的潑濺以權重 {1} 參與抽樣"),
    KO("관심 영역: 프로그램 노드 {0}, 영역 밖 스플랫은 가중치 {1}로 추첨"),
    DE("Interessenbereich: Programmknoten {0}; Splats außerhalb ziehen mit Gewicht {1}"),
    FR("Région d'intérêt : nœuds du programme {0} ; les splats extérieurs tirent avec le poids {1}"),
    ES("Región de interés: nodos del programa {0}; los splats de fuera sortean con peso {1}"),
    PT("Região de interesse: nós do programa {0}; os splats de fora sorteiam com peso {1}"),
    IT("Regione di interesse: nodi del programma {0}; gli splat esterni estraggono con peso {1}"),
    NL("Interessegebied: programmaknopen {0}; splats erbuiten loten met gewicht {1}"),
    RU("Область интереса: узлов программы {0}; сплаты снаружи участвуют в выборке с весом {1}"),
    TR("İlgi bölgesi: program düğümü {0}; dışarıdaki splatlar {1} ağırlığıyla çekilir"));

SS_MSG(roi_file,
    EN("Region of interest: {0}"), JA("関心領域: {0}"), ZH_HANS("感兴趣区域：{0}"),
    ZH_HANT("感興趣區域：{0}"), KO("관심 영역: {0}"), DE("Interessenbereich: {0}"),
    FR("Région d'intérêt : {0}"), ES("Región de interés: {0}"), PT("Região de interesse: {0}"),
    IT("Regione di interesse: {0}"), NL("Interessegebied: {0}"), RU("Область интереса: {0}"),
    TR("İlgi bölgesi: {0}"));

SS_MSG(roi_file_auto,
    EN("Region of interest: {0}, the first in the dataset's roi folder (--roi-region off "
       "trains the whole scene)"),
    JA("関心領域: {0}（データセットの roi フォルダの先頭。--roi-region off でシーン全体を"
       "学習）"),
    ZH_HANS("感兴趣区域：{0}，即数据集 roi 文件夹中的第一个（--roi-region off 训练整个"
            "场景）"),
    ZH_HANT("感興趣區域：{0}，即資料集 roi 資料夾中的第一個（--roi-region off 訓練整個"
            "場景）"),
    KO("관심 영역: {0}, 데이터셋 roi 폴더의 첫 번째 파일 (--roi-region off이면 장면 전체를 "
       "학습)"),
    DE("Interessenbereich: {0}, der erste im roi-Ordner des Datensatzes (--roi-region off "
       "trainiert die ganze Szene)"),
    FR("Région d'intérêt : {0}, la première du dossier roi du jeu de données (--roi-region "
       "off entraîne toute la scène)"),
    ES("Región de interés: {0}, la primera de la carpeta roi del conjunto de datos "
       "(--roi-region off entrena toda la escena)"),
    PT("Região de interesse: {0}, a primeira da pasta roi do conjunto de dados "
       "(--roi-region off treina a cena inteira)"),
    IT("Regione di interesse: {0}, la prima nella cartella roi del dataset (--roi-region "
       "off addestra l'intera scena)"),
    NL("Interessegebied: {0}, het eerste in de roi-map van de dataset (--roi-region off "
       "traint de hele scène)"),
    RU("Область интереса: {0}, первая в папке roi набора данных (--roi-region off "
       "обучает всю сцену)"),
    TR("İlgi bölgesi: {0}, veri kümesinin roi klasöründeki ilk dosya (--roi-region off "
       "tüm sahneyi eğitir)"));

SS_MSG(roi_file_missing,
    EN("Region of interest file not found: {0}"),
    JA("関心領域ファイルが見つかりません: {0}"),
    ZH_HANS("找不到感兴趣区域文件：{0}"),
    ZH_HANT("找不到感興趣區域檔案：{0}"),
    KO("관심 영역 파일을 찾을 수 없습니다: {0}"),
    DE("Datei des Interessenbereichs nicht gefunden: {0}"),
    FR("Fichier de région d'intérêt introuvable : {0}"),
    ES("No se encuentra el archivo de región de interés: {0}"),
    PT("Ficheiro da região de interesse não encontrado: {0}"),
    IT("File della regione di interesse non trovato: {0}"),
    NL("Bestand met interessegebied niet gevonden: {0}"),
    RU("Файл области интереса не найден: {0}"),
    TR("İlgi bölgesi dosyası bulunamadı: {0}"));

SS_MSG(region_masks,
    EN("Region of interest: {0} images masked to what they show of it; {1}% of pixels left out"),
    JA("関心領域: {0} 枚の画像を領域が写る部分に絞りました。画素の {1}% を除外"),
    ZH_HANS("感兴趣区域：{0} 张图像只保留拍到区域的部分；排除了 {1}% 的像素"),
    ZH_HANT("感興趣區域：{0} 張影像只保留拍到區域的部分；排除了 {1}% 的像素"),
    KO("관심 영역: 이미지 {0}장을 영역이 보이는 부분으로 제한했습니다. 픽셀의 {1}%를 제외"),
    DE("Interessenbereich: {0} Bilder auf das maskiert, was sie davon zeigen; {1}% der Pixel ausgelassen"),
    FR("Région d'intérêt : {0} images masquées à ce qu'elles en montrent ; {1} % des pixels écartés"),
    ES("Región de interés: {0} imágenes enmascaradas a lo que muestran de ella; {1}% de píxeles fuera"),
    PT("Região de interesse: {0} imagens mascaradas ao que mostram dela; {1}% dos píxeis de fora"),
    IT("Regione di interesse: {0} immagini mascherate su ciò che ne mostrano; {1}% dei pixel esclusi"),
    NL("Interessegebied: {0} beelden gemaskeerd tot wat ze ervan tonen; {1}% van de pixels weggelaten"),
    RU("Область интереса: {0} изображений ограничены тем, что они из неё показывают; исключено {1}% пикселей"),
    TR("İlgi bölgesi: {0} görüntü bölgeden gösterdikleriyle maskelendi; piksellerin %{1}'i dışarıda"));

SS_MSG(sky_prior_building,
    EN("Building the skybox's starting colors from {0} photos ..."),
    JA("写真 {0} 枚からスカイボックスの初期色を作成しています…"),
    ZH_HANS("正在用 {0} 张照片生成天空盒的初始颜色…"),
    ZH_HANT("正在用 {0} 張照片產生天空盒的初始顏色…"),
    KO("사진 {0}장으로 스카이박스의 시작 색을 만드는 중…"),
    DE("Startfarben der Skybox werden erstellt, Fotos: {0} …"),
    FR("Couleurs de départ de la skybox, photos lues : {0}…"),
    ES("Creando los colores iniciales del skybox; fotos: {0}…"),
    PT("Criando as cores iniciais do skybox; fotos: {0}…"),
    IT("Creazione dei colori iniziali della skybox; foto: {0}…"),
    NL("Beginkleuren van de skybox maken; foto's: {0}…"),
    RU("Создание начальных цветов скайбокса, фото: {0}…"),
    TR("Gökyüzü kutusunun başlangıç renkleri {0} fotoğraftan oluşturuluyor…"));

SS_MSG(sky_prior_more,
    EN("Reading {0} more photos for the skybox's starting colors ..."),
    JA("スカイボックスの初期色のため、さらに写真 {0} 枚を読み込んでいます…"),
    ZH_HANS("正在为天空盒的初始颜色再读取 {0} 张照片…"),
    ZH_HANT("正在為天空盒的初始顏色再讀取 {0} 張照片…"),
    KO("스카이박스의 시작 색을 위해 사진 {0}장을 더 읽는 중…"),
    DE("Weitere Fotos für die Startfarben der Skybox: {0} …"),
    FR("Autres photos lues pour les couleurs de la skybox : {0}…"),
    ES("Leyendo más fotos para los colores del skybox: {0}…"),
    PT("Lendo mais fotos para as cores do skybox: {0}…"),
    IT("Lettura di altre foto per i colori della skybox: {0}…"),
    NL("Meer foto's lezen voor de kleuren van de skybox: {0}…"),
    RU("Чтение ещё фото для цветов скайбокса: {0}…"),
    TR("Gökyüzü kutusunun renkleri için {0} fotoğraf daha okunuyor…"));

SS_MSG(sky_prior_reused,
    EN("Skybox's starting colors reused from an earlier run on these photos"),
    JA("同じ写真を使った以前の学習のスカイボックス初期色を再利用します"),
    ZH_HANS("沿用之前用这些照片生成的天空盒初始颜色"),
    ZH_HANT("沿用先前用這些照片產生的天空盒初始顏色"),
    KO("같은 사진으로 이전에 만든 스카이박스 시작 색을 다시 사용합니다"),
    DE("Startfarben der Skybox aus einem früheren Lauf mit diesen Fotos übernommen"),
    FR("Couleurs de départ de la skybox reprises d'un entraînement précédent sur ces photos"),
    ES("Colores iniciales del skybox reutilizados de un entrenamiento anterior con estas fotos"),
    PT("Cores iniciais do skybox reaproveitadas de um treino anterior com estas fotos"),
    IT("Colori iniziali della skybox ripresi da un addestramento precedente su queste foto"),
    NL("Beginkleuren van de skybox hergebruikt van een eerdere training met deze foto's"),
    RU("Начальные цвета скайбокса взяты из прошлого обучения на этих фото"),
    TR("Gökyüzü kutusunun başlangıç renkleri bu fotoğraflarla yapılan önceki eğitimden alındı"));

SS_MSG(sky_prior_skipped,
    EN("Skybox from photos skipped: it starts grey"),
    JA("写真からのスカイボックス作成を省略しました。灰色から始めます"),
    ZH_HANS("已跳过用照片初始化天空盒：从灰色开始"),
    ZH_HANT("已略過用照片初始化天空盒：從灰色開始"),
    KO("사진으로 스카이박스 시작을 건너뛰었습니다. 회색에서 시작합니다"),
    DE("Skybox aus Fotos übersprungen: Sie beginnt grau"),
    FR("Skybox à partir des photos ignorée : départ gris"),
    ES("Skybox a partir de las fotos omitido: empieza en gris"),
    PT("Skybox pelas fotos ignorado: começa cinza"),
    IT("Skybox dalle foto saltata: parte dal grigio"),
    NL("Skybox uit foto's overgeslagen: hij begint grijs"),
    RU("Скайбокс по фото пропущен: начало с серого"),
    TR("Fotoğraflardan gökyüzü kutusu atlandı: gri başlıyor"));

SS_MSG(sky_prior_built,
    EN("Sky prior from {0} photos ({1} unreadable): {2}% of the sphere seen, agreement {3}; {4} s"),
    JA("写真 {0} 枚から空の初期値を作成 (読めない写真 {1} 枚): 球面の {2}% を観測、一致度 {3}、{4} 秒"),
    ZH_HANS("由 {0} 张照片生成天空初值（{1} 张无法读取）：覆盖球面的 {2}%，一致度 {3}；{4} 秒"),
    ZH_HANT("由 {0} 張照片產生天空初值（{1} 張無法讀取）：涵蓋球面的 {2}%，一致度 {3}；{4} 秒"),
    KO("사진 {0}장으로 하늘 초기값 생성 (읽을 수 없는 사진 {1}장): 구의 {2}% 관측, 일치도 {3}, {4}초"),
    DE("Himmelsvorlage aus {0} Fotos ({1} unlesbar): {2}% der Sphäre gesehen, Übereinstimmung {3}; {4} s"),
    FR("Ciel initial à partir de {0} photos ({1} illisibles) : {2} % de la sphère vue, accord {3} ; {4} s"),
    ES("Cielo inicial a partir de {0} fotos ({1} ilegibles): {2}% de la esfera visto, acuerdo {3}; {4} s"),
    PT("Céu inicial a partir de {0} fotos ({1} ilegíveis): {2}% da esfera vista, concordância {3}; {4} s"),
    IT("Cielo iniziale da {0} foto ({1} illeggibili): {2}% della sfera visto, accordo {3}; {4} s"),
    NL("Beginhemel uit {0} foto's ({1} onleesbaar): {2}% van de bol gezien, overeenstemming {3}; {4} s"),
    RU("Начальное небо по {0} фото ({1} не прочитано): видно {2}% сферы, согласие {3}; {4} с"),
    TR("{0} fotoğraftan başlangıç göğü ({1} okunamadı): kürenin %{2}'si görüldü, uyum {3}; {4} sn"));

SS_MSG(sky_finder_using,
    EN("Finding the sky in {0} photos with {1} ..."),
    JA("{1} で写真 {0} 枚の空を探しています…"),
    ZH_HANS("正在用 {1} 识别 {0} 张照片中的天空…"),
    ZH_HANT("正在用 {1} 辨識 {0} 張照片中的天空…"),
    KO("{1}(으)로 사진 {0}장에서 하늘을 찾는 중…"),
    DE("Himmel wird mit {1} gesucht, Fotos: {0} …"),
    FR("Recherche du ciel avec {1}, photos : {0}…"),
    ES("Buscando el cielo con {1}; fotos: {0}…"),
    PT("Procurando o céu com {1}; fotos: {0}…"),
    IT("Ricerca del cielo con {1}; foto: {0}…"),
    NL("Lucht zoeken met {1}; foto's: {0}…"),
    RU("Поиск неба с помощью {1}, фото: {0}…"),
    TR("{0} fotoğrafta gökyüzü {1} ile aranıyor…"));

SS_MSG(sky_finder_missing,
    EN("No masking model that finds sky is installed, so roofs and trees may color the skybox's start. Spirula masks can be installed from the masking options."),
    JA("空を見つけられるマスクモデルがないため、屋根や木の色がスカイボックスの初期色に混ざることがあります。Spirula マスクはマスクの設定から入れられます。"),
    ZH_HANS("未安装能识别天空的遮罩模型，天空盒的初始颜色可能混入屋顶和树木。可在遮罩选项中安装 Spirula 蒙版。"),
    ZH_HANT("未安裝能辨識天空的遮罩模型，天空盒的初始顏色可能混入屋頂和樹木。可在遮罩選項中安裝 Spirula 遮罩。"),
    KO("하늘을 찾는 마스크 모델이 없어 지붕과 나무 색이 스카이박스 초기 색에 섞일 수 있습니다. Spirula 마스크는 마스크 옵션에서 설치할 수 있습니다."),
    DE("Kein Maskenmodell installiert, das Himmel findet; Dächer und Bäume können die Startfarben der Skybox prägen. Spirula-Masken: in den Maskenoptionen installierbar."),
    FR("Aucun modèle de masque installé ne repère le ciel : toits et arbres peuvent teinter le départ du skybox. Masques Spirula s'installe depuis les options de masque."),
    ES("No hay instalado un modelo de máscaras que encuentre el cielo: tejados y árboles pueden teñir el inicio del skybox. Máscaras Spirula se instala en las opciones de máscaras."),
    PT("Nenhum modelo de máscaras instalado encontra o céu: telhados e árvores podem tingir o início do skybox. Máscaras Spirula pode ser instalado nas opções de máscaras."),
    IT("Nessun modello di maschere installato trova il cielo: tetti e alberi possono tingere l'inizio dello skybox. Maschere Spirula si installa dalle opzioni delle maschere."),
    NL("Geen maskermodel geïnstalleerd dat lucht vindt; daken en bomen kunnen de beginkleuren van de skybox bepalen. Spirula-maskers is te installeren via de maskeropties."),
    RU("Не установлена модель масок, находящая небо: крыши и деревья могут окрасить начало скайбокса. «Маски Spirula» можно установить в параметрах масок."),
    TR("Gökyüzünü bulan bir maske modeli yüklü değil; çatılar ve ağaçlar gökyüzü kutusunun başlangıç rengine karışabilir. Spirula maskeleri maske seçeneklerinden yüklenebilir."));

SS_MSG(sky_finder_failed,
    EN("Could not search the photos for sky: {0}"),
    JA("写真の空を探せませんでした: {0}"),
    ZH_HANS("无法在照片中识别天空：{0}"),
    ZH_HANT("無法在照片中辨識天空：{0}"),
    KO("사진에서 하늘을 찾지 못했습니다: {0}"),
    DE("Himmel in den Fotos konnte nicht gesucht werden: {0}"),
    FR("Recherche du ciel dans les photos impossible : {0}"),
    ES("No se pudo buscar el cielo en las fotos: {0}"),
    PT("Não foi possível procurar o céu nas fotos: {0}"),
    IT("Impossibile cercare il cielo nelle foto: {0}"),
    NL("Kon de lucht in de foto's niet zoeken: {0}"),
    RU("Не удалось найти небо на фото: {0}"),
    TR("Fotoğraflarda gökyüzü aranamadı: {0}"));

SS_MSG(sky_prior_sky_first,
    EN("Sky found in {0} photos, over {1}% of the directions above the horizon; the rest of it is predicted"),
    JA("{0} 枚の写真で空を検出 (地平線より上の {1}%)。残りの空は推定します"),
    ZH_HANS("在 {0} 张照片中找到天空，占地平线以上方向的 {1}%；其余天空由推测补全"),
    ZH_HANT("在 {0} 張照片中找到天空，占地平線以上方向的 {1}%；其餘天空由推測補全"),
    KO("사진 {0}장에서 하늘을 찾음 (지평선 위 방향의 {1}%). 나머지 하늘은 추정합니다"),
    DE("Himmel in {0} Fotos gefunden, {1}% der Richtungen über dem Horizont; der Rest wird geschätzt"),
    FR("Ciel trouvé dans {0} photos, sur {1} % des directions au-dessus de l'horizon ; le reste est estimé"),
    ES("Cielo encontrado en {0} fotos, en el {1}% de las direcciones sobre el horizonte; el resto se estima"),
    PT("Céu encontrado em {0} fotos, em {1}% das direções acima do horizonte; o resto é estimado"),
    IT("Cielo trovato in {0} foto, sul {1}% delle direzioni sopra l'orizzonte; il resto è stimato"),
    NL("Lucht gevonden in {0} foto's, over {1}% van de richtingen boven de horizon; de rest wordt geschat"),
    RU("Небо найдено на {0} фото, {1}% направлений над горизонтом; остальное предсказано"),
    TR("{0} fotoğrafta gökyüzü bulundu, ufkun üstündeki yönlerin %{1}'i; kalanı tahmin ediliyor"));

SS_MSG(sky_suppression_off_empty,
    EN("Transparency suppression ({0}) turned off: the masks mark no segments, so it would hide the skybox from training"),
    JA("半透明の抑制（{0}）を無効にしました。マスクにセグメントがなく、スカイボックスが学習から隠れてしまうためです"),
    ZH_HANS("已关闭抑制半透明（{0}）：蒙版没有标出任何分割区域，它会使天空盒无法参与训练"),
    ZH_HANT("已關閉抑制半透明（{0}）：遮罩沒有標出任何分割區域，它會使天空盒無法參與訓練"),
    KO("반투명 억제({0})를 껐습니다. 마스크에 분할 영역이 없어 스카이박스가 학습에서 가려집니다"),
    DE("Transparenzunterdrückung ({0}) ausgeschaltet: Die Masken markieren keine Segmente, daher würde sie die Skybox vom Training ausschließen"),
    FR("Suppression de la transparence ({0}) désactivée : les masques ne marquent aucun segment, elle cacherait donc la skybox à l'entraînement"),
    ES("Supresión de transparencia ({0}) desactivada: las máscaras no marcan ningún segmento, así que ocultaría el skybox al entrenamiento"),
    PT("Supressão de transparência ({0}) desativada: as máscaras não marcam nenhum segmento, então esconderia o skybox do treino"),
    IT("Soppressione della trasparenza ({0}) disattivata: le maschere non segnano alcun segmento, quindi nasconderebbe la skybox all'addestramento"),
    NL("Transparantieonderdrukking ({0}) uitgezet: de maskers markeren geen segmenten, dus die zou de skybox buiten de training houden"),
    RU("Подавление прозрачности ({0}) отключено: маски не отмечают ни одного сегмента, и оно скрыло бы скайбокс от обучения"),
    TR("Saydamlık bastırma ({0}) kapatıldı: maskeler hiçbir bölüt işaretlemiyor, bu yüzden gökyüzü kutusunu eğitimden gizlerdi"));

SS_MSG(region_masks_reused,
    EN("Region of interest: reused an earlier run's masks for {0} images; {1}% of pixels left out"),
    JA("関心領域: 以前の実行のマスクを {0} 枚の画像に再利用しました。画素の {1}% を除外"),
    ZH_HANS("感兴趣区域：{0} 张图像沿用了之前运行的蒙版；排除了 {1}% 的像素"),
    ZH_HANT("感興趣區域：{0} 張影像沿用了之前執行的遮罩；排除了 {1}% 的像素"),
    KO("관심 영역: 이미지 {0}장에 이전 실행의 마스크를 다시 사용했습니다. 픽셀의 {1}%를 제외"),
    DE("Interessenbereich: Masken eines früheren Laufs für {0} Bilder wiederverwendet; {1}% der Pixel ausgelassen"),
    FR("Région d'intérêt : masques d'une exécution précédente réutilisés pour {0} images ; {1} % des pixels écartés"),
    ES("Región de interés: máscaras de una ejecución anterior reutilizadas para {0} imágenes; {1}% de píxeles fuera"),
    PT("Região de interesse: máscaras de uma execução anterior reutilizadas para {0} imagens; {1}% dos píxeis de fora"),
    IT("Regione di interesse: maschere di un'esecuzione precedente riutilizzate per {0} immagini; {1}% dei pixel esclusi"),
    NL("Interessegebied: maskers van een eerdere run hergebruikt voor {0} beelden; {1}% van de pixels weggelaten"),
    RU("Область интереса: для {0} изображений повторно использованы маски прошлого запуска; исключено {1}% пикселей"),
    TR("İlgi bölgesi: {0} görüntü için önceki çalıştırmanın maskeleri yeniden kullanıldı; piksellerin %{1}'i dışarıda"));

SS_MSG(warn_region_masks_empty,
    EN("warning: images that show none of the region of interest, or mask it all out: {0} of {1}\n- Their steps train nothing and count as a PSNR of 0."),
    JA("警告: 関心領域がまったく写っていない、またはすべてマスクで除外された画像: {1} 枚中 {0} 枚\n- これらのステップは何も学習せず、PSNR は 0 として数えられます。"),
    ZH_HANS("警告：完全没有拍到感兴趣区域或其被蒙版全部排除的图像：{0} / {1}\n- 这些步骤不训练任何内容，PSNR 记为 0。"),
    ZH_HANT("警告：完全沒有拍到感興趣區域或其被遮罩全部排除的影像：{0} / {1}\n- 這些步驟不訓練任何內容，PSNR 記為 0。"),
    KO("경고: 관심 영역이 전혀 보이지 않거나 마스크로 모두 제외된 이미지: {0} / {1}\n- 해당 단계는 아무것도 학습하지 않으며 PSNR은 0으로 집계됩니다."),
    DE("Warnung: Bilder, die nichts vom Interessenbereich zeigen oder ihn ganz ausmaskieren: {0} von {1}\n- Ihre Schritte trainieren nichts und zählen als PSNR 0."),
    FR("Avertissement : images qui ne montrent rien de la région d'intérêt ou la masquent entièrement : {0} sur {1}\n- Leurs étapes n'entraînent rien et comptent comme un PSNR de 0."),
    ES("Aviso: imágenes que no muestran nada de la región de interés o la enmascaran por completo: {0} de {1}\n- Sus pasos no entrenan nada y cuentan como un PSNR de 0."),
    PT("Aviso: imagens que não mostram nada da região de interesse ou a mascaram por inteiro: {0} de {1}\n- Os seus passos não treinam nada e contam como um PSNR de 0."),
    IT("Avviso: immagini che non mostrano nulla della regione di interesse o la mascherano del tutto: {0} su {1}\n- I loro passi non addestrano nulla e contano come un PSNR di 0."),
    NL("Waarschuwing: beelden die niets van het interessegebied tonen of het helemaal wegmaskeren: {0} van {1}\n- Hun stappen trainen niets en tellen als een PSNR van 0."),
    RU("Предупреждение: изображения, где области интереса совсем не видно или она целиком закрыта маской: {0} из {1}\n- Их шаги ничему не обучают, и их PSNR считается равным 0."),
    TR("Uyarı: ilgi bölgesini hiç göstermeyen ya da tamamen maskeleyen görüntüler: {0} / {1}\n- Bu adımlar hiçbir şey eğitmez ve PSNR değerleri 0 sayılır."));

SS_MSG(warn_mask_empty,
    EN("warning: every pixel of '{0}' is masked out.\n- Its steps train nothing and count as a PSNR of 0."),
    JA("警告: '{0}' はすべての画素がマスクで除外されています。\n- そのステップは何も学習せず、PSNR は 0 として数えられます。"),
    ZH_HANS("警告：'{0}' 的所有像素都被蒙版排除。\n- 它的步骤不训练任何内容，PSNR 记为 0。"),
    ZH_HANT("警告：'{0}' 的所有像素都被遮罩排除。\n- 它的步驟不訓練任何內容，PSNR 記為 0。"),
    KO("경고: '{0}'의 모든 픽셀이 마스크로 제외되었습니다.\n- 해당 단계는 아무것도 학습하지 않으며 PSNR은 0으로 집계됩니다."),
    DE("Warnung: Jedes Pixel von '{0}' ist ausmaskiert.\n- Seine Schritte trainieren nichts und zählen als PSNR 0."),
    FR("Avertissement : tous les pixels de '{0}' sont masqués.\n- Ses étapes n'entraînent rien et comptent comme un PSNR de 0."),
    ES("Aviso: todos los píxeles de '{0}' están enmascarados.\n- Sus pasos no entrenan nada y cuentan como un PSNR de 0."),
    PT("Aviso: todos os píxeis de '{0}' estão mascarados.\n- Os seus passos não treinam nada e contam como um PSNR de 0."),
    IT("Avviso: tutti i pixel di '{0}' sono mascherati.\n- I suoi passi non addestrano nulla e contano come un PSNR di 0."),
    NL("Waarschuwing: elke pixel van '{0}' is weggemaskeerd.\n- Zijn stappen trainen niets en tellen als een PSNR van 0."),
    RU("Предупреждение: все пиксели '{0}' закрыты маской.\n- Его шаги ничему не обучают, и их PSNR считается равным 0."),
    TR("Uyarı: '{0}' görüntüsünün tüm pikselleri maskelenmiş.\n- Adımları hiçbir şey eğitmez ve PSNR değerleri 0 sayılır."));

SS_MSG(warn_masks_empty_more,
    EN("warning: more images have every pixel masked out; their total follows when training ends."),
    JA("警告: ほかにもすべての画素がマスクで除外された画像があります。合計は学習の終了時に示します。"),
    ZH_HANS("警告：还有更多图像的所有像素都被蒙版排除；总数将在训练结束时给出。"),
    ZH_HANT("警告：還有更多影像的所有像素都被遮罩排除；總數將在訓練結束時列出。"),
    KO("경고: 모든 픽셀이 마스크로 제외된 이미지가 더 있습니다. 합계는 학습이 끝날 때 표시됩니다."),
    DE("Warnung: Weitere Bilder sind vollständig ausmaskiert; ihre Gesamtzahl folgt am Ende des Trainings."),
    FR("Avertissement : d'autres images ont tous leurs pixels masqués ; leur total suit à la fin de l'entraînement."),
    ES("Aviso: más imágenes tienen todos los píxeles enmascarados; su total se indica al terminar el entrenamiento."),
    PT("Aviso: mais imagens têm todos os píxeis mascarados; o total é indicado no fim do treino."),
    IT("Avviso: altre immagini hanno tutti i pixel mascherati; il totale segue alla fine dell'addestramento."),
    NL("Waarschuwing: meer beelden zijn volledig weggemaskeerd; het totaal volgt aan het einde van de training."),
    RU("Предупреждение: есть и другие изображения, все пиксели которых закрыты маской; их общее число будет указано по окончании обучения."),
    TR("Uyarı: tüm pikselleri maskelenmiş başka görüntüler de var; toplamları eğitim bitince verilecek."));

SS_MSG(warn_masks_empty_total,
    EN("warning: training images with every pixel masked out: {0}"),
    JA("警告: すべての画素がマスクで除外された学習画像: {0}"),
    ZH_HANS("警告：所有像素都被蒙版排除的训练图像：{0}"),
    ZH_HANT("警告：所有像素都被遮罩排除的訓練影像：{0}"),
    KO("경고: 모든 픽셀이 마스크로 제외된 학습 이미지: {0}"),
    DE("Warnung: Trainingsbilder, deren Pixel alle ausmaskiert sind: {0}"),
    FR("Avertissement : images d'entraînement dont tous les pixels sont masqués : {0}"),
    ES("Aviso: imágenes de entrenamiento con todos los píxeles enmascarados: {0}"),
    PT("Aviso: imagens de treino com todos os píxeis mascarados: {0}"),
    IT("Avviso: immagini di addestramento con tutti i pixel mascherati: {0}"),
    NL("Waarschuwing: trainingsbeelden met elke pixel weggemaskeerd: {0}"),
    RU("Предупреждение: обучающие изображения, все пиксели которых закрыты маской: {0}"),
    TR("Uyarı: tüm pikselleri maskelenmiş eğitim görüntüleri: {0}"));

SS_MSG(err_partition_part,
    EN("--partition needs --partition-part between 0 and {0}"),
    JA("--partition には 0 から {0} までの --partition-part が必要です"),
    ZH_HANS("--partition 需要 0 到 {0} 之间的 --partition-part"),
    ZH_HANT("--partition 需要 0 到 {0} 之間的 --partition-part"),
    KO("--partition에는 0에서 {0} 사이의 --partition-part가 필요합니다"),
    DE("--partition braucht --partition-part zwischen 0 und {0}"),
    FR("--partition exige --partition-part entre 0 et {0}"),
    ES("--partition necesita --partition-part entre 0 y {0}"),
    PT("--partition precisa de --partition-part entre 0 e {0}"),
    IT("--partition richiede --partition-part tra 0 e {0}"),
    NL("--partition vereist --partition-part tussen 0 en {0}"),
    RU("--partition требует --partition-part от 0 до {0}"),
    TR("--partition için 0 ile {0} arasında --partition-part gerekir"));

SS_MSG(eval_split_empty,
    EN("Eval: the eval split is empty; nothing to score."),
    JA("評価: 評価用の分割が空です。採点するものがありません。"),
    ZH_HANS("评估：评估集为空，没有可评分的内容。"),
    ZH_HANT("評估：評估集為空，沒有可評分的內容。"),
    KO("평가: 평가용 분할이 비어 있어 점수를 낼 것이 없습니다."),
    DE("Auswertung: Der Auswertungsanteil ist leer; nichts zu bewerten."),
    FR("Évaluation : la partie d'évaluation est vide ; rien à noter."),
    ES("Evaluación: la partición de evaluación está vacía; nada que puntuar."),
    PT("Avaliação: a divisão de avaliação está vazia; nada a pontuar."),
    IT("Valutazione: la parte di valutazione è vuota; niente da valutare."),
    NL("Evaluatie: het evaluatiedeel is leeg; niets te scoren."),
    RU("Оценка: набор для оценки пуст; оценивать нечего."),
    TR("Değerlendirme: değerlendirme bölümü boş; puanlanacak bir şey yok."));

SS_MSG(eval_views,
    EN("Eval: views to score: {0}"),
    JA("評価: 採点する視点: {0}"),
    ZH_HANS("评估：待评分的视角：{0}"),
    ZH_HANT("評估：待評分的視角：{0}"),
    KO("평가: 점수를 낼 시점: {0}"),
    DE("Auswertung: zu bewertende Ansichten: {0}"),
    FR("Évaluation : vues à noter : {0}"),
    ES("Evaluación: vistas a puntuar: {0}"),
    PT("Avaliação: vistas a pontuar: {0}"),
    IT("Valutazione: viste da valutare: {0}"),
    NL("Evaluatie: te scoren aanzichten: {0}"),
    RU("Оценка: видов для оценки: {0}"),
    TR("Değerlendirme: puanlanacak görünüm: {0}"));

SS_MSG(eval_no_views,
    EN("Eval: no views were rendered."),
    JA("評価: 描画された視点がありませんでした。"),
    ZH_HANS("评估：没有渲染出任何视角。"),
    ZH_HANT("評估：沒有算繪出任何視角。"),
    KO("평가: 렌더링된 시점이 없습니다."),
    DE("Auswertung: Es wurden keine Ansichten gerendert."),
    FR("Évaluation : aucune vue n'a été rendue."),
    ES("Evaluación: no se renderizó ninguna vista."),
    PT("Avaliação: nenhuma vista foi renderizada."),
    IT("Valutazione: nessuna vista è stata renderizzata."),
    NL("Evaluatie: er zijn geen aanzichten gerenderd."),
    RU("Оценка: ни один вид не был отрисован."),
    TR("Değerlendirme: hiçbir görünüm işlenmedi."));

SS_MSG(eval_metrics_written,
    EN("Eval metrics written to {0}"),
    JA("評価指標を {0} に書き出しました"),
    ZH_HANS("评估指标已写入 {0}"),
    ZH_HANT("評估指標已寫入 {0}"),
    KO("평가 지표를 {0}에 기록했습니다"),
    DE("Auswertungskennzahlen geschrieben nach {0}"),
    FR("Mesures d'évaluation écrites dans {0}"),
    ES("Métricas de evaluación escritas en {0}"),
    PT("Métricas de avaliação escritas em {0}"),
    IT("Metriche di valutazione scritte in {0}"),
    NL("Evaluatiecijfers weggeschreven naar {0}"),
    RU("Показатели оценки записаны в {0}"),
    TR("Değerlendirme ölçütleri {0} dosyasına yazıldı"));

SS_MSG(eval_lpips_unavailable,
    EN("Eval: this build has no inference layer (SS_BUILD_SAM), so LPIPS is left out;\nreference/python/eval_lpips.py scores the images --save-eval-images writes."),
    JA("評価: このビルドには推論レイヤー（SS_BUILD_SAM）がないため、LPIPS は省きます。\n--save-eval-images が書き出す画像は reference/python/eval_lpips.py で採点できます。"),
    ZH_HANS("评估：此构建不含推理层（SS_BUILD_SAM），因此不计算 LPIPS；\nreference/python/eval_lpips.py 可为 --save-eval-images 写出的图像评分。"),
    ZH_HANT("評估：此建置不含推論層（SS_BUILD_SAM），因此不計算 LPIPS；\nreference/python/eval_lpips.py 可為 --save-eval-images 寫出的影像評分。"),
    KO("평가: 이 빌드에는 추론 계층(SS_BUILD_SAM)이 없어 LPIPS를 뺍니다.\n--save-eval-images가 쓰는 이미지는 reference/python/eval_lpips.py로 채점할 수 있습니다."),
    DE("Auswertung: Dieser Build hat keine Inferenzschicht (SS_BUILD_SAM), daher fehlt LPIPS;\nreference/python/eval_lpips.py bewertet die Bilder, die --save-eval-images schreibt."),
    FR("Évaluation : ce build n'a pas de couche d'inférence (SS_BUILD_SAM), LPIPS est donc omis ;\nreference/python/eval_lpips.py note les images qu'écrit --save-eval-images."),
    ES("Evaluación: esta compilación no tiene capa de inferencia (SS_BUILD_SAM), así que se omite LPIPS;\nreference/python/eval_lpips.py puntúa las imágenes que escribe --save-eval-images."),
    PT("Avaliação: esta compilação não tem camada de inferência (SS_BUILD_SAM), então o LPIPS fica de fora;\nreference/python/eval_lpips.py pontua as imagens que --save-eval-images grava."),
    IT("Valutazione: questa build non ha il livello di inferenza (SS_BUILD_SAM), quindi LPIPS è escluso;\nreference/python/eval_lpips.py valuta le immagini scritte da --save-eval-images."),
    NL("Evaluatie: deze build heeft geen inferentielaag (SS_BUILD_SAM), dus LPIPS ontbreekt;\nreference/python/eval_lpips.py scoort de beelden die --save-eval-images wegschrijft."),
    RU("Оценка: в этой сборке нет слоя вывода (SS_BUILD_SAM), поэтому LPIPS пропускается;\nreference/python/eval_lpips.py оценивает изображения, которые пишет --save-eval-images."),
    TR("Değerlendirme: bu derlemede çıkarım katmanı (SS_BUILD_SAM) yok, bu yüzden LPIPS atlanıyor;\nreference/python/eval_lpips.py, --save-eval-images'ın yazdığı görüntüleri puanlar."));

SS_MSG(eval_lpips_missing,
    EN("{0}\n- LPIPS weights: --lpips-checkpoints <folder>.\n- Disable LPIPS: --eval-lpips 0."),
    JA("{0}\n- LPIPSの重み: --lpips-checkpoints <folder>.\n- LPIPSを無効化: --eval-lpips 0."),
    ZH_HANS("{0}\n- LPIPS 权重: --lpips-checkpoints <folder>.\n- 禁用 LPIPS: --eval-lpips 0."),
    ZH_HANT("{0}\n- LPIPS 權重: --lpips-checkpoints <folder>.\n- 停用 LPIPS: --eval-lpips 0."),
    KO("{0}\n- LPIPS 가중치: --lpips-checkpoints <folder>.\n- LPIPS 비활성화: --eval-lpips 0."),
    DE("{0}\n- LPIPS-Gewichte: --lpips-checkpoints <folder>.\n- LPIPS deaktivieren: --eval-lpips 0."),
    FR("{0}\n- Poids LPIPS: --lpips-checkpoints <folder>.\n- Désactiver LPIPS: --eval-lpips 0."),
    ES("{0}\n- Pesos LPIPS: --lpips-checkpoints <folder>.\n- Desactivar LPIPS: --eval-lpips 0."),
    PT("{0}\n- Pesos LPIPS: --lpips-checkpoints <folder>.\n- Desativar LPIPS: --eval-lpips 0."),
    IT("{0}\n- Pesi LPIPS: --lpips-checkpoints <folder>.\n- Disattiva LPIPS: --eval-lpips 0."),
    NL("{0}\n- LPIPS-gewichten: --lpips-checkpoints <folder>.\n- LPIPS uitschakelen: --eval-lpips 0."),
    RU("{0}\n- Веса LPIPS: --lpips-checkpoints <folder>.\n- Отключить LPIPS: --eval-lpips 0."),
    TR("{0}\n- LPIPS ağırlıkları: --lpips-checkpoints <folder>.\n- LPIPS kapat: --eval-lpips 0."));

SS_MSG(eval_lpips_failed,
    EN("Eval: LPIPS failed and is left out of metrics.json: {0}"),
    JA("評価: LPIPS に失敗したため metrics.json から省きます: {0}"),
    ZH_HANS("评估：LPIPS 失败，metrics.json 中不含它：{0}"),
    ZH_HANT("評估：LPIPS 失敗，metrics.json 中不含它：{0}"),
    KO("평가: LPIPS가 실패해 metrics.json에서 뺍니다: {0}"),
    DE("Auswertung: LPIPS ist fehlgeschlagen und fehlt in metrics.json: {0}"),
    FR("Évaluation : LPIPS a échoué et est omis de metrics.json : {0}"),
    ES("Evaluación: LPIPS falló y se omite de metrics.json: {0}"),
    PT("Avaliação: o LPIPS falhou e fica fora de metrics.json: {0}"),
    IT("Valutazione: LPIPS non è riuscito ed è escluso da metrics.json: {0}"),
    NL("Evaluatie: LPIPS is mislukt en ontbreekt in metrics.json: {0}"),
    RU("Оценка: LPIPS не удалось, в metrics.json его нет: {0}"),
    TR("Değerlendirme: LPIPS başarısız oldu ve metrics.json'a yazılmadı: {0}"));

// ===========================================================================
// Failures -- what the screen says when a run stops
// ===========================================================================

SS_MSG(err_cancelled,
    EN("cancelled"),
    JA("中止しました"),
    ZH_HANS("已取消"),
    ZH_HANT("已取消"),
    KO("취소했습니다"),
    DE("abgebrochen"),
    FR("annulé"),
    ES("cancelado"),
    PT("cancelado"),
    IT("annullato"),
    NL("geannuleerd"),
    RU("отменено"),
    TR("iptal edildi"));

SS_MSG(err_unfinished_run,
    EN("the output folder already holds an unfinished run (extracted frames / features / masks); tick \"Resume previous run\" to reuse it, or pick another folder"),
    JA("出力先のフォルダーには終わっていない実行の残り（取り出したフレーム、特徴点、マスク）があります。「前回の続きから」を入れて使い回すか、別のフォルダーを選んでください"),
    ZH_HANS("输出文件夹里已有一次未完成运行的残留（提取的帧／特征点／蒙版）。勾选“接着上次继续”来复用，或换一个文件夹"),
    ZH_HANT("輸出資料夾裡已有一次未完成執行的殘留（擷取的影格／特徵點／遮罩）。勾選「接著上次繼續」來重用，或換一個資料夾"),
    KO("출력 폴더에 끝나지 않은 실행의 흔적(뽑아 둔 프레임·특징점·마스크)이 있습니다. \"이전 작업 이어서\"를 켜서 재사용하거나 다른 폴더를 고르세요"),
    DE("Ausgabeordner enthält einen unfertigen Lauf. „Vorherigen Lauf fortsetzen“ zur Wiederverwendung wählen oder anderen Ordner nutzen."),
    FR("Le dossier contient une exécution inachevée. Cocher « Reprendre l’exécution précédente » pour la réutiliser ou choisir un autre dossier."),
    ES("La carpeta contiene una ejecución incompleta. Marca «Reanudar la ejecución anterior» para reutilizarla o elige otra carpeta."),
    PT("A pasta contém uma execução incompleta. Marque «Retomar a execução anterior» para a reutilizar ou escolha outra pasta."),
    IT("La cartella contiene una sessione incompleta. Seleziona «Riprendi l’esecuzione precedente» per riusarla o scegli un’altra cartella."),
    NL("Uitvoermap bevat een onvoltooide run. Kies „Vorige uitvoering hervatten“ om die te hergebruiken of kies een andere map."),
    RU("В папке вывода уже есть незавершённый запуск (извлечённые кадры, особые точки, маски); отметьте «Продолжить предыдущий запуск», чтобы использовать его, или выберите другую папку"),
    TR("Çıktı klasöründe yarım çalışma var. Yeniden kullanmak için “Önceki çalıştırmayı sürdür” seçin ya da başka klasör kullanın."));

// {0} the folder, {1} the system's reason.
SS_MSG(err_create_output_folder,
    EN("could not create the output folder {0} ({1}); choose another folder"),
    JA("出力先のフォルダー {0} を作成できませんでした（{1}）。別のフォルダーを"
       "選んでください"),
    ZH_HANS("无法创建输出文件夹 {0}（{1}）。请换一个文件夹"),
    ZH_HANT("無法建立輸出資料夾 {0}（{1}）。請換一個資料夾"),
    KO("출력 폴더 {0}을(를) 만들지 못했습니다({1}). 다른 폴더를 고르세요"),
    DE("Der Ausgabeordner {0} konnte nicht angelegt werden ({1}); wählen Sie "
       "einen anderen Ordner"),
    FR("Impossible de créer le dossier de sortie {0} ({1}) ; choisissez un "
       "autre dossier"),
    ES("No se pudo crear la carpeta de salida {0} ({1}); elija otra carpeta"),
    PT("Não foi possível criar a pasta de saída {0} ({1}); escolha outra pasta"),
    IT("Non è stato possibile creare la cartella di uscita {0} ({1}); scelga "
       "un'altra cartella"),
    NL("De uitvoermap {0} kon niet worden aangemaakt ({1}); kies een andere map"),
    RU("Не удалось создать папку вывода {0} ({1}); выберите другую папку"),
    TR("Çıktı klasörü {0} oluşturulamadı ({1}); başka bir klasör seçin"));

// {0} the program that would not start.
SS_MSG(err_spawn_recon,
    EN("could not start the reconstruction ({0})"),
    JA("復元処理を起動できませんでした（{0}）"),
    ZH_HANS("无法启动重建程序（{0}）"),
    ZH_HANT("無法啟動重建程式（{0}）"),
    KO("복원 프로그램을 시작하지 못했습니다({0})"),
    DE("Die Rekonstruktion konnte nicht gestartet werden ({0})"),
    FR("Impossible de lancer la reconstruction ({0})"),
    ES("No se pudo iniciar la reconstrucción ({0})"),
    PT("Não foi possível iniciar a reconstrução ({0})"),
    IT("Non è stato possibile avviare la ricostruzione ({0})"),
    NL("De reconstructie kon niet worden gestart ({0})"),
    RU("Не удалось запустить реконструкцию ({0})"),
    TR("Yeniden kurulum başlatılamadı ({0})"));

SS_MSG(err_recon_gpu,
    EN("GPU reconstruction failed: device lost or out of memory (see log). Enable \"{0}\" in Advanced and retry on the slower CPU path."),
    JA("GPU再構成が失敗しました：デバイス喪失またはメモリ不足（ログ参照）。詳細設定の「{0}」を有効にし、遅いCPU処理で再試行してください。"),
    ZH_HANS("GPU 重建失败：设备丢失或内存不足（见日志）。在高级设置中启用“{0}”，以较慢的 CPU 方式重试。"),
    ZH_HANT("GPU 重建失敗：裝置遺失或記憶體不足（見記錄）。在進階設定中啟用「{0}」，以較慢的 CPU 方式重試。"),
    KO("GPU 재구성 실패: 장치 손실 또는 메모리 부족(로그 참조). 고급에서 \"{0}\"을 켜고 느린 CPU 경로로 다시 시도하세요."),
    DE("GPU-Rekonstruktion gescheitert: Geräteverlust oder Speichermangel (siehe Log). Unter Erweitert \"{0}\" aktivieren und langsamer auf CPU neu starten."),
    FR("Échec GPU : périphérique perdu ou mémoire insuffisante (voir journal). Activer « {0} » dans Avancé et réessayer sur CPU, plus lent."),
    ES("Falló la GPU: dispositivo perdido o sin memoria (ver registro). Activa \"{0}\" en Avanzado y reintenta en CPU, más lenta."),
    PT("Falha na GPU: dispositivo perdido ou sem memória (ver registo). Ative \"{0}\" em Avançado e repita na CPU, mais lenta."),
    IT("GPU fallita: dispositivo perso o memoria esaurita (vedi registro). Attiva \"{0}\" in Avanzate e riprova sulla CPU, più lenta."),
    NL("GPU-reconstructie mislukt: apparaat verloren of geheugen vol (zie log). Schakel \"{0}\" in bij Geavanceerd en probeer de tragere CPU."),
    RU("Сбой GPU: потеря устройства или нехватка памяти (см. журнал). Включите «{0}» в расширенных настройках и повторите на более медленном CPU."),
    TR("GPU hatası: aygıt kaybı veya bellek yetersiz (günlüğe bakın). Gelişmiş’te \"{0}\" seçeneğini açıp daha yavaş CPU yolunda tekrar deneyin."));

SS_MSG(err_recon_failed,
    EN("reconstruction failed (see the log). Common causes: too few overlapping images, not enough overlap between them, or the wrong camera model for the lens."),
    JA("復元に失敗しました（ログを見てください）。よくある原因は、重なりのある画像が少なすぎる、画像どうしの重なりが足りない、レンズに合わないカメラモデルを選んでいる、などです。"),
    ZH_HANS("重建失败（请看日志）。常见原因：有重叠的图像太少、图像之间重叠不够、或者选的相机模型与镜头不匹配。"),
    ZH_HANT("重建失敗（請看日誌）。常見原因：有重疊的影像太少、影像之間重疊不夠、或者選的相機模型與鏡頭不符。"),
    KO("복원에 실패했습니다(로그를 보세요). 흔한 원인은 겹치는 이미지가 너무 적음, 이미지끼리 겹침이 부족함, 렌즈에 맞지 않는 카메라 모델 선택 등입니다."),
    DE("Die Rekonstruktion ist fehlgeschlagen (siehe Protokoll). Häufige Ursachen: zu wenige überlappende Bilder, zu geringe Überlappung, oder das falsche Kameramodell für das Objektiv."),
    FR("Échec de reconstruction (voir journal). Vérifier le nombre d’images, leur recouvrement et le modèle de caméra pour l’objectif."),
    ES("Falló la reconstrucción (ver registro). Comprueba cantidad de imágenes, solapamiento y modelo de cámara para la lente."),
    PT("A reconstrução falhou (veja o registro). Causas comuns: imagens sobrepostas de menos, sobreposição insuficiente entre elas, ou o modelo de câmera errado para a lente."),
    IT("Ricostruzione fallita (vedi registro). Controlla numero di immagini, sovrapposizione e modello di camera per l’obiettivo."),
    NL("Reconstructie mislukt (zie log). Controleer aantal beelden, overlap en cameramodel voor de lens."),
    RU("Сбой реконструкции (см. журнал). Проверьте число снимков, их перекрытие и соответствие модели камеры объективу."),
    TR("Yeniden yapım başarısız (günlüğe bakın). Görüntü sayısını, örtüşmeyi ve objektife uygun kamera modelini denetleyin."));

SS_MSG(err_no_reconstruction,
    EN("no reconstruction was produced -- the images may not overlap enough.\nTry more photos around the subject, or a higher quality setting."),
    JA("復元結果ができませんでした。\n- 画像どうしの重なりが足りない可能性があります。\n- 被写体のまわりで写真を増やすか、品質を上げてみてください。"),
    ZH_HANS("没有产生任何重建结果——图像之间的重叠可能不够。\n试着围着拍摄对象多拍一些照片，或者把质量调高。"),
    ZH_HANT("沒有產生任何重建結果——影像之間的重疊可能不夠。\n試著繞著拍攝對象多拍一些照片，或者把品質調高。"),
    KO("복원 결과가 나오지 않았습니다.\n- 이미지끼리 겹침이 부족할 수 있습니다.\n- 피사체 주위에서 사진을 더 찍거나 품질을 높여 보세요."),
    DE("Es wurde keine Rekonstruktion erzeugt -- die Bilder überlappen vermutlich zu wenig.\nNehmen Sie mehr Fotos rund um das Motiv auf, oder wählen Sie eine höhere Qualitätsstufe."),
    FR("Aucune reconstruction n'a été produite -- les images ne se recouvrent peut-être pas assez.\nPrenez plus de photos autour du sujet, ou montez le réglage de qualité."),
    ES("No se produjo ninguna reconstrucción: puede que las imágenes no se solapen lo bastante.\nHaga más fotos alrededor del motivo, o suba el ajuste de calidad."),
    PT("Nenhuma reconstrução foi produzida -- talvez as imagens não se sobreponham o bastante.\nTire mais fotos ao redor do objeto, ou aumente a qualidade."),
    IT("Non è stata prodotta alcuna ricostruzione: forse le immagini non si sovrappongono abbastanza.\nScatti più foto attorno al soggetto, oppure alzi il livello di qualità."),
    NL("Er is geen reconstructie ontstaan -- de beelden overlappen wellicht te weinig.\nMaak meer foto's rond het onderwerp, of zet de kwaliteit hoger."),
    RU("Реконструкция не получена — вероятно, снимки перекрываются слишком мало.\nСнимите больше кадров вокруг объекта или поднимите уровень качества."),
    TR("Hiçbir yeniden kurulum üretilmedi -- görüntüler yeterince örtüşmüyor olabilir.\nNesnenin çevresinde daha çok fotoğraf çekin ya da kalite ayarını yükseltin."));

SS_MSG(err_mesh_failed,
    EN("mesh extraction failed (see the log)."),
    JA("メッシュの抽出に失敗しました（ログを見てください）。"),
    ZH_HANS("网格提取失败（请看日志）。"),
    ZH_HANT("網格擷取失敗（請看日誌）。"),
    KO("메시 추출에 실패했습니다(로그를 보세요)."),
    DE("Die Netzerzeugung ist fehlgeschlagen (siehe Protokoll)."),
    FR("L'extraction du maillage a échoué (voir le journal)."),
    ES("La extracción de la malla falló (consulta el registro)."),
    PT("A extração da malha falhou (veja o registro)."),
    IT("L'estrazione della mesh non è riuscita (vedi il registro)."),
    NL("Het maken van de mesh is mislukt (zie het logboek)."),
    RU("Не удалось построить меш (смотрите журнал)."),
    TR("Ağ çıkarma başarısız oldu (günlüğe bakın)."));


// ===========================================================================
// What the trainer says about its own limits
// ===========================================================================

SS_MSG(ppisp_before_color_space_order,
    EN("{0} needs {1}: the per-photo color correction is always applied in sRGB"),
    JA("{0} には {1} が必要です。写真ごとの色補正はつねに sRGB で適用されます"),
    ZH_HANS("{0} 需要同时开启 {1}：逐张照片的颜色校正始终在 sRGB 中进行"),
    ZH_HANT("{0} 需要同時開啟 {1}：逐張照片的色彩校正始終在 sRGB 中進行"),
    KO("{0}에는 {1}이(가) 필요합니다. 사진별 색 보정은 항상 sRGB에서 적용됩니다"),
    DE("{0} setzt {1} voraus: Die Farbkorrektur pro Foto wird immer in sRGB "
       "angewendet"),
    FR("{0} requiert {1} : la correction de couleur par photo est toujours "
       "appliquée en sRGB"),
    ES("{0} requiere {1}: la corrección de color por foto siempre se aplica en "
       "sRGB"),
    PT("{0} exige {1}: a correção de cor por foto é sempre aplicada em sRGB"),
    IT("{0} richiede {1}: la correzione del colore per foto è sempre applicata "
       "in sRGB"),
    NL("{0} vereist {1}: de kleurcorrectie per foto wordt altijd in sRGB "
       "toegepast"),
    RU("{0} требует {1}: покадровая коррекция цвета всегда применяется в sRGB"),
    TR("{0}, {1} gerektirir: fotoğraf başına renk düzeltmesi her zaman sRGB'de "
       "uygulanır"));
SS_MSG(learned_score_needs,
    EN("--densify-learned-score requires:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    JA("--densify-learned-score には次が必要:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    ZH_HANS("--densify-learned-score 需要:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    ZH_HANT("--densify-learned-score 需要:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    KO("--densify-learned-score 에 필요:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    DE("--densify-learned-score benötigt:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    FR("--densify-learned-score requiert:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    ES("--densify-learned-score requiere:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    PT("--densify-learned-score exige:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    IT("--densify-learned-score richiede:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    NL("--densify-learned-score vereist:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    RU("--densify-learned-score требует:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."),
    TR("--densify-learned-score gerektirir:\n- --densify-loss-map-mode != none; --densify-score-blend-world-grad 0.\n- --densify-score-power > 0; --densify-loss-map-power > 0."));
SS_MSG(bad_quantization_level,
    EN("quantization_level must be 0 or 1"),
    JA("quantization_level は 0 か 1 にしてください"),
    ZH_HANS("quantization_level 必须是 0 或 1"),
    ZH_HANT("quantization_level 必須是 0 或 1"),
    KO("quantization_level은 0 또는 1이어야 합니다"),
    DE("quantization_level muss 0 oder 1 sein"),
    FR("quantization_level doit valoir 0 ou 1"),
    ES("quantization_level debe ser 0 o 1"),
    PT("quantization_level precisa ser 0 ou 1"),
    IT("quantization_level deve essere 0 o 1"),
    NL("quantization_level moet 0 of 1 zijn"),
    RU("quantization_level должен быть 0 или 1"),
    TR("quantization_level 0 ya da 1 olmalı"));
SS_MSG(bad_sb_lobes,
    EN("sb_lobes must be between 0 and {0}"),
    JA("sb_lobes は 0 から {0} の間にしてください"),
    ZH_HANS("sb_lobes 必须在 0 到 {0} 之间"),
    ZH_HANT("sb_lobes 必須在 0 到 {0} 之間"),
    KO("sb_lobes는 0에서 {0} 사이여야 합니다"),
    DE("sb_lobes muss zwischen 0 und {0} liegen"),
    FR("sb_lobes doit être compris entre 0 et {0}"),
    ES("sb_lobes debe estar entre 0 y {0}"),
    PT("sb_lobes precisa estar entre 0 e {0}"),
    IT("sb_lobes deve essere compreso tra 0 e {0}"),
    NL("sb_lobes moet tussen 0 en {0} liggen"),
    RU("sb_lobes должен быть от 0 до {0}"),
    TR("sb_lobes 0 ile {0} arasında olmalı"));
// {0} is the background_mode value.
SS_MSG(warn_suppression_ignored,
    EN("Warning: --background-transparency-suppression is ignored. With the {0} background it needs a mask mode that cuts out segments."),
    JA("警告：--background-transparency-suppression は無視されます。背景が {0} の場合は、セグメントを切り抜くマスクモードが必要です。"),
    ZH_HANS("警告：--background-transparency-suppression 将被忽略。背景为 {0} 时，需要会裁掉分割区域的蒙版模式。"),
    ZH_HANT("警告：--background-transparency-suppression 將被忽略。背景為 {0} 時，需要會裁掉分割區域的遮罩模式。"),
    KO("경고: --background-transparency-suppression 옵션은 무시됩니다. {0} 배경에서는 분할 영역을 잘라내는 마스크 모드가 필요합니다."),
    DE("Warnung: --background-transparency-suppression wird ignoriert. Mit dem Hintergrund {0} ist ein Maskenmodus nötig, der Segmente freistellt."),
    FR("Avertissement : --background-transparency-suppression est ignoré. Avec le fond {0}, il faut un mode de masque qui détoure des segments."),
    ES("Aviso: --background-transparency-suppression se ignora. Con el fondo {0} requiere un modo de máscara que recorte segmentos."),
    PT("Aviso: --background-transparency-suppression é ignorado. Com o fundo {0}, requer um modo de máscara que recorte segmentos."),
    IT("Avviso: --background-transparency-suppression viene ignorato. Con lo sfondo {0} serve una modalità maschera che ritagli segmenti."),
    NL("Waarschuwing: --background-transparency-suppression wordt genegeerd. Met achtergrond {0} is een maskermodus nodig die segmenten uitsnijdt."),
    RU("Предупреждение: --background-transparency-suppression игнорируется. С фоном {0} нужен режим масок, вырезающий сегменты."),
    TR("Uyarı: --background-transparency-suppression yok sayılıyor. {0} arka planında bölütleri kesip çıkaran bir maske kipi gerekir."));

SS_MSG(warn_init_ply_ignored,
    EN("warning: --resume restores the checkpoint's own splats, so --init-ply "
       "is ignored"),
    JA("警告: --resume はチェックポイント自身のスプラットを復元するため、"
       "--init-ply は無視されます"),
    ZH_HANS("警告：--resume 会恢复检查点自己的泼溅，因此 --init-ply 会被忽略"),
    ZH_HANT("警告：--resume 會恢復檢查點自己的潑濺，因此 --init-ply 會被忽略"),
    KO("경고: --resume은 체크포인트 자체의 스플랫을 되살리므로 --init-ply는 "
       "무시됩니다"),
    DE("Warnung: --resume stellt die Splats des Checkpoints selbst wieder her, "
       "--init-ply wird ignoriert"),
    FR("Avertissement : --resume restaure les splats du point de reprise "
       "lui-même, donc --init-ply est ignoré"),
    ES("Aviso: --resume restaura los splats del propio punto de control, así "
       "que --init-ply se ignora"),
    PT("Aviso: --resume restaura os splats do próprio ponto de verificação, "
       "então --init-ply é ignorado"),
    IT("Avviso: --resume ripristina gli splat del checkpoint stesso, quindi "
       "--init-ply viene ignorato"),
    NL("Waarschuwing: --resume herstelt de splats van het controlepunt zelf, "
       "dus --init-ply wordt genegeerd"),
    RU("Предупреждение: --resume восстанавливает сплаты самой контрольной "
       "точки, поэтому --init-ply игнорируется"),
    TR("Uyarı: --resume denetim noktasının kendi splat'larını geri yükler, bu "
       "yüzden --init-ply yok sayılır"));
SS_MSG(val_split_empty,
    EN("Validation: too few images to hold a split out; continuing without validation."),
    JA("検証: 画像数が少ないため検証セットを分離できません。検証なしで続行します。"),
    ZH_HANS("验证：图像太少，无法划出验证集；将在不启用验证的情况下继续。"),
    ZH_HANT("驗證：影像太少，無法劃出驗證集；將在不啟用驗證的情況下繼續。"),
    KO("검증: 이미지 수가 너무 적어 검증 세트를 나눌 수 없습니다. 검증 없이 계속합니다."),
    DE("Validierung: Zu wenige Bilder für eine Aufteilung; Training läuft ohne Validierung weiter."),
    FR("Validation : trop peu d'images pour isoler un jeu de validation ; poursuite sans validation."),
    ES("Validación: muy pocas imágenes para apartar una parte; se continúa sin validación."),
    PT("Validação: imagens insuficientes para separar uma parte; seguindo sem validação."),
    IT("Validazione: troppe poche immagini per creare una parte dedicata; continuo senza validazione."),
    NL("Validatie: te weinig beelden om een split apart te houden; doorgaan zonder validatie."),
    RU("Проверка: слишком мало снимков для выделения доли; продолжаем без проверки."),
    TR("Doğrulama: ayırmak için yeterli görüntü yok; doğrulama olmadan devam ediliyor."));
SS_MSG(val_schedule,
    EN("Validation -- views: {0}   interval (steps): {1}   early stopping: off"),
    JA("検証 -- 視点数: {0}   間隔（ステップ）: {1}   早期終了: オフ"),
    ZH_HANS("验证 —— 视角数：{0}   间隔（步）：{1}   早停：关"),
    ZH_HANT("驗證 —— 視角數：{0}   間隔（步）：{1}   早停：關"),
    KO("검증 -- 시점 수: {0}   간격(스텝): {1}   조기 종료: 꺼짐"),
    DE("Validierung -- Ansichten: {0}   Intervall (Schritte): {1}   Frühstopp: aus"),
    FR("Validation -- vues : {0}   intervalle (étapes) : {1}   arrêt anticipé : inactif"),
    ES("Validación -- vistas: {0}   intervalo (pasos): {1}   parada temprana: desactivada"),
    PT("Validação -- vistas: {0}   intervalo (passos): {1}   parada antecipada: desligada"),
    IT("Validazione -- viste: {0}   intervallo (passi): {1}   stop anticipato: disattivo"),
    NL("Validatie -- aanzichten: {0}   interval (stappen): {1}   vroeg stoppen: uit"),
    RU("Проверка -- видов: {0}   интервал (шагов): {1}   ранняя остановка: выкл."),
    TR("Doğrulama -- görünüm: {0}   aralık (adım): {1}   erken durdurma: kapalı"));
SS_MSG(val_schedule_early_stop,
    EN("Validation -- views: {0}   interval (steps): {1}   patience: {2}"),
    JA("検証 -- 視点数: {0}   間隔（ステップ）: {1}   猶予: {2}"),
    ZH_HANS("验证 —— 视角数：{0}   间隔（步）：{1}   耐心：{2}"),
    ZH_HANT("驗證 —— 視角數：{0}   間隔（步）：{1}   耐心：{2}"),
    KO("검증 -- 시점 수: {0}   간격(스텝): {1}   인내: {2}"),
    DE("Validierung -- Ansichten: {0}   Intervall (Schritte): {1}   Geduld: {2}"),
    FR("Validation -- vues : {0}   intervalle (étapes) : {1}   patience : {2}"),
    ES("Validación -- vistas: {0}   intervalo (pasos): {1}   paciencia: {2}"),
    PT("Validação -- vistas: {0}   intervalo (passos): {1}   paciência: {2}"),
    IT("Validazione -- viste: {0}   intervallo (passi): {1}   pazienza: {2}"),
    NL("Validatie -- aanzichten: {0}   interval (stappen): {1}   geduld: {2}"),
    RU("Проверка -- видов: {0}   интервал (шагов): {1}   терпение: {2}"),
    TR("Doğrulama -- görünüm: {0}   aralık (adım): {1}   sabır: {2}"));
SS_MSG(val_variant,
    EN("Validation compares {0}psnr and {0}ssim, named as in metrics.json"),
    JA("検証は {0}psnr と {0}ssim で比べます（名前は metrics.json と同じ）"),
    ZH_HANS("验证比较 {0}psnr 和 {0}ssim（名称同 metrics.json）"),
    ZH_HANT("驗證比較 {0}psnr 與 {0}ssim（名稱同 metrics.json）"),
    KO("검증은 {0}psnr와 {0}ssim으로 비교합니다(이름은 metrics.json과 같음)"),
    DE("Validierung vergleicht {0}psnr und {0}ssim, benannt wie in metrics.json"),
    FR("La validation compare {0}psnr et {0}ssim, nommés comme dans metrics.json"),
    ES("La validación compara {0}psnr y {0}ssim, con los nombres de metrics.json"),
    PT("A validação compara {0}psnr e {0}ssim, com os nomes de metrics.json"),
    IT("La validazione confronta {0}psnr e {0}ssim, con i nomi di metrics.json"),
    NL("Validatie vergelijkt {0}psnr en {0}ssim, genoemd zoals in metrics.json"),
    RU("Проверка сравнивает {0}psnr и {0}ssim, названные как в metrics.json"),
    TR("Doğrulama {0}psnr ve {0}ssim'i karşılaştırır, adlar metrics.json'daki gibi"));
SS_MSG(val_holdout_disabled,
    EN("Validation -- held-out views: {0}   periodic checks: off"),
    JA("検証 -- 取り分け視点: {0}   定期検証: オフ"),
    ZH_HANS("验证 —— 留出视角：{0}   定期检查：关"),
    ZH_HANT("驗證 —— 留出視角：{0}   定期檢查：關"),
    KO("검증 -- 제외된 시점: {0}   주기적 검증: 꺼짐"),
    DE("Validierung -- zurückgehaltene Ansichten: {0}   Prüfungen: aus"),
    FR("Validation -- vues réservées : {0}   vérifications : inactives"),
    ES("Validación -- vistas apartadas: {0}   comprobaciones: desactivadas"),
    PT("Validação -- vistas reservadas: {0}   checagens: desligadas"),
    IT("Validazione -- viste escluse: {0}   controlli periodici: disattivi"),
    NL("Validatie -- aparte aanzichten: {0}   controles: uit"),
    RU("Проверка -- отложенных видов: {0}   периодическая оценка: выкл."),
    TR("Doğrulama -- ayrılan görünüm: {0}   periyodik kontrol: kapalı"));
SS_MSG(val_step_score,
    EN("Validation step {0}: PSNR {1} dB   SSIM {2}   best {3} dB (step {4}, no-gain {5})"),
    JA("検証 ステップ {0}: PSNR {1} dB   SSIM {2}   最良 {3} dB (ステップ {4}, 未更新 {5})"),
    ZH_HANS("验证 第 {0} 步：PSNR {1} dB   SSIM {2}   最佳 {3} dB（第 {4} 步，未提升 {5}）"),
    ZH_HANT("驗證 第 {0} 步：PSNR {1} dB   SSIM {2}   最佳 {3} dB（第 {4} 步，未提升 {5}）"),
    KO("검증 스텝 {0}: PSNR {1} dB   SSIM {2}   최고 {3} dB (스텝 {4}, 무향상 {5})"),
    DE("Validierung Schritt {0}: PSNR {1} dB   SSIM {2}   Bestwert {3} dB (Schritt {4}, ohne Gewinn {5})"),
    FR("Validation étape {0} : PSNR {1} dB   SSIM {2}   meilleur {3} dB (étape {4}, sans gain {5})"),
    ES("Validación paso {0}: PSNR {1} dB   SSIM {2}   mejor {3} dB (paso {4}, sin mejora {5})"),
    PT("Validação passo {0}: PSNR {1} dB   SSIM {2}   melhor {3} dB (passo {4}, sem ganho {5})"),
    IT("Validazione passo {0}: PSNR {1} dB   SSIM {2}   migliore {3} dB (passo {4}, senza guadagno {5})"),
    NL("Validatie stap {0}: PSNR {1} dB   SSIM {2}   beste {3} dB (stap {4}, geen winst {5})"),
    RU("Проверка шаг {0}: PSNR {1} дБ   SSIM {2}   лучший {3} дБ (шаг {4}, без роста {5})"),
    TR("Doğrulama adım {0}: PSNR {1} dB   SSIM {2}   en iyi {3} dB (adım {4}, artışsız {5})"));
SS_MSG(val_step_score_coarse,
    EN("Validation step {0}: PSNR {1} dB   SSIM {2}   (coarse training stage)"),
    JA("検証 ステップ {0}: PSNR {1} dB   SSIM {2}   (低解像度ステージ)"),
    ZH_HANS("验证 第 {0} 步：PSNR {1} dB   SSIM {2}   （粗分辨率训练阶段）"),
    ZH_HANT("驗證 第 {0} 步：PSNR {1} dB   SSIM {2}   （粗解析度訓練階段）"),
    KO("검증 스텝 {0}: PSNR {1} dB   SSIM {2}   (저해상도 학습 단계)"),
    DE("Validierung Schritt {0}: PSNR {1} dB   SSIM {2}   (grobe Trainingsstufe)"),
    FR("Validation étape {0} : PSNR {1} dB   SSIM {2}   (phase basse résolution)"),
    ES("Validación paso {0}: PSNR {1} dB   SSIM {2}   (fase de baja resolución)"),
    PT("Validação passo {0}: PSNR {1} dB   SSIM {2}   (estágio de baixa resolução)"),
    IT("Validazione passo {0}: PSNR {1} dB   SSIM {2}   (fase a bassa risoluzione)"),
    NL("Validatie stap {0}: PSNR {1} dB   SSIM {2}   (lage-resolutiefase)"),
    RU("Проверка шаг {0}: PSNR {1} дБ   SSIM {2}   (стадия пониженного разрешения)"),
    TR("Doğrulama adım {0}: PSNR {1} dB   SSIM {2}   (düşük çözünürlük aşaması)"));
SS_MSG(val_early_stop,
    EN("Early stopping at step {0} -- no-gain checks: {1}   best PSNR: {2} dB (step {3})"),
    JA("ステップ {0} で早期終了 -- 未更新回数: {1}   最良 PSNR: {2} dB (ステップ {3})"),
    ZH_HANS("在第 {0} 步触发早停 —— 连续未提升：{1}   最佳 PSNR：{2} dB（第 {3} 步）"),
    ZH_HANT("在第 {0} 步觸發早停 —— 連續未提升：{1}   最佳 PSNR：{2} dB（第 {3} 步）"),
    KO("스텝 {0}에서 조기 종료 -- 무향상 횟수: {1}   최고 PSNR: {2} dB (스텝 {3})"),
    DE("Vorzeitiger Stopp bei Schritt {0} -- Prüfungen ohne Gewinn: {1}   Bestes PSNR: {2} dB (Schritt {3})"),
    FR("Arrêt anticipé à l'étape {0} -- contrôles sans gain : {1}   meilleur PSNR : {2} dB (étape {3})"),
    ES("Parada temprana en el paso {0} -- pruebas sin mejora: {1}   mejor PSNR: {2} dB (paso {3})"),
    PT("Parada antecipada no passo {0} -- checagens sem ganho: {1}   melhor PSNR: {2} dB (passo {3})"),
    IT("Arresto anticipato al passo {0} -- verifiche senza guadagno: {1}   miglior PSNR: {2} dB (passo {3})"),
    NL("Vroegtijdig gestopt bij stap {0} -- zonder winst: {1}   beste PSNR: {2} dB (stap {3})"),
    RU("Ранняя остановка на шаге {0} -- проверок без роста: {1}   лучший PSNR: {2} дБ (шаг {3})"),
    TR("Adım {0} aşamasında erken durduruldu -- artışsız kontrol: {1}   en iyi PSNR: {2} dB (adım {3})"));
SS_MSG(val_restored_best,
    EN("Restored best validation checkpoint -- step: {0}   PSNR: {1} dB"),
    JA("最良の検証チェックポイントを復元しました -- ステップ: {0}   PSNR: {1} dB"),
    ZH_HANS("已恢复最佳验证检查点 —— 步数：{0}   PSNR：{1} dB"),
    ZH_HANT("已還原最佳驗證檢查點 —— 步數：{0}   PSNR：{1} dB"),
    KO("최고 검증 체크포인트를 복원했습니다 -- 스텝: {0}   PSNR: {1} dB"),
    DE("Bestes Validierungsmodell wiederhergestellt -- Schritt: {0}   PSNR: {1} dB"),
    FR("Meilleur point de validation restauré -- étape : {0}   PSNR : {1} dB"),
    ES("Restaurado el mejor punto de validación -- paso: {0}   PSNR: {1} dB"),
    PT("Melhor checkpoint de validação restaurado -- passo: {0}   PSNR: {1} dB"),
    IT("Ripristinato il miglior checkpoint di validazione -- passo: {0}   PSNR: {1} dB"),
    NL("Beste validatie-checkpoint hersteld -- stap: {0}   PSNR: {1} dB"),
    RU("Восстановлена лучшая по проверке точка -- шаг: {0}   PSNR: {1} дБ"),
    TR("En iyi doğrulama denetim noktası geri yüklendi -- adım: {0}   PSNR: {1} dB"));
SS_MSG(val_best_save_failed,
    EN("Warning: could not keep a copy of the best validation model ({0})."),
    JA("警告: 検証で最良のモデルの写しを保持できませんでした（{0}）。"),
    ZH_HANS("警告：无法保留验证最佳模型的副本（{0}）。"),
    ZH_HANT("警告：無法保留驗證最佳模型的副本（{0}）。"),
    KO("경고: 검증 최고 모델의 사본을 보관하지 못했습니다({0})."),
    DE("Warnung: Kopie des besten Validierungsmodells nicht möglich ({0})."),
    FR("Avertissement : impossible de garder une copie du meilleur modèle de validation ({0})."),
    ES("Aviso: no se pudo guardar una copia del mejor modelo de validación ({0})."),
    PT("Aviso: não foi possível guardar uma cópia do melhor modelo de validação ({0})."),
    IT("Avviso: impossibile conservare una copia del miglior modello di validazione ({0})."),
    NL("Waarschuwing: kon geen kopie van het beste validatiemodel bewaren ({0})."),
    RU("Предупреждение: не удалось сохранить копию лучшей по проверке модели ({0})."),
    TR("Uyarı: en iyi doğrulama modelinin kopyası tutulamadı ({0})."));
SS_MSG(val_restore_failed,
    EN("Warning: could not restore the best validation model; keeping the final one ({0})."),
    JA("警告: 検証で最良のモデルを戻せませんでした。最終モデルを使います（{0}）。"),
    ZH_HANS("警告：无法恢复验证最佳模型，保留最终模型（{0}）。"),
    ZH_HANT("警告：無法還原驗證最佳模型，保留最終模型（{0}）。"),
    KO("경고: 검증 최고 모델을 복원하지 못해 최종 모델을 유지합니다({0})."),
    DE("Warnung: bestes Validierungsmodell nicht wiederherstellbar; Endmodell bleibt ({0})."),
    FR("Avertissement : impossible de restaurer le meilleur modèle de validation ; le modèle final est conservé ({0})."),
    ES("Aviso: no se pudo restaurar el mejor modelo de validación; se conserva el final ({0})."),
    PT("Aviso: não foi possível restaurar o melhor modelo de validação; o final é mantido ({0})."),
    IT("Avviso: impossibile ripristinare il miglior modello di validazione; resta quello finale ({0})."),
    NL("Waarschuwing: kon het beste validatiemodel niet herstellen; het eindmodel blijft ({0})."),
    RU("Предупреждение: не удалось восстановить лучшую по проверке модель; остаётся итоговая ({0})."),
    TR("Uyarı: en iyi doğrulama modeli geri yüklenemedi; son model korunuyor ({0})."));
// {0} is --orientation-method's value and {1} is --center-method's; both are
// identifiers ('up', 'poses') and print verbatim.
SS_MSG(warn_pose_normalization_approx,
    EN("Warning: orientation/center {0}/{1} approximated as up/poses for train_frame_scale. See docs/notes/pose-normalization.md."),
    JA("警告：train_frame_scale 用の向き/中心 {0}/{1} を up/poses で近似します。docs/notes/pose-normalization.md 参照。"),
    ZH_HANS("警告：train_frame_scale 的方向/中心 {0}/{1} 近似为 up/poses。见 docs/notes/pose-normalization.md。"),
    ZH_HANT("警告：train_frame_scale 的方向/中心 {0}/{1} 近似為 up/poses。見 docs/notes/pose-normalization.md。"),
    KO("경고: train_frame_scale의 방향/중심 {0}/{1}을 up/poses로 근사합니다. docs/notes/pose-normalization.md 참조."),
    DE("Warnung: Ausrichtung/Zentrum {0}/{1} für train_frame_scale als up/poses angenähert. Siehe docs/notes/pose-normalization.md."),
    FR("Avertissement : orientation/centre {0}/{1} approchés par up/poses pour train_frame_scale. Voir docs/notes/pose-normalization.md."),
    ES("Aviso: orientación/centro {0}/{1} aproximados como up/poses para train_frame_scale. Ver docs/notes/pose-normalization.md."),
    PT("Aviso: orientação/centro {0}/{1} aproximados como up/poses para train_frame_scale. Ver docs/notes/pose-normalization.md."),
    IT("Avviso: orientamento/centro {0}/{1} approssimati con up/poses per train_frame_scale. Vedi docs/notes/pose-normalization.md."),
    NL("Waarschuwing: oriëntatie/centrum {0}/{1} benaderd als up/poses voor train_frame_scale. Zie docs/notes/pose-normalization.md."),
    RU("Предупреждение: ориентация/центр {0}/{1} заменены приближением up/poses для train_frame_scale. См. docs/notes/pose-normalization.md."),
    TR("Uyarı: train_frame_scale için yön/merkez {0}/{1}, up/poses ile yaklaştırıldı. Bkz. docs/notes/pose-normalization.md."));

// ===========================================================================
// Meshing stages -- the caption under the GUI's mesh progress bar
// ===========================================================================
//
// `spirula mesh` runs as a child process and prints "[meshing] <stage> ..."
// lines that are DIAGNOSTICS: numbers, timings, chart counts, read by whoever
// is tuning the pipeline, and English like the rest of that layer. The GUI
// reads those same lines to move its progress bar (src/app/gui/MeshRunner.cpp),
// which is the second reason they do not get translated -- they are a protocol
// between two processes, and a protocol in thirteen languages is thirteen
// protocols.
//
// What the GUI SHOWS, though, is addressed to whoever is waiting for a mesh.
// So MeshRunner matches the English stage word and displays the message below
// it. One entry per row of kStages there; adding a stage there without one
// here shows nothing, which is why the two lists sit next to each other in
// that file.

SS_MSG(mesh_stage_loading,
    EN("Loading the model"),
    JA("モデルを読み込んでいます"),
    ZH_HANS("正在加载模型"),
    ZH_HANT("正在載入模型"),
    KO("모델을 불러오는 중"),
    DE("Modell wird geladen"),
    FR("Chargement du modèle"),
    ES("Cargando el modelo"),
    PT("Carregando o modelo"),
    IT("Caricamento del modello"),
    NL("Model laden"),
    RU("Загрузка модели"),
    TR("Model yükleniyor"));
SS_MSG(mesh_stage_tsdf,
    EN("Fusing the depth maps"),
    JA("深度マップを統合しています"),
    ZH_HANS("正在融合深度图"),
    ZH_HANT("正在融合深度圖"),
    KO("깊이 맵을 융합하는 중"),
    DE("Tiefenkarten werden fusioniert"),
    FR("Fusion des cartes de profondeur"),
    ES("Fusionando los mapas de profundidad"),
    PT("Fundindo os mapas de profundidade"),
    IT("Fusione delle mappe di profondità"),
    NL("Dieptekaarten samenvoegen"),
    RU("Слияние карт глубины"),
    TR("Derinlik haritaları birleştiriliyor"));

SS_MSG(mesh_stage_point_cloud,
    EN("Sampling a point cloud"),
    JA("点群をサンプリングしています"),
    ZH_HANS("正在采样点云"),
    ZH_HANT("正在取樣點雲"),
    KO("점 구름을 표본으로 뽑는 중"),
    DE("Punktwolke wird abgetastet"),
    FR("Échantillonnage d'un nuage de points"),
    ES("Muestreando una nube de puntos"),
    PT("Amostrando uma nuvem de pontos"),
    IT("Campionamento di una nuvola di punti"),
    NL("Puntenwolk bemonsteren"),
    RU("Выборка облака точек"),
    TR("Nokta bulutu örnekleniyor"));
SS_MSG(mesh_stage_delaunay,
    EN("Triangulating the points"),
    JA("点を三角形分割しています"),
    ZH_HANS("正在对点做三角剖分"),
    ZH_HANT("正在對點做三角剖分"),
    KO("점을 삼각 분할하는 중"),
    DE("Punkte werden trianguliert"),
    FR("Triangulation des points"),
    ES("Triangulando los puntos"),
    PT("Triangulando os pontos"),
    IT("Triangolazione dei punti"),
    NL("Punten trianguleren"),
    RU("Триангуляция точек"),
    TR("Noktalar üçgenleniyor"));
SS_MSG(mesh_stage_occupancy,
    EN("Measuring where the surface is"),
    JA("面がどこにあるかを調べています"),
    ZH_HANS("正在判断表面在哪里"),
    ZH_HANT("正在判斷表面在哪裡"),
    KO("표면이 어디인지 재는 중"),
    DE("Es wird ermittelt, wo die Oberfläche liegt"),
    FR("Repérage de la surface"),
    ES("Midiendo dónde está la superficie"),
    PT("Medindo onde está a superfície"),
    IT("Individuazione della superficie"),
    NL("Bepalen waar het oppervlak ligt"),
    RU("Определение положения поверхности"),
    TR("Yüzeyin nerede olduğu ölçülüyor"));
SS_MSG(mesh_stage_cut_edges,
    EN("Finding the surface crossings"),
    JA("面と交わる辺を探しています"),
    ZH_HANS("正在寻找与表面相交的边"),
    ZH_HANT("正在尋找與表面相交的邊"),
    KO("표면과 만나는 모서리를 찾는 중"),
    DE("Die Kanten durch die Oberfläche werden gesucht"),
    FR("Recherche des arêtes traversant la surface"),
    ES("Buscando las aristas que cruzan la superficie"),
    PT("Procurando as arestas que cruzam a superfície"),
    IT("Ricerca degli spigoli che attraversano la superficie"),
    NL("Zoeken naar de ribben door het oppervlak"),
    RU("Поиск рёбер, пересекающих поверхность"),
    TR("Yüzeyi kesen kenarlar aranıyor"));
SS_MSG(mesh_stage_bisection,
    EN("Pinning the surface down"),
    JA("面の位置を絞り込んでいます"),
    ZH_HANS("正在把表面位置收紧"),
    ZH_HANT("正在把表面位置收緊"),
    KO("표면 위치를 좁히는 중"),
    DE("Die Lage der Oberfläche wird eingegrenzt"),
    FR("Localisation précise de la surface"),
    ES("Afinando la posición de la superficie"),
    PT("Afinando a posição da superfície"),
    IT("Individuazione precisa della superficie"),
    NL("De ligging van het oppervlak nauwkeuriger bepalen"),
    RU("Уточнение положения поверхности"),
    TR("Yüzeyin yeri daraltılıyor"));
SS_MSG(mesh_stage_marching_tets,
    EN("Building the triangles"),
    JA("三角形を組み立てています"),
    ZH_HANS("正在生成三角面"),
    ZH_HANT("正在產生三角面"),
    KO("삼각형을 만드는 중"),
    DE("Dreiecke werden gebaut"),
    FR("Construction des triangles"),
    ES("Construyendo los triángulos"),
    PT("Construindo os triângulos"),
    IT("Costruzione dei triangoli"),
    NL("Driehoeken bouwen"),
    RU("Построение треугольников"),
    TR("Üçgenler oluşturuluyor"));
SS_MSG(mesh_stage_merge,
    EN("Merging short edges"),
    JA("短い辺をまとめています"),
    ZH_HANS("正在合并过短的边"),
    ZH_HANT("正在合併過短的邊"),
    KO("짧은 모서리를 합치는 중"),
    DE("Kurze Kanten werden zusammengefasst"),
    FR("Fusion des arêtes courtes"),
    ES("Fusionando las aristas cortas"),
    PT("Juntando as arestas curtas"),
    IT("Unione degli spigoli corti"),
    NL("Korte ribben samenvoegen"),
    RU("Слияние коротких рёбер"),
    TR("Kısa kenarlar birleştiriliyor"));
SS_MSG(mesh_stage_cleanup,
    EN("Cleaning up the mesh"),
    JA("メッシュを整理しています"),
    ZH_HANS("正在清理网格"),
    ZH_HANT("正在清理網格"),
    KO("메시를 정리하는 중"),
    DE("Das Netz wird aufgeräumt"),
    FR("Nettoyage du maillage"),
    ES("Limpiando la malla"),
    PT("Limpando a malha"),
    IT("Pulizia della mesh"),
    NL("De mesh opschonen"),
    RU("Очистка меша"),
    TR("Ağ temizleniyor"));
SS_MSG(mesh_stage_cull_unseen,
    EN("Dropping what no camera saw"),
    JA("どのカメラからも見えない部分を落としています"),
    ZH_HANS("正在丢掉没有相机看到的部分"),
    ZH_HANT("正在丟掉沒有相機看到的部分"),
    KO("어느 카메라에도 보이지 않은 부분을 버리는 중"),
    DE("Was keine Kamera gesehen hat, wird entfernt"),
    FR("Suppression de ce qu'aucune caméra n'a vu"),
    ES("Descartando lo que ninguna cámara vio"),
    PT("Descartando o que nenhuma câmera viu"),
    IT("Rimozione di ciò che nessuna camera ha visto"),
    NL("Weggooien wat geen camera zag"),
    RU("Удаление того, чего не видела ни одна камера"),
    TR("Hiçbir kameranın görmediği kısımlar atılıyor"));
SS_MSG(mesh_stage_quality,
    EN("Improving the triangles"),
    JA("三角形の質を上げています"),
    ZH_HANS("正在改善三角面质量"),
    ZH_HANT("正在改善三角面品質"),
    KO("삼각형 품질을 높이는 중"),
    DE("Die Dreiecke werden verbessert"),
    FR("Amélioration des triangles"),
    ES("Mejorando los triángulos"),
    PT("Melhorando os triângulos"),
    IT("Miglioramento dei triangoli"),
    NL("De driehoeken verbeteren"),
    RU("Улучшение треугольников"),
    TR("Üçgenler iyileştiriliyor"));
SS_MSG(mesh_stage_orient,
    EN("Orienting the surface"),
    JA("面の向きをそろえています"),
    ZH_HANS("正在统一表面朝向"),
    ZH_HANT("正在統一表面朝向"),
    KO("표면 방향을 맞추는 중"),
    DE("Die Oberfläche wird ausgerichtet"),
    FR("Orientation de la surface"),
    ES("Orientando la superficie"),
    PT("Orientando a superfície"),
    IT("Orientamento della superficie"),
    NL("Het oppervlak oriënteren"),
    RU("Ориентирование поверхности"),
    TR("Yüzey yönlendiriliyor"));
SS_MSG(mesh_stage_color,
    EN("Coloring the vertices"),
    JA("頂点に色を付けています"),
    ZH_HANS("正在给顶点上色"),
    ZH_HANT("正在給頂點上色"),
    KO("정점에 색을 입히는 중"),
    DE("Die Eckpunkte werden eingefärbt"),
    FR("Coloration des sommets"),
    ES("Coloreando los vértices"),
    PT("Colorindo os vértices"),
    IT("Colorazione dei vertici"),
    NL("De hoekpunten kleuren"),
    RU("Раскраска вершин"),
    TR("Köşeler renklendiriliyor"));
SS_MSG(mesh_stage_uv,
    EN("Laying out the texture map"),
    JA("テクスチャの配置を決めています"),
    ZH_HANS("正在排布纹理贴图"),
    ZH_HANT("正在排布紋理貼圖"),
    KO("텍스처 배치를 잡는 중"),
    DE("Die Texturbelegung wird angeordnet"),
    FR("Disposition de la carte de texture"),
    ES("Distribuyendo el mapa de textura"),
    PT("Distribuindo o mapa de textura"),
    IT("Disposizione della mappa di texture"),
    NL("De textuurkaart indelen"),
    RU("Раскладка текстурной карты"),
    TR("Doku haritası yerleştiriliyor"));
SS_MSG(mesh_stage_bake,
    EN("Baking the texture"),
    JA("テクスチャを焼き付けています"),
    ZH_HANS("正在烘焙纹理"),
    ZH_HANT("正在烘焙紋理"),
    KO("텍스처를 굽는 중"),
    DE("Die Textur wird gebacken"),
    FR("Cuisson de la texture"),
    ES("Horneando la textura"),
    PT("Assando a textura"),
    IT("Baking della texture"),
    NL("De textuur bakken"),
    RU("Запекание текстуры"),
    TR("Doku pişiriliyor"));
SS_MSG(mesh_stage_texture,
    EN("Finishing the texture"),
    JA("テクスチャを仕上げています"),
    ZH_HANS("正在完成纹理"),
    ZH_HANT("正在完成紋理"),
    KO("텍스처를 마무리하는 중"),
    DE("Die Textur wird fertiggestellt"),
    FR("Finition de la texture"),
    ES("Terminando la textura"),
    PT("Finalizando a textura"),
    IT("Rifinitura della texture"),
    NL("De textuur afwerken"),
    RU("Завершение текстуры"),
    TR("Doku tamamlanıyor"));
SS_MSG(mesh_stage_stats,
    EN("Measuring the mesh"),
    JA("メッシュを計測しています"),
    ZH_HANS("正在统计网格"),
    ZH_HANT("正在統計網格"),
    KO("메시를 재는 중"),
    DE("Das Netz wird vermessen"),
    FR("Mesure du maillage"),
    ES("Midiendo la malla"),
    PT("Medindo a malha"),
    IT("Misurazione della mesh"),
    NL("De mesh opmeten"),
    RU("Измерение меша"),
    TR("Ağ ölçülüyor"));
SS_MSG(mesh_stage_wrote,
    EN("Writing the files"),
    JA("ファイルを書き出しています"),
    ZH_HANS("正在写出文件"),
    ZH_HANT("正在寫出檔案"),
    KO("파일을 쓰는 중"),
    DE("Die Dateien werden geschrieben"),
    FR("Écriture des fichiers"),
    ES("Escribiendo los archivos"),
    PT("Escrevendo os arquivos"),
    IT("Scrittura dei file"),
    NL("De bestanden schrijven"),
    RU("Запись файлов"),
    TR("Dosyalar yazılıyor"));


// Both `split_batch` and `use_fused_proj_bwd_optim` on at once is a
// contradiction the engine resolves for you; these say which way it went. The
// two flag names are identifiers and stay as they are -- what is translated is
// the reason.

SS_MSG(warn_split_batch_noop,
    EN("Warning: one camera per batch; split_batch does nothing. Disabling it and keeping use_fused_proj_bwd_optim."),
    JA("警告：各バッチはカメラ1台のため split_batch は効果なし。無効にし、use_fused_proj_bwd_optim を維持します。"),
    ZH_HANS("警告：每批仅一台相机，split_batch 无效。将其关闭，保留 use_fused_proj_bwd_optim。"),
    ZH_HANT("警告：每批僅一台相機，split_batch 無效。將其關閉，保留 use_fused_proj_bwd_optim。"),
    KO("경고: 배치당 카메라가 하나라 split_batch는 무효입니다. 이를 끄고 use_fused_proj_bwd_optim을 유지합니다."),
    DE("Warnung: eine Kamera je Batch; split_batch wirkungslos. Wird deaktiviert; use_fused_proj_bwd_optim bleibt."),
    FR("Avertissement : une caméra par lot, split_batch est inutile. Désactivé ; use_fused_proj_bwd_optim conservé."),
    ES("Aviso: una cámara por lote; split_batch es inútil. Se desactiva y se mantiene use_fused_proj_bwd_optim."),
    PT("Aviso: uma câmara por lote; split_batch é inútil. Desativado; use_fused_proj_bwd_optim mantido."),
    IT("Avviso: una camera per batch; split_batch inutile. Disattivato; use_fused_proj_bwd_optim mantenuto."),
    NL("Waarschuwing: één camera per batch; split_batch doet niets. Uitgeschakeld; use_fused_proj_bwd_optim blijft."),
    RU("Предупреждение: одна камера на пакет; split_batch бесполезен. Отключён, use_fused_proj_bwd_optim сохранён."),
    TR("Uyarı: yığın başına tek kamera; split_batch etkisiz. Kapatılıyor, use_fused_proj_bwd_optim korunuyor."));
// {0} is the largest batch this dataset produces.
SS_MSG(warn_fpbo_incompatible,
    EN("Warning: batches hold up to {0} cameras. use_fused_proj_bwd_optim cannot accumulate across cameras; disabling it, keeping split_batch."),
    JA("警告：バッチは最大 {0} 台のカメラを含みます。カメラ間で勾配を累積できない use_fused_proj_bwd_optim を無効化し、split_batch を維持します。"),
    ZH_HANS("警告：每批最多 {0} 台相机。use_fused_proj_bwd_optim 无法跨相机累积梯度，将其关闭，保留 split_batch。"),
    ZH_HANT("警告：每批最多 {0} 台相機。use_fused_proj_bwd_optim 無法跨相機累積梯度，將其關閉，保留 split_batch。"),
    KO("경고: 배치당 최대 {0}대입니다. use_fused_proj_bwd_optim은 카메라 간 기울기를 누적하지 못해 끄며 split_batch는 유지합니다."),
    DE("Warnung: bis zu {0} Kameras je Batch. use_fused_proj_bwd_optim kann nicht über Kameras akkumulieren; wird deaktiviert, split_batch bleibt."),
    FR("Avertissement : jusqu’à {0} caméras par lot. use_fused_proj_bwd_optim ne cumule pas entre caméras ; désactivé, split_batch conservé."),
    ES("Aviso: hasta {0} cámaras por lote. use_fused_proj_bwd_optim no acumula entre cámaras; se desactiva y se mantiene split_batch."),
    PT("Aviso: até {0} câmaras por lote. use_fused_proj_bwd_optim não acumula entre câmaras; desativado, split_batch mantido."),
    IT("Avviso: fino a {0} camere per batch. use_fused_proj_bwd_optim non accumula fra camere; disattivato, split_batch mantenuto."),
    NL("Waarschuwing: maximaal {0} camera’s per batch. use_fused_proj_bwd_optim kan niet over camera’s accumuleren; uit, split_batch blijft."),
    RU("Предупреждение: до {0} камер на пакет. use_fused_proj_bwd_optim не суммирует градиенты между камерами; отключён, split_batch сохранён."),
    TR("Uyarı: yığın başına en fazla {0} kamera. use_fused_proj_bwd_optim kameralar arası biriktiremez; kapatılıyor, split_batch korunuyor."));

SS_MSG(warn_diverged_loss,
    EN("warning: training diverged at step {0} (`{1}` = {2}).\n- It will not recover, and the result will render black.\n- Please report it with the run's config.json."),
    JA("警告: ステップ {0} で学習が発散しました（`{1}` = {2}）。\n- これは元に戻らず、結果は真っ黒に描画されます。\n- 実行の config.json を添えて報告してください。"),
    ZH_HANS("警告：训练在第 {0} 步发散（`{1}` = {2}）。\n- 它无法恢复，结果会渲染成全黑。\n- 请附上本次运行的 config.json 报告此问题。"),
    ZH_HANT("警告：訓練在第 {0} 步發散（`{1}` = {2}）。\n- 它無法恢復，結果會算繪成全黑。\n- 請附上本次執行的 config.json 回報此問題。"),
    KO("경고: {0}단계에서 학습이 발산했습니다(`{1}` = {2}).\n- 회복되지 않으며 결과는 검게 렌더링됩니다.\n- 실행의 config.json과 함께 보고해 주세요."),
    DE("Warnung: Das Training ist in Schritt {0} divergiert (`{1}` = {2}).\n- Es erholt sich nicht, und das Ergebnis wird schwarz gerendert.\n- Bitte mit der config.json des Laufs melden."),
    FR("Avertissement : l'entraînement a divergé à l'étape {0} (`{1}` = {2}).\n- Il ne s'en remettra pas et le résultat s'affichera en noir.\n- Merci de le signaler avec le config.json de l'exécution."),
    ES("Aviso: el entrenamiento divergió en el paso {0} (`{1}` = {2}).\n- No se recuperará y el resultado se verá negro.\n- Comunícalo junto con el config.json de la ejecución."),
    PT("Aviso: o treino divergiu no passo {0} (`{1}` = {2}).\n- Não se recupera e o resultado será renderizado preto.\n- Relate o caso junto com o config.json da execução."),
    IT("Avviso: l'addestramento è divergito al passo {0} (`{1}` = {2}).\n- Non si riprende e il risultato verrà reso nero.\n- Segnalalo insieme al config.json dell'esecuzione."),
    NL("Waarschuwing: de training is bij stap {0} gedivergeerd (`{1}` = {2}).\n- Het herstelt niet en het resultaat wordt zwart weergegeven.\n- Meld het met de config.json van de run."),
    RU("Предупреждение: на шаге {0} обучение разошлось (`{1}` = {2}).\n- Оно не восстановится, а результат отрисуется чёрным.\n- Сообщите об этом, приложив config.json запуска."),
    TR("Uyarı: eğitim {0}. adımda ıraksadı (`{1}` = {2}). Toparlanmaz ve sonuç siyah görüntülenir. Lütfen çalışmanın config.json dosyasıyla birlikte bildirin."));


// ===========================================================================
// Progress while a long pass runs
// ===========================================================================
// "how long is this going to take" is the only question a user has during a
// twenty-minute masking pass, so the line answers it. Each shape is a whole
// sentence rather than a stem with clauses glued on: the rate and the estimate
// land in different places in a verb-final language, and "about ... left"
// cannot be appended to a Japanese noun phrase and still parse.

SS_MSG(prog_count,
    EN("  {0}: {1}"),
    JA("  {0}: {1}"),
    ZH_HANS("  {0}：{1}"),
    ZH_HANT("  {0}：{1}"),
    KO("  {0}: {1}"),
    DE("  {0}: {1}"),
    FR("  {0} : {1}"),
    ES("  {0}: {1}"),
    PT("  {0}: {1}"),
    IT("  {0}: {1}"),
    NL("  {0}: {1}"),
    RU("  {0}: {1}"),
    TR("  {0}: {1}"));

SS_MSG(prog_count_total,
    EN("  {0}: {1} / {2}"),
    JA("  {0}: {1} / {2}"),
    ZH_HANS("  {0}：{1} / {2}"),
    ZH_HANT("  {0}：{1} / {2}"),
    KO("  {0}: {1} / {2}"),
    DE("  {0}: {1} / {2}"),
    FR("  {0} : {1} / {2}"),
    ES("  {0}: {1} / {2}"),
    PT("  {0}: {1} / {2}"),
    IT("  {0}: {1} / {2}"),
    NL("  {0}: {1} / {2}"),
    RU("  {0}: {1} / {2}"),
    TR("  {0}: {1} / {2}"));

SS_MSG(prog_count_rate,
    EN("  {0}: {1}  ({2})"),
    JA("  {0}: {1}（{2}）"),
    ZH_HANS("  {0}：{1}（{2}）"),
    ZH_HANT("  {0}：{1}（{2}）"),
    KO("  {0}: {1}({2})"),
    DE("  {0}: {1}  ({2})"),
    FR("  {0} : {1}  ({2})"),
    ES("  {0}: {1}  ({2})"),
    PT("  {0}: {1}  ({2})"),
    IT("  {0}: {1}  ({2})"),
    NL("  {0}: {1}  ({2})"),
    RU("  {0}: {1}  ({2})"),
    TR("  {0}: {1}  ({2})"));

SS_MSG(prog_count_total_rate,
    EN("  {0}: {1} / {2}  ({3})"),
    JA("  {0}: {1} / {2}（{3}）"),
    ZH_HANS("  {0}：{1} / {2}（{3}）"),
    ZH_HANT("  {0}：{1} / {2}（{3}）"),
    KO("  {0}: {1} / {2}({3})"),
    DE("  {0}: {1} / {2}  ({3})"),
    FR("  {0} : {1} / {2}  ({3})"),
    ES("  {0}: {1} / {2}  ({3})"),
    PT("  {0}: {1} / {2}  ({3})"),
    IT("  {0}: {1} / {2}  ({3})"),
    NL("  {0}: {1} / {2}  ({3})"),
    RU("  {0}: {1} / {2}  ({3})"),
    TR("  {0}: {1} / {2}  ({3})"));

SS_MSG(rate_each,
    EN("{0} s each"),
    JA("1 件あたり {0} 秒"),
    ZH_HANS("每个 {0} 秒"),
    ZH_HANT("每個 {0} 秒"),
    KO("개당 {0}초"),
    DE("{0} s je Stück"),
    FR("{0} s chacun"),
    ES("{0} s cada uno"),
    PT("{0} s cada"),
    IT("{0} s ciascuno"),
    NL("{0} s per stuk"),
    RU("по {0} с"),
    TR("her biri {0} sn"));

SS_MSG(rate_per_second,
    EN("{0} per second"),
    JA("毎秒 {0} 件"),
    ZH_HANS("每秒 {0} 个"),
    ZH_HANT("每秒 {0} 個"),
    KO("초당 {0}개"),
    DE("{0} je Sekunde"),
    FR("{0} par seconde"),
    ES("{0} por segundo"),
    PT("{0} por segundo"),
    IT("{0} al secondo"),
    NL("{0} per seconde"),
    RU("{0} в секунду"),
    TR("saniyede {0}"));

SS_MSG(dur_seconds,
    EN("{0} s"),
    JA("{0} 秒"),
    ZH_HANS("{0} 秒"),
    ZH_HANT("{0} 秒"),
    KO("{0}초"),
    DE("{0} s"),
    FR("{0} s"),
    ES("{0} s"),
    PT("{0} s"),
    IT("{0} s"),
    NL("{0} s"),
    RU("{0} с"),
    TR("{0} sn"));

SS_MSG(dur_minutes,
    EN("{0} min"),
    JA("{0} 分"),
    ZH_HANS("{0} 分钟"),
    ZH_HANT("{0} 分鐘"),
    KO("{0}분"),
    DE("{0} min"),
    FR("{0} min"),
    ES("{0} min"),
    PT("{0} min"),
    IT("{0} min"),
    NL("{0} min"),
    RU("{0} мин"),
    TR("{0} dk"));

SS_MSG(dur_hours,
    EN("{0} h"),
    JA("{0} 時間"),
    ZH_HANS("{0} 小时"),
    ZH_HANT("{0} 小時"),
    KO("{0}시간"),
    DE("{0} h"),
    FR("{0} h"),
    ES("{0} h"),
    PT("{0} h"),
    IT("{0} h"),
    NL("{0} u"),
    RU("{0} ч"),
    TR("{0} sa"));

// What is being counted. A label, so no plural agreement is needed.
SS_MSG(noun_frames_written,
    EN("frames written"),
    JA("書き出したフレーム"),
    ZH_HANS("已写出的帧"),
    ZH_HANT("已寫出的影格"),
    KO("저장한 프레임"),
    DE("geschriebene Einzelbilder"),
    FR("images écrites"),
    ES("fotogramas escritos"),
    PT("quadros escritos"),
    IT("fotogrammi scritti"),
    NL("geschreven beelden"),
    RU("записано кадров"),
    TR("yazılan kare"));

SS_MSG(noun_frames_written_masked,
    EN("frames written and masked"),
    JA("書き出してマスクしたフレーム"),
    ZH_HANS("已写出并遮罩的帧"),
    ZH_HANT("已寫出並遮罩的影格"),
    KO("저장하고 마스크한 프레임"),
    DE("geschriebene und maskierte Einzelbilder"),
    FR("images écrites et masquées"),
    ES("fotogramas escritos y enmascarados"),
    PT("quadros escritos e mascarados"),
    IT("fotogrammi scritti e mascherati"),
    NL("geschreven en gemaskeerde beelden"),
    RU("записано и замаскировано кадров"),
    TR("yazılan ve maskelenen kare"));

SS_MSG(noun_photos_collected,
    EN("photos collected"),
    JA("集めた写真"),
    ZH_HANS("已收集的照片"),
    ZH_HANT("已收集的照片"),
    KO("모은 사진"),
    DE("gesammelte Fotos"),
    FR("photos rassemblées"),
    ES("fotos recopiladas"),
    PT("fotos reunidas"),
    IT("foto raccolte"),
    NL("verzamelde foto's"),
    RU("собрано фотографий"),
    TR("toplanan fotoğraf"));

SS_MSG(noun_masks_collected,
    EN("masks collected"),
    JA("集めたマスク"),
    ZH_HANS("已收集的掩码"),
    ZH_HANT("已收集的遮罩"),
    KO("모은 마스크"),
    DE("gesammelte Masken"),
    FR("masques rassemblés"),
    ES("máscaras recopiladas"),
    PT("máscaras reunidas"),
    IT("maschere raccolte"),
    NL("verzamelde maskers"),
    RU("собрано масок"),
    TR("toplanan maske"));

SS_MSG(noun_images_masked,
    EN("images masked"),
    JA("マスクした画像"),
    ZH_HANS("已遮罩的图像"),
    ZH_HANT("已遮罩的影像"),
    KO("마스크한 이미지"),
    DE("maskierte Bilder"),
    FR("images masquées"),
    ES("imágenes enmascaradas"),
    PT("imagens mascaradas"),
    IT("immagini mascherate"),
    NL("gemaskeerde beelden"),
    RU("замаскировано изображений"),
    TR("maskelenen görüntü"));

SS_MSG(copying_photos,
    EN("photos: {0} -> {1}"),
    JA("写真: {0} -> {1}"),
    ZH_HANS("照片：{0} -> {1}"),
    ZH_HANT("照片：{0} -> {1}"),
    KO("사진: {0} -> {1}"),
    DE("Fotos: {0} -> {1}"),
    FR("photos : {0} -> {1}"),
    ES("fotos: {0} -> {1}"),
    PT("fotos: {0} -> {1}"),
    IT("foto: {0} -> {1}"),
    NL("foto's: {0} -> {1}"),
    RU("фотографии: {0} -> {1}"),
    TR("fotoğraflar: {0} -> {1}"));

SS_MSG(copying_masks,
    EN("masks: {0} -> {1}"),
    JA("マスク: {0} -> {1}"),
    ZH_HANS("掩码：{0} -> {1}"),
    ZH_HANT("遮罩：{0} -> {1}"),
    KO("마스크: {0} -> {1}"),
    DE("Masken: {0} -> {1}"),
    FR("masques : {0} -> {1}"),
    ES("máscaras: {0} -> {1}"),
    PT("máscaras: {0} -> {1}"),
    IT("maschere: {0} -> {1}"),
    NL("maskers: {0} -> {1}"),
    RU("маски: {0} -> {1}"),
    TR("maskeler: {0} -> {1}"));

SS_MSG(download_percent_of,
    EN("{0}% of {1}"),
    JA("{1} のうち {0}%"),
    ZH_HANS("{0}%，共 {1}"),
    ZH_HANT("{0}%，共 {1}"),
    KO("{1} 중 {0}%"),
    DE("{0} % von {1}"),
    FR("{0} % de {1}"),
    ES("{0} % de {1}"),
    PT("{0}% de {1}"),
    IT("{0}% di {1}"),
    NL("{0}% van {1}"),
    RU("{0} % из {1}"),
    TR("{1} içinden %{0}"));

SS_MSG(colmap_reproj_error,
    EN("Mean reprojection error: {0} px -> {1} px"),
    JA("平均再投影誤差: {0} px -> {1} px"),
    ZH_HANS("平均重投影误差：{0} px -> {1} px"),
    ZH_HANT("平均重投影誤差：{0} px -> {1} px"),
    KO("평균 재투영 오차: {0} px -> {1} px"),
    DE("mittlerer Rückprojektionsfehler: {0} px -> {1} px"),
    FR("erreur de reprojection moyenne : {0} px -> {1} px"),
    ES("error medio de reproyección: {0} px -> {1} px"),
    PT("erro médio de reprojeção: {0} px -> {1} px"),
    IT("errore medio di riproiezione: {0} px -> {1} px"),
    NL("gemiddelde herprojectiefout: {0} px -> {1} px"),
    RU("средняя ошибка репроекции: {0} px -> {1} px"),
    TR("ortalama yeniden izdüşüm hatası: {0} px -> {1} px"));

// ===========================================================================
// What went wrong
// ===========================================================================

SS_MSG(err_nothing_to_prepare,
    EN("Nothing to prepare: no video and no photo folder was picked."),
    JA("準備するものがありません。動画も写真フォルダーも選ばれていません。"),
    ZH_HANS("没有可准备的内容：既没有选视频，也没有选照片文件夹。"),
    ZH_HANT("沒有可準備的內容：既沒有選影片，也沒有選照片資料夾。"),
    KO("준비할 것이 없습니다. 동영상도 사진 폴더도 고르지 않았습니다."),
    DE("Es gibt nichts vorzubereiten: weder ein Video noch ein Fotoordner wurde "
       "gewählt."),
    FR("Rien à préparer : ni vidéo ni dossier de photos n'a été choisi."),
    ES("No hay nada que preparar: no se eligió ni un vídeo ni una carpeta de "
       "fotos."),
    PT("Não há nada a preparar: nem um vídeo nem uma pasta de fotos foi "
       "escolhida."),
    IT("Non c'è nulla da preparare: non è stato scelto né un video né una "
       "cartella di foto."),
    NL("Er valt niets voor te bereiden: er is geen video en geen fotomap "
       "gekozen."),
    RU("Готовить нечего: не выбраны ни видео, ни папка с фотографиями."),
    TR("Hazırlanacak bir şey yok: ne video ne de fotoğraf klasörü seçildi."));

SS_MSG(err_too_few_images,
    EN("At least 3 images are needed, and this has {0}."),
    JA("画像は最低 3 枚必要ですが、{0} 枚しかありません。"),
    ZH_HANS("至少需要 3 张图像，这里只有 {0} 张。"),
    ZH_HANT("至少需要 3 張影像，這裡只有 {0} 張。"),
    KO("이미지가 최소 3장 필요한데 {0}장뿐입니다."),
    DE("Es werden mindestens 3 Bilder gebraucht, hier sind es {0}."),
    FR("Il faut au moins 3 images, et il y en a {0}."),
    ES("Hacen falta al menos 3 imágenes, y aquí hay {0}."),
    PT("São necessárias pelo menos 3 imagens, e aqui há {0}."),
    IT("Servono almeno 3 immagini, e qui ce ne sono {0}."),
    NL("Er zijn minstens 3 beelden nodig, en dit zijn er {0}."),
    RU("Нужно не меньше 3 изображений, а здесь их {0}."),
    TR("En az 3 görüntü gerekiyor, burada {0} tane var."));

SS_MSG(err_mask_no_target,
    EN("Masking is on, but nothing says what to mask.\nType a prompt (\"people; cars\"), or open \"Try the mask\" and click the object."),
    JA("マスクは有効ですが、何をマスクするかが指定されていません。\nプロンプトを入力するか（\"people; cars\" など）、「マスクを試す」を開いて対象をクリックしてください。"),
    ZH_HANS("遮罩已开启，但没有说明要遮罩什么。\n请输入提示词（如 \"people; cars\"），或打开“试一下遮罩”并点击目标。"),
    ZH_HANT("遮罩已開啟，但沒有說明要遮罩什麼。\n請輸入提示詞（如 \"people; cars\"），或開啟「試一下遮罩」並點選目標。"),
    KO("마스크가 켜져 있지만 무엇을 마스크할지 정해지지 않았습니다.\n프롬프트를 입력하거나(\"people; cars\") \"마스크 시험\"을 열어 대상을 클릭하세요."),
    DE("Die Maskierung ist an, aber nichts sagt, was maskiert werden soll.\nGeben Sie einen Prompt ein (\"people; cars\") oder öffnen Sie \"Maske ausprobieren\" und klicken Sie das Objekt an."),
    FR("Le masquage est activé, mais rien n'indique quoi masquer.\nSaisissez une consigne (\"people; cars\"), ou ouvrez « Essayer le masque » et cliquez sur l'objet."),
    ES("El enmascarado está activado, pero nada dice qué enmascarar.\nEscribe una indicación (\"people; cars\"), o abre «Probar la máscara» y haz clic en el objeto."),
    PT("A máscara está ligada, mas nada diz o que mascarar.\nEscreva um comando (\"people; cars\"), ou abra \"Experimentar a máscara\" e clique no objeto."),
    IT("La mascheratura è attiva, ma nulla dice cosa mascherare.\nScriva un prompt (\"people; cars\"), oppure apra \"Prova la maschera\" e clicchi l'oggetto."),
    NL("Maskeren staat aan, maar niets zegt wat er gemaskeerd moet worden.\nTyp een prompt (\"people; cars\"), of open \"Masker proberen\" en klik het object aan."),
    RU("Маскирование включено, но не сказано, что маскировать.\nВведите запрос (\"people; cars\") или откройте «Проверить маску» и щёлкните по объекту."),
    TR("Maskeleme açık, ama neyin maskeleneceğini söyleyen bir şey yok.\nBir istem yazın (\"people; cars\") ya da \"Maskeyi dene\" bölümünü açıp nesneye tıklayın."));

SS_MSG(err_capture_too_short,
    EN("the capture is too short to space its frames by motion"),
    JA("この撮影は短すぎて、動きでフレームを配分できません"),
    ZH_HANS("这段素材太短，无法按运动分配帧"),
    ZH_HANT("這段素材太短，無法按運動分配影格"),
    KO("이 촬영본은 너무 짧아 움직임으로 프레임을 나눌 수 없습니다"),
    DE("die Aufnahme ist zu kurz, um ihre Einzelbilder nach der Bewegung zu verteilen"),
    FR("la prise est trop courte pour espacer ses images selon le mouvement"),
    ES("la toma es demasiado corta para espaciar sus fotogramas según el movimiento"),
    PT("a captura é curta demais para espaçar os quadros pelo movimento"),
    IT("la ripresa è troppo corta per distanziarne i fotogrammi in base al movimento"),
    NL("de opname is te kort om de beelden op beweging te verdelen"),
    RU("съёмка слишком коротка, чтобы расставить кадры по движению"),
    TR("çekim, karelerini harekete göre aralamak için fazla kısa"));

SS_MSG(err_no_frames_extracted,
    EN("No frames came out of the video."),
    JA("動画からフレームが 1 枚も取り出せませんでした。"),
    ZH_HANS("没有从视频中提取到任何帧。"),
    ZH_HANT("沒有從影片中擷取到任何影格。"),
    KO("동영상에서 프레임이 하나도 나오지 않았습니다."),
    DE("Aus dem Video kamen keine Einzelbilder."),
    FR("Aucune image n'est sortie de la vidéo."),
    ES("No salió ningún fotograma del vídeo."),
    PT("Nenhum quadro saiu do vídeo."),
    IT("Dal video non è uscito alcun fotogramma."),
    NL("Er kwamen geen beelden uit de video."),
    RU("Из видео не получилось ни одного кадра."),
    TR("Videodan hiç kare çıkmadı."));

SS_MSG(err_ffmpeg_unrunnable,
    EN("FFmpeg is installed but does not start ({0}). Reinstall it, or install a version made for this computer (arm64 on Apple Silicon)."),
    JA("FFmpeg はインストールされていますが、起動できません（{0}）。入れ直すか、このコンピュータ向けの版（Apple Silicon では arm64）を入れてください。"),
    ZH_HANS("FFmpeg 已安装，但无法启动（{0}）。请重新安装，或安装适用于本机的版本（Apple Silicon 上为 arm64）。"),
    ZH_HANT("FFmpeg 已安裝，但無法啟動（{0}）。請重新安裝，或安裝適用於本機的版本（Apple Silicon 上為 arm64）。"),
    KO("FFmpeg이 설치되어 있지만 시작되지 않습니다({0}). 다시 설치하거나 이 컴퓨터용 버전(Apple Silicon에서는 arm64)을 설치하세요."),
    DE("FFmpeg ist installiert, startet aber nicht ({0}). Neu installieren oder eine Version für diesen Computer installieren (arm64 auf Apple Silicon)."),
    FR("FFmpeg est installé mais ne démarre pas ({0}). Réinstallez-le, ou installez une version prévue pour cet ordinateur (arm64 sur Apple Silicon)."),
    ES("FFmpeg está instalado, pero no arranca ({0}). Reinstálalo o instala una versión para este equipo (arm64 en Apple Silicon)."),
    PT("O FFmpeg está instalado, mas não inicia ({0}). Reinstale-o ou instale uma versão para este computador (arm64 em Apple Silicon)."),
    IT("FFmpeg è installato ma non si avvia ({0}). Lo reinstalli, o installi una versione per questo computer (arm64 su Apple Silicon)."),
    NL("FFmpeg is geïnstalleerd maar start niet ({0}). Installeer het opnieuw, of kies een versie voor deze computer (arm64 op Apple Silicon)."),
    RU("FFmpeg установлен, но не запускается ({0}). Переустановите его или установите версию для этого компьютера (arm64 на Apple Silicon)."),
    TR("FFmpeg kurulu ama başlamıyor ({0}). Yeniden kurun ya da bu bilgisayara uygun bir sürüm kurun (Apple Silicon'da arm64)."));

SS_MSG(err_ffmpeg_missing,
    EN("FFmpeg was not found ('{0}'). It is a free program that Spirula Studio needs to read this file."),
    JA("FFmpeg が見つかりません（'{0}'）。このファイルを読み込むには、無料のプログラム FFmpeg が必要です。"),
    ZH_HANS("找不到 FFmpeg（'{0}'）。Spirula Studio 需要这个免费程序才能读取此文件。"),
    ZH_HANT("找不到 FFmpeg（'{0}'）。Spirula Studio 需要這個免費程式才能讀取此檔案。"),
    KO("FFmpeg을 찾지 못했습니다('{0}'). 이 파일을 읽으려면 무료 프로그램인 FFmpeg이 필요합니다."),
    DE("FFmpeg wurde nicht gefunden ('{0}'). Spirula Studio braucht dieses kostenlose Programm, um diese Datei zu lesen."),
    FR("FFmpeg est introuvable ('{0}'). Spirula Studio a besoin de ce programme gratuit pour lire ce fichier."),
    ES("No se encontró FFmpeg ('{0}'). Spirula Studio necesita este programa gratuito para leer este archivo."),
    PT("O FFmpeg não foi encontrado ('{0}'). O Spirula Studio precisa desse programa gratuito para ler este arquivo."),
    IT("FFmpeg non è stato trovato ('{0}'). Spirula Studio ha bisogno di questo programma gratuito per leggere questo file."),
    NL("FFmpeg is niet gevonden ('{0}'). Spirula Studio heeft dit gratis programma nodig om dit bestand te lezen."),
    RU("FFmpeg не найден ('{0}'). Эта бесплатная программа нужна Spirula Studio, чтобы прочитать этот файл."),
    TR("FFmpeg bulunamadı ('{0}'). Spirula Studio'nun bu dosyayı okumak için bu ücretsiz programa ihtiyacı var."));

SS_MSG(ffmpeg_install_command,
    EN("To install it, open the Terminal app, run this command, then restart Spirula Studio:\n{0}"),
    JA("インストールするには、ターミナルを開いて次のコマンドを実行し、Spirula Studio を再起動してください：\n{0}"),
    ZH_HANS("安装方法：打开“终端”，运行以下命令，然后重新启动 Spirula Studio：\n{0}"),
    ZH_HANT("安裝方法：開啟「終端機」，執行以下命令，然後重新啟動 Spirula Studio：\n{0}"),
    KO("설치하려면 터미널 앱을 열고 다음 명령을 실행한 뒤 Spirula Studio를 다시 시작하세요:\n{0}"),
    DE("Zum Installieren die Terminal-App öffnen, diesen Befehl ausführen und Spirula Studio neu starten:\n{0}"),
    FR("Pour l'installer, ouvrez l'application Terminal, lancez cette commande, puis redémarrez Spirula Studio :\n{0}"),
    ES("Para instalarlo, abre la aplicación Terminal, ejecuta este comando y reinicia Spirula Studio:\n{0}"),
    PT("Para instalá-lo, abra o aplicativo Terminal, execute este comando e reinicie o Spirula Studio:\n{0}"),
    IT("Per installarlo, apra l'app Terminale, esegua questo comando e riavvii Spirula Studio:\n{0}"),
    NL("Open om het te installeren de app Terminal, voer deze opdracht uit en start Spirula Studio opnieuw:\n{0}"),
    RU("Чтобы установить его, откройте приложение «Терминал», выполните эту команду и перезапустите Spirula Studio:\n{0}"),
    TR("Kurmak için Terminal uygulamasını açın, bu komutu çalıştırın ve Spirula Studio'yu yeniden başlatın:\n{0}"));

SS_MSG(ffmpeg_install_homebrew,
    EN("To install it, first install Homebrew from https://brew.sh. Then open the Terminal app, run this command and restart Spirula Studio:\n{0}"),
    JA("インストールするには、まず https://brew.sh から Homebrew を入れます。次にターミナルで次のコマンドを実行し、Spirula Studio を再起動してください：\n{0}"),
    ZH_HANS("安装方法：先从 https://brew.sh 安装 Homebrew，再打开“终端”运行以下命令，然后重新启动 Spirula Studio：\n{0}"),
    ZH_HANT("安裝方法：先從 https://brew.sh 安裝 Homebrew，再開啟「終端機」執行以下命令，然後重新啟動 Spirula Studio：\n{0}"),
    KO("설치하려면 먼저 https://brew.sh 에서 Homebrew를 설치하세요. 그런 다음 터미널 앱에서 다음 명령을 실행하고 Spirula Studio를 다시 시작하세요:\n{0}"),
    DE("Zum Installieren zuerst Homebrew von https://brew.sh installieren. Dann im Terminal diesen Befehl ausführen und Spirula Studio neu starten:\n{0}"),
    FR("Pour l'installer, installez d'abord Homebrew depuis https://brew.sh. Lancez ensuite cette commande dans le Terminal et redémarrez Spirula Studio :\n{0}"),
    ES("Para instalarlo, instala primero Homebrew desde https://brew.sh. Después ejecuta este comando en Terminal y reinicia Spirula Studio:\n{0}"),
    PT("Para instalá-lo, instale primeiro o Homebrew em https://brew.sh. Depois execute este comando no Terminal e reinicie o Spirula Studio:\n{0}"),
    IT("Per installarlo, installi prima Homebrew da https://brew.sh. Poi esegua questo comando nel Terminale e riavvii Spirula Studio:\n{0}"),
    NL("Installeer eerst Homebrew via https://brew.sh. Voer daarna deze opdracht uit in Terminal en start Spirula Studio opnieuw:\n{0}"),
    RU("Сначала установите Homebrew с https://brew.sh. Затем выполните эту команду в «Терминале» и перезапустите Spirula Studio:\n{0}"),
    TR("Kurmak için önce https://brew.sh adresinden Homebrew'u kurun. Sonra Terminal'de bu komutu çalıştırın ve Spirula Studio'yu yeniden başlatın:\n{0}"));

SS_MSG(ffmpeg_install_package,
    EN("Install the FFmpeg package with your system's package manager, then restart Spirula Studio."),
    JA("システムのパッケージマネージャーで FFmpeg パッケージをインストールし、Spirula Studio を再起動してください。"),
    ZH_HANS("请用系统的软件包管理器安装 FFmpeg 软件包，然后重新启动 Spirula Studio。"),
    ZH_HANT("請用系統的套件管理員安裝 FFmpeg 套件，然後重新啟動 Spirula Studio。"),
    KO("시스템의 패키지 관리자로 FFmpeg 패키지를 설치한 뒤 Spirula Studio를 다시 시작하세요."),
    DE("Das Paket FFmpeg mit der Paketverwaltung des Systems installieren und Spirula Studio neu starten."),
    FR("Installez le paquet FFmpeg avec le gestionnaire de paquets du système, puis redémarrez Spirula Studio."),
    ES("Instala el paquete FFmpeg con el gestor de paquetes del sistema y reinicia Spirula Studio."),
    PT("Instale o pacote FFmpeg com o gerenciador de pacotes do sistema e reinicie o Spirula Studio."),
    IT("Installi il pacchetto FFmpeg con il gestore di pacchetti del sistema e riavvii Spirula Studio."),
    NL("Installeer het pakket FFmpeg met het pakketbeheer van het systeem en start Spirula Studio opnieuw."),
    RU("Установите пакет FFmpeg через менеджер пакетов системы и перезапустите Spirula Studio."),
    TR("FFmpeg paketini sisteminizin paket yöneticisiyle kurun ve Spirula Studio'yu yeniden başlatın."));

// {0} is dataset::section_tool_locations.
SS_MSG(ffmpeg_path_in_settings,
    EN("Installed somewhere else? Set its path in the dataset settings, under \"{0}\"."),
    JA("別の場所にある場合は、データセット設定の「{0}」でパスを指定してください。"),
    ZH_HANS("安装在别处？请在数据集设置的“{0}”中指定它的路径。"),
    ZH_HANT("安裝在別處？請在資料集設定的「{0}」中指定它的路徑。"),
    KO("다른 곳에 설치했다면 데이터셋 설정의 \"{0}\"에서 경로를 지정하세요."),
    DE("Anderswo installiert? Den Pfad in den Datensatz-Einstellungen unter \"{0}\" angeben."),
    FR("Installé ailleurs ? Indiquez son chemin dans les réglages du jeu de données, sous « {0} »."),
    ES("¿Está instalado en otro lugar? Indica su ruta en los ajustes del conjunto de datos, en «{0}»."),
    PT("Está instalado em outro lugar? Informe o caminho nas configurações do conjunto de dados, em \"{0}\"."),
    IT("È installato altrove? Ne indichi il percorso nelle impostazioni del dataset, in \"{0}\"."),
    NL("Ergens anders geïnstalleerd? Geef het pad op in de datasetinstellingen, onder \"{0}\"."),
    RU("Установлен в другом месте? Укажите путь к нему в настройках набора данных, в разделе «{0}»."),
    TR("Başka bir yerde mi kurulu? Yolunu veri kümesi ayarlarında, \"{0}\" altında belirtin."));

SS_MSG(ffmpeg_path_flag,
    EN("Installed somewhere else? Pass its path with --ffmpeg."),
    JA("別の場所にある場合は、--ffmpeg でパスを指定してください。"),
    ZH_HANS("安装在别处？请用 --ffmpeg 指定它的路径。"),
    ZH_HANT("安裝在別處？請用 --ffmpeg 指定它的路徑。"),
    KO("다른 곳에 설치했다면 --ffmpeg 로 경로를 지정하세요."),
    DE("Anderswo installiert? Den Pfad mit --ffmpeg angeben."),
    FR("Installé ailleurs ? Indiquez son chemin avec --ffmpeg."),
    ES("¿Está instalado en otro lugar? Indica su ruta con --ffmpeg."),
    PT("Está instalado em outro lugar? Informe o caminho com --ffmpeg."),
    IT("È installato altrove? Ne indichi il percorso con --ffmpeg."),
    NL("Ergens anders geïnstalleerd? Geef het pad op met --ffmpeg."),
    RU("Установлен в другом месте? Укажите путь к нему через --ffmpeg."),
    TR("Başka bir yerde mi kurulu? Yolunu --ffmpeg ile verin."));

SS_MSG(ffmpeg_details,
    EN("Details: {0}"),
    JA("詳細: {0}"),
    ZH_HANS("详细信息：{0}"),
    ZH_HANT("詳細資訊：{0}"),
    KO("자세한 내용: {0}"),
    DE("Einzelheiten: {0}"),
    FR("Détails : {0}"),
    ES("Detalles: {0}"),
    PT("Detalhes: {0}"),
    IT("Dettagli: {0}"),
    NL("Details: {0}"),
    RU("Подробности: {0}"),
    TR("Ayrıntılar: {0}"));

SS_MSG(err_ffmpeg_read,
    EN("FFmpeg could not read this video: {0}"),
    JA("FFmpeg がこの動画を読み込めませんでした: {0}"),
    ZH_HANS("FFmpeg 无法读取这个视频：{0}"),
    ZH_HANT("FFmpeg 無法讀取這個影片：{0}"),
    KO("FFmpeg이 이 동영상을 읽지 못했습니다: {0}"),
    DE("FFmpeg konnte dieses Video nicht lesen: {0}"),
    FR("FFmpeg n'a pas pu lire cette vidéo : {0}"),
    ES("FFmpeg no pudo leer este vídeo: {0}"),
    PT("O FFmpeg não conseguiu ler este vídeo: {0}"),
    IT("FFmpeg non è riuscito a leggere questo video: {0}"),
    NL("FFmpeg kon deze video niet lezen: {0}"),
    RU("FFmpeg не смог прочитать это видео: {0}"),
    TR("FFmpeg bu videoyu okuyamadı: {0}"));

SS_MSG(err_ffmpeg_split_failed,
    EN("FFmpeg could not split the tracks (see the log)."),
    JA("FFmpeg がトラックを分割できませんでした（ログを参照）。"),
    ZH_HANS("FFmpeg 无法拆分轨道（详见日志）。"),
    ZH_HANT("FFmpeg 無法拆分軌道（詳見記錄）。"),
    KO("FFmpeg 이 트랙을 나누지 못했습니다(로그 참고)."),
    DE("FFmpeg konnte die Spuren nicht trennen (siehe Protokoll)."),
    FR("FFmpeg n'a pas pu séparer les pistes (voir le journal)."),
    ES("FFmpeg no pudo separar las pistas (mira el registro)."),
    PT("O FFmpeg não conseguiu separar as trilhas (veja o registro)."),
    IT("FFmpeg non è riuscito a separare le tracce (veda il registro)."),
    NL("FFmpeg kon de sporen niet splitsen (zie het logboek)."),
    RU("FFmpeg не смог разделить дорожки (см. журнал)."),
    TR("FFmpeg izleri ayıramadı (günlüğe bakın)."));

SS_MSG(err_video_gpu_lost,
    EN("The GPU stopped while extracting frames. Turn on \"Extract frames with "
       "FFmpeg\" in Advanced (--decoder ffmpeg), or update the graphics driver."),
    JA("切り出し中に GPU が停止しました。詳細設定の「フレームの切り出しに FFmpeg "
       "を使う」（--decoder ffmpeg）か、ドライバの更新を試してください。"),
    ZH_HANS("从视频抽取帧时 GPU 停止了响应。请在高级设置中打开“用 FFmpeg 抽取帧”"
            "（--decoder ffmpeg），或更新显卡驱动。"),
    ZH_HANT("從影片抽取影格時 GPU 停止了回應。請在進階設定中開啟「用 FFmpeg 抽取影"
            "格」（--decoder ffmpeg），或更新顯示卡驅動程式。"),
    KO("동영상에서 프레임을 추출하는 중에 GPU가 멈췄습니다. 고급에서 ‘FFmpeg으로 "
       "프레임 추출’을 켜거나(--decoder ffmpeg) 그래픽 드라이버를 업데이트하세요."),
    DE("Die GPU blieb beim Extrahieren stehen. Unter Erweitert „Bilder mit "
       "FFmpeg extrahieren“ (--decoder ffmpeg) einschalten oder den Treiber "
       "aktualisieren."),
    FR("Le GPU s'est arrêté pendant l'extraction. Activez « Extraire les images "
       "avec FFmpeg » dans Avancé (--decoder ffmpeg), ou mettez à jour le pilote."),
    ES("La GPU se detuvo al extraer los fotogramas del vídeo. Activa «Extraer los "
       "fotogramas con FFmpeg» en Avanzado (--decoder ffmpeg) o actualiza el "
       "controlador gráfico."),
    PT("A GPU parou ao extrair os quadros do vídeo. Ative “Extrair os quadros com "
       "FFmpeg” em Avançado (--decoder ffmpeg) ou atualize o driver gráfico."),
    IT("La GPU si è fermata durante l'estrazione dei fotogrammi dal video. Attiva "
       "«Estrarre i fotogrammi con FFmpeg» in Avanzate (--decoder ffmpeg), oppure "
       "aggiorna il driver grafico."),
    NL("De GPU is gestopt tijdens het uithalen. Zet ‘Beelden met FFmpeg uithalen’ "
       "aan bij Geavanceerd (--decoder ffmpeg), of werk het stuurprogramma bij."),
    RU("GPU остановился при извлечении кадров из видео. Включите «Извлекать кадры "
       "через FFmpeg» в расширенных настройках (--decoder ffmpeg) или обновите "
       "графический драйвер."),
    TR("Videodan kareler çıkarılırken GPU durdu. Gelişmiş’te “Kareleri FFmpeg ile "
       "çıkar” seçeneğini açın (--decoder ffmpeg) veya grafik sürücüsünü "
       "güncelleyin."));

SS_MSG(vk_layer_turned_off,
    EN("Turned off the Vulkan layer of {0}, which is known to crash this app. Set "
       "SS_VK_KEEP_LAYERS=1 to keep it."),
    JA("{0} の Vulkan レイヤーを無効にしました。このアプリをクラッシュさせることが"
       "分かっています。残すには SS_VK_KEEP_LAYERS=1 を設定してください。"),
    ZH_HANS("已关闭 {0} 的 Vulkan 层，已知它会使本应用崩溃。如需保留，请设置 "
            "SS_VK_KEEP_LAYERS=1。"),
    ZH_HANT("已關閉 {0} 的 Vulkan 層，已知它會使本應用程式當機。如需保留，請設定 "
            "SS_VK_KEEP_LAYERS=1。"),
    KO("{0}의 Vulkan 레이어를 껐습니다. 이 앱을 충돌시키는 것으로 알려져 있습니다. "
       "유지하려면 SS_VK_KEEP_LAYERS=1 을 설정하세요."),
    DE("Die Vulkan-Ebene von {0} wurde abgeschaltet; sie bringt diese App "
       "bekanntermaßen zum Absturz. Mit SS_VK_KEEP_LAYERS=1 bleibt sie an."),
    FR("La couche Vulkan de {0} a été désactivée : elle fait planter cette "
       "application. Définissez SS_VK_KEEP_LAYERS=1 pour la garder."),
    ES("Se desactivó la capa Vulkan de {0}, que hace fallar esta aplicación. "
       "Define SS_VK_KEEP_LAYERS=1 para mantenerla."),
    PT("A camada Vulkan de {0} foi desativada: ela faz este app travar. Defina "
       "SS_VK_KEEP_LAYERS=1 para mantê-la."),
    IT("Il layer Vulkan di {0} è stato disattivato: fa andare in crash questa "
       "app. Imposta SS_VK_KEEP_LAYERS=1 per tenerlo."),
    NL("De Vulkan-laag van {0} is uitgezet: die laat deze app vastlopen. Zet "
       "SS_VK_KEEP_LAYERS=1 om hem te houden."),
    RU("Слой Vulkan программы {0} отключён: известно, что он роняет это "
       "приложение. Чтобы оставить его, задайте SS_VK_KEEP_LAYERS=1."),
    TR("{0} uygulamasının Vulkan katmanı kapatıldı: bu uygulamayı çökerttiği "
       "biliniyor. Açık kalması için SS_VK_KEEP_LAYERS=1 ayarlayın."));

SS_MSG(err_ffmpeg_extract_failed,
    EN("FFmpeg could not extract the frames (see the log)."),
    JA("FFmpeg がフレームを取り出せませんでした（ログを参照）。"),
    ZH_HANS("FFmpeg 无法提取帧（详见日志）。"),
    ZH_HANT("FFmpeg 無法擷取影格（詳見記錄）。"),
    KO("FFmpeg 이 프레임을 뽑아내지 못했습니다(로그 참고)."),
    DE("FFmpeg konnte die Einzelbilder nicht entnehmen (siehe Protokoll)."),
    FR("FFmpeg n'a pas pu extraire les images (voir le journal)."),
    ES("FFmpeg no pudo extraer los fotogramas (mira el registro)."),
    PT("O FFmpeg não conseguiu extrair os quadros (veja o registro)."),
    IT("FFmpeg non è riuscito a estrarre i fotogrammi (veda il registro)."),
    NL("FFmpeg kon de beelden niet uitpakken (zie het logboek)."),
    RU("FFmpeg не смог извлечь кадры (см. журнал)."),
    TR("FFmpeg kareleri çıkaramadı (günlüğe bakın)."));

SS_MSG(err_not_a_folder,
    EN("Not a folder: {0}"),
    JA("フォルダーではありません: {0}"),
    ZH_HANS("不是文件夹：{0}"),
    ZH_HANT("不是資料夾：{0}"),
    KO("폴더가 아닙니다: {0}"),
    DE("Kein Ordner: {0}"),
    FR("Ce n'est pas un dossier : {0}"),
    ES("No es una carpeta: {0}"),
    PT("Não é uma pasta: {0}"),
    IT("Non è una cartella: {0}"),
    NL("Geen map: {0}"),
    RU("Это не папка: {0}"),
    TR("Klasör değil: {0}"));

SS_MSG(err_no_photos_in,
    EN("There are no photos in {0}."),
    JA("{0} に写真がありません。"),
    ZH_HANS("{0} 中没有照片。"),
    ZH_HANT("{0} 中沒有照片。"),
    KO("{0} 에 사진이 없습니다."),
    DE("In {0} sind keine Fotos."),
    FR("Il n'y a aucune photo dans {0}."),
    ES("No hay fotos en {0}."),
    PT("Não há fotos em {0}."),
    IT("In {0} non ci sono foto."),
    NL("Er staan geen foto's in {0}."),
    RU("В {0} нет фотографий."),
    TR("{0} içinde fotoğraf yok."));

SS_MSG(err_no_masks_in,
    EN("There are no masks in {0}."),
    JA("{0} にマスクがありません。"),
    ZH_HANS("{0} 中没有掩码。"),
    ZH_HANT("{0} 中沒有遮罩。"),
    KO("{0} 에 마스크가 없습니다."),
    DE("In {0} sind keine Masken."),
    FR("Il n'y a aucun masque dans {0}."),
    ES("No hay máscaras en {0}."),
    PT("Não há máscaras em {0}."),
    IT("In {0} non ci sono maschere."),
    NL("Er staan geen maskers in {0}."),
    RU("В {0} нет масок."),
    TR("{0} içinde maske yok."));

SS_MSG(err_copy_failed,
    EN("{0} could not be put into {1} ({2})."),
    JA("{0} を {1} に入れられませんでした（{2}）。"),
    ZH_HANS("无法把 {0} 放入 {1}（{2}）。"),
    ZH_HANT("無法把 {0} 放入 {1}（{2}）。"),
    KO("{0} 을(를) {1} 에 넣지 못했습니다({2})."),
    DE("{0} konnte nicht nach {1} gebracht werden ({2})."),
    FR("{0} n'a pas pu être placé dans {1} ({2})."),
    ES("No se pudo poner {0} en {1} ({2})."),
    PT("Não foi possível colocar {0} em {1} ({2})."),
    IT("Non è stato possibile mettere {0} in {1} ({2})."),
    NL("{0} kon niet in {1} gezet worden ({2})."),
    RU("Не удалось поместить {0} в {1} ({2})."),
    TR("{0}, {1} içine konulamadı ({2})."));

SS_MSG(err_no_images_to_mask,
    EN("There are no images to mask."),
    JA("マスクする画像がありません。"),
    ZH_HANS("没有可遮罩的图像。"),
    ZH_HANT("沒有可遮罩的影像。"),
    KO("마스크할 이미지가 없습니다."),
    DE("Es gibt keine Bilder zum Maskieren."),
    FR("Il n'y a aucune image à masquer."),
    ES("No hay imágenes que enmascarar."),
    PT("Não há imagens para mascarar."),
    IT("Non ci sono immagini da mascherare."),
    NL("Er zijn geen beelden om te maskeren."),
    RU("Маскировать нечего."),
    TR("Maskelenecek görüntü yok."));

SS_MSG(err_masking_failed_on,
    EN("Masking failed on {0}: {1}"),
    JA("{0} のマスクに失敗しました: {1}"),
    ZH_HANS("对 {0} 的遮罩失败：{1}"),
    ZH_HANT("對 {0} 的遮罩失敗：{1}"),
    KO("{0} 의 마스크에 실패했습니다: {1}"),
    DE("Das Maskieren von {0} ist fehlgeschlagen: {1}"),
    FR("Le masquage de {0} a échoué : {1}"),
    ES("Falló el enmascarado de {0}: {1}"),
    PT("A máscara de {0} falhou: {1}"),
    IT("La mascheratura di {0} non è riuscita: {1}"),
    NL("Het maskeren van {0} is mislukt: {1}"),
    RU("Не удалось замаскировать {0}: {1}"),
    TR("{0} maskelenemedi: {1}"));

SS_MSG(err_mask_model_not_downloaded,
    EN("The masking model has not been downloaded yet. Get it under the masking "
       "options -- it is a one-time download -- and start the run again."),
    JA("マスク用のモデルがまだダウンロードされていません。マスクの設定から取得して"
       "ください。ダウンロードは初回だけです。そのうえで、もう一度実行してください。"),
    ZH_HANS("遮罩用的模型还没有下载。请在遮罩选项里获取它，只需下载一次，"
            "然后重新开始运行。"),
    ZH_HANT("遮罩用的模型還沒有下載。請在遮罩選項裡取得它，只需下載一次，"
            "然後重新開始執行。"),
    KO("마스킹에 쓸 모델을 아직 내려받지 않았습니다. 마스크 설정에서 받으세요. "
       "내려받기는 한 번뿐입니다. 그런 다음 다시 실행하세요."),
    DE("Das Maskierungsmodell ist noch nicht heruntergeladen. Holen Sie es "
       "unter den Maskierungsoptionen -- einmalig -- und starten Sie den Lauf "
       "erneut."),
    FR("Le modèle de masquage n'est pas encore téléchargé. Obtenez-le dans les "
       "options de masquage -- c'est un téléchargement unique -- puis relancez "
       "le traitement."),
    ES("El modelo de enmascarado todavía no está descargado. Obténgalo en las "
       "opciones de enmascarado -- es una descarga única -- y vuelva a iniciar "
       "la ejecución."),
    PT("O modelo de máscara ainda não foi baixado. Obtenha-o nas opções de "
       "máscara -- é um download único -- e inicie a execução de novo."),
    IT("Il modello per le maschere non è ancora stato scaricato. Lo ottenga "
       "dalle opzioni delle maschere -- si scarica una volta sola -- e avvii di "
       "nuovo l'elaborazione."),
    NL("Het maskeermodel is nog niet gedownload. Haal het op bij de "
       "maskeeropties -- eenmalig -- en start de verwerking opnieuw."),
    RU("Модель для масок ещё не загружена. Получите её в настройках масок -- "
       "загрузка нужна только один раз -- и запустите обработку снова."),
    TR("Maskeleme modeli henüz indirilmedi. Maskeleme seçeneklerinden getirin "
       "-- bir kez indirilir -- ve işlemi yeniden başlatın."));

SS_MSG(err_geometry_model_not_downloaded,
    EN("The geometry model has not been downloaded yet. Get it under the depth "
       "and normal options -- it is a one-time download -- and try again."),
    JA("ジオメトリのモデルがまだダウンロードされていません。深度と法線の設定から"
       "取得してください。ダウンロードは初回だけです。そのうえで、もう一度お試し"
       "ください。"),
    ZH_HANS("几何模型还没有下载。请在深度与法线选项里获取它，只需下载一次，"
            "然后再试一次。"),
    ZH_HANT("幾何模型還沒有下載。請在深度與法線選項裡取得它，只需下載一次，"
            "然後再試一次。"),
    KO("기하 모델을 아직 내려받지 않았습니다. 깊이와 법선 설정에서 받으세요. "
       "내려받기는 한 번뿐입니다. 그런 다음 다시 시도하세요."),
    DE("Das Geometriemodell ist noch nicht heruntergeladen. Holen Sie es unter "
       "den Tiefen- und Normalenoptionen -- einmalig -- und versuchen Sie es "
       "erneut."),
    FR("Le modèle de géométrie n'est pas encore téléchargé. Obtenez-le dans les "
       "options de profondeur et de normales -- c'est un téléchargement "
       "unique -- puis réessayez."),
    ES("El modelo de geometría todavía no está descargado. Obténgalo en las "
       "opciones de profundidad y normales -- es una descarga única -- e "
       "inténtelo de nuevo."),
    PT("O modelo de geometria ainda não foi baixado. Obtenha-o nas opções de "
       "profundidade e normais -- é um download único -- e tente de novo."),
    IT("Il modello di geometria non è ancora stato scaricato. Lo ottenga dalle "
       "opzioni di profondità e normali -- si scarica una volta sola -- e "
       "riprovi."),
    NL("Het geometriemodel is nog niet gedownload. Haal het op bij de opties "
       "voor diepte en normalen -- eenmalig -- en probeer het opnieuw."),
    RU("Модель геометрии ещё не загружена. Получите её в настройках глубины и "
       "нормалей -- загрузка нужна только один раз -- и попробуйте снова."),
    TR("Geometri modeli henüz indirilmedi. Derinlik ve normal seçeneklerinden "
       "getirin -- bir kez indirilir -- ve yeniden deneyin."));

SS_MSG(err_no_builtin_segmentation,
    EN("This build has no built-in segmentation (-DSS_BUILD_SAM=OFF)."),
    JA("このビルドには内蔵のセグメンテーションがありません（-DSS_BUILD_SAM=OFF）。"),
    ZH_HANS("本版本没有内置分割（-DSS_BUILD_SAM=OFF）。"),
    ZH_HANT("本版本沒有內建分割（-DSS_BUILD_SAM=OFF）。"),
    KO("이 빌드에는 내장 분할이 없습니다(-DSS_BUILD_SAM=OFF)."),
    DE("Dieser Build hat keine eingebaute Segmentierung (-DSS_BUILD_SAM=OFF)."),
    FR("Cette version n'a pas de segmentation intégrée (-DSS_BUILD_SAM=OFF)."),
    ES("Esta compilación no tiene segmentación integrada (-DSS_BUILD_SAM=OFF)."),
    PT("Esta compilação não tem segmentação embutida (-DSS_BUILD_SAM=OFF)."),
    IT("Questa build non ha la segmentazione integrata (-DSS_BUILD_SAM=OFF)."),
    NL("Deze build heeft geen ingebouwde segmentatie (-DSS_BUILD_SAM=OFF)."),
    RU("В этой сборке нет встроенной сегментации (-DSS_BUILD_SAM=OFF)."),
    TR("Bu derlemede yerleşik bölütleme yok (-DSS_BUILD_SAM=OFF)."));

SS_MSG(err_no_model_selected,
    EN("No model is selected -- download one first."),
    JA("モデルが選ばれていません。まずダウンロードしてください。"),
    ZH_HANS("没有选择模型 —— 请先下载一个。"),
    ZH_HANT("沒有選擇模型 —— 請先下載一個。"),
    KO("모델이 선택되지 않았습니다 -- 먼저 내려받으세요."),
    DE("Es ist kein Modell gewählt -- laden Sie zuerst eines herunter."),
    FR("Aucun modèle n'est choisi -- téléchargez-en un d'abord."),
    ES("No hay ningún modelo elegido: descarga uno primero."),
    PT("Nenhum modelo está escolhido -- baixe um primeiro."),
    IT("Non è scelto alcun modello -- ne scarichi prima uno."),
    NL("Er is geen model gekozen -- download er eerst een."),
    RU("Модель не выбрана -- сначала загрузите её."),
    TR("Seçili model yok -- önce bir tane indirin."));

SS_MSG(err_prompt_matched_nothing,
    EN("Nothing on this frame matched the prompt."),
    JA("このフレームにはプロンプトに合うものがありませんでした。"),
    ZH_HANS("这一帧上没有与提示词匹配的内容。"),
    ZH_HANT("這一格上沒有與提示詞相符的內容。"),
    KO("이 프레임에서 프롬프트에 맞는 것이 없습니다."),
    DE("Auf diesem Bild passte nichts zum Prompt."),
    FR("Rien sur cette image ne correspond à la consigne."),
    ES("Nada de este fotograma coincidió con la indicación."),
    PT("Nada neste quadro correspondeu ao comando."),
    IT("In questo fotogramma nulla corrisponde al prompt."),
    NL("Niets op dit beeld kwam overeen met de prompt."),
    RU("На этом кадре ничего не подошло под запрос."),
    TR("Bu karede isteme uyan bir şey çıkmadı."));

SS_MSG(err_clicks_matched_nothing,
    EN("The clicks on this frame did not select anything."),
    JA("このフレームでのクリックは何も選びませんでした。"),
    ZH_HANS("这一帧上的点击没有选中任何东西。"),
    ZH_HANT("這一格上的點選沒有選中任何東西。"),
    KO("이 프레임에서 한 클릭이 아무것도 고르지 못했습니다."),
    DE("Die Klicks auf diesem Bild haben nichts ausgewählt."),
    FR("Les clics sur cette image n'ont rien sélectionné."),
    ES("Los clics en este fotograma no seleccionaron nada."),
    PT("Os cliques neste quadro não selecionaram nada."),
    IT("I clic su questo fotogramma non hanno selezionato nulla."),
    NL("De klikken op dit beeld hebben niets geselecteerd."),
    RU("Щелчки на этом кадре ничего не выделили."),
    TR("Bu karedeki tıklamalar hiçbir şey seçmedi."));

SS_MSG(err_preview_unavailable,
    EN("The preview renderer is unavailable (OpenGL 3.2 is required)."),
    JA("プレビューの描画が使えません（OpenGL 3.2 が必要です）。"),
    ZH_HANS("预览渲染器不可用（需要 OpenGL 3.2）。"),
    ZH_HANT("預覽算繪器不可用（需要 OpenGL 3.2）。"),
    KO("미리보기 렌더러를 쓸 수 없습니다(OpenGL 3.2 필요)."),
    DE("Die Vorschau-Darstellung steht nicht zur Verfügung (OpenGL 3.2 wird "
       "gebraucht)."),
    FR("Le rendu d'aperçu n'est pas disponible (OpenGL 3.2 est requis)."),
    ES("El renderizador de vista previa no está disponible (hace falta OpenGL "
       "3.2)."),
    PT("O renderizador de pré-visualização não está disponível (é preciso "
       "OpenGL 3.2)."),
    IT("Il rendering dell'anteprima non è disponibile (serve OpenGL 3.2)."),
    NL("De voorbeeldweergave is niet beschikbaar (OpenGL 3.2 is vereist)."),
    RU("Просмотр недоступен (нужен OpenGL 3.2)."),
    TR("Önizleme işleyicisi kullanılamıyor (OpenGL 3.2 gerekiyor)."));

SS_MSG(err_unknown_preset,
    EN("Unknown preset: {0}"),
    JA("知らないプリセットです: {0}"),
    ZH_HANS("未知的预设：{0}"),
    ZH_HANT("未知的預設：{0}"),
    KO("모르는 프리셋입니다: {0}"),
    DE("Unbekannte Voreinstellung: {0}"),
    FR("Préréglage inconnu : {0}"),
    ES("Ajuste preestablecido desconocido: {0}"),
    PT("Predefinição desconhecida: {0}"),
    IT("Preimpostazione sconosciuta: {0}"),
    NL("Onbekende voorinstelling: {0}"),
    RU("Неизвестная предустановка: {0}"),
    TR("Bilinmeyen ön ayar: {0}"));

SS_MSG(err_bad_flag_value,
    EN("{0}: '{1}' is not a value this accepts."),
    JA("{0}: '{1}' は受け付けられない値です。"),
    ZH_HANS("{0}：'{1}' 不是可接受的值。"),
    ZH_HANT("{0}：'{1}' 不是可接受的值。"),
    KO("{0}: '{1}' 은(는) 받을 수 없는 값입니다."),
    DE("{0}: '{1}' ist kein Wert, den das annimmt."),
    FR("{0} : « {1} » n'est pas une valeur acceptée."),
    ES("{0}: «{1}» no es un valor admitido."),
    PT("{0}: '{1}' não é um valor aceito."),
    IT("{0}: '{1}' non è un valore accettato."),
    NL("{0}: '{1}' is geen waarde die hier kan."),
    RU("{0}: «{1}» -- недопустимое значение."),
    TR("{0}: '{1}' kabul edilen bir değer değil."));

SS_MSG(err_glfw_init,
    EN("GLFW could not start. Is a display available?"),
    JA("GLFW を起動できませんでした。ディスプレイはありますか。"),
    ZH_HANS("GLFW 无法启动。是否有可用的显示设备？"),
    ZH_HANT("GLFW 無法啟動。是否有可用的顯示裝置？"),
    KO("GLFW 를 시작하지 못했습니다. 디스플레이가 있습니까?"),
    DE("GLFW konnte nicht starten. Gibt es eine Anzeige?"),
    FR("GLFW n'a pas pu démarrer. Y a-t-il un affichage ?"),
    ES("GLFW no pudo arrancar. ¿Hay alguna pantalla disponible?"),
    PT("O GLFW não conseguiu iniciar. Há algum monitor disponível?"),
    IT("GLFW non è riuscito ad avviarsi. C'è uno schermo disponibile?"),
    NL("GLFW kon niet starten. Is er een scherm beschikbaar?"),
    RU("GLFW не запустился. Есть ли доступный дисплей?"),
    TR("GLFW başlatılamadı. Kullanılabilir bir ekran var mı?"));

SS_MSG(err_window_create,
    EN("The window or the GL context could not be created."),
    JA("ウィンドウまたは GL コンテキストを作成できませんでした。"),
    ZH_HANS("无法创建窗口或 GL 上下文。"),
    ZH_HANT("無法建立視窗或 GL 內容。"),
    KO("창이나 GL 컨텍스트를 만들지 못했습니다."),
    DE("Das Fenster oder der GL-Kontext ließ sich nicht anlegen."),
    FR("La fenêtre ou le contexte GL n'a pas pu être créé."),
    ES("No se pudo crear la ventana o el contexto de GL."),
    PT("Não foi possível criar a janela ou o contexto GL."),
    IT("Non è stato possibile creare la finestra o il contesto GL."),
    NL("Het venster of de GL-context kon niet gemaakt worden."),
    RU("Не удалось создать окно или контекст GL."),
    TR("Pencere ya da GL bağlamı oluşturulamadı."));

SS_MSG(warn_font_unreadable,
    EN("{0} could not be read."),
    JA("{0} を読めませんでした。"),
    ZH_HANS("无法读取 {0}。"),
    ZH_HANT("無法讀取 {0}。"),
    KO("{0} 을(를) 읽지 못했습니다."),
    DE("{0} konnte nicht gelesen werden."),
    FR("{0} n'a pas pu être lu."),
    ES("No se pudo leer {0}."),
    PT("Não foi possível ler {0}."),
    IT("Non è stato possibile leggere {0}."),
    NL("{0} kon niet gelezen worden."),
    RU("Не удалось прочитать {0}."),
    TR("{0} okunamadı."));

SS_MSG(err_no_sfm_module,
    EN("This build has no structure-from-motion module (-DSS_BUILD_SFM=OFF); "
       "use COLMAP instead."),
    JA("このビルドには Structure from Motion のモジュールがありません"
       "（-DSS_BUILD_SFM=OFF）。代わりに COLMAP を使ってください。"),
    ZH_HANS("本版本没有运动恢复结构模块（-DSS_BUILD_SFM=OFF），请改用 COLMAP。"),
    ZH_HANT("本版本沒有運動恢復結構模組（-DSS_BUILD_SFM=OFF），請改用 COLMAP。"),
    KO("이 빌드에는 Structure from Motion 모듈이 없습니다(-DSS_BUILD_SFM=OFF). "
       "대신 COLMAP 을 쓰세요."),
    DE("Dieser Build hat kein Structure-from-Motion-Modul "
       "(-DSS_BUILD_SFM=OFF); verwenden Sie stattdessen COLMAP."),
    FR("Cette version n'a pas de module structure-from-motion "
       "(-DSS_BUILD_SFM=OFF) ; utilisez COLMAP à la place."),
    ES("Esta compilación no tiene módulo de structure-from-motion "
       "(-DSS_BUILD_SFM=OFF); usa COLMAP en su lugar."),
    PT("Esta compilação não tem módulo de structure-from-motion "
       "(-DSS_BUILD_SFM=OFF); use o COLMAP no lugar."),
    IT("Questa build non ha il modulo structure-from-motion "
       "(-DSS_BUILD_SFM=OFF); usi COLMAP al suo posto."),
    NL("Deze build heeft geen structure-from-motion-module "
       "(-DSS_BUILD_SFM=OFF); gebruik in plaats daarvan COLMAP."),
    RU("В этой сборке нет модуля structure-from-motion (-DSS_BUILD_SFM=OFF); "
       "используйте COLMAP."),
    TR("Bu derlemede structure-from-motion modülü yok (-DSS_BUILD_SFM=OFF); "
       "bunun yerine COLMAP kullanın."));

SS_MSG(err_no_exe_path,
    EN("This program could not work out its own path, so it cannot run the "
       "reconstruction step."),
    JA("このプログラムは自分自身のパスを特定できなかったため、再構成の段階を"
       "実行できません。"),
    ZH_HANS("本程序无法确定自身路径，因而无法运行重建步骤。"),
    ZH_HANT("本程式無法確定自身路徑，因而無法執行重建步驟。"),
    KO("이 프로그램이 자신의 경로를 알아내지 못해 재구성 단계를 실행할 수 없습니다."),
    DE("Dieses Programm konnte seinen eigenen Pfad nicht ermitteln und kann den "
       "Rekonstruktionsschritt daher nicht ausführen."),
    FR("Ce programme n'a pas pu déterminer son propre chemin, il ne peut donc "
       "pas lancer l'étape de reconstruction."),
    ES("Este programa no pudo averiguar su propia ruta, así que no puede "
       "ejecutar el paso de reconstrucción."),
    PT("Este programa não conseguiu descobrir o próprio caminho, então não pode "
       "executar a etapa de reconstrução."),
    IT("Questo programma non è riuscito a determinare il proprio percorso, "
       "quindi non può eseguire la fase di ricostruzione."),
    NL("Dit programma kon zijn eigen pad niet bepalen en kan de "
       "reconstructiestap daarom niet uitvoeren."),
    RU("Программа не смогла определить собственный путь, поэтому не может "
       "выполнить этап реконструкции."),
    TR("Bu program kendi yolunu belirleyemedi, bu yüzden yeniden oluşturma "
       "adımını çalıştıramıyor."));

SS_MSG(stage_geometry,
    EN("Estimating depth and normals"),
    JA("深度と法線を推定しています"),
    ZH_HANS("正在估计深度与法线"),
    ZH_HANT("正在估計深度與法線"),
    KO("깊이와 법선을 추정하는 중"),
    DE("Tiefe und Normalen werden geschätzt"),
    FR("Estimation de la profondeur et des normales"),
    ES("Estimando profundidad y normales"),
    PT("A estimar profundidade e normais"),
    IT("Stima di profondità e normali"),
    NL("Diepte en normalen worden geschat"),
    RU("Оценка глубины и нормалей"),
    TR("Derinlik ve normaller kestiriliyor"));

SS_MSG(sfm_settings_changed,
    EN("the settings have moved since the reconstruction in the output folder "
       "was built ({0}); building it again"),
    JA("出力フォルダの再構成結果を作ったときから設定が変わっています（{0}）。"
       "作り直します"),
    ZH_HANS("自输出文件夹里的重建结果做好之后，设置已经变了（{0}），将重新重建"),
    ZH_HANT("自輸出資料夾裡的重建結果做好之後，設定已經變了（{0}），將重新重建"),
    KO("출력 폴더의 재구성 결과를 만든 뒤로 설정이 바뀌었습니다({0}). 다시 "
       "만듭니다"),
    DE("die Einstellungen haben sich geändert, seit die Rekonstruktion im "
       "Ausgabeordner gebaut wurde ({0}); sie wird neu gebaut"),
    FR("les réglages ont changé depuis la construction de la reconstruction du "
       "dossier de sortie ({0}) ; elle est refaite"),
    ES("los ajustes han cambiado desde que se construyó la reconstrucción de "
       "la carpeta de salida ({0}); se rehace"),
    PT("as definições mudaram desde que a reconstrução da pasta de saída foi "
       "construída ({0}); vai ser refeita"),
    IT("le impostazioni sono cambiate da quando è stata costruita la "
       "ricostruzione nella cartella di uscita ({0}); viene rifatta"),
    NL("de instellingen zijn veranderd sinds de reconstructie in de uitvoermap "
       "is gebouwd ({0}); die wordt opnieuw gemaakt"),
    RU("настройки изменились с тех пор, как была построена реконструкция в "
       "папке вывода ({0}); она строится заново"),
    TR("çıktı klasöründeki yeniden kurma yapıldığından beri ayarlar değişti "
       "({0}); yeniden kuruluyor"));

SS_MSG(frames_settings_changed,
    EN("the frames in the output folder were extracted with other settings "
       "({0}); extracting them again"),
    JA("出力フォルダのフレームは別の設定で切り出されています（{0}）。"
       "切り出し直します"),
    ZH_HANS("输出文件夹里的帧是用别的设置抽取的（{0}），将重新抽取"),
    ZH_HANT("輸出資料夾裡的影格是用別的設定擷取的（{0}），將重新擷取"),
    KO("출력 폴더의 프레임은 다른 설정으로 뽑은 것입니다({0}). 다시 뽑습니다"),
    DE("die Bilder im Ausgabeordner wurden mit anderen Einstellungen "
       "herausgeholt ({0}); sie werden neu herausgeholt"),
    FR("les images du dossier de sortie ont été extraites avec d'autres "
       "réglages ({0}) ; elles sont extraites de nouveau"),
    ES("los fotogramas de la carpeta de salida se extrajeron con otros ajustes "
       "({0}); se extraen de nuevo"),
    PT("os fotogramas da pasta de saída foram extraídos com outras definições "
       "({0}); vão ser extraídos de novo"),
    IT("i fotogrammi nella cartella di uscita sono stati estratti con altre "
       "impostazioni ({0}); vengono estratti di nuovo"),
    NL("de beelden in de uitvoermap zijn met andere instellingen uitgehaald "
       "({0}); ze worden opnieuw uitgehaald"),
    RU("кадры в папке вывода были извлечены с другими настройками ({0}); "
       "они извлекаются заново"),
    TR("çıktı klasöründeki kareler başka ayarlarla çıkarılmış ({0}); yeniden "
       "çıkarılıyor"));

SS_MSG(sfm_reusing_model,
    EN("{0} already holds a reconstruction; keeping it and only adding to it "
       "(tick \"Reconstruct again\" to replace it)"),
    JA("{0} にはすでに再構成結果があります。それを残し、上に足すだけにします"
       "（置き換えるには「再構成をやり直す」を有効にしてください）"),
    ZH_HANS("{0} 中已有一份重建结果，将保留它并只在其上追加（要替换请勾选"
            "“重新重建”）"),
    ZH_HANT("{0} 中已有一份重建結果，將保留它並只在其上追加（要取代請勾選"
            "「重新重建」）"),
    KO("{0} 에 이미 재구성 결과가 있어 그대로 두고 위에 더하기만 합니다"
       "(바꾸려면 \"다시 재구성\" 을 켜세요)"),
    DE("{0} enthält bereits eine Rekonstruktion; sie bleibt und es wird nur "
       "ergänzt (\"Neu rekonstruieren\" ersetzt sie)"),
    FR("{0} contient déjà une reconstruction ; elle est conservée et seulement "
       "complétée (cochez « Reconstruire à nouveau » pour la remplacer)"),
    ES("{0} ya contiene una reconstrucción; se conserva y solo se le añade "
       "(marque «Reconstruir de nuevo» para sustituirla)"),
    PT("{0} já contém uma reconstrução; fica e apenas se lhe acrescenta "
       "(marque \"Reconstruir de novo\" para a substituir)"),
    IT("{0} contiene già una ricostruzione; resta e le si aggiunge soltanto "
       "(spunta \"Ricostruisci di nuovo\" per sostituirla)"),
    NL("{0} bevat al een reconstructie; die blijft en er wordt alleen aan "
       "toegevoegd (vink \"Opnieuw reconstrueren\" aan om hem te vervangen)"),
    RU("В {0} уже есть реконструкция; она сохраняется, к ней только добавляется "
       "(чтобы заменить, включите «Реконструировать заново»)"),
    TR("{0} zaten bir yeniden kurma içeriyor; korunur ve yalnızca üzerine eklenir "
       "(değiştirmek için \"Yeniden kur\" seçeneğini işaretleyin)"));

// What the plan decided for a step a run is about to reach (app/gui/
// DatasetPlan.h). {0}, where there is one, is the settings that moved.
SS_MSG(plan_frames_kept,
    EN("the frames in the output folder were extracted with other settings "
       "({0}); keeping them, as asked"),
    JA("出力フォルダのフレームは別の設定で切り出されています（{0}）。"
       "指示どおりそのまま使います"),
    ZH_HANS("输出文件夹里的帧是用别的设置抽取的（{0}），按要求保留"),
    ZH_HANT("輸出資料夾裡的影格是用別的設定擷取的（{0}），按要求保留"),
    KO("출력 폴더의 프레임은 다른 설정으로 뽑은 것입니다({0}). 요청대로 그대로 "
       "둡니다"),
    DE("die Bilder im Ausgabeordner wurden mit anderen Einstellungen "
       "herausgeholt ({0}); sie bleiben, wie verlangt"),
    FR("les images du dossier de sortie ont été extraites avec d'autres "
       "réglages ({0}) ; elles sont gardées, comme demandé"),
    ES("los fotogramas de la carpeta de salida se extrajeron con otros ajustes "
       "({0}); se conservan, como se pidió"),
    PT("os fotogramas da pasta de saída foram extraídos com outras definições "
       "({0}); ficam, como pedido"),
    IT("i fotogrammi nella cartella di uscita sono stati estratti con altre "
       "impostazioni ({0}); restano, come richiesto"),
    NL("de beelden in de uitvoermap zijn met andere instellingen uitgehaald "
       "({0}); ze blijven, zoals gevraagd"),
    RU("кадры в папке вывода были извлечены с другими настройками ({0}); "
       "они остаются, как просили"),
    TR("çıktı klasöründeki kareler başka ayarlarla çıkarılmış ({0}); istendiği "
       "gibi korunuyor"));

SS_MSG(plan_masks_changed,
    EN("the masks in the output folder were made with other settings ({0}); "
       "making them again"),
    JA("出力フォルダのマスクは別の設定で作られています（{0}）。作り直します"),
    ZH_HANS("输出文件夹里的蒙版是用别的设置做的（{0}），将重新生成"),
    ZH_HANT("輸出資料夾裡的遮罩是用別的設定做的（{0}），將重新產生"),
    KO("출력 폴더의 마스크는 다른 설정으로 만든 것입니다({0}). 다시 만듭니다"),
    DE("die Masken im Ausgabeordner wurden mit anderen Einstellungen gemacht "
       "({0}); sie werden neu gemacht"),
    FR("les masques du dossier de sortie ont été faits avec d'autres réglages "
       "({0}) ; ils sont refaits"),
    ES("las máscaras de la carpeta de salida se hicieron con otros ajustes "
       "({0}); se rehacen"),
    PT("as máscaras da pasta de saída foram feitas com outras definições "
       "({0}); vão ser refeitas"),
    IT("le maschere nella cartella di uscita sono state fatte con altre "
       "impostazioni ({0}); vengono rifatte"),
    NL("de maskers in de uitvoermap zijn met andere instellingen gemaakt "
       "({0}); ze worden opnieuw gemaakt"),
    RU("маски в папке вывода сделаны с другими настройками ({0}); они "
       "делаются заново"),
    TR("çıktı klasöründeki maskeler başka ayarlarla yapılmış ({0}); yeniden "
       "yapılıyor"));

SS_MSG(plan_masks_stale,
    EN("the masks in the output folder were made from earlier frames; making "
       "them again"),
    JA("出力フォルダのマスクは以前のフレームから作られています。作り直します"),
    ZH_HANS("输出文件夹里的蒙版是从之前的帧做出来的，将重新生成"),
    ZH_HANT("輸出資料夾裡的遮罩是從之前的影格做出來的，將重新產生"),
    KO("출력 폴더의 마스크는 예전 프레임으로 만든 것입니다. 다시 만듭니다"),
    DE("die Masken im Ausgabeordner stammen von früheren Bildern; sie werden "
       "neu gemacht"),
    FR("les masques du dossier de sortie viennent d'images antérieures ; ils "
       "sont refaits"),
    ES("las máscaras de la carpeta de salida salen de fotogramas anteriores; "
       "se rehacen"),
    PT("as máscaras da pasta de saída vêm de fotogramas anteriores; vão ser "
       "refeitas"),
    IT("le maschere nella cartella di uscita vengono da fotogrammi precedenti; "
       "vengono rifatte"),
    NL("de maskers in de uitvoermap komen van eerdere beelden; ze worden "
       "opnieuw gemaakt"),
    RU("маски в папке вывода сделаны по прежним кадрам; они делаются заново"),
    TR("çıktı klasöründeki maskeler önceki karelerden yapılmış; yeniden "
       "yapılıyor"));

SS_MSG(plan_model_masks_changed,
    EN("the masks have changed since the reconstruction was built; it is kept "
       "(tick \"Reconstruct again\" to build it with them)"),
    JA("再構成を作ったあとでマスクが変わっています。再構成はそのまま残します"
       "（マスクを使って作り直すには「再構成をやり直す」を有効にしてください）"),
    ZH_HANS("重建做好之后蒙版变了，重建会保留（要用新蒙版重做请勾选"
            "“重新重建”）"),
    ZH_HANT("重建做好之後遮罩變了，重建會保留（要用新遮罩重做請勾選"
            "「重新重建」）"),
    KO("재구성을 만든 뒤로 마스크가 바뀌었습니다. 재구성은 그대로 둡니다"
       "(새 마스크로 다시 만들려면 \"다시 재구성\" 을 켜세요)"),
    DE("die Masken haben sich geändert, seit die Rekonstruktion gebaut wurde; "
       "sie bleibt (\"Neu rekonstruieren\" baut sie mit ihnen neu)"),
    FR("les masques ont changé depuis la construction de la reconstruction ; "
       "elle est gardée (cochez « Reconstruire à nouveau » pour la refaire "
       "avec eux)"),
    ES("las máscaras han cambiado desde que se construyó la reconstrucción; se "
       "conserva (marque «Reconstruir de nuevo» para rehacerla con ellas)"),
    PT("as máscaras mudaram desde que a reconstrução foi construída; ela fica "
       "(marque \"Reconstruir de novo\" para a refazer com elas)"),
    IT("le maschere sono cambiate da quando è stata costruita la "
       "ricostruzione; resta (spunta \"Ricostruisci di nuovo\" per rifarla con "
       "esse)"),
    NL("de maskers zijn veranderd sinds de reconstructie is gebouwd; die "
       "blijft (vink \"Opnieuw reconstrueren\" aan om hem ermee te bouwen)"),
    RU("маски изменились с тех пор, как была построена реконструкция; она "
       "остаётся (чтобы построить её с ними, включите «Реконструировать "
       "заново»)"),
    TR("yeniden kurma yapıldığından beri maskeler değişti; korunuyor (onlarla "
       "yeniden kurmak için \"Yeniden kur\" seçeneğini işaretleyin)"));

SS_MSG(plan_model_kept,
    EN("the reconstruction in the output folder was built with other settings "
       "({0}); keeping it, as asked"),
    JA("出力フォルダの再構成結果は別の設定で作られています（{0}）。"
       "指示どおりそのまま使います"),
    ZH_HANS("输出文件夹里的重建结果是用别的设置做的（{0}），按要求保留"),
    ZH_HANT("輸出資料夾裡的重建結果是用別的設定做的（{0}），按要求保留"),
    KO("출력 폴더의 재구성 결과는 다른 설정으로 만든 것입니다({0}). 요청대로 "
       "그대로 둡니다"),
    DE("die Rekonstruktion im Ausgabeordner wurde mit anderen Einstellungen "
       "gebaut ({0}); sie bleibt, wie verlangt"),
    FR("la reconstruction du dossier de sortie a été construite avec d'autres "
       "réglages ({0}) ; elle est gardée, comme demandé"),
    ES("la reconstrucción de la carpeta de salida se construyó con otros "
       "ajustes ({0}); se conserva, como se pidió"),
    PT("a reconstrução da pasta de saída foi construída com outras definições "
       "({0}); fica, como pedido"),
    IT("la ricostruzione nella cartella di uscita è stata costruita con altre "
       "impostazioni ({0}); resta, come richiesto"),
    NL("de reconstructie in de uitvoermap is met andere instellingen gebouwd "
       "({0}); die blijft, zoals gevraagd"),
    RU("реконструкция в папке вывода построена с другими настройками ({0}); "
       "она остаётся, как просили"),
    TR("çıktı klasöründeki yeniden kurma başka ayarlarla yapılmış ({0}); "
       "istendiği gibi korunuyor"));

SS_MSG(plan_model_stale,
    EN("the frames have changed since the reconstruction was built; building "
       "it again"),
    JA("再構成を作ったあとでフレームが変わっています。作り直します"),
    ZH_HANS("重建做好之后帧变了，将重新重建"),
    ZH_HANT("重建做好之後影格變了，將重新重建"),
    KO("재구성을 만든 뒤로 프레임이 바뀌었습니다. 다시 만듭니다"),
    DE("die Bilder haben sich geändert, seit die Rekonstruktion gebaut wurde; "
       "sie wird neu gebaut"),
    FR("les images ont changé depuis la construction de la reconstruction ; "
       "elle est refaite"),
    ES("los fotogramas han cambiado desde que se construyó la reconstrucción; "
       "se rehace"),
    PT("os fotogramas mudaram desde que a reconstrução foi construída; vai ser "
       "refeita"),
    IT("i fotogrammi sono cambiati da quando è stata costruita la "
       "ricostruzione; viene rifatta"),
    NL("de beelden zijn veranderd sinds de reconstructie is gebouwd; die wordt "
       "opnieuw gemaakt"),
    RU("кадры изменились с тех пор, как была построена реконструкция; она "
       "строится заново"),
    TR("yeniden kurma yapıldığından beri kareler değişti; yeniden kuruluyor"));

SS_MSG(plan_geometry_current,
    EN("the depth and normal maps are up to date; nothing to estimate"),
    JA("深度と法線のマップは最新です。推定するものはありません"),
    ZH_HANS("深度图和法线图都是最新的，没有需要估计的"),
    ZH_HANT("深度圖和法線圖都是最新的，沒有需要估計的"),
    KO("깊이와 법선 맵이 최신입니다. 추정할 것이 없습니다"),
    DE("die Tiefen- und Normalenkarten sind aktuell; nichts zu schätzen"),
    FR("les cartes de profondeur et de normales sont à jour ; rien à estimer"),
    ES("los mapas de profundidad y normales están al día; nada que estimar"),
    PT("os mapas de profundidade e normais estão atualizados; nada a estimar"),
    IT("le mappe di profondità e normali sono aggiornate; niente da stimare"),
    NL("de diepte- en normaalkaarten zijn bijgewerkt; niets te schatten"),
    RU("карты глубины и нормалей актуальны; оценивать нечего"),
    TR("derinlik ve normal haritaları güncel; kestirilecek bir şey yok"));

SS_MSG(plan_geometry_changed,
    EN("the depth and normal maps were made with other settings ({0}); "
       "estimating them again"),
    JA("深度と法線のマップは別の設定で作られています（{0}）。推定し直します"),
    ZH_HANS("深度图和法线图是用别的设置做的（{0}），将重新估计"),
    ZH_HANT("深度圖和法線圖是用別的設定做的（{0}），將重新估計"),
    KO("깊이와 법선 맵은 다른 설정으로 만든 것입니다({0}). 다시 추정합니다"),
    DE("die Tiefen- und Normalenkarten wurden mit anderen Einstellungen "
       "gemacht ({0}); sie werden neu geschätzt"),
    FR("les cartes de profondeur et de normales ont été faites avec d'autres "
       "réglages ({0}) ; elles sont réestimées"),
    ES("los mapas de profundidad y normales se hicieron con otros ajustes "
       "({0}); se vuelven a estimar"),
    PT("os mapas de profundidade e normais foram feitos com outras definições "
       "({0}); vão ser estimados de novo"),
    IT("le mappe di profondità e normali sono state fatte con altre "
       "impostazioni ({0}); vengono stimate di nuovo"),
    NL("de diepte- en normaalkaarten zijn met andere instellingen gemaakt "
       "({0}); ze worden opnieuw geschat"),
    RU("карты глубины и нормалей сделаны с другими настройками ({0}); они "
       "оцениваются заново"),
    TR("derinlik ve normal haritaları başka ayarlarla yapılmış ({0}); yeniden "
       "kestiriliyor"));

SS_MSG(plan_geometry_stale,
    EN("the frames or the reconstruction under the depth and normal maps have "
       "changed; estimating them again"),
    JA("深度と法線のマップのもとになったフレームか再構成が変わっています。"
       "推定し直します"),
    ZH_HANS("深度图和法线图所依据的帧或重建变了，将重新估计"),
    ZH_HANT("深度圖和法線圖所依據的影格或重建變了，將重新估計"),
    KO("깊이와 법선 맵의 바탕이 된 프레임이나 재구성이 바뀌었습니다. 다시 "
       "추정합니다"),
    DE("die Bilder oder die Rekonstruktion unter den Tiefen- und "
       "Normalenkarten haben sich geändert; sie werden neu geschätzt"),
    FR("les images ou la reconstruction sous les cartes de profondeur et de "
       "normales ont changé ; elles sont réestimées"),
    ES("han cambiado los fotogramas o la reconstrucción de los que salen los "
       "mapas de profundidad y normales; se vuelven a estimar"),
    PT("mudaram os fotogramas ou a reconstrução de que saem os mapas de "
       "profundidade e normais; vão ser estimados de novo"),
    IT("sono cambiati i fotogrammi o la ricostruzione da cui vengono le mappe "
       "di profondità e normali; vengono stimate di nuovo"),
    NL("de beelden of de reconstructie onder de diepte- en normaalkaarten zijn "
       "veranderd; ze worden opnieuw geschat"),
    RU("изменились кадры или реконструкция, по которым сделаны карты глубины "
       "и нормалей; они оцениваются заново"),
    TR("derinlik ve normal haritalarının dayandığı kareler ya da yeniden kurma "
       "değişti; yeniden kestiriliyor"));

SS_MSG(err_no_geometry_module,
    EN("This build cannot estimate depth and normals (-DSS_BUILD_SAM=OFF); use "
       "`spirula geometry` from a build that has it."),
    JA("このビルドでは深度と法線を推定できません（-DSS_BUILD_SAM=OFF）。"
       "対応したビルドの `spirula geometry` を使ってください。"),
    ZH_HANS("这个构建无法估计深度与法线（-DSS_BUILD_SAM=OFF）；请用带该功能的构建"
            "运行 `spirula geometry`。"),
    ZH_HANT("這個組建無法估計深度與法線（-DSS_BUILD_SAM=OFF）；請用帶該功能的組建"
            "執行 `spirula geometry`。"),
    KO("이 빌드에서는 깊이와 법선을 추정할 수 없습니다(-DSS_BUILD_SAM=OFF). 해당 "
       "기능이 있는 빌드의 `spirula geometry` 를 쓰세요."),
    DE("Diese Fassung kann Tiefe und Normalen nicht schätzen "
       "(-DSS_BUILD_SAM=OFF); `spirula geometry` aus einer Fassung nutzen, die "
       "es kann."),
    FR("Cette version ne peut pas estimer profondeur et normales "
       "(-DSS_BUILD_SAM=OFF) ; utilisez `spirula geometry` d'une version qui le "
       "peut."),
    ES("Esta compilación no puede estimar profundidad ni normales "
       "(-DSS_BUILD_SAM=OFF); use `spirula geometry` de una que sí pueda."),
    PT("Esta compilação não consegue estimar profundidade nem normais "
       "(-DSS_BUILD_SAM=OFF); use `spirula geometry` de uma que consiga."),
    IT("Questa build non può stimare profondità e normali (-DSS_BUILD_SAM=OFF); "
       "usa `spirula geometry` da una build che lo fa."),
    NL("Deze build kan diepte en normalen niet schatten (-DSS_BUILD_SAM=OFF); "
       "gebruik `spirula geometry` uit een build die het wel kan."),
    RU("Эта сборка не умеет оценивать глубину и нормали (-DSS_BUILD_SAM=OFF); "
       "используйте `spirula geometry` из сборки, где это есть."),
    TR("Bu yapı derinlik ve normalleri kestiremez (-DSS_BUILD_SAM=OFF); bunu "
       "yapabilen bir yapıdan `spirula geometry` kullanın."));

SS_MSG(err_spawn_geometry,
    EN("could not start the depth and normal estimation ({0})"),
    JA("深度と法線の推定を起動できませんでした（{0}）"),
    ZH_HANS("无法启动深度与法线估计程序（{0}）"),
    ZH_HANT("無法啟動深度與法線估計程式（{0}）"),
    KO("깊이와 법선 추정을 시작할 수 없습니다({0})"),
    DE("die Schätzung von Tiefe und Normalen konnte nicht gestartet werden ({0})"),
    FR("impossible de lancer l'estimation de profondeur et de normales ({0})"),
    ES("no se pudo iniciar la estimación de profundidad y normales ({0})"),
    PT("não foi possível iniciar a estimativa de profundidade e normais ({0})"),
    IT("non è stato possibile avviare la stima di profondità e normali ({0})"),
    NL("kon het schatten van diepte en normalen niet starten ({0})"),
    RU("не удалось запустить оценку глубины и нормалей ({0})"),
    TR("derinlik ve normal kestirimi başlatılamadı ({0})"));

SS_MSG(err_geometry_failed,
    EN("estimating depth and normals failed (see the log). The reconstruction "
       "itself is finished and can be trained on as it is."),
    JA("深度と法線の推定に失敗しました（ログを見てください）。再構成そのものは"
       "完了しているので、そのまま学習に使えます。"),
    ZH_HANS("深度与法线估计失败（请看日志）。重建本身已经完成，可以直接拿来训练。"),
    ZH_HANT("深度與法線估計失敗（請看記錄）。重建本身已經完成，可以直接拿來訓練。"),
    KO("깊이와 법선 추정에 실패했습니다(로그를 보세요). 재구성 자체는 끝났으므로 "
       "그대로 학습에 쓸 수 있습니다."),
    DE("das Schätzen von Tiefe und Normalen ist fehlgeschlagen (siehe Log). Die "
       "Rekonstruktion selbst ist fertig und kann so trainiert werden."),
    FR("l'estimation de la profondeur et des normales a échoué (voir le journal). "
       "La reconstruction elle-même est terminée et peut servir telle quelle."),
    ES("falló la estimación de profundidad y normales (mire el registro). La "
       "reconstrucción en sí está terminada y sirve tal cual."),
    PT("a estimativa de profundidade e normais falhou (veja o registo). A "
       "reconstrução em si está concluída e serve tal como está."),
    IT("la stima di profondità e normali è fallita (vedi il registro). La "
       "ricostruzione è comunque completa e si può addestrare così com'è."),
    NL("het schatten van diepte en normalen is mislukt (zie het logboek). De "
       "reconstructie zelf is af en kan zo gebruikt worden."),
    RU("оценка глубины и нормалей не удалась (см. журнал). Сама реконструкция "
       "завершена, и на ней можно обучать как есть."),
    TR("derinlik ve normal kestirimi başarısız oldu (günlüğe bakın). Yeniden "
       "kurmanın kendisi tamamlandı ve olduğu gibi eğitilebilir."));

SS_MSG(progressive_stage,
    EN("Progressive resolution: 1/{0} of the loaded size from about step {1}"),
    JA("段階的な解像度: 約ステップ {1} から読み込みサイズの 1/{0}"),
    ZH_HANS("渐进分辨率：约从第 {1} 步起为加载尺寸的 1/{0}"),
    ZH_HANT("漸進解析度：約從第 {1} 步起為載入尺寸的 1/{0}"),
    KO("점진적 해상도: 약 {1}단계부터 불러온 크기의 1/{0}"),
    DE("Schrittweise Auflösung: 1/{0} der geladenen Größe ab etwa Schritt {1}"),
    FR("Résolution progressive : 1/{0} de la taille chargée à partir de l'étape {1} environ"),
    ES("Resolución progresiva: 1/{0} del tamaño cargado desde el paso {1} aproximadamente"),
    PT("Resolução progressiva: 1/{0} do tamanho carregado a partir do passo {1} aproximadamente"),
    IT("Risoluzione progressiva: 1/{0} della dimensione caricata dal passo {1} circa"),
    NL("Oplopende resolutie: 1/{0} van de geladen grootte vanaf ongeveer stap {1}"),
    RU("Постепенное разрешение: 1/{0} загруженного размера примерно с шага {1}"),
    TR("Kademeli çözünürlük: yaklaşık {1}. adımdan itibaren yüklenen boyutun 1/{0}'i"));
SS_MSG(progressive_stage_full,
    EN("Progressive resolution: the full loaded size from about step {0}"),
    JA("段階的な解像度: 約ステップ {0} から読み込みサイズのまま"),
    ZH_HANS("渐进分辨率：约从第 {0} 步起为完整加载尺寸"),
    ZH_HANT("漸進解析度：約從第 {0} 步起為完整載入尺寸"),
    KO("점진적 해상도: 약 {0}단계부터 불러온 원래 크기"),
    DE("Schrittweise Auflösung: volle geladene Größe ab etwa Schritt {0}"),
    FR("Résolution progressive : pleine taille chargée à partir de l'étape {0} environ"),
    ES("Resolución progresiva: tamaño cargado completo desde el paso {0} aproximadamente"),
    PT("Resolução progressiva: tamanho carregado completo a partir do passo {0} aproximadamente"),
    IT("Risoluzione progressiva: dimensione caricata piena dal passo {0} circa"),
    NL("Oplopende resolutie: volledige geladen grootte vanaf ongeveer stap {0}"),
    RU("Постепенное разрешение: полный загруженный размер примерно с шага {0}"),
    TR("Kademeli çözünürlük: yaklaşık {0}. adımdan itibaren yüklenen tam boyut"));
SS_MSG(progressive_now,
    EN("Training resolution is now 1/{0} of the loaded size (step {1})"),
    JA("学習解像度は読み込みサイズの 1/{0} になりました（ステップ {1}）"),
    ZH_HANS("训练分辨率现为加载尺寸的 1/{0}（第 {1} 步）"),
    ZH_HANT("訓練解析度現為載入尺寸的 1/{0}（第 {1} 步）"),
    KO("학습 해상도가 이제 불러온 크기의 1/{0}입니다({1}단계)"),
    DE("Die Trainingsauflösung ist jetzt 1/{0} der geladenen Größe (Schritt {1})"),
    FR("La résolution d'entraînement est maintenant 1/{0} de la taille chargée (étape {1})"),
    ES("La resolución de entrenamiento es ahora 1/{0} del tamaño cargado (paso {1})"),
    PT("A resolução de treino agora é 1/{0} do tamanho carregado (passo {1})"),
    IT("La risoluzione di addestramento è ora 1/{0} della dimensione caricata (passo {1})"),
    NL("De trainingsresolutie is nu 1/{0} van de geladen grootte (stap {1})"),
    RU("Разрешение обучения теперь 1/{0} загруженного размера (шаг {1})"),
    TR("Eğitim çözünürlüğü artık yüklenen boyutun 1/{0}'i ({1}. adım)"));
SS_MSG(progressive_now_full,
    EN("Training resolution is now the full loaded size (step {0})"),
    JA("学習解像度は読み込みサイズのままになりました（ステップ {0}）"),
    ZH_HANS("训练分辨率现为完整加载尺寸（第 {0} 步）"),
    ZH_HANT("訓練解析度現為完整載入尺寸（第 {0} 步）"),
    KO("학습 해상도가 이제 불러온 원래 크기입니다({0}단계)"),
    DE("Die Trainingsauflösung ist jetzt die volle geladene Größe (Schritt {0})"),
    FR("La résolution d'entraînement est maintenant la pleine taille chargée (étape {0})"),
    ES("La resolución de entrenamiento es ahora el tamaño cargado completo (paso {0})"),
    PT("A resolução de treino agora é o tamanho carregado completo (passo {0})"),
    IT("La risoluzione di addestramento è ora la dimensione caricata piena (passo {0})"),
    NL("De trainingsresolutie is nu de volledige geladen grootte (stap {0})"),
    RU("Разрешение обучения теперь равно полному загруженному размеру (шаг {0})"),
    TR("Eğitim çözünürlüğü artık yüklenen tam boyut ({0}. adım)"));
SS_MSG(splat_budget_seed,
    EN("Splat budget: from {0} starting splats to a maximum of {1}"),
    JA("スプラット予算: 開始時の {0} 個から最大 {1} 個まで"),
    ZH_HANS("泼溅预算：从初始 {0} 个到最多 {1} 个"),
    ZH_HANT("潑濺預算：從初始 {0} 個到最多 {1} 個"),
    KO("스플랫 예산: 시작 {0}개에서 최대 {1}개까지"),
    DE("Splat-Budget: von {0} Start-Splats bis zu höchstens {1}"),
    FR("Budget de splats : de {0} splats de départ jusqu'à {1} au plus"),
    ES("Presupuesto de splats: de {0} splats iniciales hasta un máximo de {1}"),
    PT("Orçamento de splats: de {0} splats iniciais até no máximo {1}"),
    IT("Budget di splat: da {0} splat iniziali fino a un massimo di {1}"),
    NL("Splatbudget: van {0} start-splats tot hoogstens {1}"),
    RU("Бюджет сплатов: от {0} начальных сплатов до максимума {1}"),
    TR("Splat bütçesi: {0} başlangıç splat'inden en çok {1} değerine"));
SS_MSG(splat_budget_stage,
    EN("Splat budget: up to {0} splats from about step {1}"),
    JA("スプラット予算: 約ステップ {1} から最大 {0} 個"),
    ZH_HANS("泼溅预算：约从第 {1} 步起最多 {0} 个"),
    ZH_HANT("潑濺預算：約從第 {1} 步起最多 {0} 個"),
    KO("스플랫 예산: 약 {1}단계부터 최대 {0}개"),
    DE("Splat-Budget: bis zu {0} Splats ab etwa Schritt {1}"),
    FR("Budget de splats : jusqu'à {0} splats à partir de l'étape {1} environ"),
    ES("Presupuesto de splats: hasta {0} splats desde el paso {1} aproximadamente"),
    PT("Orçamento de splats: até {0} splats a partir do passo {1} aproximadamente"),
    IT("Budget di splat: fino a {0} splat dal passo {1} circa"),
    NL("Splatbudget: tot {0} splats vanaf ongeveer stap {1}"),
    RU("Бюджет сплатов: до {0} сплатов примерно с шага {1}"),
    TR("Splat bütçesi: yaklaşık {1}. adımdan itibaren en çok {0} splat"));
SS_MSG(splat_budget_late,
    EN("The splat budget rises to {0} at step {1}, but splats stop growing at step {2}, so the extra budget goes unused"),
    JA("スプラット予算はステップ {1} で {0} に上がりますが、スプラットの増加はステップ {2} で止まるため、増えた分は使われません"),
    ZH_HANS("泼溅预算在第 {1} 步升到 {0}，但泼溅在第 {2} 步就停止增长，多出的预算不会被用到"),
    ZH_HANT("潑濺預算在第 {1} 步升到 {0}，但潑濺在第 {2} 步就停止增長，多出的預算不會被用到"),
    KO("스플랫 예산이 {1}단계에서 {0}(으)로 오르지만 스플랫 증가는 {2}단계에서 멈추므로 늘어난 예산은 쓰이지 않습니다"),
    DE("Das Splat-Budget steigt bei Schritt {1} auf {0}, aber die Splats hören bei Schritt {2} auf zu wachsen; das zusätzliche Budget bleibt ungenutzt"),
    FR("Le budget de splats passe à {0} à l'étape {1}, mais les splats cessent de croître à l'étape {2} : le budget supplémentaire restera inutilisé"),
    ES("El presupuesto de splats sube a {0} en el paso {1}, pero los splats dejan de crecer en el paso {2}, así que el presupuesto extra no se usará"),
    PT("O orçamento de splats sobe para {0} no passo {1}, mas os splats param de crescer no passo {2}, então o orçamento extra não será usado"),
    IT("Il budget di splat sale a {0} al passo {1}, ma gli splat smettono di crescere al passo {2}, quindi il budget in più resta inutilizzato"),
    NL("Het splatbudget stijgt bij stap {1} naar {0}, maar de splats groeien vanaf stap {2} niet meer, dus het extra budget blijft ongebruikt"),
    RU("Бюджет сплатов вырастает до {0} на шаге {1}, но рост сплатов прекращается на шаге {2}, так что добавленный бюджет не будет использован"),
    TR("Splat bütçesi {1}. adımda {0} değerine çıkıyor, ancak splat'ler {2}. adımda büyümeyi bırakıyor; ek bütçe kullanılmayacak"));
SS_MSG(perf_log_started,
    EN("Logging performance stats to {0}"),
    JA("性能の統計を {0} に記録しています"),
    ZH_HANS("正在将性能统计记录到 {0}"),
    ZH_HANT("正在將效能統計記錄到 {0}"),
    KO("성능 통계를 {0}에 기록하는 중"),
    DE("Leistungsdaten werden in {0} protokolliert"),
    FR("Statistiques de performance enregistrées dans {0}"),
    ES("Registrando estadísticas de rendimiento en {0}"),
    PT("Registrando estatísticas de desempenho em {0}"),
    IT("Registrazione delle statistiche delle prestazioni in {0}"),
    NL("Prestatiestatistieken worden vastgelegd in {0}"),
    RU("Статистика производительности записывается в {0}"),
    TR("Performans istatistikleri {0} konumuna kaydediliyor"));
SS_MSG(perf_log_failed,
    EN("Could not write performance stats to {0}; training continues without them"),
    JA("性能の統計を {0} に書き込めませんでした。統計なしで学習を続けます"),
    ZH_HANS("无法将性能统计写入 {0}；训练将在不记录的情况下继续"),
    ZH_HANT("無法將效能統計寫入 {0}；訓練將在不記錄的情況下繼續"),
    KO("성능 통계를 {0}에 쓸 수 없습니다. 통계 없이 학습을 계속합니다"),
    DE("Leistungsdaten konnten nicht in {0} geschrieben werden; das Training läuft ohne sie weiter"),
    FR("Impossible d'écrire les statistiques de performance dans {0} ; l'entraînement continue sans elles"),
    ES("No se pudieron escribir las estadísticas de rendimiento en {0}; el entrenamiento continúa sin ellas"),
    PT("Não foi possível gravar as estatísticas de desempenho em {0}; o treinamento continua sem elas"),
    IT("Impossibile scrivere le statistiche delle prestazioni in {0}; l'addestramento continua senza"),
    NL("Kon geen prestatiestatistieken schrijven naar {0}; de training gaat zonder door"),
    RU("Не удалось записать статистику производительности в {0}; обучение продолжится без неё"),
    TR("Performans istatistikleri {0} konumuna yazılamadı; eğitim onlarsız sürüyor"));
SS_MSG(perf_log_report,
    EN("Performance stats saved. For a report, run: python tools/perf/perf_report.py \"{0}\""),
    JA("性能の統計を保存しました。レポートを作るには次を実行します: python tools/perf/perf_report.py \"{0}\""),
    ZH_HANS("性能统计已保存。如需报告，请运行：python tools/perf/perf_report.py \"{0}\""),
    ZH_HANT("效能統計已儲存。如需報告，請執行：python tools/perf/perf_report.py \"{0}\""),
    KO("성능 통계를 저장했습니다. 보고서를 만들려면 다음을 실행하세요: python tools/perf/perf_report.py \"{0}\""),
    DE("Leistungsdaten gespeichert. Für einen Bericht ausführen: python tools/perf/perf_report.py \"{0}\""),
    FR("Statistiques de performance enregistrées. Pour un rapport, exécutez : python tools/perf/perf_report.py \"{0}\""),
    ES("Estadísticas de rendimiento guardadas. Para un informe, ejecute: python tools/perf/perf_report.py \"{0}\""),
    PT("Estatísticas de desempenho salvas. Para um relatório, execute: python tools/perf/perf_report.py \"{0}\""),
    IT("Statistiche delle prestazioni salvate. Per un rapporto, eseguire: python tools/perf/perf_report.py \"{0}\""),
    NL("Prestatiestatistieken opgeslagen. Voor een rapport, voer uit: python tools/perf/perf_report.py \"{0}\""),
    RU("Статистика производительности сохранена. Для отчёта выполните: python tools/perf/perf_report.py \"{0}\""),
    TR("Performans istatistikleri kaydedildi. Rapor için şunu çalıştırın: python tools/perf/perf_report.py \"{0}\""));


// ===========================================================================
// The command a finished batch queue or training run runs (--finish-command)
// ===========================================================================

SS_MSG(finish_cmd_running,
    EN("Running the finish command: {0}"),
    JA("終了時のコマンドを実行します: {0}"),
    ZH_HANS("正在运行结束命令：{0}"),
    ZH_HANT("正在執行結束命令：{0}"),
    KO("종료 명령을 실행합니다: {0}"),
    DE("Abschlussbefehl wird ausgeführt: {0}"),
    FR("Exécution de la commande de fin : {0}"),
    ES("Ejecutando el comando de fin: {0}"),
    PT("Executando o comando de fim: {0}"),
    IT("Esecuzione del comando di fine: {0}"),
    NL("De afsluitopdracht draait: {0}"),
    RU("Запускается команда завершения: {0}"),
    TR("Bitiş komutu çalıştırılıyor: {0}"));
SS_MSG(finish_cmd_missing,
    EN("Could not run the finish command: {0} was not found."),
    JA("終了時のコマンドを実行できませんでした: {0} が見つかりません。"),
    ZH_HANS("无法运行结束命令：找不到 {0}。"),
    ZH_HANT("無法執行結束命令：找不到 {0}。"),
    KO("종료 명령을 실행할 수 없습니다: {0} 을(를) 찾을 수 없습니다."),
    DE("Der Abschlussbefehl ließ sich nicht ausführen: {0} wurde nicht "
       "gefunden."),
    FR("Impossible de lancer la commande de fin : {0} est introuvable."),
    ES("No se ha podido ejecutar el comando de fin: no se encuentra {0}."),
    PT("Não foi possível executar o comando de fim: {0} não foi encontrado."),
    IT("Non è stato possibile eseguire il comando di fine: {0} non si trova."),
    NL("De afsluitopdracht kon niet draaien: {0} is niet gevonden."),
    RU("Не удалось выполнить команду завершения: {0} не найден."),
    TR("Bitiş komutu çalıştırılamadı: {0} bulunamadı."));
SS_MSG(finish_cmd_exit,
    EN("The finish command exited with code {0}."),
    JA("終了時のコマンドが終了コード {0} で終わりました。"),
    ZH_HANS("结束命令退出，返回码 {0}。"),
    ZH_HANT("結束命令結束，回傳碼 {0}。"),
    KO("종료 명령이 코드 {0}(으)로 끝났습니다."),
    DE("Der Abschlussbefehl endete mit Code {0}."),
    FR("La commande de fin s’est terminée avec le code {0}."),
    ES("El comando de fin ha terminado con el código {0}."),
    PT("O comando de fim terminou com o código {0}."),
    IT("Il comando di fine è terminato con codice {0}."),
    NL("De afsluitopdracht eindigde met code {0}."),
    RU("Команда завершения закончилась с кодом {0}."),
    TR("Bitiş komutu {0} koduyla sona erdi."));
SS_MSG(finish_cmd_ok,
    EN("The finish command finished."),
    JA("終了時のコマンドが完了しました。"),
    ZH_HANS("结束命令已完成。"),
    ZH_HANT("結束命令已完成。"),
    KO("종료 명령이 끝났습니다."),
    DE("Der Abschlussbefehl ist durch."),
    FR("La commande de fin est terminée."),
    ES("El comando de fin ha terminado."),
    PT("O comando de fim terminou."),
    IT("Il comando di fine è finito."),
    NL("De afsluitopdracht is klaar."),
    RU("Команда завершения выполнена."),
    TR("Bitiş komutu tamamlandı."));
SS_MSG(finish_cmd_busy,
    EN("The finish command is already running; this one was not started."),
    JA("終了時のコマンドはすでに実行中です。今回は実行しませんでした。"),
    ZH_HANS("结束命令已经在运行，这一次没有再启动。"),
    ZH_HANT("結束命令已經在執行，這一次沒有再啟動。"),
    KO("종료 명령이 이미 실행 중이어서 이번에는 실행하지 않았습니다."),
    DE("Der Abschlussbefehl läuft schon; dieser wurde nicht gestartet."),
    FR("La commande de fin est déjà en cours ; celle-ci n’a pas été lancée."),
    ES("El comando de fin ya se está ejecutando; este no se ha iniciado."),
    PT("O comando de fim já está em execução; este não foi iniciado."),
    IT("Il comando di fine è già in esecuzione; questo non è stato avviato."),
    NL("De afsluitopdracht draait al; deze is niet gestart."),
    RU("Команда завершения уже выполняется; эта не запущена."),
    TR("Bitiş komutu zaten çalışıyor; bu çalıştırılmadı."));

SS_MSG(warn_rig_video_unsynced,
    EN("Rig {0}: use synchronized videos with matching source fps. Set fixed extraction fps and sharpness window 1."),
    JA("リグ {0}: 撮影 fps が同じ同期済み動画を使い、抽出 fps を固定してシャープネス窓を 1 にしてください。"),
    ZH_HANS("相机组 {0}：使用原始帧率相同的同步视频，固定提取帧率并将清晰度窗口设为 1。"),
    ZH_HANT("相機組 {0}：使用原始幀率相同的同步影片，固定擷取幀率並將清晰度視窗設為 1。"),
    KO("리그 {0}: 원본 fps가 같은 동기화된 영상을 쓰세요. 추출 fps를 고정하고 선명도 창을 1로 설정하세요."),
    DE("Rig {0}: synchrone Videos mit gleicher Quellrate nutzen. Feste Entnahmerate und Schärfefenster 1 wählen."),
    FR("Rig {0} : vidéos synchronisées à la même cadence source. Cadence d’extraction fixe et fenêtre de netteté à 1."),
    ES("Rig {0}: usa vídeos sincronizados con la misma tasa de origen. Fija la tasa de extracción y la ventana en 1."),
    PT("Rig {0}: use vídeos sincronizados com a mesma taxa na origem. Fixe a taxa de extração e a janela em 1."),
    IT("Rig {0}: usa video sincronizzati con gli stessi fps all’origine. Imposta fps di estrazione fissi e finestra a 1."),
    NL("Rig {0}: gebruik synchrone video's met gelijke bron-fps. Stel vaste extractie-fps en scherptevenster 1 in."),
    RU("Риг {0}: нужны синхронные видео с одной частотой. Задайте фиксированную частоту отбора и окно резкости 1."),
    TR("Düzenek {0}: kaynak fps’si aynı, eşzamanlı videolar kullanın. Çıkarma fps’sini sabitleyin, netlik penceresini 1 yapın."));

SS_MSG(err_rig_video_timing,
    EN("Frame timing differs on rig {0}. Use synchronized videos with matching source fps and settings, or split the rig."),
    JA("リグ {0} のフレーム時刻が異なります。撮影 fps と抽出設定が同じ同期済み動画を使うか、リグを分けてください。"),
    ZH_HANS("相机组 {0} 的帧时间不一致。请使用原始帧率和提取设置相同的同步视频，或拆分相机组。"),
    ZH_HANT("相機組 {0} 的幀時間不一致。請使用原始幀率及擷取設定相同的同步影片，或拆分相機組。"),
    KO("리그 {0}의 프레임 타이밍이 다릅니다. 원본 fps와 추출 설정이 같은 동기화된 영상을 쓰거나 리그를 나누세요."),
    DE("Bildzeiten in Rig {0} weichen ab. Synchrone Videos mit gleicher Quellrate und Entnahme nutzen oder Rig teilen."),
    FR("Rig {0} : temps d’image différents. Utilisez des vidéos synchronisées de même cadence et réglages, ou scindez le rig."),
    ES("Rig {0}: los tiempos difieren. Usa vídeos sincronizados con la misma tasa de origen y ajustes, o separa el rig."),
    PT("Rig {0}: os tempos dos quadros diferem. Use vídeos sincronizados com a mesma taxa e ajustes ou divida o rig."),
    IT("Rig {0}: i tempi dei fotogrammi differiscono. Usa video sincronizzati con stessi fps e impostazioni o dividi il rig."),
    NL("Beeldtijden wijken af in rig {0}. Gebruik synchrone video's met gelijke bron-fps en extractie of splits de rig."),
    RU("Риг {0}: время кадров различается. Используйте синхронные видео с одной частотой и настройками или разделите риг."),
    TR("Düzenek {0}: kare zamanları farklı. Kaynak fps ve çıkarma ayarları aynı eşzamanlı videolar kullanın ya da düzeneği bölün."));

SS_MSG(err_rig_frame_sets,
    EN("Rig {0}: lenses kept different frames. Match the video trims and extract again."),
    JA("リグ {0} のレンズでフレームが一致しません。動画の切り出し範囲を揃えて再抽出してください。"),
    ZH_HANS("相机组 {0} 的镜头保留了不同的帧。请统一视频裁剪范围后重新提取。"),
    ZH_HANT("相機組 {0} 的鏡頭保留了不同的影格。請統一影片裁剪範圍後重新擷取。"),
    KO("리그 {0}의 렌즈별 프레임이 다릅니다. 영상 구간을 맞추고 다시 추출하세요."),
    DE("Rig {0}: Bilder je Objektiv weichen ab. Videozuschnitte angleichen und erneut extrahieren."),
    FR("Rig {0} : images différentes par objectif. Alignez les coupes vidéo et relancez l’extraction."),
    ES("Rig {0}: los fotogramas difieren. Iguala los recortes de video y vuelve a extraer."),
    PT("Rig {0}: os quadros diferem. Alinhe os cortes dos vídeos e extraia novamente."),
    IT("Rig {0}: i fotogrammi differiscono. Allinea i tagli video ed estrai di nuovo."),
    NL("Rig {0}: verschillende beelden per lens. Lijn de videocoupes uit en extraheer opnieuw."),
    RU("Риг {0}: наборы кадров различаются. Выровняйте обрезку видео и извлеките кадры снова."),
    TR("Düzenek {0}: lenslerin kareleri farklı. Video kesimlerini eşitleyip tekrar çıkarın."));

SS_MSG(pgsr_requirements,
    EN("PGSR requires 3DGUT or 2DGS, one image per step and pinhole or fisheye training views, not panoramas, split views or re-distorted images."),
    JA("PGSR には 3DGUT または 2DGS、ステップごとに 1 枚、ピンホールまたは魚眼の画像が必要です。パノラマ、分割ビュー、再歪曲した画像は使えません。"),
    ZH_HANS("PGSR 需要 3DGUT 或 2DGS、每步一张图像以及针孔或鱼眼训练视图，不支持全景图、拆分视图或重新畸变的图像。"),
    ZH_HANT("PGSR 需要 3DGUT 或 2DGS、每步一張影像以及針孔或魚眼訓練視圖，不支援全景圖、拆分視圖或重新畸變的影像。"),
    KO("PGSR에는 3DGUT 또는 2DGS, 단계당 이미지 한 장, 핀홀 또는 어안 훈련 뷰가 필요합니다. 파노라마, 분할 뷰, 다시 왜곡한 이미지는 지원하지 않습니다."),
    DE("PGSR braucht 3DGUT oder 2DGS, ein Bild pro Schritt und Lochkamera- oder Fisheye-Aufnahmen, keine Panoramen, geteilten Ansichten oder neu verzeichneten Bilder."),
    FR("PGSR exige 3DGUT ou 2DGS, une image par étape et des vues sténopé ou fisheye, sans panoramas, vues découpées ni images redistordues."),
    ES("PGSR requiere 3DGUT o 2DGS, una imagen por paso y vistas estenopeicas u ojo de pez, sin panoramas, vistas divididas ni imágenes redistorsionadas."),
    PT("PGSR exige 3DGUT ou 2DGS, uma imagem por passo e vistas pinhole ou olho de peixe, sem panoramas, vistas divididas ou imagens redistorcidas."),
    IT("PGSR richiede 3DGUT o 2DGS, un’immagine per passo e viste stenopeiche o fisheye, non panorami, viste divise o immagini ridistorte."),
    NL("PGSR vereist 3DGUT of 2DGS, één beeld per stap en pinhole- of fisheyebeelden, geen panorama's, gesplitste beelden of opnieuw vervormde beelden."),
    RU("Для PGSR нужны 3DGUT или 2DGS, один кадр на шаг и обычные или фишай-кадры, но не панорамы, разбитые виды или переискажённые кадры."),
    TR("PGSR için 3DGUT veya 2DGS, adım başına bir görüntü ve iğne deliği veya balıkgözü görüntüler gerekir; panorama, bölünmüş görünüm veya yeniden bozulmuş görüntü olmaz."));
SS_MSG(pgsr_invalid,
    EN("Use nonnegative PGSR weights and warm-up, 1–64 neighbors and a positive pixel limit."),
    JA("PGSR の重みとウォームアップは 0 以上、近傍数は 1～64、ピクセル上限は正にします。"),
    ZH_HANS("PGSR 权重和预热步数须非负，邻居数为 1–64，像素上限须为正。"),
    ZH_HANT("PGSR 權重和預熱步數須非負，鄰居數為 1–64，像素上限須為正。"),
    KO("PGSR 가중치와 워밍업은 0 이상, 이웃은 1–64, 픽셀 한계는 양수로 설정하세요."),
    DE("PGSR-Gewichte und Anlauf ab 0, 1–64 Nachbarn und positive Pixelgrenze wählen."),
    FR("Utilisez des poids et un préchauffage PGSR positifs ou nuls, 1–64 voisins et un seuil positif."),
    ES("Usa pesos y arranque PGSR no negativos, 1–64 vecinos y un límite positivo."),
    PT("Use pesos e aquecimento PGSR não negativos, 1–64 vizinhos e limite positivo."),
    IT("Usa pesi e avvio PGSR non negativi, 1–64 vicini e un limite positivo."),
    NL("Gebruik PGSR-gewichten en opbouw vanaf 0, 1–64 buren en een positieve pixelgrens."),
    RU("Задайте веса и разгон PGSR от 0, 1–64 соседей и положительный порог в пикселях."),
    TR("PGSR ağırlıkları ve ısınma en az 0, komşu sayısı 1–64, piksel sınırı pozitif olmalı."));

}  // namespace log
}  // namespace msg
}  // namespace i18n
}  // namespace spirula

#include "i18n/EndCatalog.h"
