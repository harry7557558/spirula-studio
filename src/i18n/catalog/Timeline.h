#pragma once

#include "i18n/BeginCatalog.h"

namespace spirula {
namespace i18n {
namespace msg {
namespace render {

SS_MSG(tl_length,
    EN("Project duration"),
    JA("プロジェクトの長さ"),
    ZH_HANS("项目时长"),
    ZH_HANT("專案長度"),
    KO("프로젝트 길이"),
    DE("Projektdauer"),
    FR("Durée du projet"),
    ES("Duración del proyecto"),
    PT("Duração do projeto"),
    IT("Durata progetto"),
    NL("Projectduur"),
    RU("Длительность проекта"),
    TR("Proje süresi"));

SS_MSG(tl_apply_length,
    EN("Set duration"),
    JA("長さを設定"),
    ZH_HANS("设置时长"),
    ZH_HANT("設定長度"),
    KO("길이 설정"),
    DE("Dauer festlegen"),
    FR("Définir la durée"),
    ES("Fijar duración"),
    PT("Definir duração"),
    IT("Imposta durata"),
    NL("Duur instellen"),
    RU("Задать длительность"),
    TR("Süreyi ayarla"));

SS_MSG(tl_full,
    EN("Full range"),
    JA("全範囲"),
    ZH_HANS("全部范围"),
    ZH_HANT("完整範圍"),
    KO("전체 범위"),
    DE("Gesamter Bereich"),
    FR("Plage entière"),
    ES("Rango completo"),
    PT("Intervalo inteiro"),
    IT("Intervallo intero"),
    NL("Volledig bereik"),
    RU("Весь диапазон"),
    TR("Tüm aralık"));

SS_MSG(tl_retime,
    EN("Retime"),
    JA("時間を伸縮"),
    ZH_HANS("重定时"),
    ZH_HANT("調整時間"),
    KO("시간 조정"),
    DE("Zeit skalieren"),
    FR("Adapter la durée"),
    ES("Reajustar tiempos"),
    PT("Ajustar tempos"),
    IT("Riscala tempi"),
    NL("Tijd schalen"),
    RU("Изменить скорость"),
    TR("Zamanı ölçekle"));

SS_MSG(tl_trim,
    EN("Delete later content"),
    JA("後の内容を削除"),
    ZH_HANS("删除后续内容"),
    ZH_HANT("刪除後續內容"),
    KO("이후 내용 삭제"),
    DE("Späteren Inhalt löschen"),
    FR("Supprimer la suite"),
    ES("Eliminar lo posterior"),
    PT("Excluir conteúdo posterior"),
    IT("Elimina contenuto successivo"),
    NL("Later materiaal wissen"),
    RU("Удалить всё после"),
    TR("Sonraki içeriği sil"));

SS_MSG(tl_review,
    EN("Review"),
    JA("確認範囲"),
    ZH_HANS("预览"),
    ZH_HANT("預覽"),
    KO("검토"),
    DE("Vorschau"),
    FR("Aperçu"),
    ES("Revisión"),
    PT("Revisão"),
    IT("Anteprima"),
    NL("Voorbeeld"),
    RU("Просмотр"),
    TR("Önizleme"));

SS_MSG(tl_export,
    EN("Export"),
    JA("書き出し"),
    ZH_HANS("导出"),
    ZH_HANT("匯出"),
    KO("내보내기"),
    DE("Export"),
    FR("Export"),
    ES("Exportar"),
    PT("Exportar"),
    IT("Esporta"),
    NL("Exporteren"),
    RU("Экспорт"),
    TR("Dışa aktar"));

SS_MSG(tl_edit_fps,
    EN("Project FPS"),
    JA("プロジェクト FPS"),
    ZH_HANS("项目帧率"),
    ZH_HANT("專案幀率"),
    KO("프로젝트 FPS"),
    DE("Projekt-FPS"),
    FR("FPS du projet"),
    ES("FPS del proyecto"),
    PT("FPS do projeto"),
    IT("FPS progetto"),
    NL("Project-FPS"),
    RU("FPS проекта"),
    TR("Proje FPS"));

SS_MSG(tl_copy,
    EN("Save as a new v2 file. Older viewers ignore ranges."),
    JA("別名で v2 保存。旧版は範囲を無視します。"),
    ZH_HANS("另存为 v2。旧版会忽略范围。"),
    ZH_HANT("另存為 v2。舊版會忽略範圍。"),
    KO("v2로 새로 저장하세요. 이전 버전은 범위를 무시합니다."),
    DE("Als v2 neu speichern. Alte Versionen ignorieren Bereiche."),
    FR("Enregistrer en v2. Les anciens lecteurs ignorent les plages."),
    ES("Guardar como v2. Versiones previas omiten rangos."),
    PT("Salvar como v2. Versões antigas ignoram intervalos."),
    IT("Salva come v2. Le versioni vecchie ignorano gli intervalli."),
    NL("Bewaar als v2. Oude versies negeren bereiken."),
    RU("Сохраните как v2. Старые версии игнорируют диапазоны."),
    TR("v2 olarak kaydedin. Eski sürümler aralıkları yok sayar."));

}  // namespace render
}  // namespace msg
}  // namespace i18n
}  // namespace spirula

#include "i18n/EndCatalog.h"
