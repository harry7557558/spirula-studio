#pragma once

#include "i18n/BeginCatalog.h"

namespace spirula {
namespace i18n {
namespace msg {
namespace render {

SS_MSG(keys_copy,
    EN("Copy"),
    JA("コピー"),
    ZH_HANS("复制"),
    ZH_HANT("複製"),
    KO("복사"),
    DE("Kopieren"),
    FR("Copier"),
    ES("Copiar"),
    PT("Copiar"),
    IT("Copia"),
    NL("Kopiëren"),
    RU("Копировать"),
    TR("Kopyala"));

SS_MSG(keys_cut,
    EN("Cut"),
    JA("切り取り"),
    ZH_HANS("剪切"),
    ZH_HANT("剪下"),
    KO("잘라내기"),
    DE("Ausschneiden"),
    FR("Couper"),
    ES("Cortar"),
    PT("Cortar"),
    IT("Taglia"),
    NL("Knippen"),
    RU("Вырезать"),
    TR("Kes"));

SS_MSG(keys_paste,
    EN("Paste"),
    JA("貼り付け"),
    ZH_HANS("粘贴"),
    ZH_HANT("貼上"),
    KO("붙여넣기"),
    DE("Einfügen"),
    FR("Coller"),
    ES("Pegar"),
    PT("Colar"),
    IT("Incolla"),
    NL("Plakken"),
    RU("Вставить"),
    TR("Yapıştır"));

SS_MSG(keys_duplicate,
    EN("Duplicate"),
    JA("複製"),
    ZH_HANS("创建副本"),
    ZH_HANT("建立副本"),
    KO("복제"),
    DE("Duplizieren"),
    FR("Dupliquer"),
    ES("Duplicar"),
    PT("Duplicar"),
    IT("Duplica"),
    NL("Dupliceren"),
    RU("Дублировать"),
    TR("Çoğalt"));

SS_MSG(keys_insert,
    EN("Insert and shift"),
    JA("挿入して移動"),
    ZH_HANS("插入并后移"),
    ZH_HANT("插入並後移"),
    KO("삽입 후 이동"),
    DE("Einfügen und verschieben"),
    FR("Insérer et décaler"),
    ES("Insertar y desplazar"),
    PT("Inserir e deslocar"),
    IT("Inserisci e sposta"),
    NL("Invoegen en verschuiven"),
    RU("Вставить и сдвинуть"),
    TR("Ekle ve kaydır"));

SS_MSG(keys_mismatch,
    EN("Missing model for keyframe style"),
    JA("スタイルのモデルがありません"),
    ZH_HANS("缺少样式对应的模型"),
    ZH_HANT("缺少樣式對應的模型"),
    KO("스타일의 모델이 없습니다"),
    DE("Modell für Stil fehlt"),
    FR("Modèle du style manquant"),
    ES("Falta el modelo del estilo"),
    PT("Falta o modelo do estilo"),
    IT("Modello dello stile mancante"),
    NL("Model voor stijl ontbreekt"),
    RU("Нет модели для стиля"),
    TR("Stil için model eksik"));

}  // namespace render
}  // namespace msg
}  // namespace i18n
}  // namespace spirula

#include "i18n/EndCatalog.h"
