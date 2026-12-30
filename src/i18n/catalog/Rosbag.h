#pragma once

// What reading a ROS bag says: the scan's notes on timing and calibration,
// `spirula rosbag`'s --help and report, and the GUI's bag rows.
//
// Topic names, message types, model names and flags stay as they are.

#include "i18n/BeginCatalog.h"

namespace spirula {
namespace i18n {
namespace msg {
namespace rosbag {

// ===========================================================================
// Opening
// ===========================================================================

SS_MSG(not_a_bag,
    EN("{0} is not a ROS bag (.bag, .mcap or a rosbag2 folder)"),
    JA("{0} は ROS バッグではありません（.bag、.mcap、rosbag2 フォルダ）"),
    ZH_HANS("{0} 不是 ROS bag（.bag、.mcap 或 rosbag2 文件夹）"),
    ZH_HANT("{0} 不是 ROS bag（.bag、.mcap 或 rosbag2 資料夾）"),
    KO("{0}은(는) ROS 백이 아닙니다(.bag, .mcap 또는 rosbag2 폴더)"),
    DE("{0} ist kein ROS-Bag (.bag, .mcap oder ein rosbag2-Ordner)"),
    FR("{0} n'est pas un bag ROS (.bag, .mcap ou dossier rosbag2)"),
    ES("{0} no es un bag de ROS (.bag, .mcap o una carpeta rosbag2)"),
    PT("{0} não é um bag ROS (.bag, .mcap ou uma pasta rosbag2)"),
    IT("{0} non è un bag ROS (.bag, .mcap o una cartella rosbag2)"),
    NL("{0} is geen ROS-bag (.bag, .mcap of een rosbag2-map)"),
    RU("{0} не является ROS bag (.bag, .mcap или папка rosbag2)"),
    TR("{0} bir ROS bag değil (.bag, .mcap veya rosbag2 klasörü)"));

SS_MSG(no_metadata,
    EN("{0} has no readable metadata.yaml"),
    JA("{0} に読める metadata.yaml がありません"),
    ZH_HANS("{0} 中没有可读取的 metadata.yaml"),
    ZH_HANT("{0} 中沒有可讀取的 metadata.yaml"),
    KO("{0}에 읽을 수 있는 metadata.yaml이 없습니다"),
    DE("{0} hat keine lesbare metadata.yaml"),
    FR("{0} n'a pas de metadata.yaml lisible"),
    ES("{0} no tiene un metadata.yaml legible"),
    PT("{0} não tem um metadata.yaml legível"),
    IT("{0} non ha un metadata.yaml leggibile"),
    NL("{0} heeft geen leesbare metadata.yaml"),
    RU("В {0} нет читаемого metadata.yaml"),
    TR("{0} içinde okunabilir bir metadata.yaml yok"));

SS_MSG(file_compressed,
    EN("{0} is compressed as whole files: run `ros2 bag decompress` on it first"),
    JA("{0} はファイル全体が圧縮されています。先に `ros2 bag decompress` を実行してください"),
    ZH_HANS("{0} 按整个文件压缩：请先对它运行 `ros2 bag decompress`"),
    ZH_HANT("{0} 按整個檔案壓縮：請先對它執行 `ros2 bag decompress`"),
    KO("{0}은(는) 파일 전체가 압축되어 있습니다. 먼저 `ros2 bag decompress`를 실행하세요"),
    DE("{0} ist dateiweise komprimiert: zuerst `ros2 bag decompress` darauf ausführen"),
    FR("{0} est compressé fichier par fichier : lancez d'abord `ros2 bag decompress`"),
    ES("{0} está comprimido por archivos enteros: ejecute antes `ros2 bag decompress`"),
    PT("{0} está compactado por arquivo inteiro: execute antes `ros2 bag decompress`"),
    IT("{0} è compresso a file interi: eseguire prima `ros2 bag decompress`"),
    NL("{0} is per heel bestand gecomprimeerd: voer eerst `ros2 bag decompress` uit"),
    RU("{0} сжат целыми файлами: сначала выполните для него `ros2 bag decompress`"),
    TR("{0} dosya bazında sıkıştırılmış: önce üzerinde `ros2 bag decompress` çalıştırın"));

SS_MSG(no_index,
    EN("The bag has no index (`rosbag reindex` writes one): read in full."),
    JA("バッグに索引がありません（`rosbag reindex` で作れます）。全体を読みます。"),
    ZH_HANS("该 bag 没有索引（`rosbag reindex` 可生成）：将完整读取。"),
    ZH_HANT("該 bag 沒有索引（`rosbag reindex` 可產生）：將完整讀取。"),
    KO("백에 인덱스가 없습니다(`rosbag reindex`로 만들 수 있음). 전체를 읽습니다."),
    DE("Das Bag hat keinen Index (`rosbag reindex` schreibt einen): wird ganz gelesen."),
    FR("Le bag n'a pas d'index (`rosbag reindex` en écrit un) : lu en entier."),
    ES("El bag no tiene índice (`rosbag reindex` lo crea): se lee entero."),
    PT("O bag não tem índice (`rosbag reindex` cria um): lido por inteiro."),
    IT("Il bag non ha indice (`rosbag reindex` lo crea): letto per intero."),
    NL("De bag heeft geen index (`rosbag reindex` maakt er een): volledig gelezen."),
    RU("У bag нет индекса (его создаёт `rosbag reindex`): читается целиком."),
    TR("Bag'in dizini yok (`rosbag reindex` oluşturur): tamamı okunuyor."));

SS_MSG(no_summary,
    EN("{0} has no summary: read in full."),
    JA("{0} にサマリーがありません。全体を読みます。"),
    ZH_HANS("{0} 没有摘要：将完整读取。"),
    ZH_HANT("{0} 沒有摘要：將完整讀取。"),
    KO("{0}에 요약이 없습니다. 전체를 읽습니다."),
    DE("{0} hat keine Zusammenfassung: wird ganz gelesen."),
    FR("{0} n'a pas de résumé : lu en entier."),
    ES("{0} no tiene resumen: se lee entero."),
    PT("{0} não tem resumo: lido por inteiro."),
    IT("{0} non ha un riepilogo: letto per intero."),
    NL("{0} heeft geen samenvatting: volledig gelezen."),
    RU("У {0} нет сводки: читается целиком."),
    TR("{0} özeti yok: tamamı okunuyor."));

SS_MSG(joined_files,
    EN("Read with the rest of its recording (metadata.yaml). Files: {0}"),
    JA("同じ記録の他のファイルと一緒に読みます（metadata.yaml）。ファイル数: {0}"),
    ZH_HANS("与同一录制的其他文件一起读取（metadata.yaml）。文件数：{0}"),
    ZH_HANT("與同一錄製的其他檔案一起讀取（metadata.yaml）。檔案數：{0}"),
    KO("같은 기록의 나머지 파일과 함께 읽습니다(metadata.yaml). 파일 수: {0}"),
    DE("Mit dem Rest der Aufnahme gelesen (metadata.yaml). Dateien: {0}"),
    FR("Lu avec le reste de son enregistrement (metadata.yaml). Fichiers : {0}"),
    ES("Leído con el resto de su grabación (metadata.yaml). Archivos: {0}"),
    PT("Lido com o restante da gravação (metadata.yaml). Arquivos: {0}"),
    IT("Letto con il resto della registrazione (metadata.yaml). File: {0}"),
    NL("Gelezen met de rest van de opname (metadata.yaml). Bestanden: {0}"),
    RU("Прочитан вместе с остальной записью (metadata.yaml). Файлов: {0}"),
    TR("Kaydın geri kalanıyla birlikte okundu (metadata.yaml). Dosya: {0}"));

// ===========================================================================
// Scan notes
// ===========================================================================

SS_MSG(calib_zero,
    EN("its CameraInfo has no focal length"),
    JA("CameraInfo に焦点距離がありません"),
    ZH_HANS("其 CameraInfo 没有焦距"),
    ZH_HANT("其 CameraInfo 沒有焦距"),
    KO("CameraInfo에 초점 거리가 없습니다"),
    DE("ihre CameraInfo nennt keine Brennweite"),
    FR("son CameraInfo n'indique pas de focale"),
    ES("su CameraInfo no tiene distancia focal"),
    PT("seu CameraInfo não tem distância focal"),
    IT("il suo CameraInfo non ha la lunghezza focale"),
    NL("de CameraInfo noemt geen brandpuntsafstand"),
    RU("в её CameraInfo нет фокусного расстояния"),
    TR("CameraInfo'sunda odak uzaklığı yok"));

SS_MSG(calib_size,
    EN("its CameraInfo is for {0}x{1} pictures, the topic's are {2}x{3}"),
    JA("CameraInfo は {0}x{1} の画像用ですが、トピックの画像は {2}x{3} です"),
    ZH_HANS("其 CameraInfo 对应 {0}x{1} 的图像，而该主题的图像是 {2}x{3}"),
    ZH_HANT("其 CameraInfo 對應 {0}x{1} 的影像，而該主題的影像是 {2}x{3}"),
    KO("CameraInfo는 {0}x{1} 이미지용인데 토픽의 이미지는 {2}x{3}입니다"),
    DE("ihre CameraInfo gilt für {0}x{1}-Bilder, die des Topics sind {2}x{3}"),
    FR("son CameraInfo vaut pour des images {0}x{1}, celles du topic font {2}x{3}"),
    ES("su CameraInfo es para imágenes de {0}x{1}; las del topic son de {2}x{3}"),
    PT("seu CameraInfo é para imagens {0}x{1}; as do tópico são {2}x{3}"),
    IT("il suo CameraInfo è per immagini {0}x{1}, quelle del topic sono {2}x{3}"),
    NL("de CameraInfo geldt voor {0}x{1}-beelden, die van het topic zijn {2}x{3}"),
    RU("её CameraInfo для кадров {0}x{1}, а кадры топика {2}x{3}"),
    TR("CameraInfo'su {0}x{1} görüntüler için, konunun görüntüleri {2}x{3}"));

SS_MSG(calib_model,
    EN("distortion model '{0}' is not read"),
    JA("歪みモデル '{0}' は読めません"),
    ZH_HANS("不读取畸变模型“{0}”"),
    ZH_HANT("不讀取畸變模型「{0}」"),
    KO("왜곡 모델 '{0}'은(는) 읽지 않습니다"),
    DE("Verzeichnungsmodell '{0}' wird nicht gelesen"),
    FR("le modèle de distorsion '{0}' n'est pas lu"),
    ES("el modelo de distorsión '{0}' no se lee"),
    PT("o modelo de distorção '{0}' não é lido"),
    IT("il modello di distorsione '{0}' non viene letto"),
    NL("vervormingsmodel '{0}' wordt niet gelezen"),
    RU("модель дисторсии '{0}' не читается"),
    TR("'{0}' bozulma modeli okunmuyor"));

SS_MSG(unknown_picture,
    EN("pictures in an unknown format '{0}'"),
    JA("不明な形式 '{0}' の画像"),
    ZH_HANS("格式未知（“{0}”）的图像"),
    ZH_HANT("格式未知（「{0}」）的影像"),
    KO("알 수 없는 형식 '{0}'의 이미지"),
    DE("Bilder in einem unbekannten Format '{0}'"),
    FR("images dans un format inconnu '{0}'"),
    ES("imágenes en un formato desconocido '{0}'"),
    PT("imagens em um formato desconhecido '{0}'"),
    IT("immagini in un formato sconosciuto '{0}'"),
    NL("beelden in een onbekende indeling '{0}'"),
    RU("кадры в неизвестном формате '{0}'"),
    TR("bilinmeyen '{0}' biçiminde görüntüler"));

SS_MSG(video_not_read,
    EN("{0} video, which is not read yet"),
    JA("{0} 動画（まだ読めません）"),
    ZH_HANS("{0} 视频，暂不支持读取"),
    ZH_HANT("{0} 影片，暫不支援讀取"),
    KO("{0} 비디오(아직 읽지 않음)"),
    DE("{0}-Video, das noch nicht gelesen wird"),
    FR("vidéo {0}, pas encore lue"),
    ES("vídeo {0}, que aún no se lee"),
    PT("vídeo {0}, que ainda não é lido"),
    IT("video {0}, non ancora letto"),
    NL("{0}-video, die nog niet gelezen wordt"),
    RU("видео {0}, которое пока не читается"),
    TR("henüz okunmayan {0} video"));

SS_MSG(note_malformed,
    EN("{0}: messages that do not decode as their type: {1}"),
    JA("{0}: 型どおりに解読できないメッセージ: {1}"),
    ZH_HANS("{0}：无法按其类型解码的消息：{1}"),
    ZH_HANT("{0}：無法按其型別解碼的訊息：{1}"),
    KO("{0}: 형식대로 해독되지 않는 메시지: {1}"),
    DE("{0}: Nachrichten, die sich nicht als ihr Typ lesen lassen: {1}"),
    FR("{0} : messages illisibles selon leur type : {1}"),
    ES("{0}: mensajes que no se decodifican según su tipo: {1}"),
    PT("{0}: mensagens que não decodificam como seu tipo: {1}"),
    IT("{0}: messaggi non decodificabili secondo il loro tipo: {1}"),
    NL("{0}: berichten die niet als hun type te lezen zijn: {1}"),
    RU("{0}: сообщения, не читаемые как свой тип: {1}"),
    TR("{0}: türü olarak çözülemeyen iletiler: {1}"));

SS_MSG(note_duplicates,
    EN("{0}: repeated messages dropped (a stamp seen before): {1}"),
    JA("{0}: 重複メッセージを除外（同じタイムスタンプ）: {1}"),
    ZH_HANS("{0}：丢弃重复的消息（时间戳已出现过）：{1}"),
    ZH_HANT("{0}：捨棄重複的訊息（時間戳已出現過）：{1}"),
    KO("{0}: 반복된 메시지 제외(이미 본 타임스탬프): {1}"),
    DE("{0}: wiederholte Nachrichten verworfen (Zeitstempel schon gesehen): {1}"),
    FR("{0} : messages répétés écartés (horodatage déjà vu) : {1}"),
    ES("{0}: mensajes repetidos descartados (marca de tiempo ya vista): {1}"),
    PT("{0}: mensagens repetidas descartadas (carimbo já visto): {1}"),
    IT("{0}: messaggi ripetuti scartati (timestamp già visto): {1}"),
    NL("{0}: herhaalde berichten weggelaten (tijdstempel al gezien): {1}"),
    RU("{0}: отброшены повторы (метка времени уже встречалась): {1}"),
    TR("{0}: yinelenen iletiler atıldı (zaman damgası görülmüştü): {1}"));

SS_MSG(note_unset,
    EN("{0}: header stamps are unset, so the bag's record time is used"),
    JA("{0}: ヘッダのタイムスタンプが空のため、バッグの記録時刻を使います"),
    ZH_HANS("{0}：消息头时间戳未设置，改用 bag 的记录时间"),
    ZH_HANT("{0}：訊息標頭時間戳未設定，改用 bag 的記錄時間"),
    KO("{0}: 헤더 타임스탬프가 비어 있어 백의 기록 시각을 씁니다"),
    DE("{0}: Header-Zeitstempel fehlen, daher gilt die Aufnahmezeit des Bags"),
    FR("{0} : horodatages d'en-tête absents, l'heure d'enregistrement du bag sert"),
    ES("{0}: sin marcas de tiempo en la cabecera; se usa la hora de grabación"),
    PT("{0}: carimbos do cabeçalho ausentes; usa-se a hora de gravação do bag"),
    IT("{0}: timestamp d'intestazione assenti, si usa l'ora di registrazione"),
    NL("{0}: header-tijdstempels ontbreken, dus geldt de opnametijd van de bag"),
    RU("{0}: метки времени в заголовках пусты, берётся время записи bag"),
    TR("{0}: başlık zaman damgaları boş, bag'in kayıt zamanı kullanılıyor"));

SS_MSG(note_strays,
    EN("{0}: stamps far off the topic's clock, replaced by record time: {1}"),
    JA("{0}: トピックの時計から大きく外れ、記録時刻で置き換えたタイムスタンプ: {1}"),
    ZH_HANS("{0}：严重偏离该主题时钟、已改用记录时间的时间戳：{1}"),
    ZH_HANT("{0}：嚴重偏離該主題時鐘、已改用記錄時間的時間戳：{1}"),
    KO("{0}: 토픽 시계에서 크게 벗어나 기록 시각으로 바꾼 타임스탬프: {1}"),
    DE("{0}: Zeitstempel weit neben der Uhr des Topics, durch Aufnahmezeit ersetzt: {1}"),
    FR("{0} : horodatages loin de l'horloge du topic, remplacés par l'heure d'enregistrement : {1}"),
    ES("{0}: marcas lejos del reloj del topic, sustituidas por la hora de grabación: {1}"),
    PT("{0}: carimbos longe do relógio do tópico, trocados pela hora de gravação: {1}"),
    IT("{0}: timestamp lontani dall'orologio del topic, sostituiti dall'ora di registrazione: {1}"),
    NL("{0}: tijdstempels ver naast de klok van het topic, vervangen door opnametijd: {1}"),
    RU("{0}: метки далеко от часов топика, заменены временем записи: {1}"),
    TR("{0}: konunun saatinden çok sapan, kayıt zamanıyla değiştirilen damgalar: {1}"));

SS_MSG(note_reordered,
    EN("{0}: messages stamped earlier than the one before: {1}"),
    JA("{0}: 直前より早いタイムスタンプのメッセージ: {1}"),
    ZH_HANS("{0}：时间戳早于前一条的消息：{1}"),
    ZH_HANT("{0}：時間戳早於前一則的訊息：{1}"),
    KO("{0}: 이전보다 이른 타임스탬프의 메시지: {1}"),
    DE("{0}: Nachrichten mit früherem Zeitstempel als die vorige: {1}"),
    FR("{0} : messages horodatés avant le précédent : {1}"),
    ES("{0}: mensajes con marca anterior a la del previo: {1}"),
    PT("{0}: mensagens com carimbo anterior ao da anterior: {1}"),
    IT("{0}: messaggi con timestamp precedente al precedente: {1}"),
    NL("{0}: berichten met een eerdere tijdstempel dan de vorige: {1}"),
    RU("{0}: сообщения с меткой раньше предыдущей: {1}"),
    TR("{0}: bir öncekinden erken damgalı iletiler: {1}"));

SS_MSG(note_drift,
    EN("{0}: its clock drifts against the record time over the bag (s): {1}"),
    JA("{0}: バッグの間に時計が記録時刻からずれていきます（秒）: {1}"),
    ZH_HANS("{0}：在整个 bag 中其时钟相对记录时间漂移（秒）：{1}"),
    ZH_HANT("{0}：在整個 bag 中其時鐘相對記錄時間漂移（秒）：{1}"),
    KO("{0}: 백 동안 시계가 기록 시각에서 어긋납니다(초): {1}"),
    DE("{0}: seine Uhr driftet über das Bag gegen die Aufnahmezeit (s): {1}"),
    FR("{0} : son horloge dérive par rapport à l'heure d'enregistrement (s) : {1}"),
    ES("{0}: su reloj deriva respecto a la hora de grabación (s): {1}"),
    PT("{0}: seu relógio deriva em relação à hora de gravação (s): {1}"),
    IT("{0}: il suo orologio deriva rispetto all'ora di registrazione (s): {1}"),
    NL("{0}: de klok verloopt over de bag t.o.v. de opnametijd (s): {1}"),
    RU("{0}: часы уходят относительно времени записи за bag (с): {1}"),
    TR("{0}: saati bag boyunca kayıt zamanına göre kayıyor (sn): {1}"));

SS_MSG(note_gap,
    EN("{0}: longest gap in the data (s): {1}"),
    JA("{0}: データの最長の欠落（秒）: {1}"),
    ZH_HANS("{0}：数据中最长的间断（秒）：{1}"),
    ZH_HANT("{0}：資料中最長的中斷（秒）：{1}"),
    KO("{0}: 데이터의 가장 긴 공백(초): {1}"),
    DE("{0}: längste Lücke in den Daten (s): {1}"),
    FR("{0} : plus long trou dans les données (s) : {1}"),
    ES("{0}: hueco más largo en los datos (s): {1}"),
    PT("{0}: maior lacuna nos dados (s): {1}"),
    IT("{0}: buco più lungo nei dati (s): {1}"),
    NL("{0}: langste gat in de gegevens (s): {1}"),
    RU("{0}: самый длинный пропуск данных (с): {1}"),
    TR("{0}: verideki en uzun boşluk (sn): {1}"));

SS_MSG(note_imu_g,
    EN("{0}: the accelerometer reads in g, scaled to m/s^2"),
    JA("{0}: 加速度計の単位が g のため m/s^2 に換算しました"),
    ZH_HANS("{0}：加速度计以 g 为单位，已换算为 m/s^2"),
    ZH_HANT("{0}：加速度計以 g 為單位，已換算為 m/s^2"),
    KO("{0}: 가속도계 단위가 g여서 m/s^2로 환산했습니다"),
    DE("{0}: der Beschleunigungssensor misst in g, auf m/s^2 umgerechnet"),
    FR("{0} : l'accéléromètre mesure en g, converti en m/s^2"),
    ES("{0}: el acelerómetro mide en g; convertido a m/s^2"),
    PT("{0}: o acelerômetro mede em g; convertido para m/s^2"),
    IT("{0}: l'accelerometro misura in g, convertito in m/s^2"),
    NL("{0}: de versnellingsmeter meet in g, omgerekend naar m/s^2"),
    RU("{0}: акселерометр в g, пересчитан в м/с^2"),
    TR("{0}: ivmeölçer g cinsinden, m/s^2'ye çevrildi"));

SS_MSG(note_imu_no_gyro,
    EN("{0}: no gyro readings, so it cannot help the reconstruction"),
    JA("{0}: ジャイロの値がないため、再構成には使えません"),
    ZH_HANS("{0}：没有陀螺仪读数，无法帮助重建"),
    ZH_HANT("{0}：沒有陀螺儀讀數，無法幫助重建"),
    KO("{0}: 자이로 값이 없어 재구성에 쓸 수 없습니다"),
    DE("{0}: keine Gyro-Werte, hilft der Rekonstruktion daher nicht"),
    FR("{0} : aucune mesure gyroscopique, inutile pour la reconstruction"),
    ES("{0}: sin lecturas del giróscopo; no sirve a la reconstrucción"),
    PT("{0}: sem leituras do giroscópio; não ajuda a reconstrução"),
    IT("{0}: nessuna lettura del giroscopio, non aiuta la ricostruzione"),
    NL("{0}: geen gyrowaarden, helpt de reconstructie dus niet"),
    RU("{0}: нет показаний гироскопа, для реконструкции бесполезен"),
    TR("{0}: jiroskop okuması yok, yeniden oluşturmaya yardımcı olamaz"));

SS_MSG(note_imu_no_accel,
    EN("{0}: accelerometer unusable (median norm {1}), gyro only"),
    JA("{0}: 加速度計は使えません（ノルムの中央値 {1}）。ジャイロのみ使います"),
    ZH_HANS("{0}：加速度计不可用（模长中位数 {1}），仅用陀螺仪"),
    ZH_HANT("{0}：加速度計不可用（模長中位數 {1}），僅用陀螺儀"),
    KO("{0}: 가속도계를 쓸 수 없어(노름 중앙값 {1}) 자이로만 씁니다"),
    DE("{0}: Beschleunigungssensor unbrauchbar (Median-Norm {1}), nur Gyro"),
    FR("{0} : accéléromètre inutilisable (norme médiane {1}), gyro seul"),
    ES("{0}: acelerómetro inservible (norma mediana {1}); solo giróscopo"),
    PT("{0}: acelerômetro inutilizável (norma mediana {1}); só giroscópio"),
    IT("{0}: accelerometro inutilizzabile (norma mediana {1}), solo giroscopio"),
    NL("{0}: versnellingsmeter onbruikbaar (mediaannorm {1}), alleen gyro"),
    RU("{0}: акселерометр непригоден (медиана нормы {1}), только гироскоп"),
    TR("{0}: ivmeölçer kullanılamaz (ortanca norm {1}), yalnız jiroskop"));

SS_MSG(note_imu_slow,
    EN("{0}: IMU rate (Hz) {1}; below 100 Hz the gyro helps little"),
    JA("{0}: IMU のレート（Hz）{1}。100 Hz 未満ではジャイロの効果は小さくなります"),
    ZH_HANS("{0}：IMU 频率（Hz）{1}；低于 100 Hz 时陀螺仪作用不大"),
    ZH_HANT("{0}：IMU 頻率（Hz）{1}；低於 100 Hz 時陀螺儀作用不大"),
    KO("{0}: IMU 주기(Hz) {1}. 100 Hz 미만이면 자이로의 도움이 적습니다"),
    DE("{0}: IMU-Rate (Hz) {1}; unter 100 Hz hilft das Gyro wenig"),
    FR("{0} : fréquence IMU (Hz) {1} ; sous 100 Hz le gyro aide peu"),
    ES("{0}: frecuencia de la IMU (Hz) {1}; por debajo de 100 Hz el giróscopo ayuda poco"),
    PT("{0}: taxa da IMU (Hz) {1}; abaixo de 100 Hz o giroscópio ajuda pouco"),
    IT("{0}: frequenza IMU (Hz) {1}; sotto i 100 Hz il giroscopio aiuta poco"),
    NL("{0}: IMU-frequentie (Hz) {1}; onder 100 Hz helpt de gyro weinig"),
    RU("{0}: частота IMU (Гц) {1}; ниже 100 Гц гироскоп мало помогает"),
    TR("{0}: IMU hızı (Hz) {1}; 100 Hz altında jiroskop az yardımcı olur"));

SS_MSG(note_lidar_unread,
    EN("{0}: not a 3D point cloud this reads, not used"),
    JA("{0}: 読める 3D 点群ではないため使いません"),
    ZH_HANS("{0}：不是可读取的三维点云，不使用"),
    ZH_HANT("{0}：不是可讀取的三維點雲，不使用"),
    KO("{0}: 읽을 수 있는 3D 점군이 아니어서 쓰지 않습니다"),
    DE("{0}: keine lesbare 3D-Punktwolke, nicht genutzt"),
    FR("{0} : pas un nuage de points 3D lisible, non utilisé"),
    ES("{0}: no es una nube de puntos 3D legible, no se usa"),
    PT("{0}: não é uma nuvem de pontos 3D legível, não usada"),
    IT("{0}: non è una nuvola di punti 3D leggibile, non usata"),
    NL("{0}: geen leesbare 3D-puntenwolk, niet gebruikt"),
    RU("{0}: не читаемое 3D-облако точек, не используется"),
    TR("{0}: okunabilir bir 3B nokta bulutu değil, kullanılmıyor"));

SS_MSG(note_unreadable,
    EN("{0}: not used: {1}"),
    JA("{0}: 使いません: {1}"),
    ZH_HANS("{0}：不使用：{1}"),
    ZH_HANT("{0}：不使用：{1}"),
    KO("{0}: 쓰지 않음: {1}"),
    DE("{0}: nicht genutzt: {1}"),
    FR("{0} : non utilisé : {1}"),
    ES("{0}: no se usa: {1}"),
    PT("{0}: não usado: {1}"),
    IT("{0}: non usato: {1}"),
    NL("{0}: niet gebruikt: {1}"),
    RU("{0}: не используется: {1}"),
    TR("{0}: kullanılmıyor: {1}"));

SS_MSG(note_calib_unused,
    EN("{0}: calibration not used: {1}"),
    JA("{0}: キャリブレーションを使いません: {1}"),
    ZH_HANS("{0}：不使用标定：{1}"),
    ZH_HANT("{0}：不使用校正：{1}"),
    KO("{0}: 캘리브레이션을 쓰지 않음: {1}"),
    DE("{0}: Kalibrierung nicht genutzt: {1}"),
    FR("{0} : étalonnage non utilisé : {1}"),
    ES("{0}: calibración no usada: {1}"),
    PT("{0}: calibração não usada: {1}"),
    IT("{0}: calibrazione non usata: {1}"),
    NL("{0}: kalibratie niet gebruikt: {1}"),
    RU("{0}: калибровка не используется: {1}"),
    TR("{0}: kalibrasyon kullanılmıyor: {1}"));

SS_MSG(note_clock_shift,
    EN("{0} stamps on another clock than {1}: moved (s) {2} by the bag's record times; SfM refines only 0.2 s more"),
    JA("{0} は {1} と別の時計で記録されています。バッグの記録時刻で {2} 秒ずらしました。SfM が補正できるのはさらに 0.2 秒までです"),
    ZH_HANS("{0} 与 {1} 使用不同的时钟：已按 bag 的记录时间平移 {2} 秒；SfM 只能再微调 0.2 秒"),
    ZH_HANT("{0} 與 {1} 使用不同的時鐘：已按 bag 的記錄時間平移 {2} 秒；SfM 只能再微調 0.2 秒"),
    KO("{0}은(는) {1}과(와) 다른 시계를 씁니다. 백의 기록 시각으로 {2}초 옮겼습니다. SfM은 0.2초까지만 더 보정합니다"),
    DE("{0} stempelt auf einer anderen Uhr als {1}: um (s) {2} nach den Aufnahmezeiten verschoben; SfM korrigiert nur 0,2 s mehr"),
    FR("{0} horodate sur une autre horloge que {1} : décalé (s) de {2} d'après les heures d'enregistrement ; SfM n'affine que 0,2 s de plus"),
    ES("{0} marca con otro reloj que {1}: desplazado (s) {2} según las horas de grabación; SfM solo afina 0,2 s más"),
    PT("{0} carimba em outro relógio que {1}: deslocado (s) {2} pelas horas de gravação; o SfM só refina mais 0,2 s"),
    IT("{0} usa un altro orologio rispetto a {1}: spostato (s) di {2} secondo le ore di registrazione; SfM affina solo altri 0,2 s"),
    NL("{0} stempelt op een andere klok dan {1}: verschoven (s) {2} via de opnametijden; SfM verfijnt nog maar 0,2 s"),
    RU("{0} ставит метки по другим часам, чем {1}: сдвинут (с) на {2} по времени записи bag; SfM уточняет ещё лишь 0,2 с"),
    TR("{0}, {1} ile başka bir saatle damgalıyor: kayıt zamanlarına göre (sn) {2} kaydırıldı; SfM yalnızca 0,2 sn daha düzeltir"));

SS_MSG(note_imu_cover,
    EN("{0} covers part of {1}'s frames (%): {2}"),
    JA("{0} は {1} のフレームの一部しか覆いません（%）: {2}"),
    ZH_HANS("{0} 只覆盖了 {1} 的部分帧（%）：{2}"),
    ZH_HANT("{0} 只涵蓋了 {1} 的部分影格（%）：{2}"),
    KO("{0}은(는) {1} 프레임의 일부만 덮습니다(%): {2}"),
    DE("{0} deckt nur einen Teil der Bilder von {1} ab (%): {2}"),
    FR("{0} ne couvre qu'une partie des images de {1} (%) : {2}"),
    ES("{0} cubre solo parte de los fotogramas de {1} (%): {2}"),
    PT("{0} cobre só parte dos quadros de {1} (%): {2}"),
    IT("{0} copre solo parte dei fotogrammi di {1} (%): {2}"),
    NL("{0} dekt slechts een deel van de beelden van {1} (%): {2}"),
    RU("{0} покрывает лишь часть кадров {1} (%): {2}"),
    TR("{0}, {1} karelerinin yalnızca bir kısmını kapsıyor (%): {2}"));

// ===========================================================================
// Report
// ===========================================================================

SS_MSG(report_head,
    EN("{0}, compression {1}, files {2}, {3} GB, {4} s, messages {5}"),
    JA("{0}、圧縮 {1}、ファイル {2}、{3} GB、{4} 秒、メッセージ {5}"),
    ZH_HANS("{0}，压缩 {1}，文件 {2}，{3} GB，{4} 秒，消息 {5}"),
    ZH_HANT("{0}，壓縮 {1}，檔案 {2}，{3} GB，{4} 秒，訊息 {5}"),
    KO("{0}, 압축 {1}, 파일 {2}, {3} GB, {4}초, 메시지 {5}"),
    DE("{0}, Kompression {1}, Dateien {2}, {3} GB, {4} s, Nachrichten {5}"),
    FR("{0}, compression {1}, fichiers {2}, {3} Go, {4} s, messages {5}"),
    ES("{0}, compresión {1}, archivos {2}, {3} GB, {4} s, mensajes {5}"),
    PT("{0}, compressão {1}, arquivos {2}, {3} GB, {4} s, mensagens {5}"),
    IT("{0}, compressione {1}, file {2}, {3} GB, {4} s, messaggi {5}"),
    NL("{0}, compressie {1}, bestanden {2}, {3} GB, {4} s, berichten {5}"),
    RU("{0}, сжатие {1}, файлов {2}, {3} ГБ, {4} с, сообщений {5}"),
    TR("{0}, sıkıştırma {1}, dosya {2}, {3} GB, {4} sn, ileti {5}"));

SS_MSG(col_topic, EN("topic"), JA("トピック"), ZH_HANS("主题"), ZH_HANT("主題"), KO("토픽"),
    DE("Topic"), FR("topic"), ES("topic"), PT("tópico"), IT("topic"), NL("topic"), RU("топик"),
    TR("konu"));

SS_MSG(col_role, EN("role"), JA("役割"), ZH_HANS("用途"), ZH_HANT("用途"), KO("역할"),
    DE("Rolle"), FR("rôle"), ES("papel"), PT("papel"), IT("ruolo"), NL("rol"), RU("роль"),
    TR("rol"));

SS_MSG(col_count, EN("count"), JA("件数"), ZH_HANS("数量"), ZH_HANT("數量"), KO("개수"),
    DE("Anzahl"), FR("nombre"), ES("número"), PT("número"), IT("numero"), NL("aantal"),
    RU("число"), TR("adet"));

SS_MSG(col_rate, EN("Hz"), JA("Hz"), ZH_HANS("Hz"), ZH_HANT("Hz"), KO("Hz"), DE("Hz"),
    FR("Hz"), ES("Hz"), PT("Hz"), IT("Hz"), NL("Hz"), RU("Гц"), TR("Hz"));

SS_MSG(col_about, EN("details"), JA("詳細"), ZH_HANS("详情"), ZH_HANT("詳情"), KO("세부"),
    DE("Details"), FR("détails"), ES("detalles"), PT("detalhes"), IT("dettagli"),
    NL("details"), RU("сведения"), TR("ayrıntı"));

SS_MSG(lidar_unread,
    EN("not used"), JA("使いません"), ZH_HANS("不使用"), ZH_HANT("不使用"),
    KO("쓰지 않음"), DE("nicht genutzt"), FR("non utilisé"),
    ES("no se usa"), PT("não usado"), IT("non usato"),
    NL("niet gebruikt"), RU("не используется"), TR("kullanılmıyor"));

SS_MSG(lidar_about,
    EN("points per sweep: {0}"), JA("1 スイープの点数: {0}"), ZH_HANS("每帧点数：{0}"),
    ZH_HANT("每幀點數：{0}"), KO("스윕당 점 수: {0}"), DE("Punkte pro Umlauf: {0}"),
    FR("points par balayage : {0}"), ES("puntos por barrido: {0}"),
    PT("pontos por varredura: {0}"), IT("punti per scansione: {0}"),
    NL("punten per sweep: {0}"), RU("точек за оборот: {0}"), TR("tarama başına nokta: {0}"));

SS_MSG(lidar_about_timed,
    EN("points per sweep: {0}, each timed"),
    JA("1 スイープの点数: {0}、点ごとの時刻あり"),
    ZH_HANS("每帧点数：{0}，逐点带时间"),
    ZH_HANT("每幀點數：{0}，逐點帶時間"),
    KO("스윕당 점 수: {0}, 점마다 시각 있음"),
    DE("Punkte pro Umlauf: {0}, je mit Zeit"),
    FR("points par balayage : {0}, horodatés un par un"),
    ES("puntos por barrido: {0}, cada uno con su tiempo"),
    PT("pontos por varredura: {0}, cada um com seu tempo"),
    IT("punti per scansione: {0}, ciascuno con il suo tempo"),
    NL("punten per sweep: {0}, elk met tijd"),
    RU("точек за оборот: {0}, у каждой своё время"),
    TR("tarama başına nokta: {0}, her biri zamanlı"));

SS_MSG(report_clocks,
    EN("Clocks (stamp minus record time, and its spread):"),
    JA("時計（タイムスタンプ − 記録時刻、とそのばらつき）:"),
    ZH_HANS("时钟（时间戳减记录时间，及其离散）："),
    ZH_HANT("時鐘（時間戳減記錄時間，及其離散）："),
    KO("시계(타임스탬프 − 기록 시각, 그리고 그 퍼짐):"),
    DE("Uhren (Zeitstempel minus Aufnahmezeit, und deren Streuung):"),
    FR("Horloges (horodatage moins heure d'enregistrement, et sa dispersion) :"),
    ES("Relojes (marca menos hora de grabación, y su dispersión):"),
    PT("Relógios (carimbo menos hora de gravação, e sua dispersão):"),
    IT("Orologi (timestamp meno ora di registrazione, e sua dispersione):"),
    NL("Klokken (tijdstempel min opnametijd, en de spreiding):"),
    RU("Часы (метка минус время записи и её разброс):"),
    TR("Saatler (damga eksi kayıt zamanı ve yayılımı):"));

SS_MSG(report_default,
    EN("Written without --topics: {0}\nIMU without --imu-topic: {1}"),
    JA("--topics なしで書き出すもの: {0}\n--imu-topic なしで使う IMU: {1}"),
    ZH_HANS("不加 --topics 时写出：{0}\n不加 --imu-topic 时使用的 IMU：{1}"),
    ZH_HANT("不加 --topics 時寫出：{0}\n不加 --imu-topic 時使用的 IMU：{1}"),
    KO("--topics 없이 기록: {0}\n--imu-topic 없이 쓰는 IMU: {1}"),
    DE("Ohne --topics geschrieben: {0}\nIMU ohne --imu-topic: {1}"),
    FR("Écrit sans --topics : {0}\nIMU sans --imu-topic : {1}"),
    ES("Se escribe sin --topics: {0}\nIMU sin --imu-topic: {1}"),
    PT("Gravado sem --topics: {0}\nIMU sem --imu-topic: {1}"),
    IT("Scritto senza --topics: {0}\nIMU senza --imu-topic: {1}"),
    NL("Geschreven zonder --topics: {0}\nIMU zonder --imu-topic: {1}"),
    RU("Записывается без --topics: {0}\nIMU без --imu-topic: {1}"),
    TR("--topics olmadan yazılan: {0}\n--imu-topic olmadan IMU: {1}"));

SS_MSG(report_tf,
    EN("Fixed transforms (tf, metres):"),
    JA("固定の変換（tf、メートル）:"),
    ZH_HANS("固定变换（tf，米）："),
    ZH_HANT("固定變換（tf，公尺）："),
    KO("고정 변환(tf, 미터):"),
    DE("Feste Transformationen (tf, Meter):"),
    FR("Transformations fixes (tf, mètres) :"),
    ES("Transformaciones fijas (tf, metros):"),
    PT("Transformações fixas (tf, metros):"),
    IT("Trasformazioni fisse (tf, metri):"),
    NL("Vaste transformaties (tf, meter):"),
    RU("Постоянные преобразования (tf, метры):"),
    TR("Sabit dönüşümler (tf, metre):"));

SS_MSG(report_notes,
    EN("Notes:"), JA("注意:"), ZH_HANS("注意："), ZH_HANT("注意："), KO("참고:"),
    DE("Hinweise:"), FR("Remarques :"), ES("Notas:"), PT("Notas:"), IT("Note:"),
    NL("Opmerkingen:"), RU("Примечания:"), TR("Notlar:"));


// ===========================================================================
// Extraction
// ===========================================================================

SS_MSG(err_no_topic,
    EN("the bag has no topic {0}"),
    JA("バッグにトピック {0} がありません"),
    ZH_HANS("该 bag 中没有话题 {0}"),
    ZH_HANT("該 bag 中沒有話題 {0}"),
    KO("백에 토픽 {0}이(가) 없습니다"),
    DE("der Bag hat kein Topic {0}"),
    FR("le bag n'a pas de topic {0}"),
    ES("el bag no tiene el tópico {0}"),
    PT("o bag não tem o tópico {0}"),
    IT("il bag non ha il topic {0}"),
    NL("de bag heeft geen topic {0}"),
    RU("в bag нет топика {0}"),
    TR("bag içinde {0} konusu yok"));

SS_MSG(err_not_camera,
    EN("{0} cannot be written as pictures: {1}"),
    JA("{0} は画像として書き出せません: {1}"),
    ZH_HANS("{0} 无法写成图片：{1}"),
    ZH_HANT("{0} 無法寫成圖片：{1}"),
    KO("{0}은(는) 사진으로 쓸 수 없습니다: {1}"),
    DE("{0} lässt sich nicht als Bilder schreiben: {1}"),
    FR("{0} ne peut pas être écrit en images : {1}"),
    ES("{0} no se puede escribir como imágenes: {1}"),
    PT("{0} não pode ser gravado como imagens: {1}"),
    IT("{0} non può essere scritto come immagini: {1}"),
    NL("{0} kan niet als beelden worden geschreven: {1}"),
    RU("{0} нельзя записать как снимки: {1}"),
    TR("{0} resim olarak yazılamaz: {1}"));

SS_MSG(err_no_camera,
    EN("the bag has no camera topic that can be read"),
    JA("バッグに読めるカメラトピックがありません"),
    ZH_HANS("该 bag 中没有可读取的相机话题"),
    ZH_HANT("該 bag 中沒有可讀取的相機話題"),
    KO("백에 읽을 수 있는 카메라 토픽이 없습니다"),
    DE("der Bag hat kein lesbares Kamera-Topic"),
    FR("le bag n'a aucun topic de caméra lisible"),
    ES("el bag no tiene ningún tópico de cámara legible"),
    PT("o bag não tem nenhum tópico de câmera legível"),
    IT("il bag non ha alcun topic di camera leggibile"),
    NL("de bag heeft geen leesbaar cameratopic"),
    RU("в bag нет читаемого топика камеры"),
    TR("bag içinde okunabilen kamera konusu yok"));

SS_MSG(err_not_sensor,
    EN("{0} is not a topic of type {1}"),
    JA("{0} は {1} 型のトピックではありません"),
    ZH_HANS("{0} 不是 {1} 类型的话题"),
    ZH_HANT("{0} 不是 {1} 類型的話題"),
    KO("{0}은(는) {1} 유형의 토픽이 아닙니다"),
    DE("{0} ist kein Topic vom Typ {1}"),
    FR("{0} n'est pas un topic de type {1}"),
    ES("{0} no es un tópico de tipo {1}"),
    PT("{0} não é um tópico do tipo {1}"),
    IT("{0} non è un topic di tipo {1}"),
    NL("{0} is geen topic van het type {1}"),
    RU("{0} не является топиком типа {1}"),
    TR("{0}, {1} türünde bir konu değil"));

SS_MSG(err_bag_mask,
    EN("masking during extraction does not support a ROS bag; mask the extracted frames instead"),
    JA("抽出中のマスク処理は ROS バッグに対応していません。抽出したフレームをマスクしてください"),
    ZH_HANS("提取时的遮罩不支持 ROS bag；请改为对提取出的帧做遮罩"),
    ZH_HANT("擷取時的遮罩不支援 ROS bag；請改為對擷取出的影格做遮罩"),
    KO("추출 중 마스킹은 ROS 백을 지원하지 않습니다. 추출한 프레임을 대신 마스킹하세요"),
    DE("Maskieren beim Extrahieren unterstützt keinen ROS-Bag; maskieren Sie stattdessen die extrahierten Bilder"),
    FR("le masquage pendant l'extraction ne prend pas en charge un bag ROS ; masquez plutôt les images extraites"),
    ES("el enmascarado durante la extracción no admite un bag de ROS; enmascare en su lugar los fotogramas extraídos"),
    PT("o mascaramento durante a extração não suporta um bag ROS; mascare os quadros extraídos"),
    IT("il mascheramento durante l'estrazione non supporta un bag ROS; maschera invece i fotogrammi estratti"),
    NL("maskeren tijdens extractie ondersteunt geen ROS-bag; maskeer in plaats daarvan de geëxtraheerde beelden"),
    RU("маскирование при извлечении не поддерживает ROS bag; маскируйте извлечённые кадры"),
    TR("çıkarma sırasında maskeleme ROS bag desteklemez; bunun yerine çıkarılan kareleri maskeleyin"));

SS_MSG(err_bag_look,
    EN("a ROS bag's topics are written as published: no 360 layout or packed lenses"),
    JA("ROS バッグのトピックは配信されたまま書き出されます。360 レイアウトや複合レンズは使えません"),
    ZH_HANS("ROS bag 的话题按发布原样写出：不支持 360 布局或拼合镜头"),
    ZH_HANT("ROS bag 的話題按發布原樣寫出：不支援 360 版面或拼合鏡頭"),
    KO("ROS 백의 토픽은 게시된 그대로 기록됩니다. 360 레이아웃이나 묶인 렌즈는 쓸 수 없습니다"),
    DE("die Topics eines ROS-Bags werden so geschrieben, wie sie veröffentlicht wurden: kein 360-Layout, keine gepackten Objektive"),
    FR("les topics d'un bag ROS sont écrits tels que publiés : pas de disposition 360 ni d'objectifs groupés"),
    ES("los tópicos de un bag de ROS se escriben tal como se publicaron: sin diseño 360 ni lentes agrupadas"),
    PT("os tópicos de um bag ROS são gravados como publicados: sem layout 360 nem lentes agrupadas"),
    IT("i topic di un bag ROS sono scritti come pubblicati: niente layout 360 né obiettivi accorpati"),
    NL("de topics van een ROS-bag worden geschreven zoals gepubliceerd: geen 360-indeling of samengevoegde lenzen"),
    RU("топики ROS bag записываются как опубликованы: без раскладки 360 и упакованных объективов"),
    TR("bir ROS bag'in konuları yayımlandığı gibi yazılır: 360 düzeni ya da birleşik mercek yok"));

SS_MSG(note_rig_unpaired,
    EN("{0}: {1} of {2} frames are not taken {4} ms from {3} as the rest are, and are left out of the rig (--no-bag-rig keeps them)"),
    JA("{0}: {2} フレーム中 {1} は他と違い {3} から {4} ms の時刻で撮られていないため、リグから外します（--no-bag-rig で残せます）"),
    ZH_HANS("{0}：{2} 帧中有 {1} 帧不像其余帧那样在 {3} 之后 {4} ms 拍摄，已从相机组中去掉（--no-bag-rig 可保留）"),
    ZH_HANT("{0}：{2} 影格中有 {1} 格不像其餘影格那樣在 {3} 之後 {4} ms 拍攝，已從相機組中去掉（--no-bag-rig 可保留）"),
    KO("{0}: {2}개 중 {1}개 프레임은 나머지처럼 {3}에서 {4} ms 떨어져 찍히지 않아 리그에서 뺍니다(--no-bag-rig로 유지)"),
    DE("{0}: {1} von {2} Bildern sind nicht wie die übrigen {4} ms nach {3} aufgenommen und bleiben aus dem Rig (--no-bag-rig behält sie)"),
    FR("{0} : {1} images sur {2} ne sont pas prises à {4} ms de {3} comme les autres et sont exclues du rig (--no-bag-rig les garde)"),
    ES("{0}: {1} de {2} fotogramas no se tomaron a {4} ms de {3} como el resto y quedan fuera del rig (--no-bag-rig los conserva)"),
    PT("{0}: {1} de {2} quadros não foram feitos a {4} ms de {3} como os demais e ficam fora do rig (--no-bag-rig os mantém)"),
    IT("{0}: {1} fotogrammi su {2} non sono presi a {4} ms da {3} come gli altri e restano fuori dal rig (--no-bag-rig li tiene)"),
    NL("{0}: {1} van {2} beelden zijn niet zoals de rest {4} ms na {3} genomen en blijven buiten de rig (--no-bag-rig houdt ze)"),
    RU("{0}: {1} из {2} кадров сняты не через {4} мс после {3}, как остальные, и исключены из связки (--no-bag-rig их сохраняет)"),
    TR("{0}: {2} karenin {1} tanesi diğerleri gibi {3} karesinden {4} ms sonra çekilmemiş, rig dışında bırakıldı (--no-bag-rig tutar)"));

SS_MSG(scanning,
    EN("Reading the topics of {0}"),
    JA("{0} のトピックを読み込んでいます"),
    ZH_HANS("正在读取 {0} 的话题"),
    ZH_HANT("正在讀取 {0} 的話題"),
    KO("{0}의 토픽을 읽는 중"),
    DE("Topics von {0} werden gelesen"),
    FR("Lecture des topics de {0}"),
    ES("Leyendo los tópicos de {0}"),
    PT("Lendo os tópicos de {0}"),
    IT("Lettura dei topic di {0}"),
    NL("Topics van {0} lezen"),
    RU("Чтение топиков {0}"),
    TR("{0} konuları okunuyor"));

SS_MSG(topic_folder,
    EN("Topic {0} is written to {1}"),
    JA("トピック {0} を {1} に書き出します"),
    ZH_HANS("话题 {0} 写入 {1}"),
    ZH_HANT("話題 {0} 寫入 {1}"),
    KO("토픽 {0}을(를) {1}에 씁니다"),
    DE("Topic {0} wird nach {1} geschrieben"),
    FR("Le topic {0} est écrit dans {1}"),
    ES("El tópico {0} se escribe en {1}"),
    PT("O tópico {0} é gravado em {1}"),
    IT("Il topic {0} viene scritto in {1}"),
    NL("Topic {0} wordt geschreven naar {1}"),
    RU("Топик {0} записывается в {1}"),
    TR("{0} konusu {1} içine yazılıyor"));

SS_MSG(rig_frames,
    EN("Cameras triggered together share their frame names: {0}"),
    JA("同時に撮影するカメラはフレーム名を共有します: {0}"),
    ZH_HANS("同时触发的相机共用帧名：{0}"),
    ZH_HANT("同時觸發的相機共用影格名稱：{0}"),
    KO("함께 촬영하는 카메라는 프레임 이름을 공유합니다: {0}"),
    DE("Gemeinsam ausgelöste Kameras teilen ihre Bildnamen: {0}"),
    FR("Les caméras déclenchées ensemble partagent leurs noms d'images : {0}"),
    ES("Las cámaras disparadas a la vez comparten nombres de fotograma: {0}"),
    PT("Câmeras disparadas juntas compartilham os nomes dos quadros: {0}"),
    IT("Le camere scattate insieme condividono i nomi dei fotogrammi: {0}"),
    NL("Samen getriggerde camera's delen hun beeldnamen: {0}"),
    RU("Камеры, срабатывающие вместе, делят имена кадров: {0}"),
    TR("Birlikte tetiklenen kameralar kare adlarını paylaşır: {0}"));

SS_MSG(imu_used,
    EN("IMU: {0}"), JA("IMU: {0}"), ZH_HANS("IMU：{0}"), ZH_HANT("IMU：{0}"), KO("IMU: {0}"),
    DE("IMU: {0}"), FR("IMU : {0}"), ES("IMU: {0}"), PT("IMU: {0}"), IT("IMU: {0}"),
    NL("IMU: {0}"), RU("IMU: {0}"), TR("IMU: {0}"));

SS_MSG(gps_used,
    EN("GNSS: {0}"), JA("GNSS: {0}"), ZH_HANS("GNSS：{0}"), ZH_HANT("GNSS：{0}"), KO("GNSS: {0}"),
    DE("GNSS: {0}"), FR("GNSS : {0}"), ES("GNSS: {0}"), PT("GNSS: {0}"), IT("GNSS: {0}"),
    NL("GNSS: {0}"), RU("GNSS: {0}"), TR("GNSS: {0}"));

SS_MSG(manifest_written,
    EN("Sensor logs and manifest written to {0} (spirula sfm --manifest {0})"),
    JA("センサーログとマニフェストを {0} に書き出しました（spirula sfm --manifest {0}）"),
    ZH_HANS("传感器日志和清单已写入 {0}（spirula sfm --manifest {0}）"),
    ZH_HANT("感測器日誌和清單已寫入 {0}（spirula sfm --manifest {0}）"),
    KO("센서 로그와 매니페스트를 {0}에 기록했습니다(spirula sfm --manifest {0})"),
    DE("Sensorprotokolle und Manifest nach {0} geschrieben (spirula sfm --manifest {0})"),
    FR("Journaux de capteurs et manifeste écrits dans {0} (spirula sfm --manifest {0})"),
    ES("Registros de sensores y manifiesto escritos en {0} (spirula sfm --manifest {0})"),
    PT("Registros de sensores e manifesto gravados em {0} (spirula sfm --manifest {0})"),
    IT("Registri dei sensori e manifesto scritti in {0} (spirula sfm --manifest {0})"),
    NL("Sensorlogboeken en manifest geschreven naar {0} (spirula sfm --manifest {0})"),
    RU("Журналы датчиков и манифест записаны в {0} (spirula sfm --manifest {0})"),
    TR("Sensör kayıtları ve manifest {0} içine yazıldı (spirula sfm --manifest {0})"));

SS_MSG(calib_turned,
    EN("{0}: its calibration is not used, since the pictures are turned"),
    JA("{0}: 画像を回転するため、キャリブレーションは使いません"),
    ZH_HANS("{0}：图片经过旋转，不使用其标定"),
    ZH_HANT("{0}：圖片經過旋轉，不使用其校正"),
    KO("{0}: 사진을 회전하므로 캘리브레이션을 쓰지 않습니다"),
    DE("{0}: die Kalibrierung wird nicht verwendet, da die Bilder gedreht werden"),
    FR("{0} : sa calibration n'est pas utilisée, car les images sont tournées"),
    ES("{0}: no se usa su calibración, porque las imágenes se giran"),
    PT("{0}: a calibração não é usada, pois as imagens são giradas"),
    IT("{0}: la calibrazione non viene usata, perché le immagini sono ruotate"),
    NL("{0}: de kalibratie wordt niet gebruikt, omdat de beelden gedraaid worden"),
    RU("{0}: калибровка не используется, так как снимки повёрнуты"),
    TR("{0}: resimler döndürüldüğü için kalibrasyonu kullanılmıyor"));


// ===========================================================================
// spirula rosbag --help
// ===========================================================================

SS_MSG(help_about,
    EN("Lists a ROS bag's topics, their rates and clocks, and faults in their stamps. Frames and the LiDAR's cloud: spirula sam extract <bag>"),
    JA("ROS バッグのトピック、頻度、時計、タイムスタンプの問題を一覧します。フレームと LiDAR 点群: spirula sam extract <bag>"),
    ZH_HANS("列出 ROS bag 的话题、频率、时钟及时间戳问题。帧与 LiDAR 点云：spirula sam extract <bag>"),
    ZH_HANT("列出 ROS bag 的話題、頻率、時鐘及時間戳問題。影格與 LiDAR 點雲：spirula sam extract <bag>"),
    KO("ROS 백의 토픽, 빈도, 시계와 타임스탬프 문제를 나열합니다. 프레임과 LiDAR 점군: spirula sam extract <bag>"),
    DE("Listet die Topics eines ROS-Bags, Raten, Uhren und Fehler der Zeitstempel. Bilder und LiDAR-Wolke: spirula sam extract <bag>"),
    FR("Liste les topics d'un bag ROS, fréquences, horloges et défauts d'horodatage. Images et nuage LiDAR : spirula sam extract <bag>"),
    ES("Lista los tópicos de un bag de ROS, frecuencias, relojes y fallos de marcas. Fotogramas y nube LiDAR: spirula sam extract <bag>"),
    PT("Lista os tópicos de um bag ROS, taxas, relógios e falhas de carimbo. Quadros e nuvem LiDAR: spirula sam extract <bag>"),
    IT("Elenca i topic di un bag ROS, frequenze, orologi e difetti dei timestamp. Fotogrammi e nuvola LiDAR: spirula sam extract <bag>"),
    NL("Toont de topics van een ROS-bag, frequenties, klokken en fouten in tijdstempels. Beelden en LiDAR-wolk: spirula sam extract <bag>"),
    RU("Показывает топики ROS bag, частоты, часы и ошибки меток. Кадры и облако LiDAR: spirula sam extract <bag>"),
    TR("Bir ROS bag'in konularını, hızlarını, saatlerini ve damga hatalarını listeler. Kareler ve LiDAR bulutu: spirula sam extract <bag>"));

SS_MSG(help_threads,
    EN("threads that decompress the bag; 0 = every core"),
    JA("バッグを展開するスレッド数。0 = 全コア"),
    ZH_HANS("解压 bag 的线程数；0 = 全部核心"),
    ZH_HANT("解壓 bag 的執行緒數；0 = 全部核心"),
    KO("백 압축을 푸는 스레드 수, 0 = 모든 코어"),
    DE("Threads, die den Bag entpacken; 0 = alle Kerne"),
    FR("threads qui décompressent le bag ; 0 = tous les cœurs"),
    ES("hilos que descomprimen el bag; 0 = todos los núcleos"),
    PT("threads que descompactam o bag; 0 = todos os núcleos"),
    IT("thread che decomprimono il bag; 0 = tutti i core"),
    NL("threads die de bag uitpakken; 0 = alle kernen"),
    RU("потоки распаковки bag; 0 = все ядра"),
    TR("bag'i açan iş parçacıkları; 0 = tüm çekirdekler"));

// ---- The dataset screen ----

SS_MSG(kind_bag,
    EN("ROS bag"), JA("ROS bag ファイル"), ZH_HANS("ROS bag 文件"), ZH_HANT("ROS bag 檔"),
    KO("ROS bag 파일"), DE("ROS-Bag"), FR("bag ROS"), ES("bag de ROS"), PT("bag do ROS"),
    IT("bag ROS"), NL("ROS-bag"), RU("ROS bag"), TR("ROS bag"));

SS_MSG(row_bag_to,
    EN("ROS bag -> images/{0}"), JA("ROS bag → images/{0}"), ZH_HANS("ROS bag → images/{0}"),
    ZH_HANT("ROS bag → images/{0}"), KO("ROS bag → images/{0}"), DE("ROS-Bag -> images/{0}"),
    FR("bag ROS -> images/{0}"), ES("bag de ROS -> images/{0}"), PT("bag do ROS -> images/{0}"),
    IT("bag ROS -> images/{0}"), NL("ROS-bag -> images/{0}"), RU("ROS bag -> images/{0}"),
    TR("ROS bag -> images/{0}"));

SS_MSG(gui_reading,
    EN("reading, {0}%"), JA("読み込み中 {0}%"), ZH_HANS("读取中 {0}%"), ZH_HANT("讀取中 {0}%"),
    KO("읽는 중 {0}%"), DE("wird gelesen, {0} %"), FR("lecture, {0} %"), ES("leyendo, {0} %"),
    PT("lendo, {0}%"), IT("lettura, {0}%"), NL("wordt gelezen, {0}%"), RU("чтение, {0}%"),
    TR("okunuyor, %{0}"));

SS_MSG(gui_unreadable,
    EN("cannot be read"), JA("読み込めません"), ZH_HANS("无法读取"), ZH_HANT("無法讀取"),
    KO("읽을 수 없음"), DE("nicht lesbar"), FR("illisible"), ES("ilegible"), PT("ilegível"),
    IT("illeggibile"), NL("onleesbaar"), RU("не читается"), TR("okunamıyor"));

SS_MSG(gui_cameras,
    EN("cameras: {0}"), JA("カメラ {0} 台"), ZH_HANS("相机 {0} 台"), ZH_HANT("相機 {0} 台"),
    KO("카메라 {0}대"), DE("Kameras: {0}"), FR("caméras : {0}"), ES("cámaras: {0}"),
    PT("câmeras: {0}"), IT("fotocamere: {0}"), NL("camera's: {0}"), RU("камер: {0}"),
    TR("kamera: {0}"));

SS_MSG(gui_no_cameras,
    EN("No camera topics"), JA("カメラトピックなし"), ZH_HANS("没有相机话题"), ZH_HANT("沒有相機話題"),
    KO("카메라 토픽 없음"), DE("Keine Kamera-Topics"), FR("Aucun topic de caméra"),
    ES("Sin topics de cámara"), PT("Sem tópicos de câmara"), IT("Nessun topic di fotocamera"),
    NL("Geen cameratopics"), RU("Нет топиков камер"), TR("Kamera topic'i yok"));

SS_MSG(gui_cameras_help,
    EN("The camera topics written, each to a folder of its own. Pick them in the preview's Topics tab."),
    JA("書き出すカメラのトピックで、それぞれ専用のフォルダーに入ります。プレビューの「トピック」タブで選びます。"),
    ZH_HANS("写出的相机主题，各占一个文件夹。在预览的“主题”标签页中选择。"),
    ZH_HANT("寫出的相機主題，各占一個資料夾。在預覽的「主題」分頁中選擇。"),
    KO("기록할 카메라 토픽이며, 각각 자체 폴더에 들어갑니다. 미리보기의 토픽 탭에서 고릅니다."),
    DE("Die geschriebenen Kamera-Topics, jedes in einem eigenen Ordner. Gewählt werden sie im Vorschau-Tab „Topics“."),
    FR("Les topics de caméra écrits, chacun dans son propre dossier. Choisissez-les dans l'onglet Topics de l'aperçu."),
    ES("Los topics de cámara que se escriben, cada uno en su propia carpeta. Se eligen en la pestaña Topics de la vista previa."),
    PT("Os tópicos de câmera gravados, cada um em sua própria pasta. Escolha-os na aba Tópicos da pré-visualização."),
    IT("I topic delle fotocamere scritti, ognuno in una cartella propria. Si scelgono nella scheda Topic dell'anteprima."),
    NL("De cameratopics die worden geschreven, elk in een eigen map. Kies ze op het tabblad Topics van de voorvertoning."),
    RU("Записываемые топики камер, каждый в своей папке. Выбираются на вкладке «Топики» предпросмотра."),
    TR("Yazılan kamera konuları, her biri kendi klasöründe. Önizlemenin Konular sekmesinden seçilir."));

SS_MSG(gui_no_extract,
    EN("This build cannot write a ROS bag's frames: it has no frame extraction."),
    JA("このビルドは ROS bag のフレームを書き出せません（フレーム抽出がありません）。"),
    ZH_HANS("此版本无法写出 ROS bag 的帧：它没有帧提取功能。"),
    ZH_HANT("此版本無法寫出 ROS bag 的影格：它沒有影格擷取功能。"),
    KO("이 빌드는 ROS bag의 프레임을 기록할 수 없습니다. 프레임 추출이 없습니다."),
    DE("Dieser Build kann die Bilder einer ROS-Bag nicht schreiben: Ihm fehlt die Bildextraktion."),
    FR("Cette version ne peut pas écrire les images d'un bag ROS : elle n'a pas d'extraction d'images."),
    ES("Esta compilación no puede escribir los fotogramas de un bag de ROS: no tiene extracción de fotogramas."),
    PT("Esta compilação não consegue gravar os quadros de um bag do ROS: não tem extração de quadros."),
    IT("Questa build non può scrivere i fotogrammi di un bag ROS: non ha l'estrazione dei fotogrammi."),
    NL("Deze build kan de beelden van een ROS-bag niet schrijven: hij heeft geen beeldextractie."),
    RU("Эта сборка не может записать кадры ROS bag: в ней нет извлечения кадров."),
    TR("Bu derleme bir ROS bag'in karelerini yazamaz: kare çıkarma özelliği yok."));

SS_MSG(gui_not_read,
    EN("{0} has not been read yet; wait until its row says how many cameras it has."),
    JA("{0} はまだ読み込まれていません。行にカメラの台数が出るまでお待ちください。"),
    ZH_HANS("{0} 尚未读取完；请等到它那一行显示相机数量。"),
    ZH_HANT("{0} 尚未讀取完；請等到它那一列顯示相機數量。"),
    KO("{0}은(는) 아직 읽지 않았습니다. 행에 카메라 수가 표시될 때까지 기다리세요."),
    DE("{0} ist noch nicht gelesen; warten, bis seine Zeile die Zahl der Kameras zeigt."),
    FR("{0} n'est pas encore lu ; attendez que sa ligne indique combien de caméras il a."),
    ES("{0} aún no se ha leído; espere a que su fila indique cuántas cámaras tiene."),
    PT("{0} ainda não foi lido; espere até a linha dele mostrar quantas câmeras tem."),
    IT("{0} non è ancora stato letto; attendere che la sua riga indichi quante fotocamere ha."),
    NL("{0} is nog niet gelezen; wacht tot de rij laat zien hoeveel camera's het heeft."),
    RU("{0} ещё не прочитан; дождитесь, пока в его строке появится число камер."),
    TR("{0} henüz okunmadı; satırı kaç kamerası olduğunu gösterene kadar bekleyin."));

SS_MSG(gui_no_manifest,
    EN("{0} has no manifest.yaml: the bag's frames are reconstructed without its sensors or calibration."),
    JA("{0} に manifest.yaml がありません。bag のフレームはセンサーとキャリブレーションなしで再構成します。"),
    ZH_HANS("{0} 中没有 manifest.yaml：bag 的帧将在没有其传感器和标定的情况下重建。"),
    ZH_HANT("{0} 中沒有 manifest.yaml：bag 的影格將在沒有其感測器和校正的情況下重建。"),
    KO("{0}에 manifest.yaml이 없습니다. bag의 프레임은 센서와 캘리브레이션 없이 재구성합니다."),
    DE("{0} hat keine manifest.yaml: Die Bilder der Bag werden ohne ihre Sensoren und Kalibrierung rekonstruiert."),
    FR("{0} n'a pas de manifest.yaml : les images du bag sont reconstruites sans ses capteurs ni son étalonnage."),
    ES("{0} no tiene manifest.yaml: los fotogramas del bag se reconstruyen sin sus sensores ni su calibración."),
    PT("{0} não tem manifest.yaml: os quadros do bag são reconstruídos sem os seus sensores nem a calibração."),
    IT("{0} non ha manifest.yaml: i fotogrammi del bag sono ricostruiti senza i suoi sensori né la calibrazione."),
    NL("{0} heeft geen manifest.yaml: de beelden van de bag worden gereconstrueerd zonder sensoren of kalibratie."),
    RU("В {0} нет manifest.yaml: кадры bag восстанавливаются без его датчиков и калибровки."),
    TR("{0} içinde manifest.yaml yok: bag'in kareleri sensörleri ve kalibrasyonu olmadan yeniden oluşturulur."));

// ---- The preview's Details tab ----

SS_MSG(gui_section_topics,
    EN("All topics"), JA("すべてのトピック"), ZH_HANS("全部主题"), ZH_HANT("全部主題"),
    KO("모든 토픽"), DE("Alle Topics"), FR("Tous les topics"), ES("Todos los topics"),
    PT("Todos os tópicos"), IT("Tutti i topic"), NL("Alle topics"), RU("Все топики"),
    TR("Tüm konular"));

SS_MSG(gui_col_type,
    EN("type"), JA("型"), ZH_HANS("类型"), ZH_HANT("類型"), KO("타입"), DE("Typ"), FR("type"),
    ES("tipo"), PT("tipo"), IT("tipo"), NL("type"), RU("тип"), TR("tür"));

SS_MSG(gui_col_frame,
    EN("frame_id"), JA("frame_id"), ZH_HANS("frame_id"), ZH_HANT("frame_id"), KO("frame_id"),
    DE("frame_id"), FR("frame_id"), ES("frame_id"), PT("frame_id"), IT("frame_id"),
    NL("frame_id"), RU("frame_id"), TR("frame_id"));

SS_MSG(gui_has_gyro,
    EN("gyro"), JA("ジャイロ"), ZH_HANS("陀螺仪"), ZH_HANT("陀螺儀"), KO("자이로"), DE("Gyro"),
    FR("gyro"), ES("giroscopio"), PT("giroscópio"), IT("giroscopio"), NL("gyro"),
    RU("гироскоп"), TR("jiroskop"));

SS_MSG(gui_has_accel,
    EN("accelerometer"), JA("加速度計"), ZH_HANS("加速度计"), ZH_HANT("加速度計"), KO("가속도계"),
    DE("Beschleunigungssensor"), FR("accéléromètre"), ES("acelerómetro"), PT("acelerômetro"),
    IT("accelerometro"), NL("versnellingsmeter"), RU("акселерометр"), TR("ivmeölçer"));

SS_MSG(gui_has_orientation,
    EN("orientation"), JA("姿勢"), ZH_HANS("姿态"), ZH_HANT("姿態"), KO("자세"), DE("Lage"),
    FR("orientation"), ES("orientación"), PT("orientação"), IT("orientamento"), NL("oriëntatie"),
    RU("ориентация"), TR("yönelim"));

SS_MSG(gui_accel_in_g,
    EN("accelerometer in g"), JA("加速度は g 単位"), ZH_HANS("加速度以 g 为单位"),
    ZH_HANT("加速度以 g 為單位"), KO("가속도 단위 g"), DE("Beschleunigung in g"),
    FR("accélération en g"), ES("aceleración en g"), PT("aceleração em g"),
    IT("accelerazione in g"), NL("versnelling in g"), RU("ускорение в g"), TR("ivme g cinsinden"));

SS_MSG(gui_section_clocks,
    EN("Clocks"), JA("時計"), ZH_HANS("时钟"), ZH_HANT("時鐘"), KO("시계"), DE("Uhren"),
    FR("Horloges"), ES("Relojes"), PT("Relógios"), IT("Orologi"), NL("Klokken"), RU("Часы"),
    TR("Saatler"));

SS_MSG(gui_clocks_help,
    EN("Each sensor's stamp minus the time the bag recorded it, and how much that varies. Sensors far apart here do not share a clock."),
    JA("各センサーのタイムスタンプからバッグの記録時刻を引いた値と、そのばらつきです。ここで大きく離れたセンサーは時計を共有していません。"),
    ZH_HANS("各传感器的时间戳减去包的记录时间，以及其波动。此处相差很大的传感器不共用时钟。"),
    ZH_HANT("各感測器的時間戳減去包的記錄時間，以及其波動。此處相差很大的感測器不共用時鐘。"),
    KO("각 센서의 타임스탬프에서 백의 기록 시각을 뺀 값과 그 흔들림입니다. 여기서 크게 다른 센서는 시계를 공유하지 않습니다."),
    DE("Zeitstempel jedes Sensors minus Aufnahmezeit der Bag, und wie stark das schwankt. Weit auseinanderliegende Sensoren teilen keine Uhr."),
    FR("Horodatage de chaque capteur moins l'heure d'enregistrement du bag, et sa dispersion. Des capteurs très écartés ici n'ont pas la même horloge."),
    ES("Marca de cada sensor menos la hora en que el bag la grabó, y cuánto varía. Sensores muy separados aquí no comparten reloj."),
    PT("Carimbo de cada sensor menos a hora em que o bag o gravou, e quanto varia. Sensores muito afastados aqui não partilham relógio."),
    IT("Timestamp di ogni sensore meno l'ora di registrazione del bag, e quanto varia. Sensori molto distanti qui non condividono l'orologio."),
    NL("Tijdstempel van elke sensor min de opnametijd van de bag, en hoeveel dat varieert. Sensoren die hier ver uiteen liggen delen geen klok."),
    RU("Метка каждого датчика минус время записи в бэг и её разброс. Датчики, далеко разошедшиеся здесь, не делят часы."),
    TR("Her sensörün zaman damgası eksi bag'in kayıt zamanı ve ne kadar değiştiği. Burada çok ayrışan sensörler aynı saati paylaşmaz."));

SS_MSG(gui_col_offset,
    EN("offset (s)"), JA("差（秒）"), ZH_HANS("偏移（秒）"), ZH_HANT("偏移（秒）"), KO("차이(초)"),
    DE("Versatz (s)"), FR("décalage (s)"), ES("desfase (s)"), PT("desvio (s)"),
    IT("scarto (s)"), NL("verschil (s)"), RU("сдвиг (с)"), TR("fark (sn)"));

SS_MSG(gui_col_spread,
    EN("spread (s)"), JA("ばらつき（秒）"), ZH_HANS("波动（秒）"), ZH_HANT("波動（秒）"),
    KO("흔들림(초)"), DE("Streuung (s)"), FR("dispersion (s)"), ES("dispersión (s)"),
    PT("dispersão (s)"), IT("dispersione (s)"), NL("spreiding (s)"), RU("разброс (с)"),
    TR("sapma (sn)"));

SS_MSG(gui_clock_record,
    EN("its own stamps unusable: the record time is used"),
    JA("自身のタイムスタンプが使えないため記録時刻を使います"),
    ZH_HANS("自身时间戳不可用：改用记录时间"), ZH_HANT("自身時間戳不可用：改用記錄時間"),
    KO("자체 타임스탬프를 쓸 수 없어 기록 시각을 씁니다"),
    DE("eigene Zeitstempel unbrauchbar: die Aufnahmezeit gilt"),
    FR("horodatage inutilisable : l'heure d'enregistrement sert"),
    ES("marcas propias inservibles: se usa la hora de grabación"),
    PT("carimbos próprios inutilizáveis: usa-se a hora de gravação"),
    IT("timestamp propri inutilizzabili: si usa l'ora di registrazione"),
    NL("eigen tijdstempels onbruikbaar: de opnametijd telt"),
    RU("свои метки непригодны: берётся время записи"),
    TR("kendi damgaları kullanılamaz: kayıt zamanı kullanılır"));

SS_MSG(gui_section_tf,
    EN("Fixed transforms (tf)"), JA("固定の変換（tf）"), ZH_HANS("固定变换（tf）"),
    ZH_HANT("固定變換（tf）"), KO("고정 변환(tf)"), DE("Feste Transformationen (tf)"),
    FR("Transformations fixes (tf)"), ES("Transformaciones fijas (tf)"),
    PT("Transformações fixas (tf)"), IT("Trasformazioni fisse (tf)"),
    NL("Vaste transformaties (tf)"), RU("Постоянные преобразования (tf)"),
    TR("Sabit dönüşümler (tf)"));

SS_MSG(gui_col_parent,
    EN("parent"), JA("親"), ZH_HANS("父坐标系"), ZH_HANT("父座標系"), KO("부모"), DE("Eltern"),
    FR("parent"), ES("padre"), PT("pai"), IT("padre"), NL("ouder"), RU("родитель"), TR("üst"));

SS_MSG(gui_col_child,
    EN("child"), JA("子"), ZH_HANS("子坐标系"), ZH_HANT("子座標系"), KO("자식"), DE("Kind"),
    FR("enfant"), ES("hijo"), PT("filho"), IT("figlio"), NL("kind"), RU("потомок"), TR("alt"));

SS_MSG(gui_col_translation,
    EN("translation (m)"), JA("並進（m）"), ZH_HANS("平移（米）"), ZH_HANT("平移（公尺）"),
    KO("이동(m)"), DE("Verschiebung (m)"), FR("translation (m)"), ES("traslación (m)"),
    PT("translação (m)"), IT("traslazione (m)"), NL("verschuiving (m)"), RU("сдвиг (м)"),
    TR("öteleme (m)"));

SS_MSG(gui_auto,
    EN("automatic ({0})"), JA("自動（{0}）"), ZH_HANS("自动（{0}）"), ZH_HANT("自動（{0}）"),
    KO("자동 ({0})"), DE("automatisch ({0})"), FR("automatique ({0})"), ES("automático ({0})"),
    PT("automático ({0})"), IT("automatico ({0})"), NL("automatisch ({0})"),
    RU("автоматически ({0})"), TR("otomatik ({0})"));

SS_MSG(gui_none,
    EN("none"), JA("なし"), ZH_HANS("无"), ZH_HANT("無"), KO("없음"), DE("keine"), FR("aucun"),
    ES("ninguno"), PT("nenhum"), IT("nessuno"), NL("geen"), RU("нет"), TR("yok"));

SS_MSG(gui_section_cameras,
    EN("Cameras"), JA("カメラ"), ZH_HANS("相机"), ZH_HANT("相機"), KO("카메라"), DE("Kameras"),
    FR("Caméras"), ES("Cámaras"), PT("Câmeras"), IT("Fotocamere"), NL("Camera's"),
    RU("Камеры"), TR("Kameralar"));

SS_MSG(gui_col_size,
    EN("size"), JA("サイズ"), ZH_HANS("尺寸"), ZH_HANT("尺寸"), KO("크기"), DE("Größe"),
    FR("taille"), ES("tamaño"), PT("tamanho"), IT("dimensione"), NL("grootte"), RU("размер"),
    TR("boyut"));

SS_MSG(gui_col_lens,
    EN("lens"), JA("レンズ"), ZH_HANS("镜头"), ZH_HANT("鏡頭"), KO("렌즈"), DE("Objektiv"),
    FR("objectif"), ES("lente"), PT("lente"), IT("obiettivo"), NL("lens"), RU("объектив"),
    TR("lens"));

SS_MSG(gui_camera,
    EN("Camera"), JA("カメラ"), ZH_HANS("相机"), ZH_HANT("相機"), KO("카메라"), DE("Kamera"),
    FR("Caméra"), ES("Cámara"), PT("Câmera"), IT("Fotocamera"), NL("Camera"), RU("Камера"),
    TR("Kamera"));

SS_MSG(gui_sweeps_of,
    EN("LiDAR sweeps: {0}"),
    JA("LiDAR スイープ: {0}"),
    ZH_HANS("LiDAR 扫描帧：{0}"),
    ZH_HANT("LiDAR 掃描幀：{0}"),
    KO("LiDAR 스윕: {0}"),
    DE("LiDAR-Sweeps: {0}"),
    FR("Balayages LiDAR : {0}"),
    ES("Barridos LiDAR: {0}"),
    PT("Passadas do LiDAR: {0}"),
    IT("Spazzate LiDAR: {0}"),
    NL("LiDAR-sweeps: {0}"),
    RU("Развёртки LiDAR: {0}"),
    TR("LiDAR süpürmeleri: {0}"));

SS_MSG(gui_sweep_picture,
    EN("Top: from above, a ring every {0} m. Bottom: all around the sensor, by distance."),
    JA("上: 真上から、{0} m ごとに輪。下: センサーの全周、距離で色分け。"),
    ZH_HANS("上：俯视，每 {0} 米一圈。下：传感器四周，按距离着色。"),
    ZH_HANT("上：俯視，每 {0} 公尺一圈。下：感測器四周，按距離著色。"),
    KO("위: 위에서 본 모습, {0} m마다 원. 아래: 센서 주위 전체, 거리별 색."),
    DE("Oben: von oben, ein Ring alle {0} m. Unten: rund um den Sensor, nach Entfernung."),
    FR("Haut : vu de dessus, un cercle tous les {0} m. Bas : tout autour du capteur, selon la distance."),
    ES("Arriba: desde arriba, un anillo cada {0} m. Abajo: alrededor del sensor, según la distancia."),
    PT("Em cima: de cima, um anel a cada {0} m. Em baixo: em volta do sensor, pela distância."),
    IT("Sopra: dall'alto, un anello ogni {0} m. Sotto: tutto intorno al sensore, per distanza."),
    NL("Boven: van boven, een ring per {0} m. Onder: rondom de sensor, op afstand."),
    RU("Вверху: вид сверху, кольцо каждые {0} м. Внизу: вокруг датчика, по расстоянию."),
    TR("Üst: üstten, her {0} m'de bir halka. Alt: sensörün çevresi, uzaklığa göre."));

SS_MSG(gui_overlay_help,
    EN("Looks drawn on, an overlay or a debug view: written only when ticked."),
    JA("描き込まれた画像（オーバーレイやデバッグ表示）のようです。チェックしたときだけ書き出します。"),
    ZH_HANS("看起来是叠加绘制的画面（覆盖层或调试视图）：只有勾选时才写出。"),
    ZH_HANT("看起來是疊加繪製的畫面（覆蓋層或除錯檢視）：只有勾選時才寫出。"),
    KO("덧그린 화면(오버레이, 디버그 화면)으로 보입니다. 체크했을 때만 기록합니다."),
    DE("Sieht gezeichnet aus, ein Overlay oder eine Debug-Ansicht: wird nur angehakt geschrieben."),
    FR("Semble dessiné, une surimpression ou une vue de débogage : écrit seulement si coché."),
    ES("Parece dibujado, una superposición o una vista de depuración: solo se escribe si se marca."),
    PT("Parece desenhado, uma sobreposição ou uma visão de depuração: só é gravado se marcado."),
    IT("Sembra disegnato, una sovrapposizione o una vista di debug: scritto solo se spuntato."),
    NL("Lijkt getekend, een overlay of een debugweergave: alleen geschreven als aangevinkt."),
    RU("Похоже на нарисованное -- наложение или отладочный вид: записывается, только если отмечено."),
    TR("Üzerine çizilmiş görünüyor, bir kaplama ya da hata ayıklama görünümü: yalnızca işaretliyse yazılır."));

SS_MSG(gui_rig_member,
    EN("rig {0}"), JA("リグ {0}"), ZH_HANS("装置 {0}"), ZH_HANT("裝置 {0}"), KO("리그 {0}"),
    DE("Rig {0}"), FR("rig {0}"), ES("rig {0}"), PT("rig {0}"), IT("rig {0}"), NL("rig {0}"),
    RU("риг {0}"), TR("düzenek {0}"));

SS_MSG(gui_uncalibrated,
    EN("no calibration"), JA("キャリブレーションなし"), ZH_HANS("无标定"), ZH_HANT("無校正"),
    KO("캘리브레이션 없음"), DE("keine Kalibrierung"), FR("pas d'étalonnage"),
    ES("sin calibración"), PT("sem calibração"), IT("nessuna calibrazione"),
    NL("geen kalibratie"), RU("нет калибровки"), TR("kalibrasyon yok"));

SS_MSG(gui_lens_by_name,
    EN("{0}, by its name"), JA("{0}（名前から）"), ZH_HANS("{0}（据名称）"), ZH_HANT("{0}（依名稱）"),
    KO("{0} (이름으로 판단)"), DE("{0}, nach dem Namen"), FR("{0}, d'après son nom"),
    ES("{0}, por su nombre"), PT("{0}, pelo nome"), IT("{0}, dal nome"),
    NL("{0}, naar de naam"), RU("{0}, по названию"), TR("{0}, adına göre"));

SS_MSG(gui_use_calibration,
    EN("Use the bag's calibration"), JA("bag のキャリブレーションを使う"),
    ZH_HANS("使用 bag 中的标定"), ZH_HANT("使用 bag 中的校正"), KO("bag의 캘리브레이션 사용"),
    DE("Kalibrierung der Bag verwenden"), FR("Utiliser l'étalonnage du bag"),
    ES("Usar la calibración del bag"), PT("Usar a calibração do bag"),
    IT("Usare la calibrazione del bag"), NL("De kalibratie van de bag gebruiken"),
    RU("Использовать калибровку из bag"), TR("Bag'in kalibrasyonunu kullan"));

SS_MSG(gui_use_calibration_help,
    EN("Each calibrated camera starts from its CameraInfo and is fitted with the lens model it names."),
    JA("キャリブレーションのあるカメラは CameraInfo から始め、そこに書かれたレンズモデルで合わせます。"),
    ZH_HANS("有标定的相机从其 CameraInfo 开始，并用其中指明的镜头模型拟合。"),
    ZH_HANT("有校正的相機從其 CameraInfo 開始，並用其中指明的鏡頭模型擬合。"),
    KO("캘리브레이션이 있는 카메라는 CameraInfo에서 시작하고, 거기 적힌 렌즈 모델로 맞춥니다."),
    DE("Jede kalibrierte Kamera beginnt mit ihrer CameraInfo und wird mit dem dort genannten Objektivmodell angepasst."),
    FR("Chaque caméra étalonnée part de son CameraInfo et est ajustée avec le modèle d'objectif qu'il nomme."),
    ES("Cada cámara calibrada parte de su CameraInfo y se ajusta con el modelo de lente que indica."),
    PT("Cada câmera calibrada parte do seu CameraInfo e é ajustada com o modelo de lente que ele indica."),
    IT("Ogni fotocamera calibrata parte dal suo CameraInfo ed è adattata con il modello di obiettivo che indica."),
    NL("Elke gekalibreerde camera begint bij zijn CameraInfo en wordt gepast met het lensmodel dat die noemt."),
    RU("Каждая откалиброванная камера начинает с её CameraInfo и подгоняется по названной там модели объектива."),
    TR("Kalibre edilmiş her kamera kendi CameraInfo'sundan başlar ve orada adı geçen lens modeliyle uydurulur."));

SS_MSG(gui_rig,
    EN("Cameras triggered together are a rig"), JA("同時に撮るカメラはリグにする"),
    ZH_HANS("同时触发的相机组成装置"), ZH_HANT("同時觸發的相機組成裝置"),
    KO("함께 트리거되는 카메라는 리그로"), DE("Gemeinsam ausgelöste Kameras sind ein Rig"),
    FR("Les caméras déclenchées ensemble forment un rig"),
    ES("Las cámaras disparadas a la vez forman un rig"),
    PT("Câmeras disparadas juntas formam um rig"),
    IT("Le fotocamere scattate insieme formano un rig"),
    NL("Samen getriggerde camera's vormen een rig"),
    RU("Камеры, снимающие вместе, -- это риг"), TR("Birlikte tetiklenen kameralar bir düzenektir"));

SS_MSG(gui_rig_help,
    EN("Their frames share names and one pose an instant. A frame taken off the rig's beat is not written."),
    JA("フレームは名前を共有し、瞬間ごとに 1 つの姿勢になります。リグの拍子から外れて撮られたフレームは書き出しません。"),
    ZH_HANS("它们的帧共用文件名，每个瞬间一个位姿。偏离装置节拍拍下的帧不会写出。"),
    ZH_HANT("它們的影格共用檔名，每個瞬間一個姿態。偏離裝置節拍拍下的影格不會寫出。"),
    KO("프레임은 이름을 공유하고 순간마다 자세 하나가 됩니다. 리그의 박자에서 벗어나 찍힌 프레임은 기록하지 않습니다."),
    DE("Ihre Bilder teilen Namen und eine Pose je Augenblick. Ein Bild außerhalb des Rig-Takts wird nicht geschrieben."),
    FR("Leurs images partagent les noms et une pose par instant. Une image prise hors du rythme du rig n'est pas écrite."),
    ES("Sus fotogramas comparten nombres y una pose por instante. Un fotograma tomado fuera del ritmo del rig no se escribe."),
    PT("Os seus quadros partilham nomes e uma pose por instante. Um quadro tirado fora do ritmo do rig não é gravado."),
    IT("I loro fotogrammi condividono i nomi e una posa per istante. Un fotogramma fuori dal ritmo del rig non è scritto."),
    NL("Hun beelden delen namen en één pose per moment. Een beeld buiten de maat van de rig wordt niet geschreven."),
    RU("Их кадры делят имена и одну позу на момент. Кадр, снятый не в такт ригу, не записывается."),
    TR("Kareleri adları ve her an için tek duruşu paylaşır. Düzeneğin temposu dışında çekilen kare yazılmaz."));

SS_MSG(gui_section_sensors,
    EN("Sensors"), JA("センサー"), ZH_HANS("传感器"), ZH_HANT("感測器"), KO("센서"),
    DE("Sensoren"), FR("Capteurs"), ES("Sensores"), PT("Sensores"), IT("Sensori"),
    NL("Sensoren"), RU("Датчики"), TR("Sensörler"));

SS_MSG(gui_imu,
    EN("IMU"), JA("IMU"), ZH_HANS("IMU"), ZH_HANT("IMU"), KO("IMU"), DE("IMU"), FR("IMU"),
    ES("IMU"), PT("IMU"), IT("IMU"), NL("IMU"), RU("IMU"), TR("IMU"));

SS_MSG(gui_camera_imu,
    EN("Camera IMU"), JA("カメラ IMU"), ZH_HANS("相机 IMU"), ZH_HANT("相機 IMU"), KO("카메라 IMU"),
    DE("Kamera-IMU"), FR("IMU caméra"), ES("IMU de la cámara"), PT("IMU da câmara"),
    IT("IMU della fotocamera"), NL("Camera-IMU"), RU("IMU камеры"), TR("Kamera IMU’su"));

SS_MSG(gui_lidar_imu,
    EN("LiDAR IMU"), JA("LiDAR IMU"), ZH_HANS("LiDAR IMU"), ZH_HANT("LiDAR IMU"), KO("LiDAR IMU"),
    DE("LiDAR-IMU"), FR("IMU LiDAR"), ES("IMU del LiDAR"), PT("IMU do LiDAR"),
    IT("IMU del LiDAR"), NL("LiDAR-IMU"), RU("IMU лидара"), TR("LiDAR IMU’su"));

SS_MSG(gui_imu_help,
    EN("Timed against the frames, for tracking and reconstruction. Automatic: the fastest IMU, else an odometry topic's orientation."),
    JA("フレームと時刻を合わせ、追跡と再構成に使います。自動では最も速い IMU、なければオドメトリの姿勢を使います。"),
    ZH_HANS("与帧对齐时间，供跟踪和重建使用。自动选最快的 IMU，没有时用里程计的姿态。"),
    ZH_HANT("與影格對齊時間，供追蹤和重建使用。自動選最快的 IMU，沒有時用里程計的姿態。"),
    KO("프레임과 시간을 맞춰 추적과 재구성에 씁니다. 자동은 가장 빠른 IMU, 없으면 오도메트리의 자세를 씁니다."),
    DE("Zeitlich an die Bilder angepasst, für Spur und Rekonstruktion. Automatisch: die schnellste IMU, sonst die Lage einer Odometrie."),
    FR("Calé sur les images, pour le suivi et la reconstruction. Automatique : l'IMU la plus rapide, sinon l'orientation d'une odométrie."),
    ES("Sincronizado con los fotogramas, para el seguimiento y la reconstrucción. Automático: la IMU más rápida, si no la orientación de una odometría."),
    PT("Sincronizado com os quadros, para o rastreio e a reconstrução. Automático: a IMU mais rápida, senão a orientação de uma odometria."),
    IT("Sincronizzato con i fotogrammi, per tracciamento e ricostruzione. Automatico: l'IMU più veloce, altrimenti l'orientamento di un'odometria."),
    NL("Op de beelden afgestemd, voor spoor en reconstructie. Automatisch: de snelste IMU, anders de oriëntatie van een odometrie."),
    RU("Сверяется по времени с кадрами, для трека и реконструкции. Автоматически: самый быстрый IMU, иначе ориентация одометрии."),
    TR("Karelere göre zamanlanır; iz ve yeniden oluşturma için. Otomatik: en hızlı IMU, yoksa bir odometrinin yönelimi."));

SS_MSG(gui_gps,
    EN("GNSS"), JA("GNSS"), ZH_HANS("GNSS"), ZH_HANT("GNSS"), KO("GNSS"), DE("GNSS"), FR("GNSS"),
    ES("GNSS"), PT("GNSS"), IT("GNSS"), NL("GNSS"), RU("GNSS"), TR("GNSS"));

SS_MSG(gui_section_notes,
    EN("What reading it found"), JA("読み込んで分かったこと"), ZH_HANS("读取时发现的情况"),
    ZH_HANT("讀取時發現的情況"), KO("읽으며 알게 된 것"), DE("Was das Lesen ergab"),
    FR("Ce que la lecture a trouvé"), ES("Lo que encontró la lectura"),
    PT("O que a leitura encontrou"), IT("Cosa ha trovato la lettura"),
    NL("Wat het lezen opleverde"), RU("Что нашлось при чтении"), TR("Okurken bulunanlar"));

SS_MSG(gui_lidar,
    EN("LiDAR"), JA("LiDAR"), ZH_HANS("LiDAR"), ZH_HANT("LiDAR"), KO("LiDAR"), DE("LiDAR"), FR("LiDAR"), ES("LiDAR"), PT("LiDAR"), IT("LiDAR"), NL("LiDAR"), RU("LiDAR"), TR("LiDAR"));

SS_MSG(gui_lidar_help,
    EN("Its sweeps are followed into a point cloud, with the IMU where there is one. The reconstruction is placed in the cloud, and depth and normals come from it."),
    JA("スイープを追跡して点群にします。IMU があれば併用します。再構成はこの点群の中に配置され、深度と法線も点群から得ます。"),
    ZH_HANS("跟踪其扫描帧并生成点云，有 IMU 时一并使用。重建会定位到点云中，深度与法线也来自点云。"),
    ZH_HANT("追蹤其掃描幀並產生點雲，有 IMU 時一併使用。重建會定位到點雲中，深度與法線也來自點雲。"),
    KO("스윕을 추적해 점군으로 만들며, IMU가 있으면 함께 씁니다. 재구성은 점군 안에 배치되고 깊이와 법선도 점군에서 얻습니다."),
    DE("Seine Sweeps werden zu einer Punktwolke verfolgt, mit der IMU, wo es eine gibt. Die Rekonstruktion wird in die Wolke gesetzt; Tiefe und Normalen kommen aus ihr."),
    FR("Ses balayages sont suivis pour former un nuage de points, avec l'IMU s'il y en a une. La reconstruction est placée dans le nuage, d'où viennent profondeur et normales."),
    ES("Sus barridos se siguen hasta formar una nube de puntos, con la IMU si la hay. La reconstrucción se coloca en la nube, de la que salen la profundidad y las normales."),
    PT("Suas passadas são seguidas até formar uma nuvem de pontos, com a IMU quando houver. A reconstrução é posicionada na nuvem, de onde vêm a profundidade e as normais."),
    IT("Le sue spazzate vengono seguite fino a formare una nuvola di punti, con l'IMU se c'è. La ricostruzione è collocata nella nuvola, da cui vengono profondità e normali."),
    NL("De sweeps worden gevolgd tot een puntenwolk, met de IMU als die er is. De reconstructie wordt in de wolk geplaatst; diepte en normalen komen eruit."),
    RU("Его развёртки отслеживаются и складываются в облако точек, с IMU, если он есть. Реконструкция размещается в облаке; глубина и нормали берутся из него."),
    TR("Süpürmeleri izlenerek bir nokta bulutu oluşturulur; varsa IMU da kullanılır. Yeniden oluşturma buluta yerleştirilir; derinlik ve normaller ondan gelir."));

SS_MSG(gui_no_lidar,
    EN("No LiDAR topics"),
    JA("LiDAR トピックがありません"),
    ZH_HANS("没有 LiDAR 话题"),
    ZH_HANT("沒有 LiDAR 話題"),
    KO("LiDAR 토픽 없음"),
    DE("Keine LiDAR-Topics"),
    FR("Aucun topic LiDAR"),
    ES("Sin tópicos LiDAR"),
    PT("Sem tópicos LiDAR"),
    IT("Nessun topic LiDAR"),
    NL("Geen LiDAR-topics"),
    RU("Нет топиков LiDAR"),
    TR("LiDAR konusu yok"));

SS_MSG(gui_lidar_untracked,
    EN("Camera tracking is off. With it on, the camera and the LiDAR are followed as one rig, which places the pictures better."),
    JA("カメラ追跡がオフです。オンにすると、カメラと LiDAR を 1 つのリグとして追跡し、画像の位置がより正確になります。"),
    ZH_HANS("相机跟踪已关闭。开启后，相机和 LiDAR 会作为一个机组一起跟踪，图像定位更准确。"),
    ZH_HANT("相機追蹤已關閉。開啟後，相機和 LiDAR 會作為一個機組一起追蹤，影像定位更準確。"),
    KO("카메라 추적이 꺼져 있습니다. 켜면 카메라와 LiDAR를 하나의 리그로 추적해 이미지 위치가 더 정확해집니다."),
    DE("Die Kameraverfolgung ist aus. Ist sie an, werden Kamera und LiDAR als ein Rig verfolgt, was die Bilder genauer platziert."),
    FR("Le suivi de caméra est désactivé. Activé, la caméra et le LiDAR sont suivis comme un seul rig, ce qui place mieux les images."),
    ES("El seguimiento de cámara está desactivado. Activado, la cámara y el LiDAR se siguen como un solo rig, lo que sitúa mejor las imágenes."),
    PT("O rastreio da câmera está desligado. Ligado, a câmera e o LiDAR são seguidos como um só rig, o que posiciona melhor as imagens."),
    IT("Il tracciamento camera è disattivato. Attivandolo, camera e LiDAR vengono seguiti come un unico rig, e le immagini sono collocate meglio."),
    NL("Camera volgen staat uit. Staat het aan, dan worden camera en LiDAR als één rig gevolgd, wat de beelden beter plaatst."),
    RU("Отслеживание камеры выключено. Если его включить, камера и LiDAR отслеживаются как один риг, и кадры размещаются точнее."),
    TR("Kamera izleme kapalı. Açıkken kamera ve LiDAR tek bir rig olarak izlenir; bu, görüntüleri daha doğru yerleştirir."));

SS_MSG(lidar_cloud,
    EN("LiDAR cloud: {0}"),
    JA("LiDAR 点群: {0}"),
    ZH_HANS("LiDAR 点云：{0}"),
    ZH_HANT("LiDAR 點雲：{0}"),
    KO("LiDAR 점군: {0}"),
    DE("LiDAR-Wolke: {0}"),
    FR("Nuage LiDAR : {0}"),
    ES("Nube LiDAR: {0}"),
    PT("Nuvem LiDAR: {0}"),
    IT("Nuvola LiDAR: {0}"),
    NL("LiDAR-wolk: {0}"),
    RU("Облако LiDAR: {0}"),
    TR("LiDAR bulutu: {0}"));

SS_MSG(lidar_slam_off,
    EN("Warning: the camera is not followed. With camera tracking on, the camera and the LiDAR are followed as one rig, which places the pictures better."),
    JA("警告: カメラは追跡されません。カメラ追跡をオンにすると、カメラと LiDAR を 1 つのリグとして追跡し、画像の位置がより正確になります。"),
    ZH_HANS("警告：未跟踪相机。开启相机跟踪后，相机和 LiDAR 会作为一个机组一起跟踪，图像定位更准确。"),
    ZH_HANT("警告：未追蹤相機。開啟相機追蹤後，相機和 LiDAR 會作為一個機組一起追蹤，影像定位更準確。"),
    KO("경고: 카메라를 추적하지 않습니다. 카메라 추적을 켜면 카메라와 LiDAR를 하나의 리그로 추적해 이미지 위치가 더 정확해집니다."),
    DE("Warnung: Die Kamera wird nicht verfolgt. Mit Kameraverfolgung werden Kamera und LiDAR als ein Rig verfolgt, was die Bilder genauer platziert."),
    FR("Avertissement : la caméra n'est pas suivie. Avec le suivi de caméra, la caméra et le LiDAR sont suivis comme un seul rig, ce qui place mieux les images."),
    ES("Aviso: no se sigue la cámara. Con el seguimiento de cámara, la cámara y el LiDAR se siguen como un solo rig, lo que sitúa mejor las imágenes."),
    PT("Aviso: a câmera não é seguida. Com o rastreio da câmera, a câmera e o LiDAR são seguidos como um só rig, o que posiciona melhor as imagens."),
    IT("Avviso: la camera non viene seguita. Con il tracciamento camera, camera e LiDAR vengono seguiti come un unico rig, e le immagini sono collocate meglio."),
    NL("Waarschuwing: de camera wordt niet gevolgd. Met camera volgen aan worden camera en LiDAR als één rig gevolgd, wat de beelden beter plaatst."),
    RU("Предупреждение: камера не отслеживается. С отслеживанием камеры камера и LiDAR отслеживаются как один риг, и кадры размещаются точнее."),
    TR("Uyarı: kamera izlenmiyor. Kamera izleme açıkken kamera ve LiDAR tek bir rig olarak izlenir; bu, görüntüleri daha doğru yerleştirir."));

SS_MSG(lidar_fused,
    EN("{0}: follows the LiDAR as one rig. Frames posed by it: {1} of {2}   Clock offset: {3} ms   Turn error: {4} deg"),
    JA("{0}: LiDAR と 1 つのリグとして追跡します。LiDAR で姿勢を決めたフレーム: {1} / {2}   時計のずれ: {3} ms   回転誤差: {4} 度"),
    ZH_HANS("{0}：与 LiDAR 作为一个机组跟踪。由 LiDAR 定姿的帧：{1} / {2}   时钟偏移：{3} ms   旋转误差：{4} 度"),
    ZH_HANT("{0}：與 LiDAR 作為一個機組追蹤。由 LiDAR 定姿的影格：{1} / {2}   時鐘偏移：{3} ms   旋轉誤差：{4} 度"),
    KO("{0}: LiDAR와 하나의 리그로 추적합니다. LiDAR로 포즈를 정한 프레임: {1} / {2}   시계 오프셋: {3} ms   회전 오차: {4}도"),
    DE("{0}: folgt dem LiDAR als ein Rig. Vom LiDAR verortete Bilder: {1} von {2}   Uhrversatz: {3} ms   Drehfehler: {4} Grad"),
    FR("{0} : suit le LiDAR comme un seul rig. Images posées par le LiDAR : {1} sur {2}   Décalage d'horloge : {3} ms   Erreur de rotation : {4} degrés"),
    ES("{0}: sigue al LiDAR como un solo rig. Fotogramas situados por el LiDAR: {1} de {2}   Desfase de reloj: {3} ms   Error de giro: {4} grados"),
    PT("{0}: segue o LiDAR como um só rig. Quadros posicionados pelo LiDAR: {1} de {2}   Desvio de relógio: {3} ms   Erro de giro: {4} graus"),
    IT("{0}: segue il LiDAR come un unico rig. Fotogrammi collocati dal LiDAR: {1} di {2}   Scarto d'orologio: {3} ms   Errore di rotazione: {4} gradi"),
    NL("{0}: volgt de LiDAR als één rig. Beelden met een pose van de LiDAR: {1} van {2}   Klokverschil: {3} ms   Draaifout: {4} graden"),
    RU("{0}: отслеживается вместе с LiDAR как один риг. Кадров с позой от LiDAR: {1} из {2}   Сдвиг часов: {3} мс   Ошибка поворота: {4} град."),
    TR("{0}: LiDAR ile tek bir rig olarak izlenir. LiDAR'ın konumlandırdığı kare: {1} / {2}   Saat farkı: {3} ms   Dönüş hatası: {4} derece"));

SS_MSG(lidar_placed,
    EN("{0}: placed on the LiDAR. Offset: {1} {2} {3} cm   Clock offset: {4} ms   Focal length: {5} px   Fit error: {6} px"),
    JA("{0}: LiDAR 上に配置しました。オフセット: {1} {2} {3} cm   時計のずれ: {4} ms   焦点距離: {5} px   当てはめ誤差: {6} px"),
    ZH_HANS("{0}：已定位到 LiDAR 上。偏移：{1} {2} {3} cm   时钟偏移：{4} ms   焦距：{5} px   拟合误差：{6} px"),
    ZH_HANT("{0}：已定位到 LiDAR 上。偏移：{1} {2} {3} cm   時鐘偏移：{4} ms   焦距：{5} px   擬合誤差：{6} px"),
    KO("{0}: LiDAR 위에 배치했습니다. 오프셋: {1} {2} {3} cm   시계 오프셋: {4} ms   초점 거리: {5} px   맞춤 오차: {6} px"),
    DE("{0}: am LiDAR verortet. Versatz: {1} {2} {3} cm   Uhrversatz: {4} ms   Brennweite: {5} px   Passfehler: {6} px"),
    FR("{0} : placée sur le LiDAR. Décalage : {1} {2} {3} cm   Décalage d'horloge : {4} ms   Focale : {5} px   Écart d'ajustement : {6} px"),
    ES("{0}: situada sobre el LiDAR. Desplazamiento: {1} {2} {3} cm   Desfase de reloj: {4} ms   Distancia focal: {5} px   Error de ajuste: {6} px"),
    PT("{0}: posicionada no LiDAR. Deslocamento: {1} {2} {3} cm   Desvio de relógio: {4} ms   Distância focal: {5} px   Erro de ajuste: {6} px"),
    IT("{0}: collocata sul LiDAR. Scostamento: {1} {2} {3} cm   Scarto d'orologio: {4} ms   Focale: {5} px   Errore di adattamento: {6} px"),
    NL("{0}: op de LiDAR geplaatst. Verschuiving: {1} {2} {3} cm   Klokverschil: {4} ms   Brandpuntsafstand: {5} px   Pasfout: {6} px"),
    RU("{0}: размещена на LiDAR. Смещение: {1} {2} {3} см   Сдвиг часов: {4} мс   Фокусное расстояние: {5} пикс.   Ошибка подгонки: {6} пикс."),
    TR("{0}: LiDAR üzerine yerleştirildi. Kayma: {1} {2} {3} cm   Saat farkı: {4} ms   Odak uzaklığı: {5} px   Uyum hatası: {6} px"));

SS_MSG(lidar_placed_whole,
    EN("{0}: placed on the LiDAR from the whole recording. The LiDAR is followed again with it."),
    JA("{0}: 記録全体から LiDAR 上に配置しました。カメラとともに LiDAR をもう一度追跡します。"),
    ZH_HANS("{0}：已根据整段录制定位到 LiDAR 上，将与其一起重新跟踪 LiDAR。"),
    ZH_HANT("{0}：已根據整段錄製定位到 LiDAR 上，將與其一起重新追蹤 LiDAR。"),
    KO("{0}: 기록 전체로 LiDAR 위에 배치했습니다. 카메라와 함께 LiDAR를 다시 추적합니다."),
    DE("{0}: aus der ganzen Aufnahme am LiDAR verortet. Das LiDAR wird mit der Kamera erneut verfolgt."),
    FR("{0} : placée sur le LiDAR à partir de tout l'enregistrement. Le LiDAR est suivi de nouveau avec elle."),
    ES("{0}: situada sobre el LiDAR con toda la grabación. El LiDAR se sigue de nuevo junto con ella."),
    PT("{0}: posicionada no LiDAR pela gravação inteira. O LiDAR é seguido de novo com ela."),
    IT("{0}: collocata sul LiDAR dall'intera registrazione. Il LiDAR viene seguito di nuovo insieme a lei."),
    NL("{0}: op de LiDAR geplaatst uit de hele opname. De LiDAR wordt opnieuw gevolgd, met de camera."),
    RU("{0}: размещена на LiDAR по всей записи. LiDAR отслеживается заново вместе с камерой."),
    TR("{0}: kaydın tümünden LiDAR üzerine yerleştirildi. LiDAR kamerayla birlikte yeniden izleniyor."));

SS_MSG(lidar_placed_outside,
    EN("{0}: placed on the LiDAR by the start of the recording, outside the part kept."),
    JA("{0}: 使用範囲の外にある記録の冒頭から LiDAR 上に配置しました。"),
    ZH_HANS("{0}：已根据保留范围之外的录制开头定位到 LiDAR 上。"),
    ZH_HANT("{0}：已根據保留範圍之外的錄製開頭定位到 LiDAR 上。"),
    KO("{0}: 사용 구간 밖인 기록의 시작 부분으로 LiDAR 위에 배치했습니다."),
    DE("{0}: aus dem Anfang der Aufnahme, außerhalb des behaltenen Teils, am LiDAR verortet."),
    FR("{0} : placée sur le LiDAR à partir du début de l'enregistrement, hors de la partie gardée."),
    ES("{0}: situada sobre el LiDAR con el inicio de la grabación, fuera de la parte conservada."),
    PT("{0}: posicionada no LiDAR pelo início da gravação, fora da parte mantida."),
    IT("{0}: collocata sul LiDAR dall'inizio della registrazione, fuori dalla parte tenuta."),
    NL("{0}: op de LiDAR geplaatst uit het begin van de opname, buiten het behouden deel."),
    RU("{0}: размещена на LiDAR по началу записи, вне оставленной части."),
    TR("{0}: kaydın tutulan bölümün dışındaki başından LiDAR üzerine yerleştirildi."));

SS_MSG(lidar_unplaced,
    EN("{0}: not placed on the LiDAR from the start of the recording. It is followed on its own first."),
    JA("{0}: 記録の冒頭からは LiDAR 上に配置できませんでした。まず単独で追跡します。"),
    ZH_HANS("{0}：无法根据录制开头定位到 LiDAR 上，先单独跟踪。"),
    ZH_HANT("{0}：無法根據錄製開頭定位到 LiDAR 上，先單獨追蹤。"),
    KO("{0}: 기록의 시작 부분으로는 LiDAR 위에 배치하지 못했습니다. 먼저 따로 추적합니다."),
    DE("{0}: aus dem Anfang der Aufnahme nicht am LiDAR verortet. Die Kamera wird zuerst einzeln verfolgt."),
    FR("{0} : non placée sur le LiDAR à partir du début de l'enregistrement. Elle est d'abord suivie seule."),
    ES("{0}: no se situó sobre el LiDAR con el inicio de la grabación. Primero se sigue por separado."),
    PT("{0}: não posicionada no LiDAR pelo início da gravação. Primeiro é seguida separadamente."),
    IT("{0}: non collocata sul LiDAR dall'inizio della registrazione. Viene prima seguita per conto suo."),
    NL("{0}: niet op de LiDAR geplaatst uit het begin van de opname. De camera wordt eerst apart gevolgd."),
    RU("{0}: не удалось разместить на LiDAR по началу записи. Сначала камера отслеживается отдельно."),
    TR("{0}: kaydın başından LiDAR üzerine yerleştirilemedi. Önce ayrı izlenir."));

SS_MSG(lidar_unheld,
    EN("Warning: the cameras' places on the LiDAR did not hold over the whole recording. The LiDAR and the cameras are followed separately."),
    JA("警告: カメラの LiDAR 上の配置が記録全体では成り立ちませんでした。LiDAR とカメラを別々に追跡します。"),
    ZH_HANS("警告：相机在 LiDAR 上的定位在整段录制中不成立。LiDAR 与相机将分别跟踪。"),
    ZH_HANT("警告：相機在 LiDAR 上的定位在整段錄製中不成立。LiDAR 與相機將分別追蹤。"),
    KO("경고: LiDAR 위의 카메라 배치가 전체 녹화에서 유지되지 않았습니다. LiDAR와 카메라를 따로 추적합니다."),
    DE("Warnung: Die Lage der Kameras am LiDAR hielt nicht über die ganze Aufnahme. LiDAR und Kameras werden getrennt verfolgt."),
    FR("Avertissement : la position des caméras sur le LiDAR n'a pas tenu sur tout l'enregistrement. Le LiDAR et les caméras sont suivis séparément."),
    ES("Advertencia: la posición de las cámaras sobre el LiDAR no se mantuvo en toda la grabación. El LiDAR y las cámaras se siguen por separado."),
    PT("Aviso: a posição das câmeras no LiDAR não se manteve em toda a gravação. O LiDAR e as câmeras são seguidos separadamente."),
    IT("Avviso: la posizione delle camere sul LiDAR non ha retto per tutta la registrazione. Il LiDAR e le camere vengono seguiti separatamente."),
    NL("Waarschuwing: de plaats van de camera's op de LiDAR hield niet stand over de hele opname. De LiDAR en de camera's worden apart gevolgd."),
    RU("Предупреждение: положение камер на LiDAR не подтвердилось на всей записи. LiDAR и камеры отслеживаются по отдельности."),
    TR("Uyarı: kameraların LiDAR üzerindeki yeri kaydın tamamında tutmadı. LiDAR ve kameralar ayrı ayrı izleniyor."));

SS_MSG(lidar_joint,
    EN("LiDAR and cameras followed together. Camera sightings in the fit: {0}"),
    JA("LiDAR とカメラを一緒に追跡しました。当てはめに使ったカメラの観測: {0}"),
    ZH_HANS("LiDAR 与相机已一起跟踪。参与拟合的相机观测：{0}"),
    ZH_HANT("LiDAR 與相機已一起追蹤。參與擬合的相機觀測：{0}"),
    KO("LiDAR와 카메라를 함께 추적했습니다. 맞춤에 쓰인 카메라 관측: {0}"),
    DE("LiDAR und Kameras wurden gemeinsam verfolgt. Kamerabeobachtungen in der Anpassung: {0}"),
    FR("LiDAR et caméras suivis ensemble. Observations des caméras dans l'ajustement : {0}"),
    ES("LiDAR y cámaras seguidos juntos. Observaciones de cámara en el ajuste: {0}"),
    PT("LiDAR e câmeras seguidos juntos. Observações das câmeras no ajuste: {0}"),
    IT("LiDAR e camere seguiti insieme. Osservazioni delle camere nell'adattamento: {0}"),
    NL("LiDAR en camera's samen gevolgd. Camerawaarnemingen in de fit: {0}"),
    RU("LiDAR и камеры отслежены вместе. Наблюдений камер в подгонке: {0}"),
    TR("LiDAR ve kameralar birlikte izlendi. Uyumdaki kamera gözlemi: {0}"));

SS_MSG(lidar_apart,
    EN("Warning: {0} and the LiDAR do not move as one rig. Each is followed on its own."),
    JA("警告: {0} と LiDAR は 1 つのリグとして動いていません。それぞれ別々に追跡します。"),
    ZH_HANS("警告：{0} 与 LiDAR 并非作为一个机组运动，将分别跟踪。"),
    ZH_HANT("警告：{0} 與 LiDAR 並非作為一個機組移動，將分別追蹤。"),
    KO("경고: {0}과(와) LiDAR가 하나의 리그로 움직이지 않습니다. 각각 따로 추적합니다."),
    DE("Warnung: {0} und das LiDAR bewegen sich nicht als ein Rig. Beide werden einzeln verfolgt."),
    FR("Avertissement : {0} et le LiDAR ne bougent pas comme un seul rig. Chacun est suivi séparément."),
    ES("Aviso: {0} y el LiDAR no se mueven como un solo rig. Cada uno se sigue por separado."),
    PT("Aviso: {0} e o LiDAR não se movem como um só rig. Cada um é seguido separadamente."),
    IT("Avviso: {0} e il LiDAR non si muovono come un unico rig. Ciascuno viene seguito per conto suo."),
    NL("Waarschuwing: {0} en de LiDAR bewegen niet als één rig. Elk wordt apart gevolgd."),
    RU("Предупреждение: {0} и LiDAR движутся не как один риг. Каждый отслеживается отдельно."),
    TR("Uyarı: {0} ile LiDAR tek bir rig olarak hareket etmiyor. Her biri ayrı izlenir."));

SS_MSG(lidar_track_poses,
    EN("Camera track: the LiDAR posed its frames, in metres; their poses start the reconstruction. Frames: {0}"),
    JA("カメラ軌跡: LiDAR がフレームの姿勢をメートル単位で決めました。その姿勢から再構成を始めます。フレーム: {0}"),
    ZH_HANS("相机轨迹：LiDAR 以米为单位确定了各帧位姿，重建从这些位姿开始。帧：{0}"),
    ZH_HANT("相機軌跡：LiDAR 以公尺為單位確定了各影格位姿，重建從這些位姿開始。影格：{0}"),
    KO("카메라 궤적: LiDAR가 프레임의 포즈를 미터 단위로 정했습니다. 재구성은 그 포즈에서 시작합니다. 프레임: {0}"),
    DE("Kameraspur: Das LiDAR hat die Bilder in Metern verortet; ihre Posen starten die Rekonstruktion. Bilder: {0}"),
    FR("Trajectoire de la caméra : le LiDAR a posé ses images, en mètres ; leurs poses lancent la reconstruction. Images : {0}"),
    ES("Trayectoria de cámara: el LiDAR situó sus fotogramas, en metros; sus poses inician la reconstrucción. Fotogramas: {0}"),
    PT("Trajetória da câmera: o LiDAR posicionou os quadros, em metros; as poses iniciam a reconstrução. Quadros: {0}"),
    IT("Traiettoria della camera: il LiDAR ha collocato i fotogrammi, in metri; le loro pose avviano la ricostruzione. Fotogrammi: {0}"),
    NL("Cameraspoor: de LiDAR gaf de beelden hun pose, in meters; die poses starten de reconstructie. Beelden: {0}"),
    RU("Трек камеры: LiDAR задал позы кадров в метрах; с этих поз начинается реконструкция. Кадров: {0}"),
    TR("Kamera izi: LiDAR karelerin pozlarını metre cinsinden verdi; yeniden oluşturma bu pozlardan başlar. Kare: {0}"));

SS_MSG(lidar_failed,
    EN("The LiDAR could not be followed: {0}"),
    JA("LiDAR を追跡できませんでした: {0}"),
    ZH_HANS("无法跟踪 LiDAR：{0}"),
    ZH_HANT("無法追蹤 LiDAR：{0}"),
    KO("LiDAR를 추적하지 못했습니다: {0}"),
    DE("Das LiDAR ließ sich nicht verfolgen: {0}"),
    FR("Le LiDAR n'a pas pu être suivi : {0}"),
    ES("No se pudo seguir el LiDAR: {0}"),
    PT("Não foi possível seguir o LiDAR: {0}"),
    IT("Non è stato possibile seguire il LiDAR: {0}"),
    NL("De LiDAR kon niet worden gevolgd: {0}"),
    RU("Не удалось отследить LiDAR: {0}"),
    TR("LiDAR izlenemedi: {0}"));

}  // namespace rosbag
}  // namespace msg
}  // namespace i18n
}  // namespace spirula

#include "i18n/EndCatalog.h"
