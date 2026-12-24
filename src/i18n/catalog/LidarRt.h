#pragma once

#include "i18n/BeginCatalog.h"

namespace spirula::i18n::msg::lidar {

SS_MSG(needs_colmap,
    EN("LiDAR-RT requires metric COLMAP poses."),
    JA("LiDAR-RT にはメートル単位の COLMAP 姿勢が必要です。"),
    ZH_HANS("LiDAR-RT 需要米制 COLMAP 位姿。"),
    ZH_HANT("LiDAR-RT 需要公尺制 COLMAP 姿態。"),
    KO("LiDAR-RT에는 미터 단위의 COLMAP 포즈가 필요합니다."),
    DE("LiDAR-RT braucht metrische COLMAP-Posen."),
    FR("LiDAR-RT requiert des poses COLMAP en mètres."),
    ES("LiDAR-RT requiere poses COLMAP en metros."),
    PT("LiDAR-RT requer poses COLMAP em metros."),
    IT("LiDAR-RT richiede pose COLMAP in metri."),
    NL("LiDAR-RT vereist COLMAP-posities in meters."),
    RU("Для LiDAR-RT нужны позы COLMAP в метрах."),
    TR("LiDAR-RT için metre cinsinden COLMAP pozları gerekir."));

SS_MSG(needs_depth,
    EN("For both sources, load depth maps and set a positive depth weight."),
    JA("両方を使うには深度マップを読み込み、深度の重みを正にします。"),
    ZH_HANS("联合监督需要可用的深度图，请开启加载深度图并将图像深度权重设为正数。"),
    ZH_HANT("聯合監督需要可用的深度圖，請開啟載入深度圖並將影像深度權重設為正數。"),
    KO("두 소스를 쓰려면 깊이 맵을 불러오고 양의 깊이 가중치를 설정하세요."),
    DE("Für beide Quellen Tiefenkarten laden und ein positives Tiefengewicht setzen."),
    FR("Pour les deux sources, chargez les cartes de profondeur et utilisez un poids positif."),
    ES("Para usar ambas fuentes, cargue mapas de profundidad y asigne un peso positivo."),
    PT("Para usar ambas as fontes, carregue mapas de profundidade e use peso positivo."),
    IT("Per entrambe le fonti carica mappe di profondità con peso positivo."),
    NL("Laad voor beide bronnen dieptekaarten met positief gewicht."),
    RU("Для обоих источников загрузите карты глубины и задайте положительный вес глубины."),
    TR("İki kaynak için derinlik haritalarını yükleyip pozitif derinlik ağırlığı seçin."));

SS_MSG(indexed,
    EN("LiDAR-RT: {0} scans, up to {1} rays, loss {2}"),
    JA("LiDAR-RT: スキャン {0}、最大 {1} 本、損失 {2}"),
    ZH_HANS("LiDAR-RT：有效扫描 {0} 帧，每步最多 {1} 条射线，损失 {2}"),
    ZH_HANT("LiDAR-RT：有效掃描 {0} 幀，每步最多 {1} 條射線，損失 {2}"),
    KO("LiDAR-RT: 스캔 {0}, 최대 광선 {1}, 손실 {2}"),
    DE("LiDAR-RT: {0} Scans, bis zu {1} Strahlen, Verlust {2}"),
    FR("LiDAR-RT : {0} scans, au plus {1} rayons, perte {2}"),
    ES("LiDAR-RT: {0} barridos, hasta {1} rayos, pérdida {2}"),
    PT("LiDAR-RT: {0} varreduras, até {1} raios, perda {2}"),
    IT("LiDAR-RT: {0} scansioni, fino a {1} raggi, perdita {2}"),
    NL("LiDAR-RT: {0} scans, maximaal {1} stralen, verlies {2}"),
    RU("LiDAR-RT: сканов {0}, до {1} лучей, потери {2}"),
    TR("LiDAR-RT: {0} tarama, en çok {1} ışın, kayıp {2}"));

SS_MSG(step_weight,
    EN("LiDAR weight {0}   ·   #{1}"),
    JA("LiDAR 重み {0}   ·   #{1}"),
    ZH_HANS("LiDAR 权重 {0}   ·   #{1}"),
    ZH_HANT("LiDAR 權重 {0}   ·   #{1}"),
    KO("LiDAR 가중치 {0}   ·   #{1}"),
    DE("LiDAR-Gewicht {0}   ·   #{1}"),
    FR("Poids LiDAR {0}   ·   #{1}"),
    ES("Peso LiDAR {0}   ·   #{1}"),
    PT("Peso LiDAR {0}   ·   #{1}"),
    IT("Peso LiDAR {0}   ·   #{1}"),
    NL("LiDAR-gewicht {0}   ·   #{1}"),
    RU("Вес LiDAR {0}   ·   #{1}"),
    TR("LiDAR ağırlığı {0}   ·   #{1}"));

SS_MSG(fixed_preview,
    EN("Fixed  1–{0}   ×{1}"),
    JA("固定  1–{0}   ×{1}"),
    ZH_HANS("固定  1–{0}   ×{1}"),
    ZH_HANT("固定  1–{0}   ×{1}"),
    KO("고정  1–{0}   ×{1}"),
    DE("Konstant  1–{0}   ×{1}"),
    FR("Fixe  1–{0}   ×{1}"),
    ES("Fijo  1–{0}   ×{1}"),
    PT("Fixo  1–{0}   ×{1}"),
    IT("Fisso  1–{0}   ×{1}"),
    NL("Vast  1–{0}   ×{1}"),
    RU("Постоянный  1–{0}   ×{1}"),
    TR("Sabit  1–{0}   ×{1}"));

SS_MSG(decay_preview,
    EN("Cosine  {0}–{1}   {2} → {3}"),
    JA("コサイン  {0}–{1}   {2} → {3}"),
    ZH_HANS("余弦衰减  {0}–{1}   {2} → {3}"),
    ZH_HANT("餘弦衰減  {0}–{1}   {2} → {3}"),
    KO("코사인  {0}–{1}   {2} → {3}"),
    DE("Kosinus  {0}–{1}   {2} → {3}"),
    FR("Cosinus  {0}–{1}   {2} → {3}"),
    ES("Coseno  {0}–{1}   {2} → {3}"),
    PT("Cosseno  {0}–{1}   {2} → {3}"),
    IT("Coseno  {0}–{1}   {2} → {3}"),
    NL("Cosinus  {0}–{1}   {2} → {3}"),
    RU("Косинус  {0}–{1}   {2} → {3}"),
    TR("Kosinüs  {0}–{1}   {2} → {3}"));

SS_MSG(status,
    EN("LiDAR-RT #{0}   Loss {1}   MAE {2} m   Hits {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    JA("LiDAR-RT #{0}   損失 {1}   MAE {2} m   命中 {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    ZH_HANS("LiDAR-RT 第 {0} 步   损失 {1}   MAE {2} 米   命中率 {3}%   射线 {4}\n{7}   CSV {5} s   LAS {6} s"),
    ZH_HANT("LiDAR-RT 第 {0} 步   損失 {1}   MAE {2} 公尺   命中率 {3}%   射線 {4}\n{7}   CSV {5} s   LAS {6} s"),
    KO("LiDAR-RT #{0}   손실 {1}   MAE {2} m   적중 {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    DE("LiDAR-RT #{0}   Verlust {1}   MAE {2} m   Treffer {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    FR("LiDAR-RT #{0}   Perte {1}   MAE {2} m   Impacts {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    ES("LiDAR-RT #{0}   Pérdida {1}   MAE {2} m   Aciertos {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    PT("LiDAR-RT #{0}   Perda {1}   MAE {2} m   Acertos {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    IT("LiDAR-RT #{0}   Perdita {1}   MAE {2} m   Impatti {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    NL("LiDAR-RT #{0}   Verlies {1}   MAE {2} m   Treffers {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    RU("LiDAR-RT #{0}   Потери {1}   MAE {2} м   Попадания {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"),
    TR("LiDAR-RT #{0}   Kayıp {1}   MAE {2} m   İsabet {3}%   N {4}\n{7}   CSV {5} s   LAS {6} s"));

}  // namespace spirula::i18n::msg::lidar

#include "i18n/EndCatalog.h"
