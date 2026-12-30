#pragma once

// What `spirula sam --help` and `spirula sam extract --help` say.
//
// The flag names, their value syntax and the words they accept (`video`,
// `subject`, `background`) are identifiers and stay as they are in every
// language -- they are what the reader types. What is translated is the
// sentence beside each one, and the headings above them.
//
// `spirula sam`'s detection table is machine-readable output and is not here:
// a script reads it, and a script has no language.

#include "i18n/BeginCatalog.h"

namespace spirula {
namespace i18n {
namespace msg {
namespace samhelp {

SS_MSG(tagline,
    EN("SAM 2 / SAM 3 segmentation and tracking on Vulkan"),
    JA("Vulkan 上で動く SAM 2 / SAM 3 のセグメンテーションと追跡"),
    ZH_HANS("在 Vulkan 上运行的 SAM 2 / SAM 3 分割与跟踪"),
    ZH_HANT("在 Vulkan 上執行的 SAM 2 / SAM 3 分割與追蹤"),
    KO("Vulkan 위에서 도는 SAM 2 / SAM 3 분할과 추적"),
    DE("SAM 2 / SAM 3: Segmentierung und Verfolgung auf Vulkan"),
    FR("Segmentation et suivi SAM 2 / SAM 3 sur Vulkan"),
    ES("Segmentación y seguimiento SAM 2 / SAM 3 sobre Vulkan"),
    PT("Segmentação e rastreamento SAM 2 / SAM 3 sobre Vulkan"),
    IT("Segmentazione e tracciamento SAM 2 / SAM 3 su Vulkan"),
    NL("SAM 2 / SAM 3-segmentatie en -volging op Vulkan"),
    RU("Сегментация и слежение SAM 2 / SAM 3 на Vulkan"),
    TR("Vulkan üzerinde SAM 2 / SAM 3 bölütleme ve izleme"));

SS_MSG(cmd_devices,
    EN("List Vulkan devices and whether each meets the baseline."),
    JA("Vulkan デバイスの一覧と、それぞれが必要条件を満たすかを表示します。"),
    ZH_HANS("列出 Vulkan 设备，并说明每个是否达到基本要求。"),
    ZH_HANT("列出 Vulkan 裝置，並說明每個是否達到基本要求。"),
    KO("Vulkan 장치를 나열하고 각각이 기본 요건을 만족하는지 보입니다."),
    DE("Vulkan-Geräte auflisten und ob jedes die Mindestanforderungen erfüllt."),
    FR("Lister les périphériques Vulkan et dire si chacun atteint le minimum."),
    ES("Listar los dispositivos Vulkan y si cada uno cumple el mínimo."),
    PT("Listar os dispositivos Vulkan e se cada um cumpre o mínimo."),
    IT("Elencare i dispositivi Vulkan e se ciascuno soddisfa il minimo."),
    NL("Vulkan-apparaten opsommen en of elk aan de ondergrens voldoet."),
    RU("Перечислить устройства Vulkan и указать, отвечает ли каждое требованиям."),
    TR("Vulkan aygıtlarını listele ve her birinin taban gereksinimi karşılayıp "
       "karşılamadığını söyle."));

// ---- segment ----

SS_MSG(seg_text,
    EN("concept prompt (all matching instances)"),
    JA("概念のプロンプト（一致するインスタンスすべて）"),
    ZH_HANS("概念提示词（匹配到的全部实例）"),
    ZH_HANT("概念提示詞（匹配到的全部實例）"),
    KO("개념 프롬프트(맞아떨어지는 모든 인스턴스)"),
    DE("Begriffsprompt (alle passenden Instanzen)"),
    FR("consigne de concept (toutes les instances correspondantes)"),
    ES("indicación de concepto (todas las instancias que coincidan)"),
    PT("comando de conceito (todas as instâncias que correspondam)"),
    IT("prompt di concetto (tutte le istanze corrispondenti)"),
    NL("conceptprompt (alle overeenkomende exemplaren)"),
    RU("понятийный запрос (все подходящие экземпляры)"),
    TR("kavram istemi (uyan tüm örnekler)"));

SS_MSG(seg_box,
    EN("exemplar box; repeatable"),
    JA("見本となる矩形。複数回指定できます"),
    ZH_HANS("样例框；可重复给出"),
    ZH_HANT("樣例框；可重複給出"),
    KO("본보기 상자. 여러 번 줄 수 있습니다"),
    DE("Beispielkasten; wiederholbar"),
    FR("boîte exemple ; répétable"),
    ES("caja de ejemplo; repetible"),
    PT("caixa de exemplo; repetível"),
    IT("riquadro d'esempio; ripetibile"),
    NL("voorbeeldkader; herhaalbaar"),
    RU("образцовая рамка; можно повторять"),
    TR("örnek kutu; yinelenebilir"));

SS_MSG(seg_neg_box,
    EN("negative exemplar box; repeatable"),
    JA("負例となる矩形。複数回指定できます"),
    ZH_HANS("反例框；可重复给出"),
    ZH_HANT("反例框；可重複給出"),
    KO("반례 상자. 여러 번 줄 수 있습니다"),
    DE("negativer Beispielkasten; wiederholbar"),
    FR("boîte contre-exemple ; répétable"),
    ES("caja de contraejemplo; repetible"),
    PT("caixa de contraexemplo; repetível"),
    IT("riquadro controesempio; ripetibile"),
    NL("tegenvoorbeeldkader; herhaalbaar"),
    RU("отрицательная образцовая рамка; можно повторять"),
    TR("olumsuz örnek kutu; yinelenebilir"));

SS_MSG(seg_point,
    EN("positive click; repeatable (visual prompt)"),
    JA("正のクリック。複数回指定できます（視覚プロンプト）"),
    ZH_HANS("正向点击；可重复给出（视觉提示）"),
    ZH_HANT("正向點選；可重複給出（視覺提示）"),
    KO("긍정 클릭. 여러 번 줄 수 있습니다(시각 프롬프트)"),
    DE("positiver Klick; wiederholbar (visueller Prompt)"),
    FR("clic positif ; répétable (consigne visuelle)"),
    ES("clic positivo; repetible (indicación visual)"),
    PT("clique positivo; repetível (comando visual)"),
    IT("clic positivo; ripetibile (prompt visivo)"),
    NL("positieve klik; herhaalbaar (visuele prompt)"),
    RU("положительный щелчок; можно повторять (визуальный запрос)"),
    TR("olumlu tıklama; yinelenebilir (görsel istem)"));

SS_MSG(seg_neg_point,
    EN("negative click; repeatable"),
    JA("負のクリック。複数回指定できます"),
    ZH_HANS("负向点击；可重复给出"),
    ZH_HANT("負向點選；可重複給出"),
    KO("부정 클릭. 여러 번 줄 수 있습니다"),
    DE("negativer Klick; wiederholbar"),
    FR("clic négatif ; répétable"),
    ES("clic negativo; repetible"),
    PT("clique negativo; repetível"),
    IT("clic negativo; ripetibile"),
    NL("negatieve klik; herhaalbaar"),
    RU("отрицательный щелчок; можно повторять"),
    TR("olumsuz tıklama; yinelenebilir"));

SS_MSG(seg_prompt_box,
    EN("box prompt for the visual path"),
    JA("視覚経路に与える矩形プロンプト"),
    ZH_HANS("视觉路径的框提示"),
    ZH_HANT("視覺路徑的框提示"),
    KO("시각 경로에 주는 상자 프롬프트"),
    DE("Kastenprompt für den visuellen Pfad"),
    FR("consigne par boîte pour la voie visuelle"),
    ES("indicación por caja para la vía visual"),
    PT("comando por caixa para a via visual"),
    IT("prompt a riquadro per il percorso visivo"),
    NL("kaderprompt voor het visuele pad"),
    RU("рамочный запрос для визуального пути"),
    TR("görsel yol için kutu istemi"));

SS_MSG(seg_multimask,
    EN("return the three ambiguity masks"),
    JA("あいまい性に対応する 3 つのマスクを返します"),
    ZH_HANS("返回三张歧义掩码"),
    ZH_HANT("回傳三張歧義遮罩"),
    KO("모호성에 대응하는 마스크 세 장을 돌려줍니다"),
    DE("die drei Mehrdeutigkeitsmasken zurückgeben"),
    FR("renvoyer les trois masques d'ambiguïté"),
    ES("devolver las tres máscaras de ambigüedad"),
    PT("devolver as três máscaras de ambiguidade"),
    IT("restituire le tre maschere di ambiguità"),
    NL("de drie dubbelzinnigheidsmaskers teruggeven"),
    RU("вернуть три маски неоднозначности"),
    TR("üç belirsizlik maskesini döndür"));

SS_MSG(seg_threshold,
    EN("detection score threshold"),
    JA("検出スコアのしきい値"),
    ZH_HANS("检测得分阈值"),
    ZH_HANT("偵測得分閾值"),
    KO("검출 점수 임계값"),
    DE("Schwelle der Erkennungsbewertung"),
    FR("seuil du score de détection"),
    ES("umbral de la puntuación de detección"),
    PT("limiar da pontuação de detecção"),
    IT("soglia del punteggio di rilevamento"),
    NL("drempel van de detectiescore"),
    RU("порог оценки обнаружения"),
    TR("bulma puanı eşiği"));

SS_MSG(seg_nms,
    EN("NMS IoU threshold"),
    JA("NMS の IoU しきい値"),
    ZH_HANS("NMS 的 IoU 阈值"),
    ZH_HANT("NMS 的 IoU 閾值"),
    KO("NMS 의 IoU 임계값"),
    DE("IoU-Schwelle der NMS"),
    FR("seuil d'IoU de la NMS"),
    ES("umbral de IoU de la NMS"),
    PT("limiar de IoU da NMS"),
    IT("soglia di IoU della NMS"),
    NL("IoU-drempel van de NMS"),
    RU("порог IoU для NMS"),
    TR("NMS IoU eşiği"));

SS_MSG(seg_out,
    EN("write mask PNGs and an overlay"),
    JA("マスクの PNG とオーバーレイを書き出します"),
    ZH_HANS("写出掩码 PNG 与一张叠加图"),
    ZH_HANT("寫出遮罩 PNG 與一張疊加圖"),
    KO("마스크 PNG 와 오버레이를 씁니다"),
    DE("Masken-PNGs und eine Überlagerung schreiben"),
    FR("écrire les PNG de masque et une superposition"),
    ES("escribir los PNG de máscara y una superposición"),
    PT("escrever os PNG de máscara e uma sobreposição"),
    IT("scrivere i PNG delle maschere e una sovrapposizione"),
    NL("masker-PNG's en een overlay schrijven"),
    RU("записать PNG масок и наложение"),
    TR("maske PNG'lerini ve bir bindirmeyi yaz"));

// ---- track ----

SS_MSG(trk_neg_text,
    EN("concepts to KEEP even where --text matches"),
    JA("--text に一致しても残す概念"),
    ZH_HANS("即使与 --text 匹配也要保留的概念"),
    ZH_HANT("即使與 --text 匹配也要保留的概念"),
    KO("--text 에 맞더라도 남길 개념"),
    DE("Begriffe, die BEHALTEN werden, auch wo --text zutrifft"),
    FR("concepts à GARDER même là où --text correspond"),
    ES("conceptos que se CONSERVAN aunque --text coincida"),
    PT("conceitos a MANTER mesmo onde --text corresponde"),
    IT("concetti da TENERE anche dove --text corrisponde"),
    NL("concepten die BEHOUDEN blijven, ook waar --text matcht"),
    RU("понятия, которые СОХРАНЯЮТСЯ, даже если под --text они подходят"),
    TR("--text uysa bile KORUNACAK kavramlar"));

SS_MSG(trk_feature_text,
    EN("phrases kept out of SfM but still trained, such as \"sky; cloud\"; marked gray "
       "(128) in the same mask"),
    JA("SfM からは除き、学習には残す語句（\"sky; cloud\" など）。同じマスクに灰色（128）"
       "で記録します"),
    ZH_HANS("从 SfM 中排除但仍参与训练的短语，如 \"sky; cloud\"；在同一掩码中记为灰色（128）"),
    ZH_HANT("從 SfM 中排除但仍參與訓練的短語，如 \"sky; cloud\"；在同一遮罩中記為灰色（128）"),
    KO("SfM 에서는 빼고 학습에는 남길 구절(예: \"sky; cloud\"). 같은 마스크에 회색(128)으로 "
       "표시합니다"),
    DE("Begriffe, die aus SfM herausgehalten, aber trainiert werden, etwa \"sky; cloud\"; "
       "grau (128) in derselben Maske"),
    FR("expressions exclues de la SfM mais pas de l'entraînement, comme \"sky; cloud\" ; "
       "en gris (128) dans le même masque"),
    ES("frases excluidas de la SfM pero no del entrenamiento, como \"sky; cloud\"; en "
       "gris (128) en la misma máscara"),
    PT("frases excluídas da SfM mas não do treino, como \"sky; cloud\"; a cinzento (128) "
       "na mesma máscara"),
    IT("frasi escluse dalla SfM ma non dall'addestramento, come \"sky; cloud\"; in grigio "
       "(128) nella stessa maschera"),
    NL("zinsdelen die buiten SfM blijven maar wel getraind worden, zoals \"sky; cloud\"; "
       "grijs (128) in hetzelfde masker"),
    RU("фразы, исключаемые из SfM, но не из обучения, например \"sky; cloud\"; серым (128) "
       "в той же маске"),
    TR("SfM dışında tutulan ama eğitimde kalan ifadeler, örneğin \"sky; cloud\"; aynı "
       "maskede gri (128)"));

SS_MSG(trk_point,
    EN("click on an object to track; repeatable"),
    JA("追跡する対象をクリックします。複数回指定できます"),
    ZH_HANS("点击要跟踪的对象；可重复给出"),
    ZH_HANT("點選要追蹤的對象；可重複給出"),
    KO("추적할 대상을 클릭합니다. 여러 번 줄 수 있습니다"),
    DE("auf ein zu verfolgendes Objekt klicken; wiederholbar"),
    FR("cliquer sur un objet à suivre ; répétable"),
    ES("clic en un objeto que seguir; repetible"),
    PT("clique num objeto a rastrear; repetível"),
    IT("clic su un oggetto da tracciare; ripetibile"),
    NL("klik op een te volgen object; herhaalbaar"),
    RU("щелчок по объекту, который нужно отслеживать; можно повторять"),
    TR("izlenecek bir nesneye tıklama; yinelenebilir"));

SS_MSG(trk_neg_point,
    EN("click on something that is NOT it"),
    JA("それではないものをクリックします"),
    ZH_HANS("点击不属于它的东西"),
    ZH_HANT("點選不屬於它的東西"),
    KO("그것이 아닌 것을 클릭합니다"),
    DE("auf etwas klicken, das es NICHT ist"),
    FR("cliquer sur quelque chose qui n'est PAS lui"),
    ES("clic en algo que NO es"),
    PT("clique em algo que NÃO é"),
    IT("clic su qualcosa che NON è"),
    NL("klik op iets dat het NIET is"),
    RU("щелчок по тому, чем это НЕ является"),
    TR("o OLMAYAN bir şeye tıklama"));

SS_MSG(trk_object,
    EN("end this object, start the next one -- two things need two objects, "
       "since one instance prompted with both fits neither"),
    JA("この対象を終えて次の対象を始めます。2 つのものには 2 つの対象が必要です。"
       "両方でプロンプトされた 1 つのインスタンスはどちらにも合いません"),
    ZH_HANS("结束这个对象、开始下一个 —— 两样东西需要两个对象，"
            "因为用两者一起提示出的单个实例哪个都不合"),
    ZH_HANT("結束這個對象、開始下一個 —— 兩樣東西需要兩個對象，"
            "因為用兩者一起提示出的單個實例哪個都不合"),
    KO("이 대상을 끝내고 다음 대상을 시작합니다 -- 두 가지에는 대상이 둘 필요합니다. "
       "둘 다로 프롬프트한 하나의 인스턴스는 어느 쪽에도 맞지 않기 때문입니다"),
    DE("dieses Objekt beenden, das nächste beginnen -- zwei Dinge brauchen zwei "
       "Objekte, denn eine einzige Instanz, mit beidem geprompt, passt zu keinem"),
    FR("terminer cet objet, commencer le suivant -- deux choses demandent deux "
       "objets, car une seule instance guidée par les deux ne convient à aucune"),
    ES("terminar este objeto y empezar el siguiente: dos cosas necesitan dos "
       "objetos, porque una sola instancia guiada por ambas no encaja con "
       "ninguna"),
    PT("terminar este objeto e começar o seguinte -- duas coisas precisam de "
       "dois objetos, pois uma única instância guiada por ambas não serve a "
       "nenhuma"),
    IT("chiudere questo oggetto e iniziare il successivo -- due cose richiedono "
       "due oggetti, perché una sola istanza guidata da entrambe non va bene per "
       "nessuna"),
    NL("dit object afsluiten, het volgende beginnen -- twee dingen vragen twee "
       "objecten, want één exemplaar dat met beide geprompt is past bij geen van "
       "beide"),
    RU("закрыть этот объект и начать следующий -- на две вещи нужны два объекта, "
       "ведь один экземпляр, заданный обеими подсказками, не подходит ни к одной"),
    TR("bu nesneyi bitir, sonrakine başla -- iki şey iki nesne ister, çünkü "
       "ikisiyle birden istenen tek bir örnek hiçbirine uymaz"));

SS_MSG(trk_at_frame,
    EN("put the clicks that follow on frame n instead of the first, and use them "
       "to correct the object there. Frames are numbered as this command reads "
       "them."),
    JA("以降のクリックを最初のフレームではなくフレーム n に置き、そこで対象を"
       "修正するのに使います。フレーム番号はこのコマンドが読む順です。"),
    ZH_HANS("把随后的点击放到第 n 帧而不是第一帧，并用它们在那里修正对象。"
            "帧号按本命令读取的顺序编号。"),
    ZH_HANT("把隨後的點選放到第 n 格而不是第一格，並用它們在那裡修正對象。"
            "影格編號按本命令讀取的順序編號。"),
    KO("이후의 클릭을 첫 프레임이 아니라 n 번째 프레임에 두고, 거기서 대상을 "
       "고치는 데 씁니다. 프레임 번호는 이 명령이 읽는 순서를 따릅니다."),
    DE("die folgenden Klicks auf Bild n legen statt auf das erste und damit das "
       "Objekt dort berichtigen. Die Bilder sind so nummeriert, wie dieser "
       "Befehl sie liest."),
    FR("placer les clics qui suivent sur l'image n plutôt que sur la première, "
       "et s'en servir pour y corriger l'objet. Les images sont numérotées comme "
       "cette commande les lit."),
    ES("poner los clics siguientes en el fotograma n en vez de en el primero, y "
       "usarlos para corregir allí el objeto. Los fotogramas se numeran como los "
       "lee esta orden."),
    PT("pôr os cliques seguintes no quadro n em vez do primeiro, e usá-los para "
       "corrigir aí o objeto. Os quadros são numerados como este comando os lê."),
    IT("mettere i clic che seguono sul fotogramma n invece che sul primo, e "
       "usarli per correggervi l'oggetto. I fotogrammi sono numerati come questo "
       "comando li legge."),
    NL("de volgende klikken op beeld n zetten in plaats van op het eerste, en ze "
       "gebruiken om het object daar te verbeteren. De beelden zijn genummerd "
       "zoals deze opdracht ze leest."),
    RU("поместить последующие щелчки на кадр n, а не на первый, и поправить ими "
       "объект там. Кадры нумеруются в том порядке, в каком их читает эта "
       "команда."),
    TR("sonraki tıklamaları ilk kare yerine n'inci kareye koy ve orada nesneyi "
       "düzeltmek için kullan. Kareler, bu komutun okuduğu sıraya göre "
       "numaralanır."));

SS_MSG(trk_at_frame_example,
    EN("... is one object clicked once and corrected at frame 90, and a second "
       "object."),
    JA("... は、1 度クリックしてフレーム 90 で修正した対象が 1 つと、"
       "2 つ目の対象、という意味です。"),
    ZH_HANS("……表示一个点击过一次并在第 90 帧修正过的对象，外加第二个对象。"),
    ZH_HANT("……表示一個點選過一次並在第 90 格修正過的對象，外加第二個對象。"),
    KO("... 은 한 번 클릭하고 90번 프레임에서 고친 대상 하나와, 두 번째 대상을 "
       "뜻합니다."),
    DE("... ist ein einmal angeklicktes und bei Bild 90 berichtigtes Objekt, und "
       "ein zweites Objekt."),
    FR("... c'est un objet cliqué une fois et corrigé à l'image 90, plus un "
       "second objet."),
    ES("... es un objeto señalado una vez y corregido en el fotograma 90, más un "
       "segundo objeto."),
    PT("... é um objeto clicado uma vez e corrigido no quadro 90, mais um "
       "segundo objeto."),
    IT("... è un oggetto cliccato una volta e corretto al fotogramma 90, più un "
       "secondo oggetto."),
    NL("... is één object dat eenmaal is aangeklikt en bij beeld 90 verbeterd, "
       "plus een tweede object."),
    RU("... -- это один объект, по которому щёлкнули раз и поправили на кадре 90, "
       "и второй объект."),
    TR("... bir kez tıklanıp 90. karede düzeltilmiş bir nesne ile ikinci bir "
       "nesne demektir."));

SS_MSG(trk_mask_mode,
    EN("image masks each frame. video tracks across frames. By default, only clicks are tracked."),
    JA("image は各フレームを処理します。video はフレーム間で追跡します。 既定ではクリックで指定した物体だけを追跡します。"),
    ZH_HANS("image 逐帧生成遮罩。video 跨帧跟踪。 默认只跟踪点击的物体。"),
    ZH_HANT("image 逐格產生遮罩。video 跨格追蹤。 預設只追蹤點選的物體。"),
    KO("image는 프레임별로 마스킹합니다. video는 프레임 사이를 추적합니다. 기본적으로 클릭한 객체만 추적합니다."),
    DE("image maskiert jedes Bild. video verfolgt Objekte über mehrere Bilder. Standardmäßig werden nur angeklickte Objekte verfolgt."),
    FR("image masque chaque image. video suit les objets entre images. Par défaut, seuls les objets cliqués sont suivis."),
    ES("image enmascara cada fotograma. video sigue objetos entre fotogramas. Por defecto se siguen solo los objetos marcados con clic."),
    PT("image mascara cada quadro. video segue objetos entre quadros. Por padrão, só os objetos clicados são seguidos."),
    IT("image maschera ogni fotogramma. video segue gli oggetti tra fotogrammi. Per impostazione predefinita si seguono solo gli oggetti cliccati."),
    NL("image maskeert elk beeld. video volgt objecten tussen beelden. Standaard worden alleen aangeklikte objecten gevolgd."),
    RU("image маскирует каждый кадр. video отслеживает объекты между кадрами. По умолчанию отслеживаются только отмеченные щелчком объекты."),
    TR("image her kareyi maskeler. video nesneleri kareler boyunca izler. Varsayılan olarak yalnızca tıklanan nesneler izlenir."));

SS_MSG(trk_detect_every,
    EN("run the detector every n frames; the memory bank carries tracks in "
       "between"),
    JA("n フレームごとに検出器を走らせます。その間はメモリバンクが追跡を保ちます"),
    ZH_HANS("每 n 帧运行一次检测器；其间由记忆库维持轨迹"),
    ZH_HANT("每 n 格執行一次偵測器；其間由記憶庫維持軌跡"),
    KO("n 프레임마다 검출기를 돌립니다. 그 사이는 메모리 뱅크가 궤적을 이어 갑니다"),
    DE("den Detektor alle n Bilder laufen lassen; dazwischen trägt die "
       "Gedächtnisbank die Spuren"),
    FR("lancer le détecteur toutes les n images ; entre-temps la banque de "
       "mémoire porte les pistes"),
    ES("ejecutar el detector cada n fotogramas; entre medias el banco de memoria "
       "lleva las trazas"),
    PT("executar o detector a cada n quadros; entretanto o banco de memória "
       "carrega as trilhas"),
    IT("eseguire il rivelatore ogni n fotogrammi; nel frattempo la banca di "
       "memoria porta le tracce"),
    NL("de detector elke n beelden draaien; daartussen draagt de geheugenbank de "
       "sporen"),
    RU("запускать детектор каждые n кадров; в промежутках траектории несёт банк "
       "памяти"),
    TR("bulucuyu her n karede bir çalıştır; arada izleri bellek bankası taşır"));

SS_MSG(trk_memory_frames,
    EN("cap spatial memory frames per instance"),
    JA("インスタンスごとの空間メモリのフレーム数に上限を設けます"),
    ZH_HANS("限制每个实例的空间记忆帧数"),
    ZH_HANT("限制每個實例的空間記憶影格數"),
    KO("인스턴스마다 공간 메모리 프레임 수에 상한을 둡니다"),
    DE("räumliche Gedächtnisbilder je Instanz begrenzen"),
    FR("plafonner les images de mémoire spatiale par instance"),
    ES("limitar los fotogramas de memoria espacial por instancia"),
    PT("limitar os quadros de memória espacial por instância"),
    IT("limitare i fotogrammi di memoria spaziale per istanza"),
    NL("de ruimtelijke geheugenbeelden per exemplaar begrenzen"),
    RU("ограничить число кадров пространственной памяти на экземпляр"),
    TR("örnek başına uzamsal bellek karesini sınırla"));

SS_MSG(trk_max_frames,
    EN("stop after n frames"),
    JA("n フレームで停止します"),
    ZH_HANS("处理 n 帧后停止"),
    ZH_HANT("處理 n 格後停止"),
    KO("n 프레임 뒤에 멈춥니다"),
    DE("nach n Bildern anhalten"),
    FR("s'arrêter après n images"),
    ES("parar tras n fotogramas"),
    PT("parar após n quadros"),
    IT("fermarsi dopo n fotogrammi"),
    NL("na n beelden stoppen"),
    RU("остановиться после n кадров"),
    TR("n kareden sonra dur"));

SS_MSG(trk_out,
    EN("write a per-frame binary mask PNG"),
    JA("フレームごとの 2 値マスク PNG を書き出します"),
    ZH_HANS("逐帧写出二值掩码 PNG"),
    ZH_HANT("逐格寫出二值遮罩 PNG"),
    KO("프레임마다 이진 마스크 PNG 를 씁니다"),
    DE("je Bild ein binäres Masken-PNG schreiben"),
    FR("écrire un PNG de masque binaire par image"),
    ES("escribir un PNG de máscara binaria por fotograma"),
    PT("escrever um PNG de máscara binária por quadro"),
    IT("scrivere un PNG di maschera binaria per fotogramma"),
    NL("per beeld een binair masker-PNG schrijven"),
    RU("записывать двоичный PNG маски для каждого кадра"),
    TR("kare başına ikili maske PNG'si yaz"));

SS_MSG(trk_keep_prompted,
    EN("white = the prompted objects. By default they are BLACK and everything "
       "else is white, which is what a reconstruction pipeline wants from \"mask "
       "out the people\""),
    JA("白 = プロンプトで指した対象。既定では対象が黒で、それ以外が白になります。"
       "「人を消す」と言われた再構成のパイプラインが欲しいのはこちらです"),
    ZH_HANS("白色 = 提示指定的对象。默认相反：对象为黑、其余为白，"
            "这正是重建流程听到“把人遮掉”时想要的"),
    ZH_HANT("白色 = 提示指定的對象。預設相反：對象為黑、其餘為白，"
            "這正是重建流程聽到「把人遮掉」時想要的"),
    KO("흰색 = 프롬프트가 가리킨 대상. 기본값은 그 반대로 대상이 검고 나머지가 "
       "흰데, \"사람을 지워\"라는 말을 들은 재구성 파이프라인이 원하는 것이 그쪽입니다"),
    DE("weiß = die geprompteten Objekte. Standardmäßig sind sie SCHWARZ und "
       "alles andere weiß, und genau das will eine Rekonstruktionspipeline von "
       "\"die Leute wegmaskieren\""),
    FR("blanc = les objets désignés. Par défaut ils sont NOIRS et tout le reste "
       "blanc, ce qu'attend une chaîne de reconstruction quand on lui dit "
       "« masque les gens »"),
    ES("blanco = los objetos indicados. Por defecto son NEGROS y todo lo demás "
       "blanco, que es lo que una cadena de reconstrucción quiere de «tapa a la "
       "gente»"),
    PT("branco = os objetos indicados. Por padrão são PRETOS e tudo o resto "
       "branco, que é o que uma cadeia de reconstrução quer de \"mascare as "
       "pessoas\""),
    IT("bianco = gli oggetti indicati. Per impostazione predefinita sono NERI e "
       "tutto il resto è bianco, che è ciò che una catena di ricostruzione vuole "
       "da \"maschera le persone\""),
    NL("wit = de geprompte objecten. Standaard zijn ze ZWART en al het andere "
       "wit, en dat is wat een reconstructieketen wil van \"maskeer de mensen "
       "weg\""),
    RU("белое = объекты из подсказки. По умолчанию они ЧЁРНЫЕ, а всё остальное "
       "белое -- именно этого ждёт конвейер реконструкции от «убери людей»"),
    TR("beyaz = istemle belirtilen nesneler. Varsayılan olarak onlar SİYAH, geri "
       "kalan her şey beyazdır; \"insanları maskele\" denince bir yeniden "
       "oluşturma hattının istediği budur"));

SS_MSG(mask_dilate,
    EN("move every detection's outline by this share of its own size before it joins the mask.\n- Positive grows it, covering the rim of colour a tight outline leaves behind;\n- negative trims it back inside. 0 turns the margin off"),
    JA("マスクに加える前に、検出ごとに輪郭を自身の大きさのこの割合だけ動かします。\n正なら外側へ広げて、輪郭がきつすぎて残る色の縁を覆います。 負なら内側へ削ります。 0 で余白なし"),
    ZH_HANS("在并入蒙版之前，把每个检测的轮廓按自身尺寸的这个比例移动。 正值向外扩张，用来盖住紧贴轮廓留下的一圈残色；\n负值向内收进去。 填 0 关闭"),
    ZH_HANT("在併入遮罩之前，把每個偵測的輪廓按自身尺寸的這個比例移動。 正值向外擴張，用來蓋住緊貼輪廓留下的一圈殘色；\n負值向內收進去。 填 0 關閉"),
    KO("마스크에 합치기 전에 각 검출의 윤곽선을 자기 크기의 이 비율만큼 옮깁니다.\n양수면 바깥으로 넓혀 윤곽선이 너무 딱 맞아 남는 테두리 색을 덮고, 음수면 안쪽으로 깎습니다. 0이면 여백 없음"),
    DE("die Kontur jeder Erkennung vor dem Zusammenfassen um diesen Anteil ihrer eigenen Größe verschieben.\n- Positiv lässt sie wachsen und deckt den Farbsaum ab, den eine zu enge Kontur zurücklässt;\n- negativ trägt sie nach innen ab. 0 schaltet den Rand ab"),
    FR("déplacer le contour de chaque détection de cette fraction de sa propre taille avant de la fondre dans le masque.\n- Positif l'élargit et couvre le liseré que laisse un contour trop serré ;\n- négatif le rentre. 0 supprime la marge"),
    ES("mover el contorno de cada detección en esta fracción de su propio tamaño antes de unirla a la máscara.\n- En positivo lo agranda y tapa el borde que deja un contorno demasiado ceñido;\n- en negativo lo mete hacia dentro. 0 quita el margen"),
    PT("mover o contorno de cada detecção nesta fração do seu próprio tamanho antes de a juntar à máscara.\n- Positivo aumenta-o e tapa a orla que um contorno demasiado justo deixa;\n- negativo puxa-o para dentro. 0 desliga a margem"),
    IT("Sposta ogni contorno in proporzione alla dimensione dell’oggetto prima di unirlo alla maschera.\nPositivo espande per coprire aloni; negativo ritira. 0 disattiva il margine."),
    NL("de omtrek van elke detectie met dit deel van haar eigen grootte verplaatsen voordat ze in het masker opgaat.\n- Positief laat hem groeien en dekt de kleurrand die een te strakke omtrek achterlaat;\n- negatief trekt hem naar binnen. 0 zet de marge uit"),
    RU("сместить контур каждого обнаружения на эту долю его собственного размера перед объединением в маску.\n- Положительное расширяет его и закрывает кайму, которую оставляет слишком плотный контур;\n- отрицательное втягивает внутрь. 0 отключает поле"),
    TR("her algılamanın dış çizgisini maskeye katılmadan önce kendi boyutunun bu oranı kadar kaydırır.\nArtı değer büyütür ve fazla dar bir sınırın bıraktığı renk kenarını kapatır; eksi değer içeri çeker. 0 payı kapatır"));

SS_MSG(trk_overlay,
    EN("write a colour overlay instead"),
    JA("代わりにカラーのオーバーレイを書き出します"),
    ZH_HANS("改为写出彩色叠加图"),
    ZH_HANT("改為寫出彩色疊加圖"),
    KO("대신 컬러 오버레이를 씁니다"),
    DE("stattdessen eine farbige Überlagerung schreiben"),
    FR("écrire plutôt une superposition en couleur"),
    ES("escribir en su lugar una superposición en color"),
    PT("escrever antes uma sobreposição a cores"),
    IT("scrivere invece una sovrapposizione a colori"),
    NL("in plaats daarvan een kleurenoverlay schrijven"),
    RU("вместо этого записать цветное наложение"),
    TR("bunun yerine renkli bir bindirme yaz"));

SS_MSG(trk_worker_devices,
    EN("mask in isolated workers, one per comma-separated device UUID. Default: in process"),
    JA("カンマ区切りのデバイス UUID ごとに分離ワーカーでマスクします。既定: このプロセス内"),
    ZH_HANS("在隔离工作进程中生成掩码，每个逗号分隔的设备 UUID 一个。默认：在本进程内"),
    ZH_HANT("在隔離工作行程中產生遮罩，每個逗號分隔的裝置 UUID 一個。預設：在本行程內"),
    KO("쉼표로 구분한 장치 UUID마다 격리 작업자에서 마스크를 만듭니다. 기본값: 이 프로세스 안"),
    DE("in isolierten Workern maskieren, je einer pro kommagetrennter Geräte-UUID. "
       "Standard: im Prozess"),
    FR("masquer dans des processus isolés, un par UUID de périphérique, séparés par des "
       "virgules. Défaut : dans le processus"),
    ES("enmascarar en procesos aislados, uno por UUID de dispositivo, separados por comas. "
       "Predeterminado: en el proceso"),
    PT("mascarar em processos isolados, um por UUID de dispositivo, separados por "
       "vírgulas. Padrão: no processo"),
    IT("mascherare in processi isolati, uno per UUID dispositivo, separati da virgole. "
       "Predefinito: nel processo"),
    NL("maskeren in geïsoleerde workers, één per door komma's gescheiden apparaat-UUID. "
       "Standaard: in het proces"),
    RU("строить маски в изолированных процессах, по одному на UUID устройства через "
       "запятую. По умолчанию: в этом процессе"),
    TR("virgülle ayrılmış her aygıt UUID'si için yalıtılmış işçide maskele. Varsayılan: "
       "süreç içinde"));

// ---- video, extract, and the common tail ----

SS_MSG(cmd_video,
    EN("Probe a video file and report codec, geometry and decode support."),
    JA("動画ファイルを調べ、コーデック・寸法・デコード対応を報告します。"),
    ZH_HANS("探查视频文件，报告编解码器、几何尺寸与解码支持情况。"),
    ZH_HANT("探查影片檔案，回報編解碼器、幾何尺寸與解碼支援情況。"),
    KO("동영상 파일을 살펴 코덱, 크기, 디코딩 지원 여부를 알려 줍니다."),
    DE("Eine Videodatei prüfen und Codec, Geometrie und Dekodierunterstützung "
       "melden."),
    FR("Sonder un fichier vidéo et indiquer codec, géométrie et prise en charge "
       "du décodage."),
    ES("Sondear un archivo de vídeo e informar de códec, geometría y soporte de "
       "descodificación."),
    PT("Sondar um arquivo de vídeo e relatar códec, geometria e suporte de "
       "decodificação."),
    IT("Sondare un file video e riferire codec, geometria e supporto alla "
       "decodifica."),
    NL("Een videobestand aftasten en codec, afmetingen en decodeerondersteuning "
       "melden."),
    RU("Изучить видеофайл и сообщить кодек, геометрию и поддержку декодирования."),
    TR("Bir video dosyasını yokla; kodek, geometri ve çözme desteğini bildir."));

SS_MSG(cmd_extract,
    EN("Write the sharpest frames of a video, optionally masked."),
    JA("動画の中で最も鮮鋭なフレームを書き出します。必要ならマスクも付けます。"),
    ZH_HANS("写出视频中最清晰的帧，可选地附带遮罩。"),
    ZH_HANT("寫出影片中最清晰的影格，可選地附帶遮罩。"),
    KO("동영상에서 가장 선명한 프레임을 씁니다. 원하면 마스크도 함께."),
    DE("Die schärfsten Einzelbilder eines Videos schreiben, wahlweise maskiert."),
    FR("Écrire les images les plus nettes d'une vidéo, éventuellement masquées."),
    ES("Escribir los fotogramas más nítidos de un vídeo, con máscara si se pide."),
    PT("Escrever os quadros mais nítidos de um vídeo, com máscara se pedido."),
    IT("Scrivere i fotogrammi più nitidi di un video, con maschera se richiesto."),
    NL("De scherpste beelden van een video schrijven, desgewenst gemaskeerd."),
    RU("Записать самые резкие кадры видео, при желании с маской."),
    TR("Bir videonun en keskin karelerini yaz, istenirse maskeli."));

SS_MSG(cmd_extract_more,
    EN("`{0} extract --help` lists its own options."),
    JA("独自のオプションは `{0} extract --help` に一覧があります。"),
    ZH_HANS("它自己的选项见 `{0} extract --help`。"),
    ZH_HANT("它自己的選項見 `{0} extract --help`。"),
    KO("자체 옵션은 `{0} extract --help` 에 있습니다."),
    DE("`{0} extract --help` listet die eigenen Optionen auf."),
    FR("`{0} extract --help` liste ses propres options."),
    ES("`{0} extract --help` enumera sus propias opciones."),
    PT("`{0} extract --help` lista as suas próprias opções."),
    IT("`{0} extract --help` elenca le sue opzioni."),
    NL("`{0} extract --help` somt zijn eigen opties op."),
    RU("`{0} extract --help` перечисляет его собственные параметры."),
    TR("`{0} extract --help` kendi seçeneklerini listeler."));

SS_MSG(label_common,
    EN("Common:"), JA("共通:"), ZH_HANS("通用："), ZH_HANT("通用："),
    KO("공통:"), DE("Gemeinsam:"), FR("Communs :"), ES("Comunes:"),
    PT("Comuns:"), IT("Comuni:"), NL("Gemeenschappelijk:"), RU("Общие:"),
    TR("Ortak:"));

SS_MSG(label_environment,
    EN("Environment:"), JA("環境変数:"), ZH_HANS("环境变量："),
    ZH_HANT("環境變數："), KO("환경 변수:"), DE("Umgebung:"),
    FR("Environnement :"), ES("Entorno:"), PT("Ambiente:"), IT("Ambiente:"),
    NL("Omgeving:"), RU("Переменные окружения:"), TR("Ortam:"));

SS_MSG(common_image_gamut,
    EN("colour primaries the frames are in; they convert to sRGB first"),
    JA("フレームの色域。先に sRGB へ変換されます"),
    ZH_HANS("帧所处的色域；会先转换为 sRGB"),
    ZH_HANT("影格所處的色域；會先轉換為 sRGB"),
    KO("프레임의 색역. 먼저 sRGB 로 변환됩니다"),
    DE("Farbprimärvalenzen der Bilder; sie werden zuerst nach sRGB gewandelt"),
    FR("primaires de couleur des images ; elles passent d'abord en sRGB"),
    ES("primarios de color de los fotogramas; primero pasan a sRGB"),
    PT("primárias de cor dos quadros; passam primeiro a sRGB"),
    IT("primarie di colore dei fotogrammi; passano prima a sRGB"),
    NL("kleurprimairen van de frames; ze gaan eerst naar sRGB"),
    RU("основные цвета кадров; сначала они переводятся в sRGB"),
    TR("karelerin renk birincilleri; önce sRGB'ye çevrilirler"));

SS_MSG(common_image_linear,
    EN("frames are linear light, not display-encoded"),
    JA("フレームは表示用エンコードではなくリニア光です"),
    ZH_HANS("帧是线性光而非显示编码"),
    ZH_HANT("影格是線性光而非顯示編碼"),
    KO("프레임은 디스플레이 인코딩이 아니라 선형 광입니다"),
    DE("Bilder sind lineares Licht, nicht anzeigecodiert"),
    FR("les images sont en lumière linéaire, non encodées pour l'affichage"),
    ES("los fotogramas son luz lineal, no codificados para pantalla"),
    PT("os quadros são luz linear, não codificados para exibição"),
    IT("i fotogrammi sono luce lineare, non codificati per lo schermo"),
    NL("frames zijn lineair licht, niet weergavegecodeerd"),
    RU("кадры -- линейный свет, а не экранное кодирование"),
    TR("kareler ekran kodlu değil, doğrusal ışıktır"));

SS_MSG(common_image_exposure,
    EN("brighten what the model sees, in linear light: auto, or stops"),
    JA("モデルに渡す画像をリニア光で明るくします: auto または段数"),
    ZH_HANS("在线性光中调亮模型看到的图像：auto 或档数"),
    ZH_HANT("在線性光中調亮模型看到的影像：auto 或檔數"),
    KO("모델이 보는 이미지를 선형 광에서 밝게 합니다: auto 또는 스톱 수"),
    DE("was das Modell sieht, in linearem Licht aufhellen: auto oder Blendenstufen"),
    FR("éclaircir en lumière linéaire ce que voit le modèle : auto, ou des diaphs"),
    ES("aclarar en luz lineal lo que ve el modelo: auto, o pasos"),
    PT("clarear em luz linear o que o modelo vê: auto, ou pontos"),
    IT("schiarire in luce lineare ciò che vede il modello: auto, o stop"),
    NL("wat het model ziet in lineair licht lichter maken: auto, of stops"),
    RU("осветлить в линейном свете то, что видит модель: auto или ступени"),
    TR("modelin gördüğünü doğrusal ışıkta aydınlat: auto ya da durak sayısı"));

// ===========================================================================
// `spirula sam extract --help`
// ===========================================================================

SS_MSG(xh_frame_selection,
    EN("Frame selection"),
    JA("フレームの選択"),
    ZH_HANS("选帧"),
    ZH_HANT("選格"),
    KO("프레임 고르기"),
    DE("Bildauswahl"),
    FR("Choix des images"),
    ES("Elección de fotogramas"),
    PT("Escolha de quadros"),
    IT("Scelta dei fotogrammi"),
    NL("Beeldkeuze"),
    RU("Выбор кадров"),
    TR("Kare seçimi"));

SS_MSG(xh_several_section,
    EN("Several videos in one run:"),
    JA("複数の動画を一度に処理:"),
    ZH_HANS("一次处理多个视频："),
    ZH_HANT("一次處理多部影片："),
    KO("여러 동영상을 한 번에:"),
    DE("Mehrere Videos in einem Lauf:"),
    FR("Plusieurs vidéos à la fois :"),
    ES("Varios vídeos a la vez:"),
    PT("Vários vídeos de uma vez:"),
    IT("Più video in una volta:"),
    NL("Meerdere video's in één keer:"),
    RU("Несколько видео за один запуск:"),
    TR("Tek seferde birden çok video:"));

SS_MSG(xh_several_out,
    EN("required: each video's frames go to a folder named after it inside this one"),
    JA("必須。各動画のフレームは、この中の動画名のフォルダーに入ります"),
    ZH_HANS("必填：每个视频的帧写入此目录下以该视频命名的文件夹"),
    ZH_HANT("必填：每部影片的影格寫入此目錄下以該影片命名的資料夾"),
    KO("필수: 각 동영상의 프레임은 이 안의 동영상 이름 폴더에 저장됩니다"),
    DE("nötig: die Bilder jedes Videos kommen in einen nach ihm benannten Ordner darin"),
    FR("requis : les images de chaque vidéo vont dans un dossier à son nom, dans celui-ci"),
    ES("necesario: los fotogramas de cada vídeo van a una carpeta con su nombre dentro de esta"),
    PT("necessário: os quadros de cada vídeo vão para uma pasta com o nome dele dentro desta"),
    IT("necessario: i fotogrammi di ogni video vanno in una cartella con il suo nome dentro questa"),
    NL("verplicht: de beelden van elke video komen in een map met zijn naam hierin"),
    RU("обязательно: кадры каждого видео попадают в папку с его именем внутри этой"),
    TR("gerekli: her videonun kareleri bunun içinde kendi adını taşıyan bir klasöre yazılır"));

SS_MSG(xh_for,
    EN("the options that follow are for these videos only, up to the next --for. Options before the first --for are for every video. Names may use * and ?."),
    JA("この後のオプションは、次の --for までこれらの動画だけに効きます。最初の --for より前のオプションはすべての動画に効きます。名前には * と ? を使えます。"),
    ZH_HANS("其后的选项只用于这些视频，直到下一个 --for。第一个 --for 之前的选项用于所有视频。名称可用 * 和 ?。"),
    ZH_HANT("其後的選項只用於這些影片，直到下一個 --for。第一個 --for 之前的選項用於所有影片。名稱可用 * 和 ?。"),
    KO("뒤따르는 옵션은 다음 --for 전까지 이 동영상에만 적용됩니다. 첫 --for 앞의 옵션은 모든 동영상에 적용됩니다. 이름에 *와 ?를 쓸 수 있습니다."),
    DE("Die folgenden Optionen gelten nur für diese Videos, bis zum nächsten --for. Optionen vor dem ersten --for gelten für alle. Namen dürfen * und ? enthalten."),
    FR("Les options qui suivent ne valent que pour ces vidéos, jusqu’au prochain --for. Celles avant le premier --for valent pour toutes. Les noms acceptent * et ?."),
    ES("Las opciones que siguen son solo para estos vídeos, hasta el siguiente --for. Las anteriores al primer --for son para todos. Los nombres admiten * y ?."),
    PT("As opções seguintes valem só para estes vídeos, até o próximo --for. As anteriores ao primeiro --for valem para todos. Os nomes aceitam * e ?."),
    IT("Le opzioni che seguono valgono solo per questi video, fino al prossimo --for. Quelle prima del primo --for valgono per tutti. I nomi accettano * e ?."),
    NL("De opties hierna gelden alleen voor deze video's, tot de volgende --for. Opties vóór de eerste --for gelden voor alle. Namen mogen * en ? bevatten."),
    RU("Следующие параметры действуют только на эти видео, до следующего --for. Параметры до первого --for действуют на все. В именах можно * и ?."),
    TR("Sonraki seçenekler, bir sonraki --for'a kadar yalnızca bu videolar içindir. İlk --for'dan öncekiler tüm videolar içindir. Adlarda * ve ? kullanılabilir."));

SS_MSG(xh_no_slam,
    EN("after --for: these videos without the --slam or --adaptive given for every video"),
    JA("--for の後で: 全動画に指定した --slam や --adaptive をこれらの動画では使いません"),
    ZH_HANS("用在 --for 之后：这些视频不用为所有视频指定的 --slam 或 --adaptive"),
    ZH_HANT("用在 --for 之後：這些影片不用為所有影片指定的 --slam 或 --adaptive"),
    KO("--for 뒤에서: 모든 동영상에 지정한 --slam이나 --adaptive를 이 동영상에는 쓰지 않습니다"),
    DE("nach --for: diese Videos ohne das für alle angegebene --slam oder --adaptive"),
    FR("après --for : ces vidéos sans le --slam ou --adaptive donné pour toutes"),
    ES("tras --for: estos vídeos sin el --slam o --adaptive indicado para todos"),
    PT("após --for: estes vídeos sem o --slam ou --adaptive indicado para todos"),
    IT("dopo --for: questi video senza lo --slam o --adaptive indicato per tutti"),
    NL("na --for: deze video's zonder de --slam of --adaptive die voor alle geldt"),
    RU("после --for: эти видео без --slam или --adaptive, заданных для всех"),
    TR("--for sonrasında: bu videolarda, tümü için verilen --slam veya --adaptive kullanılmaz"));

SS_MSG(xh_adaptive_group,
    EN("--adaptive, sharing frames only with videos given the same name: whichever moves more gets more of them (default: all videos share); own = shared with none"),
    JA("--adaptive を、同じ名前を付けた動画どうしだけでフレームを分け合って使います。動きの多い動画ほど多く残ります（既定: 全動画で共有）。own = 共有しない"),
    ZH_HANS("--adaptive，仅与同名的视频共享帧数：移动更多的视频分得更多帧（默认：所有视频共享）；own = 不共享"),
    ZH_HANT("--adaptive，僅與同名的影片共享影格數：移動較多的影片分得較多影格（預設：所有影片共享）；own = 不共享"),
    KO("--adaptive를 쓰되 같은 이름을 준 동영상끼리만 프레임을 나눕니다. 많이 움직이는 쪽이 더 많이 받습니다(기본: 모두 공유). own = 공유 안 함"),
    DE("--adaptive, wobei nur Videos mit demselben Namen sich die Bilder teilen: wer sich mehr bewegt, bekommt mehr (Vorgabe: alle zusammen); own = allein"),
    FR("--adaptive, en ne partageant les images qu’entre vidéos du même nom : celle qui bouge plus en reçoit plus (défaut : toutes) ; own = seule"),
    ES("--adaptive, repartiendo fotogramas solo entre vídeos con el mismo nombre: el que más se mueve recibe más (por defecto: todos); own = ninguno"),
    PT("--adaptive, dividindo quadros só entre vídeos com o mesmo nome: o que mais se move recebe mais (padrão: todos); own = nenhum"),
    IT("--adaptive, dividendo i fotogrammi solo tra video con lo stesso nome: chi si muove di più ne riceve di più (predefinito: tutti); own = nessuno"),
    NL("--adaptive, waarbij alleen video's met dezelfde naam beelden delen: wie meer beweegt krijgt er meer (standaard: alle); own = geen"),
    RU("--adaptive, где кадры делят только видео с одним именем: больше получает то, что сильнее движется (по умолчанию: все); own = ни с кем"),
    TR("--adaptive; kareler yalnızca aynı adı alan videolar arasında paylaşılır, çok hareket eden daha çok alır (varsayılan: tümü); own = paylaşılmaz"));

SS_MSG(xh_manifest,
    EN("where the file for spirula sfm --manifest is written: the videos and their camera tracks (default: manifest.yaml beside the output folder)"),
    JA("spirula sfm --manifest 用ファイルの書き出し先。動画とそのカメラ軌跡を記します（既定: 出力フォルダーの隣の manifest.yaml）"),
    ZH_HANS("spirula sfm --manifest 所用文件的写入位置，记录视频及其相机轨迹（默认：输出文件夹旁的 manifest.yaml）"),
    ZH_HANT("spirula sfm --manifest 所用檔案的寫入位置，記錄影片及其相機軌跡（預設：輸出資料夾旁的 manifest.yaml）"),
    KO("spirula sfm --manifest용 파일을 쓸 위치. 동영상과 카메라 궤적을 담습니다(기본: 출력 폴더 옆의 manifest.yaml)"),
    DE("wohin die Datei für spirula sfm --manifest geschrieben wird: die Videos und ihre Kamerabahnen (Vorgabe: manifest.yaml neben dem Ausgabeordner)"),
    FR("où écrire le fichier pour spirula sfm --manifest : les vidéos et leurs trajectoires (défaut : manifest.yaml à côté du dossier de sortie)"),
    ES("dónde se escribe el archivo para spirula sfm --manifest: los vídeos y sus trayectorias (por defecto: manifest.yaml junto a la carpeta de salida)"),
    PT("onde gravar o arquivo para spirula sfm --manifest: os vídeos e suas trajetórias (padrão: manifest.yaml ao lado da pasta de saída)"),
    IT("dove scrivere il file per spirula sfm --manifest: i video e le loro traiettorie (predefinito: manifest.yaml accanto alla cartella di output)"),
    NL("waar het bestand voor spirula sfm --manifest komt: de video's en hun camerapaden (standaard: manifest.yaml naast de uitvoermap)"),
    RU("куда записать файл для spirula sfm --manifest: видео и их траектории камеры (по умолчанию: manifest.yaml рядом с папкой вывода)"),
    TR("spirula sfm --manifest dosyasının yazılacağı yer: videolar ve kamera izleri (varsayılan: çıktı klasörünün yanında manifest.yaml)"));

SS_MSG(xh_bag_section,
    EN("ROS bags (.bag, .mcap, a rosbag2 folder):"),
    JA("ROS バッグ（.bag、.mcap、rosbag2 フォルダ）:"),
    ZH_HANS("ROS bag（.bag、.mcap、rosbag2 文件夹）："),
    ZH_HANT("ROS bag（.bag、.mcap、rosbag2 資料夾）："),
    KO("ROS 백(.bag, .mcap, rosbag2 폴더):"),
    DE("ROS-Bags (.bag, .mcap, ein rosbag2-Ordner):"),
    FR("Bags ROS (.bag, .mcap, dossier rosbag2) :"),
    ES("Bags de ROS (.bag, .mcap, una carpeta rosbag2):"),
    PT("Bags ROS (.bag, .mcap, uma pasta rosbag2):"),
    IT("Bag ROS (.bag, .mcap, una cartella rosbag2):"),
    NL("ROS-bags (.bag, .mcap, een rosbag2-map):"),
    RU("ROS bag (.bag, .mcap, папка rosbag2):"),
    TR("ROS bag'leri (.bag, .mcap, bir rosbag2 klasörü):"));

SS_MSG(xh_bag_topics,
    EN("camera topics to write, comma-separated, a folder each (default: every camera that is not a drawn overlay; spirula rosbag lists them)"),
    JA("書き出すカメラトピック（カンマ区切り、トピックごとにフォルダー。既定: 描画オーバーレイ以外の全カメラ。spirula rosbag で一覧）"),
    ZH_HANS("要写出的相机话题，以逗号分隔，每个一个文件夹（默认：除绘制叠加层外的所有相机；用 spirula rosbag 列出）"),
    ZH_HANT("要寫出的相機話題，以逗號分隔，每個一個資料夾（預設：除繪製疊加層外的所有相機；用 spirula rosbag 列出）"),
    KO("기록할 카메라 토픽, 쉼표로 구분, 토픽마다 폴더 하나(기본: 그려진 오버레이가 아닌 모든 카메라, spirula rosbag으로 나열)"),
    DE("zu schreibende Kamera-Topics, durch Kommas getrennt, je ein Ordner (Vorgabe: jede Kamera, die kein gezeichnetes Overlay ist; spirula rosbag listet sie)"),
    FR("topics de caméra à écrire, séparés par des virgules, un dossier chacun (par défaut : toute caméra qui n'est pas une surimpression dessinée ; spirula rosbag les liste)"),
    ES("tópicos de cámara a escribir, separados por comas, una carpeta cada uno (por defecto: toda cámara que no sea una superposición dibujada; spirula rosbag los lista)"),
    PT("tópicos de câmera a gravar, separados por vírgula, uma pasta cada (padrão: toda câmera que não seja uma sobreposição desenhada; spirula rosbag os lista)"),
    IT("topic di camera da scrivere, separati da virgole, una cartella ciascuno (predefinito: ogni camera che non sia una sovrapposizione disegnata; spirula rosbag li elenca)"),
    NL("te schrijven cameratopics, door komma's gescheiden, elk een map (standaard: elke camera die geen getekende overlay is; spirula rosbag toont ze)"),
    RU("топики камер для записи через запятую, по папке на каждый (по умолчанию: все камеры, кроме нарисованных наложений; список даёт spirula rosbag)"),
    TR("yazılacak kamera konuları, virgülle ayrılmış, her biri bir klasör (varsayılan: çizilmiş bindirme olmayan her kamera; spirula rosbag listeler)"));

SS_MSG(xh_bag_imu,
    EN("the IMU topic the frames are timed against: a topic (odometry or a pose gives its orientation), auto (the fastest IMU, else odometry) or none"),
    JA("フレームと時刻を合わせる IMU トピック: トピック名（オドメトリや姿勢は向きを使う）、auto（最速の IMU、なければオドメトリ）、none"),
    ZH_HANS("与帧对时的 IMU 话题：话题名（里程计或位姿取其朝向）、auto（最快的 IMU，否则里程计）或 none"),
    ZH_HANT("與影格對時的 IMU 話題：話題名（里程計或位姿取其朝向）、auto（最快的 IMU，否則里程計）或 none"),
    KO("프레임과 시간을 맞출 IMU 토픽: 토픽 이름(오도메트리나 자세는 방향을 씀), auto(가장 빠른 IMU, 없으면 오도메트리) 또는 none"),
    DE("das IMU-Topic, gegen das die Bilder getaktet werden: ein Topic (Odometrie oder Pose liefert ihre Lage), auto (die schnellste IMU, sonst Odometrie) oder none"),
    FR("le topic IMU sur lequel les images sont datées : un topic (une odométrie ou une pose donne son orientation), auto (l'IMU la plus rapide, sinon une odométrie) ou none"),
    ES("el tópico IMU con el que se sincronizan los fotogramas: un tópico (una odometría o pose aporta su orientación), auto (la IMU más rápida, si no una odometría) o none"),
    PT("o tópico IMU com que os quadros são sincronizados: um tópico (uma odometria ou pose dá a sua orientação), auto (a IMU mais rápida, senão uma odometria) ou none"),
    IT("il topic IMU con cui sono sincronizzati i fotogrammi: un topic (un'odometria o una posa dà il suo orientamento), auto (l'IMU più veloce, altrimenti un'odometria) o none"),
    NL("de IMU-topic waarop de beelden worden getimed: een topic (odometrie of een pose geeft haar oriëntatie), auto (de snelste IMU, anders odometrie) of none"),
    RU("топик IMU, по которому синхронизируются кадры: топик (одометрия или поза дают свою ориентацию), auto (самый быстрый IMU, иначе одометрия) или none"),
    TR("karelerin zamanlandığı IMU konusu: bir konu (odometri ya da poz yönelimini verir), auto (en hızlı IMU, yoksa odometri) ya da none"));

SS_MSG(xh_bag_lidar,
    EN("the LiDAR topic followed into a cloud and a track: a topic, auto (the raw sweeps with the most points) or none"),
    JA("追跡して点群と軌跡にする LiDAR トピック: トピック名、auto（点数が最も多い生のスイープ）、none"),
    ZH_HANS("要跟踪并生成点云与轨迹的 LiDAR 话题：话题名、auto（点数最多的原始扫描帧）或 none"),
    ZH_HANT("要追蹤並產生點雲與軌跡的 LiDAR 話題：話題名、auto（點數最多的原始掃描幀）或 none"),
    KO("추적해 점군과 궤적으로 만드는 LiDAR 토픽: 토픽 이름, auto(점이 가장 많은 원시 스윕) 또는 none"),
    DE("das LiDAR-Topic, das zu Wolke und Spur verfolgt wird: ein Topic, auto (die rohen Sweeps mit den meisten Punkten) oder none"),
    FR("le topic LiDAR suivi pour donner un nuage et une trajectoire : un topic, auto (les balayages bruts ayant le plus de points) ou none"),
    ES("el tópico LiDAR que se sigue para dar una nube y una trayectoria: un tópico, auto (los barridos en bruto con más puntos) o none"),
    PT("o tópico LiDAR seguido para dar uma nuvem e uma trajetória: um tópico, auto (as passadas brutas com mais pontos) ou none"),
    IT("il topic LiDAR seguito per ottenere nuvola e traiettoria: un topic, auto (le spazzate grezze con più punti) o none"),
    NL("de LiDAR-topic die tot een wolk en een spoor wordt gevolgd: een topic, auto (de ruwe sweeps met de meeste punten) of none"),
    RU("топик LiDAR, по которому строятся облако и трек: топик, auto (сырые развёртки с наибольшим числом точек) или none"),
    TR("izlenip buluta ve ize dönüştürülen LiDAR konusu: bir konu, auto (en çok nokta içeren ham süpürmeler) ya da none"));

SS_MSG(xh_bag_lidar_imu,
    EN("the IMU that moved with the LiDAR: a topic, auto (the LiDAR's own, else the fastest) or none (follow it without one)"),
    JA("LiDAR と一緒に動いた IMU: トピック名、auto（LiDAR 内蔵の IMU、なければ最速の IMU）、none（IMU なしで追跡）"),
    ZH_HANS("随 LiDAR 一起运动的 IMU：话题名、auto（LiDAR 自带的 IMU，否则最快的）或 none（不用 IMU 跟踪）"),
    ZH_HANT("隨 LiDAR 一起移動的 IMU：話題名、auto（LiDAR 內建的 IMU，否則最快的）或 none（不用 IMU 追蹤）"),
    KO("LiDAR와 함께 움직인 IMU: 토픽 이름, auto(LiDAR 자체 IMU, 없으면 가장 빠른 IMU) 또는 none(IMU 없이 추적)"),
    DE("die IMU, die sich mit dem LiDAR bewegte: ein Topic, auto (die des LiDAR, sonst die schnellste) oder none (ohne IMU verfolgen)"),
    FR("l'IMU qui a bougé avec le LiDAR : un topic, auto (celle du LiDAR, sinon la plus rapide) ou none (suivre sans IMU)"),
    ES("la IMU que se movió con el LiDAR: un tópico, auto (la del propio LiDAR, si no la más rápida) o none (seguir sin IMU)"),
    PT("a IMU que se moveu com o LiDAR: um tópico, auto (a do próprio LiDAR, senão a mais rápida) ou none (seguir sem IMU)"),
    IT("l'IMU che si è mossa con il LiDAR: un topic, auto (quella del LiDAR, altrimenti la più veloce) o none (seguire senza IMU)"),
    NL("de IMU die met de LiDAR meebewoog: een topic, auto (die van de LiDAR, anders de snelste) of none (volgen zonder IMU)"),
    RU("IMU, двигавшийся вместе с LiDAR: топик, auto (встроенный в LiDAR, иначе самый быстрый) или none (отслеживать без IMU)"),
    TR("LiDAR ile birlikte hareket eden IMU: bir konu, auto (LiDAR'ın kendi IMU'su, yoksa en hızlısı) ya da none (IMU olmadan izle)"));

SS_MSG(xh_bag_gps,
    EN("the GNSS (NavSatFix) topic: a topic, auto or none"),
    JA("GNSS（NavSatFix）トピック: トピック名、auto、none"),
    ZH_HANS("GNSS（NavSatFix）话题：话题名、auto 或 none"),
    ZH_HANT("GNSS（NavSatFix）話題：話題名、auto 或 none"),
    KO("GNSS(NavSatFix) 토픽: 토픽 이름, auto 또는 none"),
    DE("das GNSS-Topic (NavSatFix): ein Topic, auto oder none"),
    FR("le topic GNSS (NavSatFix) : un topic, auto ou none"),
    ES("el tópico GNSS (NavSatFix): un tópico, auto o none"),
    PT("o tópico GNSS (NavSatFix): um tópico, auto ou none"),
    IT("il topic GNSS (NavSatFix): un topic, auto o none"),
    NL("de GNSS-topic (NavSatFix): een topic, auto of none"),
    RU("топик GNSS (NavSatFix): топик, auto или none"),
    TR("GNSS (NavSatFix) konusu: bir konu, auto ya da none"));

SS_MSG(xh_bag_no_calibration,
    EN("ignore the bag's CameraInfo: the reconstruction finds each lens itself"),
    JA("バッグの CameraInfo を使わない。レンズは再構成が自分で求める"),
    ZH_HANS("忽略 bag 的 CameraInfo：由重建自行求出各镜头"),
    ZH_HANT("忽略 bag 的 CameraInfo：由重建自行求出各鏡頭"),
    KO("백의 CameraInfo를 무시: 재구성이 렌즈를 직접 찾음"),
    DE("die CameraInfo des Bags ignorieren: die Rekonstruktion bestimmt jedes Objektiv selbst"),
    FR("ignorer le CameraInfo du bag : la reconstruction trouve elle-même chaque objectif"),
    ES("ignorar el CameraInfo del bag: la reconstrucción encuentra cada lente por sí misma"),
    PT("ignorar o CameraInfo do bag: a reconstrução encontra cada lente sozinha"),
    IT("ignorare il CameraInfo del bag: la ricostruzione trova da sé ogni obiettivo"),
    NL("de CameraInfo van de bag negeren: de reconstructie bepaalt elke lens zelf"),
    RU("не учитывать CameraInfo из bag: реконструкция сама найдёт каждый объектив"),
    TR("bag'in CameraInfo'sunu yok say: yeniden oluşturma her merceği kendisi bulur"));

SS_MSG(xh_bag_no_rig,
    EN("write cameras triggered together as separate cameras, not as one rig"),
    JA("同時に撮影するカメラを 1 つのリグではなく別々のカメラとして書き出す"),
    ZH_HANS("把同时触发的相机写成各自独立的相机，而非一个相机组"),
    ZH_HANT("把同時觸發的相機寫成各自獨立的相機，而非一個相機組"),
    KO("함께 촬영하는 카메라를 하나의 리그가 아닌 별도 카메라로 기록"),
    DE("gemeinsam ausgelöste Kameras als getrennte Kameras schreiben, nicht als ein Rig"),
    FR("écrire les caméras déclenchées ensemble comme des caméras séparées, pas comme un rig"),
    ES("escribir las cámaras disparadas a la vez como cámaras separadas, no como un rig"),
    PT("gravar as câmeras disparadas juntas como câmeras separadas, não como um rig"),
    IT("scrivere le camere scattate insieme come camere separate, non come un rig"),
    NL("samen getriggerde camera's als losse camera's schrijven, niet als één rig"),
    RU("записывать камеры, срабатывающие вместе, как отдельные, а не как одну связку"),
    TR("birlikte tetiklenen kameraları tek bir rig olarak değil, ayrı kameralar olarak yaz"));

SS_MSG(xh_bag_sensor_dir,
    EN("where the sensor logs and manifest.yaml go (default: sensors/<output folder> beside the output folder)"),
    JA("センサーログと manifest.yaml の書き出し先（既定: 出力フォルダーの隣の sensors/<出力フォルダー名>）"),
    ZH_HANS("传感器日志和 manifest.yaml 的写入位置（默认：输出文件夹旁的 sensors/<输出文件夹名>）"),
    ZH_HANT("感測器日誌和 manifest.yaml 的寫入位置（預設：輸出資料夾旁的 sensors/<輸出資料夾名>）"),
    KO("센서 로그와 manifest.yaml을 쓸 위치(기본: 출력 폴더 옆의 sensors/<출력 폴더 이름>)"),
    DE("wohin Sensorprotokolle und manifest.yaml kommen (Vorgabe: sensors/<Ausgabeordner> neben dem Ausgabeordner)"),
    FR("où écrire les journaux de capteurs et manifest.yaml (par défaut : sensors/<dossier de sortie> à côté du dossier de sortie)"),
    ES("dónde van los registros de sensores y manifest.yaml (por defecto: sensors/<carpeta de salida> junto a la carpeta de salida)"),
    PT("onde ficam os registros de sensores e o manifest.yaml (padrão: sensors/<pasta de saída> ao lado da pasta de saída)"),
    IT("dove vanno i registri dei sensori e manifest.yaml (predefinito: sensors/<cartella di output> accanto alla cartella di output)"),
    NL("waar de sensorlogboeken en manifest.yaml komen (standaard: sensors/<uitvoermap> naast de uitvoermap)"),
    RU("куда записать журналы датчиков и manifest.yaml (по умолчанию: sensors/<папка вывода> рядом с папкой вывода)"),
    TR("sensör kayıtlarının ve manifest.yaml'in yazılacağı yer (varsayılan: çıktı klasörünün yanında sensors/<çıktı klasörü>)"));

SS_MSG(xh_bag_topic_model,
    EN("a camera's lens model, by topic or folder (fisheye=opencv-fisheye,pano=equirectangular): for its camera track and the manifest"),
    JA("カメラのレンズモデルをトピックかフォルダーで指定（fisheye=opencv-fisheye,pano=equirectangular）。カメラ追跡とマニフェストに使う"),
    ZH_HANS("按话题或文件夹指定相机的镜头模型（fisheye=opencv-fisheye,pano=equirectangular），用于相机跟踪和清单"),
    ZH_HANT("依話題或資料夾指定相機的鏡頭模型（fisheye=opencv-fisheye,pano=equirectangular），用於相機追蹤和清單"),
    KO("토픽이나 폴더별 카메라의 렌즈 모델(fisheye=opencv-fisheye,pano=equirectangular): 카메라 추적과 매니페스트에 사용"),
    DE("Objektivmodell einer Kamera, nach Topic oder Ordner (fisheye=opencv-fisheye,pano=equirectangular): für ihre Kameraspur und das Manifest"),
    FR("le modèle d'objectif d'une caméra, par topic ou dossier (fisheye=opencv-fisheye,pano=equirectangular) : pour son suivi et le manifeste"),
    ES("el modelo de objetivo de una cámara, por topic o carpeta (fisheye=opencv-fisheye,pano=equirectangular): para su seguimiento y el manifiesto"),
    PT("o modelo de lente de uma câmera, por tópico ou pasta (fisheye=opencv-fisheye,pano=equirectangular): para o rastreio e o manifesto"),
    IT("il modello di obiettivo di una camera, per topic o cartella (fisheye=opencv-fisheye,pano=equirectangular): per il tracciamento e il manifest"),
    NL("het lensmodel van een camera, per topic of map (fisheye=opencv-fisheye,pano=equirectangular): voor het cameraspoor en het manifest"),
    RU("модель объектива камеры по топику или папке (fisheye=opencv-fisheye,pano=equirectangular): для её трека и манифеста"),
    TR("bir kameranın mercek modeli, konu ya da klasöre göre (fisheye=opencv-fisheye,pano=equirectangular): kamera izi ve manifest için"));

SS_MSG(xh_360_section,
    EN("360 cameras:"),
    JA("360 度カメラ:"),
    ZH_HANS("360 相机："),
    ZH_HANT("360 相機："),
    KO("360 카메라:"),
    DE("360-Kameras:"),
    FR("Caméras 360 :"),
    ES("Cámaras 360:"),
    PT("Câmeras 360:"),
    IT("Fotocamere 360:"),
    NL("360-camera's:"),
    RU("Камеры 360:"),
    TR("360 kameralar:"));

SS_MSG(xh_360,
    EN("faces (perspective views, default), equirect (2:1 panorama) or off (raw tracks). Dual fisheye defaults to off; select faces or equirect to stitch."),
    JA("faces（透視投影のビュー、既定）、equirect（2:1 パノラマ）、off（生のトラック）。デュアル魚眼の既定は off。スティッチするには faces か equirect を指定。"),
    ZH_HANS("faces（透视视角，默认）、equirect（2:1 全景）或 off（原始轨道）。双鱼眼默认 off；选择 faces 或 equirect 才会拼接。"),
    ZH_HANT("faces（透視視角，預設）、equirect（2:1 全景）或 off（原始軌道）。雙魚眼預設 off；選擇 faces 或 equirect 才會拼接。"),
    KO("faces(원근 뷰, 기본값), equirect(2:1 파노라마), off(원본 트랙). 듀얼 어안은 기본값이 off이며 faces 또는 equirect를 선택해야 스티칭합니다."),
    DE("faces (perspektivische Ansichten, Standard), equirect (2:1-Panorama) oder off (Rohspuren). Bei Doppel-Fisheye ist off Standard; zum Zusammenfügen faces oder equirect wählen."),
    FR("faces (vues en perspective, par défaut), equirect (panorama 2:1) ou off (pistes brutes). Double fisheye : off par défaut ; choisir faces ou equirect pour assembler."),
    ES("faces (vistas en perspectiva, por defecto), equirect (panorama 2:1) u off (pistas sin procesar). Doble ojo de pez: off por defecto; usa faces o equirect para unirlas."),
    PT("faces (vistas em perspectiva, padrão), equirect (panorama 2:1) ou off (faixas brutas). Olho de peixe duplo: off por padrão; use faces ou equirect para unir as imagens."),
    IT("faces (viste prospettiche, predefinito), equirect (panorama 2:1) o off (tracce grezze). Doppio fisheye: off di norma; scegli faces o equirect per unire le immagini."),
    NL("faces (perspectiefaanzichten, standaard), equirect (2:1-panorama) of off (ruwe sporen). Dubbele fisheye: standaard off; kies faces of equirect om te stitchen."),
    RU("faces (перспективные виды, по умолчанию), equirect (панорама 2:1) или off (исходные дорожки). Для двойного фишая по умолчанию off; для сшивки выберите faces или equirect."),
    TR("faces (perspektif görünümler, varsayılan), equirect (2:1 panorama) veya off (ham izler). Çift balıkgözünde varsayılan off; birleştirmek için faces veya equirect seçin."));

SS_MSG(xh_360_layout,
    EN("auto detects the layout (default). In faces mode with both lenses: cubemap gives 10 views; pair (one full panorama per track) gives 6. Fewer views with one lens."),
    JA("auto は自動判定（既定）。faces で両レンズを使うと cubemap は 10 ビュー、pair（トラックごとに全天球パノラマ）は 6 ビュー。片方だけならビュー数は減ります。"),
    ZH_HANS("auto 自动识别布局（默认）。faces 模式启用两个镜头时，cubemap 输出 10 个视角，pair（每条轨道一张完整全景）输出 6 个。只用一个镜头时视角较少。"),
    ZH_HANT("auto 自動辨識配置（預設）。faces 模式啟用兩個鏡頭時，cubemap 輸出 10 個視角，pair（每條軌道一張完整全景）輸出 6 個。只用一個鏡頭時視角較少。"),
    KO("auto는 자동 감지(기본값). faces에서 두 렌즈를 모두 쓰면 cubemap은 뷰 10개, pair(트랙마다 전체 파노라마)는 6개입니다. 렌즈 하나만 쓰면 뷰가 줄어듭니다."),
    DE("auto (Standard) erkennt das Layout. Bei faces mit beiden Objektiven: 10 Ansichten bei cubemap, 6 bei pair (ein ganzes Panorama je Spur). Mit einem Objektiv weniger."),
    FR("auto détecte le format (par défaut). En mode faces avec les deux objectifs : 10 vues en cubemap, 6 en pair (un panorama entier par piste). Moins avec un seul objectif."),
    ES("auto detecta el formato (por defecto). En modo faces con ambos objetivos: 10 vistas en cubemap, 6 en pair (un panorama completo por pista). Con uno solo hay menos vistas."),
    PT("auto detecta o formato (padrão). No modo faces com ambas as lentes: 10 vistas em cubemap, 6 em pair (um panorama completo por faixa). Com uma só lente há menos vistas."),
    IT("auto rileva il formato (predefinito). In modalità faces con due obiettivi: 10 viste in cubemap, 6 in pair (un panorama intero per traccia). Meno con un solo obiettivo."),
    NL("auto herkent de indeling (standaard). In faces met beide lenzen: 10 aanzichten bij cubemap, 6 bij pair (een heel panorama per spoor). Met één lens zijn het er minder."),
    RU("auto определяет формат (по умолчанию). В режиме faces с обоими объективами: 10 видов для cubemap, 6 для pair (полная панорама на дорожку). С одним объективом видов меньше."),
    TR("auto düzeni algılar (varsayılan). faces modunda iki lensle cubemap 10, pair (iz başına tam panorama) 6 görünüm verir. Tek lensle görünüm sayısı azalır."));

SS_MSG(xh_360_lenses,
    EN("lenses to read: auto (both, or the front where the back only repeats it), both, front or back; a panorama masks the half left out. Default: auto"),
    JA("読むレンズ: auto（両方。後が前の繰り返しなら前のみ）、both、front、back。パノラマでは外した半分をマスクします。既定は auto"),
    ZH_HANS("读取的镜头：auto（两个；后镜头只是重复时只读前镜头）、both、front 或 back；全景会遮罩去掉的一半。默认 auto"),
    ZH_HANT("讀取的鏡頭：auto（兩個；後鏡頭只是重複時只讀前鏡頭）、both、front 或 back；全景會遮罩去掉的一半。預設 auto"),
    KO("읽을 렌즈: auto(둘 다, 뒤가 앞의 반복이면 앞만), both, front, back. 파노라마는 뺀 절반을 마스크합니다. 기본값 auto"),
    DE("Objektive: auto (beide, oder das vordere, wenn das hintere es wiederholt), both, front oder back; ein Panorama maskiert die Lücke. Vorgabe: auto"),
    FR("objectifs : auto (les deux, ou l'avant si l'arrière le répète), both, front ou back ; un panorama masque le reste. Défaut : auto"),
    ES("objetivos: auto (ambos, o el delantero si el trasero lo repite), both, front o back; un panorama enmascara el resto. Por defecto: auto"),
    PT("lentes a ler: auto (ambas, ou a frontal se a traseira a repete), both, front ou back; um panorama mascara o resto. Padrão: auto"),
    IT("obiettivi: auto (entrambi, o l'anteriore se il posteriore lo ripete), both, front o back; un panorama maschera il resto. Predefinito: auto"),
    NL("lenzen: auto (beide, of de voorlens als de achterlens die herhaalt), both, front of back; een panorama maskeert de rest. Standaard: auto"),
    RU("объективы: auto (оба, или передний, если задний его повторяет), both, front или back; панорама маскирует убранное. По умолчанию auto"),
    TR("lensler: auto (ikisi de; arka önü tekrarlıyorsa ön), both, front veya back; panorama dışarıda kalanı maskeler. Varsayılan: auto"));

SS_MSG(xh_360_size,
    EN("pixels a side for each face, or the width of the equirectangular "
       "image; default is from the source"),
    JA("各ビューの一辺のピクセル数、または正距円筒画像の幅。既定は入力から決めます"),
    ZH_HANS("每个视角的边长像素，或等距柱状图像的宽度；默认由输入决定"),
    ZH_HANT("每個視角的邊長像素，或等距柱狀影像的寬度；預設由輸入決定"),
    KO("각 뷰의 한 변 픽셀 수 또는 등장방형 이미지의 너비. 기본값은 입력에서 정합니다"),
    DE("Pixel je Kante einer Ansicht oder die Breite des äquirektangulären "
       "Bildes; Vorgabe richtet sich nach der Quelle"),
    FR("pixels de côté pour chaque vue, ou largeur de l'image équirectangulaire ; "
       "par défaut d'après la source"),
    ES("píxeles de lado de cada vista, o el ancho de la imagen equirectangular; "
       "por defecto según la fuente"),
    PT("pixels de lado de cada vista, ou a largura da imagem equirretangular; "
       "por padrão conforme a fonte"),
    IT("pixel di lato per ogni vista, o la larghezza dell'immagine "
       "equirettangolare; per impostazione predefinita dalla sorgente"),
    NL("pixels per zijde van elk aanzicht, of de breedte van het "
       "equirectangulaire beeld; standaard uit de bron"),
    RU("пикселей на сторону каждого вида или ширина равнопромежуточного "
       "изображения; по умолчанию — из источника"),
    TR("her görünümün kenar piksel sayısı ya da eş dikdörtgen görüntünün "
       "genişliği; varsayılan kaynaktan alınır"));

SS_MSG(xh_360_orient,
    EN("how the camera was held: yaw,pitch,roll in degrees, applied to the "
       "whole sphere. 0,0,180 turns an inverted mount the right way up"),
    JA("カメラの向き: ヨー,ピッチ,ロール（度）。全天球に適用します。逆さ付けは "
       "0,0,180 で正立します"),
    ZH_HANS("相机的姿态：偏航,俯仰,翻滚（度），作用于整个球面。倒装时用 0,0,180 摆正"),
    ZH_HANT("相機的姿態：偏航,俯仰,翻滾（度），作用於整個球面。倒裝時用 0,0,180 擺正"),
    KO("카메라를 든 방향: 요,피치,롤(도)이며 구 전체에 적용됩니다. 거꾸로 장착했다면 "
       "0,0,180"),
    DE("wie die Kamera gehalten wurde: Gier,Nick,Roll in Grad, auf die ganze "
       "Kugel angewandt. 0,0,180 stellt eine kopfüber montierte Kamera aufrecht"),
    FR("comment la caméra était tenue : lacet,tangage,roulis en degrés, "
       "appliqués à toute la sphère. 0,0,180 redresse un montage à l'envers"),
    ES("cómo se sostuvo la cámara: guiñada,cabeceo,alabeo en grados, aplicados "
       "a toda la esfera. 0,0,180 endereza un montaje invertido"),
    PT("como a câmera foi segurada: guinada,arfagem,rolagem em graus, "
       "aplicados a toda a esfera. 0,0,180 endireita uma montagem invertida"),
    IT("come era tenuta la fotocamera: imbardata,beccheggio,rollio in gradi, "
       "applicati a tutta la sfera. 0,0,180 raddrizza un montaggio capovolto"),
    NL("hoe de camera gehouden werd: gier,stamp,rol in graden, op de hele bol "
       "toegepast. 0,0,180 zet een omgekeerde montage rechtop"),
    RU("как держали камеру: рыскание,тангаж,крен в градусах для всей сферы. "
       "0,0,180 переворачивает перевёрнутое крепление"),
    TR("kameranın nasıl tutulduğu: derece cinsinden sapma,yunuslama,yalpa; "
       "tüm küreye uygulanır. 0,0,180 ters takılan kamerayı düzeltir"));

SS_MSG(xh_masking,
    EN("Masking (needs --model)"),
    JA("マスク（--model が必要）"),
    ZH_HANS("遮罩（需要 --model）"),
    ZH_HANT("遮罩（需要 --model）"),
    KO("마스킹(--model 필요)"),
    DE("Maskierung (braucht --model)"),
    FR("Masquage (demande --model)"),
    ES("Enmascarado (necesita --model)"),
    PT("Máscara (precisa de --model)"),
    IT("Mascheratura (richiede --model)"),
    NL("Maskeren (heeft --model nodig)"),
    RU("Маскирование (нужен --model)"),
    TR("Maskeleme (--model ister)"));

SS_MSG(xh_out,
    EN("output directory (default: <video-without-ext>/images)"),
    JA("出力ディレクトリ（既定: <拡張子を除いた動画名>/images）"),
    ZH_HANS("输出目录（默认：<去掉扩展名的视频名>/images）"),
    ZH_HANT("輸出目錄（預設：<去掉副檔名的影片名>/images）"),
    KO("출력 디렉터리(기본값: <확장자를 뺀 동영상 이름>/images)"),
    DE("Ausgabeverzeichnis (Vorgabe: <Video ohne Endung>/images)"),
    FR("dossier de sortie (défaut : <vidéo sans extension>/images)"),
    ES("carpeta de salida (por defecto: <vídeo sin extensión>/images)"),
    PT("pasta de saída (padrão: <vídeo sem extensão>/images)"),
    IT("cartella di uscita (predefinito: <video senza estensione>/images)"),
    NL("uitvoermap (standaard: <video zonder extensie>/images)"),
    RU("каталог вывода (по умолчанию: <видео без расширения>/images)"),
    TR("çıktı dizini (varsayılan: <uzantısız video>/images)"));

SS_MSG(xh_skip,
    EN("write one frame every n source frames (default 1)"),
    JA("元の n フレームごとに 1 枚を書き出します（既定 1）"),
    ZH_HANS("每 n 个源帧写出一帧（默认 1）"),
    ZH_HANT("每 n 個來源影格寫出一格（預設 1）"),
    KO("원본 n 프레임마다 한 장을 씁니다(기본 1)"),
    DE("je n Quellbilder ein Bild schreiben (Vorgabe 1)"),
    FR("écrire une image toutes les n images source (défaut 1)"),
    ES("escribir un fotograma cada n fotogramas de origen (por defecto 1)"),
    PT("escrever um quadro a cada n quadros de origem (padrão 1)"),
    IT("scrivere un fotogramma ogni n fotogrammi sorgente (predefinito 1)"),
    NL("elke n bronbeelden één beeld schrijven (standaard 1)"),
    RU("записывать один кадр из каждых n исходных (по умолчанию 1)"),
    TR("her n kaynak karede bir kare yaz (varsayılan 1)"));

SS_MSG(xh_fps,
    EN("write this many frames per second of video, instead of --skip; 0 = every frame"),
    JA("--skip の代わりに、動画 1 秒あたりに書き出すフレーム数。0 = すべて"),
    ZH_HANS("每秒视频写出的帧数，取代 --skip；0 = 每一帧"),
    ZH_HANT("每秒影片寫出的影格數，取代 --skip；0 = 每一格"),
    KO("--skip 대신 동영상 1초당 쓸 프레임 수. 0 = 모든 프레임"),
    DE("so viele Bilder je Sekunde Video schreiben, statt --skip; 0 = jedes Bild"),
    FR("images à écrire par seconde de vidéo, au lieu de --skip ; 0 = toutes"),
    ES("fotogramas por segundo de vídeo que se escriben, en lugar de --skip; 0 = todos"),
    PT("quadros por segundo de vídeo a gravar, em vez de --skip; 0 = todos"),
    IT("fotogrammi da scrivere per secondo di video, invece di --skip; 0 = tutti"),
    NL("zoveel beelden per seconde video schrijven, in plaats van --skip; 0 = elk beeld"),
    RU("сколько кадров записывать на секунду видео, вместо --skip; 0 = все кадры"),
    TR("--skip yerine, videonun her saniyesi için yazılacak kare sayısı; 0 = her kare"));

SS_MSG(xh_keep,
    EN("choose the sharpest of the last n frames; -1 = round(skip/2) (default), "
       "0 = no selection"),
    JA("直近 n フレームのうち最も鮮鋭なものを選びます。-1 で round(skip/2)（既定）、"
       "0 で選択なし"),
    ZH_HANS("在最近 n 帧中选最清晰的一帧；-1 表示 round(skip/2)（默认），0 表示不做选择"),
    ZH_HANT("在最近 n 格中選最清晰的一格；-1 表示 round(skip/2)（預設），0 表示不做選擇"),
    KO("최근 n 프레임 중 가장 선명한 것을 고릅니다. -1 이면 round(skip/2)(기본), "
       "0 이면 고르지 않음"),
    DE("das schärfste der letzten n Bilder wählen; -1 = round(skip/2) (Vorgabe), "
       "0 = keine Auswahl"),
    FR("choisir la plus nette des n dernières images ; -1 = round(skip/2) "
       "(défaut), 0 = pas de choix"),
    ES("elegir el más nítido de los últimos n fotogramas; -1 = round(skip/2) "
       "(por defecto), 0 = sin elección"),
    PT("escolher o mais nítido dos últimos n quadros; -1 = round(skip/2) "
       "(padrão), 0 = sem escolha"),
    IT("scegliere il più nitido degli ultimi n fotogrammi; -1 = round(skip/2) "
       "(predefinito), 0 = nessuna scelta"),
    NL("het scherpste van de laatste n beelden kiezen; -1 = round(skip/2) "
       "(standaard), 0 = geen keuze"),
    RU("выбирать самый резкий из последних n кадров; -1 = round(skip/2) "
       "(по умолчанию), 0 -- без выбора"),
    TR("son n karenin en keskinini seç; -1 = round(skip/2) (varsayılan), 0 = "
       "seçim yok"));

SS_MSG(xh_max_frames,
    EN("stop after writing n frames"),
    JA("n 枚書き出したら停止します"),
    ZH_HANS("写出 n 帧后停止"),
    ZH_HANT("寫出 n 格後停止"),
    KO("n 장을 쓰고 나면 멈춥니다"),
    DE("nach n geschriebenen Bildern anhalten"),
    FR("s'arrêter après avoir écrit n images"),
    ES("parar tras escribir n fotogramas"),
    PT("parar depois de escrever n quadros"),
    IT("fermarsi dopo aver scritto n fotogrammi"),
    NL("stoppen na het schrijven van n beelden"),
    RU("остановиться, записав n кадров"),
    TR("n kare yazdıktan sonra dur"));

SS_MSG(xh_start,
    EN("read from this time on: seconds, or mm:ss / hh:mm:ss (default the start)"),
    JA("この時刻から読み込みます：秒、または mm:ss / hh:mm:ss（既定は先頭）"),
    ZH_HANS("从此时刻开始读取：秒，或 mm:ss / hh:mm:ss（默认从头开始）"),
    ZH_HANT("從此時刻開始讀取：秒，或 mm:ss / hh:mm:ss（預設從頭開始）"),
    KO("이 시각부터 읽습니다: 초, 또는 mm:ss / hh:mm:ss(기본은 처음)"),
    DE("ab dieser Zeit lesen: Sekunden oder mm:ss / hh:mm:ss (Vorgabe: Anfang)"),
    FR("lire à partir de cet instant : secondes, ou mm:ss / hh:mm:ss (défaut : le début)"),
    ES("leer a partir de este instante: segundos, o mm:ss / hh:mm:ss (por defecto, el inicio)"),
    PT("ler a partir deste instante: segundos, ou mm:ss / hh:mm:ss (padrão: o início)"),
    IT("leggere da questo istante: secondi, o mm:ss / hh:mm:ss (predefinito: l'inizio)"),
    NL("lezen vanaf dit tijdstip: seconden, of mm:ss / hh:mm:ss (standaard het begin)"),
    RU("читать с этого момента: секунды или мм:сс / чч:мм:сс (по умолчанию с начала)"),
    TR("bu andan itibaren oku: saniye ya da dd:ss / ss:dd:ss (varsayılan baştan)"));

SS_MSG(xh_end,
    EN("stop reading at this time, in the same form (default the end); frames keep their source numbers"),
    JA("この時刻で読み込みを止めます。書式は同じ（既定は末尾）。フレームは元の番号のままです"),
    ZH_HANS("在此时刻停止读取，格式相同（默认到结尾）；帧保留原始编号"),
    ZH_HANT("在此時刻停止讀取，格式相同（預設到結尾）；影格保留原始編號"),
    KO("이 시각에 읽기를 멈춥니다. 형식은 같습니다(기본은 끝). 프레임은 원래 번호를 유지합니다"),
    DE("an dieser Zeit aufhören, in derselben Form (Vorgabe: Ende); die Bilder behalten ihre Quellnummern"),
    FR("arrêter la lecture à cet instant, même forme (défaut : la fin) ; les images gardent leur numéro d'origine"),
    ES("dejar de leer en este instante, con el mismo formato (por defecto, el final); los fotogramas conservan su número de origen"),
    PT("parar de ler neste instante, no mesmo formato (padrão: o fim); os quadros mantêm o número de origem"),
    IT("smettere di leggere a questo istante, nello stesso formato (predefinito: la fine); i fotogrammi mantengono il numero d'origine"),
    NL("stoppen met lezen op dit tijdstip, in dezelfde vorm (standaard het einde); beelden houden hun bronnummer"),
    RU("закончить чтение в этот момент, в том же виде (по умолчанию в конце); кадры сохраняют исходные номера"),
    TR("bu anda okumayı bırak, aynı biçimde (varsayılan sonda); kareler kaynak numaralarını korur"));

SS_MSG(xh_quality,
    EN("JPEG quality; outside that range writes PNG (default 95)"),
    JA("JPEG の品質。範囲外の値では PNG を書き出します（既定 95）"),
    ZH_HANS("JPEG 质量；超出该范围则写出 PNG（默认 95）"),
    ZH_HANT("JPEG 品質；超出該範圍則寫出 PNG（預設 95）"),
    KO("JPEG 품질. 범위를 벗어나면 PNG 로 씁니다(기본 95)"),
    DE("JPEG-Qualität; außerhalb dieses Bereichs wird PNG geschrieben "
       "(Vorgabe 95)"),
    FR("qualité JPEG ; hors de cette plage, écrit du PNG (défaut 95)"),
    ES("calidad JPEG; fuera de ese rango escribe PNG (por defecto 95)"),
    PT("qualidade JPEG; fora dessa faixa escreve PNG (padrão 95)"),
    IT("qualità JPEG; fuori da quell'intervallo scrive PNG (predefinito 95)"),
    NL("JPEG-kwaliteit; buiten dat bereik wordt PNG geschreven (standaard 95)"),
    RU("качество JPEG; вне этого диапазона пишется PNG (по умолчанию 95)"),
    TR("JPEG kalitesi; bu aralığın dışında PNG yazar (varsayılan 95)"));

SS_MSG(xh_rotate,
    EN("0, 90, 180 or 270, clockwise"),
    JA("0、90、180、270 度（時計回り）"),
    ZH_HANS("0、90、180 或 270 度，顺时针"),
    ZH_HANT("0、90、180 或 270 度，順時針"),
    KO("0, 90, 180, 270도(시계 방향)"),
    DE("0, 90, 180 oder 270, im Uhrzeigersinn"),
    FR("0, 90, 180 ou 270, sens horaire"),
    ES("0, 90, 180 o 270, en sentido horario"),
    PT("0, 90, 180 ou 270, no sentido horário"),
    IT("0, 90, 180 o 270, in senso orario"),
    NL("0, 90, 180 of 270, met de klok mee"),
    RU("0, 90, 180 или 270 по часовой стрелке"),
    TR("0, 90, 180 ya da 270, saat yönünde"));

SS_MSG(xh_no_autorotate,
    EN("do not turn frames by the rotation the capture asks for"),
    JA("撮影が指定する回転をフレームに適用しない"),
    ZH_HANS("不按素材要求的角度旋转帧"),
    ZH_HANT("不按素材要求的角度旋轉影格"),
    KO("촬영본이 요구하는 회전을 프레임에 적용하지 않음"),
    DE("Einzelbilder nicht um die von der Aufnahme verlangte Drehung drehen"),
    FR("ne pas tourner les images selon la rotation demandée par la capture"),
    ES("no girar los fotogramas según el giro que pide la captura"),
    PT("não girar os fotogramas pela rotação que a captura pede"),
    IT("non ruotare i fotogrammi secondo la rotazione chiesta dalla ripresa"),
    NL("beelden niet draaien volgens de door de opname gevraagde rotatie"),
    RU("не поворачивать кадры на угол, который требует съёмка"),
    TR("kareleri çekimin istediği açıyla döndürme"));

SS_MSG(xh_lut,
    EN("colour LUT applied to every frame: a .cube file, a built-in name ({0}), or "
       "`auto` for the one the clip's own metadata names"),
    JA("全フレームに適用するカラー LUT。.cube ファイル、内蔵 LUT の名前（{0}）、"
       "またはクリップのメタデータが示すものを使う `auto`"),
    ZH_HANS("套用到每一帧的颜色 LUT：.cube 文件、内置 LUT 名称（{0}），或 `auto`"
            "（用片段自身元数据所指的 LUT）"),
    ZH_HANT("套用到每一幀的色彩 LUT：.cube 檔案、內建 LUT 名稱（{0}），或 `auto`"
            "（用片段本身中繼資料所指的 LUT）"),
    KO("모든 프레임에 적용할 색상 LUT: .cube 파일, 내장 LUT 이름({0}), 또는 클립 "
       "메타데이터가 가리키는 것을 쓰는 `auto`"),
    DE("Farb-LUT für jedes Einzelbild: eine .cube-Datei, ein eingebauter Name ({0}) "
       "oder `auto` für die, die die Metadaten des Clips nennen"),
    FR("LUT couleur appliquée à chaque image : un fichier .cube, un nom intégré ({0}) "
       "ou `auto` pour celle que nomment les métadonnées du clip"),
    ES("LUT de color aplicada a cada fotograma: un archivo .cube, un nombre integrado "
       "({0}) o `auto` para la que indican los metadatos del clip"),
    PT("LUT de cor aplicada a cada fotograma: um arquivo .cube, um nome integrado "
       "({0}) ou `auto` para a indicada pelos metadados do clipe"),
    IT("LUT colore applicata a ogni fotogramma: un file .cube, un nome integrato "
       "({0}) o `auto` per quella indicata dai metadati del clip"),
    NL("kleur-LUT voor elk beeld: een .cube-bestand, een ingebouwde naam ({0}) of "
       "`auto` voor de LUT die de metadata van de clip noemt"),
    RU("цветовая LUT для каждого кадра: файл .cube, встроенное имя ({0}) или `auto` "
       "— та, что указана в метаданных клипа"),
    TR("her kareye uygulanan renk LUT'u: bir .cube dosyası, yerleşik bir ad ({0}) ya "
       "da klibin kendi meta verisinin belirttiği için `auto`"));

SS_MSG(xh_scale,
    EN("resize factor, at most 1"),
    JA("リサイズ倍率。1 以下"),
    ZH_HANS("缩放系数，不大于 1"),
    ZH_HANT("縮放係數，不大於 1"),
    KO("크기 조정 배율. 1 이하"),
    DE("Skalierungsfaktor, höchstens 1"),
    FR("facteur de redimensionnement, au plus 1"),
    ES("factor de reescalado, como mucho 1"),
    PT("fator de redimensionamento, no máximo 1"),
    IT("fattore di ridimensionamento, al massimo 1"),
    NL("schaalfactor, hoogstens 1"),
    RU("коэффициент масштабирования, не больше 1"),
    TR("yeniden boyutlandırma katsayısı, en çok 1"));

SS_MSG(xh_sync,
    EN("decode a multi-track file in lockstep so every track keeps the same instants (one sharpness window over all of them);\nthe frames of one stem are then a rig"),
    JA("複数トラックのファイルを同期して読み、全トラックで同じ瞬間を残します（シャープさの判定窓は全トラック共通）。\n同じステムのフレームがリグになります"),
    ZH_HANS("多轨道文件同步解码，让每条轨道保留相同时刻（清晰度窗口对所有轨道共用）；同一文件名的帧就构成装置"),
    ZH_HANT("多軌道檔案同步解碼，讓每條軌道保留相同時刻（清晰度視窗對所有軌道共用）；同一檔名的幀就構成裝置"),
    KO("다중 트랙 파일을 맞물려 디코딩해 모든 트랙이 같은 순간을 남기게 합니다(선명도 창은 전체 트랙에 하나).\n같은 이름의 프레임이 리그가 됩니다"),
    DE("eine Mehrspur-Datei im Gleichschritt lesen, sodass jede Spur dieselben Augenblicke behält (ein Schärfefenster über alle); die Bilder eines Stamms sind dann ein Rig"),
    FR("Décode les pistes aux mêmes instants, avec une seule fenêtre de netteté. Les images de même nom forment un rig."),
    ES("Decodifica las pistas en los mismos instantes, con una ventana de nitidez común. Los fotogramas del mismo nombre forman un rig."),
    PT("Decodifica as pistas nos mesmos instantes, com janela de nitidez comum. Os quadros de mesmo nome formam um rig."),
    IT("Decodifica le tracce agli stessi istanti, con finestra di nitidezza comune. I fotogrammi con lo stesso nome formano un rig."),
    NL("een meersporenbestand gelijkop decoderen zodat elk spoor dezelfde momenten houdt (één scherptevenster over alle);\nde beelden van één naam vormen dan een rig"),
    RU("декодировать многодорожечный файл синхронно, чтобы каждая дорожка сохраняла те же мгновения (одно окно резкости на все); кадры с одним именем тогда образуют риг"),
    TR("çok izli bir dosyayı adım adım birlikte çözerek her izin aynı anları tutmasını sağla (tüm izler için tek keskinlik penceresi); aynı adlı kareler böylece bir rig olur"));

SS_MSG(xh_adaptive,
    EN("Space frames by view change: more during fast or close motion, fewer during rotation in place. --skip/--fps sets the average spacing."),
    JA("視点変化でフレーム間隔を調整。速い移動や近接時は多く、その場の回転では少なく残します。--skip/--fps は平均間隔。"),
    ZH_HANS("按视图变化安排帧间隔：快速移动或近距离时多留，原地旋转时少留。--skip/--fps 设定平均间隔。"),
    ZH_HANT("按視圖變化安排影格間隔：快速移動或近距離時多留，原地旋轉時少留。--skip/--fps 設定平均間隔。"),
    KO("시점 변화로 간격을 조절합니다. 빠르거나 가까운 이동은 촘촘히, 제자리 회전은 드물게 남깁니다. --skip/--fps는 평균 간격입니다."),
    DE("Bildabstände nach Ansichtsänderung: mehr bei schneller/naher Bewegung, weniger bei Drehung am Ort. --skip/--fps setzt den mittleren Abstand."),
    FR("Espace selon le changement de vue : plus en mouvement rapide/proche, moins en rotation sur place. --skip/--fps fixe l’écart moyen."),
    ES("Espacia según cambio de vista: más con movimiento rápido o cercano, menos al girar en el sitio. --skip/--fps fija el intervalo medio."),
    PT("Espaça conforme mudança de vista: mais em movimento rápido ou próximo, menos ao girar parado. --skip/--fps define o intervalo médio."),
    IT("Spazia secondo il cambio di vista: più in movimento rapido o vicino, meno ruotando sul posto. --skip/--fps fissa l’intervallo medio."),
    NL("Beeldafstand op basis van zichtverandering: meer bij snelle/nabije beweging, minder bij draaien op de plek. --skip/--fps stelt het gemiddelde in."),
    RU("Интервал по смене вида: чаще при быстром/близком движении, реже при вращении на месте. --skip/--fps задаёт средний интервал."),
    TR("Kare aralığı görünüm değişimine göre: hızlı/yakın harekette sık, yerinde dönüşte seyrek. --skip/--fps ortalama aralığı belirler."));

SS_MSG(xh_slam,
    EN("Follow the camera through the whole video first, keep frames by how far the view moved, and write the camera track for reconstruction. Replaces --skip and --adaptive."),
    JA("先に動画全体でカメラを追跡し、視点の移動量でフレームを残し、復元用のカメラ軌跡を書き出します。--skip と --adaptive の代わりです。"),
    ZH_HANS("先在整段视频中跟踪相机，按视角移动量保留帧，并写出供重建使用的相机轨迹。取代 --skip 和 --adaptive。"),
    ZH_HANT("先在整段影片中追蹤相機，按視角移動量保留影格，並寫出供重建使用的相機軌跡。取代 --skip 和 --adaptive。"),
    KO("먼저 영상 전체에서 카메라를 추적하고, 시점이 움직인 만큼 프레임을 남기며, 복원용 카메라 궤적을 기록합니다. --skip과 --adaptive를 대신합니다."),
    DE("Verfolgt zuerst die Kamera durch das ganze Video, behält Bilder nach Blickänderung und schreibt die Kamerabahn für die Rekonstruktion. Ersetzt --skip und --adaptive."),
    FR("Suit d’abord la caméra sur toute la vidéo, garde les images selon le déplacement de la vue et écrit la trajectoire pour la reconstruction. Remplace --skip et --adaptive."),
    ES("Sigue la cámara por todo el vídeo, conserva fotogramas según el cambio de vista y guarda la trayectoria para reconstruir. Sustituye a --skip y --adaptive."),
    PT("Primeiro segue a câmera por todo o vídeo, mantém quadros conforme a vista mudou e grava a trajetória para a reconstrução. Substitui --skip e --adaptive."),
    IT("Segue la camera per tutto il video, tiene i fotogrammi in base al cambio di vista e salva la traiettoria per la ricostruzione. Sostituisce --skip e --adaptive."),
    NL("Volgt eerst de camera door de hele video, bewaart beelden naar zichtverandering en schrijft het camerapad voor de reconstructie. Vervangt --skip en --adaptive."),
    RU("Сначала отслеживает камеру по всему видео, оставляет кадры по смещению вида и записывает траекторию для реконструкции. Заменяет --skip и --adaptive."),
    TR("Kamerayı tüm video boyunca izler, kareleri görünüm değişimine göre tutar ve yeniden yapılandırma için kamera izini yazar. --skip ve --adaptive yerine geçer."));

SS_MSG(xh_slam_overlap,
    EN("with --slam, how much of its view each kept frame shares with the next, 0 to 1 (default 0.8); higher keeps more frames"),
    JA("--slam 使用時、残した各フレームが次のフレームと共有する視野の割合（0〜1、既定 0.8）。大きいほど多く残します"),
    ZH_HANS("使用 --slam 时，每个保留帧与下一帧共享的视野比例，0 到 1（默认 0.8）；越大保留的帧越多"),
    ZH_HANT("使用 --slam 時，每個保留影格與下一影格共享的視野比例，0 到 1（預設 0.8）；越大保留的影格越多"),
    KO("--slam 사용 시 남긴 각 프레임이 다음 프레임과 공유하는 시야 비율, 0~1(기본 0.8). 클수록 더 많이 남깁니다"),
    DE("mit --slam: Anteil der Ansicht, den jedes behaltene Bild mit dem nächsten teilt, 0 bis 1 (Vorgabe 0.8); höher behält mehr Bilder"),
    FR("avec --slam, part de la vue que chaque image gardée partage avec la suivante, de 0 à 1 (0.8 par défaut) ; plus haut garde plus d’images"),
    ES("con --slam, parte de la vista que cada fotograma conservado comparte con el siguiente, de 0 a 1 (0.8 por defecto); más alto conserva más"),
    PT("com --slam, parte da vista que cada quadro mantido compartilha com o seguinte, de 0 a 1 (padrão 0.8); maior mantém mais quadros"),
    IT("con --slam, quota di vista che ogni fotogramma tenuto condivide con il successivo, da 0 a 1 (predefinito 0.8); più alto ne tiene di più"),
    NL("met --slam: het deel van het beeld dat elk bewaard beeld met het volgende deelt, 0 tot 1 (standaard 0.8); hoger bewaart meer beelden"),
    RU("с --slam: доля вида, общая у каждого оставленного кадра со следующим, от 0 до 1 (по умолчанию 0.8); больше значение — больше кадров"),
    TR("--slam ile, tutulan her karenin bir sonrakiyle paylaştığı görünüm oranı, 0 ile 1 arası (varsayılan 0.8); yükseldikçe daha çok kare tutulur"));

SS_MSG(xh_slam_focal,
    EN("with --slam, the lens's focal length in pixels of the written frames, where the video states none; refined from there unless --slam-lens-exact"),
    JA("--slam 使用時、動画に記載がない場合のレンズ焦点距離（書き出すフレームのピクセル単位）。--slam-lens-exact がなければそこから補正します"),
    ZH_HANS("使用 --slam 时，视频未给出时的镜头焦距，以写出帧的像素计；除非指定 --slam-lens-exact，否则由此继续修正"),
    ZH_HANT("使用 --slam 時，影片未給出時的鏡頭焦距，以寫出影格的像素計；除非指定 --slam-lens-exact，否則由此繼續修正"),
    KO("--slam 사용 시 영상에 없는 렌즈 초점 거리(기록되는 프레임의 픽셀 단위). --slam-lens-exact가 없으면 여기서부터 보정합니다"),
    DE("mit --slam: Brennweite in Pixeln der geschriebenen Bilder, wenn das Video keine angibt; wird von dort verfeinert, außer mit --slam-lens-exact"),
    FR("avec --slam, focale de l’objectif en pixels des images écrites, si la vidéo n’en indique pas ; affinée à partir de là sauf avec --slam-lens-exact"),
    ES("con --slam, la distancia focal en píxeles de los fotogramas escritos, si el vídeo no la indica; se refina desde ahí salvo con --slam-lens-exact"),
    PT("com --slam, a distância focal em pixels dos quadros gravados, quando o vídeo não a informa; refinada a partir daí, salvo com --slam-lens-exact"),
    IT("con --slam, la focale in pixel dei fotogrammi scritti, se il video non la indica; affinata da lì salvo con --slam-lens-exact"),
    NL("met --slam: de brandpuntsafstand in pixels van de geschreven beelden, als de video er geen geeft; van daaruit verfijnd, behalve met --slam-lens-exact"),
    RU("с --slam: фокусное расстояние в пикселях записываемых кадров, если видео его не сообщает; далее уточняется, кроме как с --slam-lens-exact"),
    TR("--slam ile, video belirtmiyorsa merceğin yazılan karelerin pikseli cinsinden odak uzaklığı; --slam-lens-exact yoksa buradan iyileştirilir"));

SS_MSG(xh_slam_fisheye,
    EN("the lens is a fisheye: its focal, or one searched for among fisheyes only"),
    JA("レンズは魚眼: --slam-focal の焦点距離、または魚眼だけから探した焦点距離を使います"),
    ZH_HANS("镜头是鱼眼：使用 --slam-focal 的焦距，或只在鱼眼中搜索焦距"),
    ZH_HANT("鏡頭是魚眼：使用 --slam-focal 的焦距，或只在魚眼中搜尋焦距"),
    KO("렌즈가 어안입니다: --slam-focal의 초점 거리, 또는 어안 중에서만 찾은 초점 거리"),
    DE("das Objektiv ist ein Fischauge: mit der Brennweite von --slam-focal, sonst nur unter Fischaugen gesucht"),
    FR("l’objectif est un fisheye : la focale de --slam-focal, ou une focale cherchée parmi les seuls fisheyes"),
    ES("el objetivo es un ojo de pez: la focal de --slam-focal, o una buscada solo entre ojos de pez"),
    PT("a lente é olho de peixe: a focal de --slam-focal, ou uma procurada só entre olhos de peixe"),
    IT("l’obiettivo è un fisheye: la focale di --slam-focal, o una cercata solo tra i fisheye"),
    NL("de lens is een fisheye: de brandpuntsafstand van --slam-focal, of een die alleen onder fisheyes wordt gezocht"),
    RU("объектив «рыбий глаз»: фокусное расстояние из --slam-focal или найденное только среди «рыбьих глаз»"),
    TR("mercek balık gözüdür: --slam-focal odak uzaklığı ya da yalnızca balık gözleri arasında aranan bir odak"));

SS_MSG(xh_slam_equirect,
    EN("with --slam, each frame is a whole 2:1 equirectangular panorama: the track follows it as the sphere"),
    JA("--slam と併用: 各フレームは 2:1 の正距円筒パノラマ全体で、カメラ軌跡は球として追跡します"),
    ZH_HANS("与 --slam 同用：每帧都是完整的 2:1 等距柱状全景，相机轨迹按球面跟踪"),
    ZH_HANT("與 --slam 同用：每幀都是完整的 2:1 等距柱狀全景，相機軌跡按球面追蹤"),
    KO("--slam과 함께: 각 프레임이 2:1 등장방형 파노라마 전체이며, 카메라 궤적은 구로 추적합니다"),
    DE("mit --slam: jedes Bild ist ein ganzes 2:1-Equirectangular-Panorama, die Spur folgt ihm als Kugel"),
    FR("avec --slam, chaque image est un panorama équirectangulaire 2:1 complet : la trajectoire le suit comme une sphère"),
    ES("con --slam, cada fotograma es un panorama equirrectangular 2:1 completo: la trayectoria lo sigue como esfera"),
    PT("com --slam, cada quadro é um panorama equirretangular 2:1 completo: a trajetória o segue como esfera"),
    IT("con --slam, ogni fotogramma è un panorama equirettangolare 2:1 intero: la traccia lo segue come sfera"),
    NL("met --slam: elk beeld is een heel 2:1-equirectangulair panorama, het spoor volgt het als bol"),
    RU("с --slam: каждый кадр — целая равнопромежуточная панорама 2:1, трек ведёт её как сферу"),
    TR("--slam ile, her kare 2:1 eşdikdörtgen panoramanın tamamıdır: iz onu küre olarak izler"));

SS_MSG(xh_slam_lens_exact,
    EN("with --slam-focal, the focal is measured, not a guess: the camera track holds it as given"),
    JA("--slam-focal と併用: 焦点距離は推測ではなく実測値で、カメラ軌跡はその値を固定します"),
    ZH_HANS("与 --slam-focal 同用：焦距是实测值而非估计，相机轨迹保持该值不变"),
    ZH_HANT("與 --slam-focal 同用：焦距是實測值而非估計，相機軌跡保持該值不變"),
    KO("--slam-focal과 함께: 초점 거리는 추정이 아닌 측정값이며 카메라 궤적이 그대로 유지합니다"),
    DE("mit --slam-focal: die Brennweite ist gemessen, keine Schätzung; die Kamerabahn hält sie fest"),
    FR("avec --slam-focal, la focale est mesurée et non estimée : la trajectoire la garde telle quelle"),
    ES("con --slam-focal, la focal es medida, no una estimación: la trayectoria la mantiene tal cual"),
    PT("com --slam-focal, a focal é medida, não uma estimativa: a trajetória a mantém como informada"),
    IT("con --slam-focal, la focale è misurata, non una stima: la traiettoria la mantiene com’è"),
    NL("met --slam-focal: de brandpuntsafstand is gemeten, geen schatting; het camerapad houdt die vast"),
    RU("с --slam-focal: фокусное расстояние измерено, а не оценено; траектория камеры его не меняет"),
    TR("--slam-focal ile, odak uzaklığı tahmin değil ölçümdür: kamera izi onu verildiği gibi tutar"));

SS_MSG(xh_slam_mask,
    EN("with --slam, areas never followed: shapes as sam mask --shape spells them, or a .svg the app saved"),
    JA("--slam と併用: 追跡しない領域。sam mask --shape と同じ書式の図形、またはアプリが保存した .svg"),
    ZH_HANS("与 --slam 同用：不跟踪的区域，写法同 sam mask --shape，或应用保存的 .svg"),
    ZH_HANT("與 --slam 同用：不追蹤的區域，寫法同 sam mask --shape，或應用程式儲存的 .svg"),
    KO("--slam과 함께: 추적하지 않을 영역. sam mask --shape와 같은 형식의 도형 또는 앱이 저장한 .svg"),
    DE("mit --slam: nie verfolgte Bereiche, Formen wie bei sam mask --shape oder ein von der App gespeichertes .svg"),
    FR("avec --slam, zones jamais suivies : formes écrites comme pour sam mask --shape, ou un .svg enregistré par l’app"),
    ES("con --slam, zonas que no se siguen: formas escritas como en sam mask --shape, o un .svg guardado por la app"),
    PT("com --slam, áreas nunca seguidas: formas escritas como em sam mask --shape, ou um .svg salvo pelo app"),
    IT("con --slam, aree mai seguite: forme scritte come per sam mask --shape, o un .svg salvato dall’app"),
    NL("met --slam: gebieden die nooit gevolgd worden, vormen als bij sam mask --shape, of een .svg van de app"),
    RU("с --slam: области, которые не отслеживаются: фигуры как в sam mask --shape или .svg, сохранённый приложением"),
    TR("--slam ile, hiç izlenmeyen alanlar: sam mask --shape gibi yazılmış şekiller ya da uygulamanın kaydettiği .svg"));

SS_MSG(xh_lenses,
    EN("with --slam, the fisheye lenses packed side by side or stacked in each frame, followed apart; an .lrv, a .prx or an unstitched QooCam .mp4 needs no count"),
    JA("--slam 使用時、各フレームに横並びまたは縦積みの魚眼レンズ数。別々に追跡します。.lrv、.prx、未スティッチの QooCam .mp4 は指定不要"),
    ZH_HANS("使用 --slam 时，每帧中并排或上下排列的鱼眼镜头数，分别跟踪；.lrv、.prx 和未拼接的 QooCam .mp4 无需指定"),
    ZH_HANT("使用 --slam 時，每個影格中並排或上下排列的魚眼鏡頭數，分別追蹤；.lrv、.prx 和未拼接的 QooCam .mp4 無需指定"),
    KO("--slam 사용 시 각 프레임에 나란히 또는 위아래로 담긴 어안 렌즈 수. 따로 추적합니다. .lrv, .prx, 스티칭 안 된 QooCam .mp4는 지정 불필요"),
    DE("mit --slam: Fischaugenlinsen neben- oder übereinander in jedem Bild, getrennt verfolgt; .lrv, .prx und ungestitchtes QooCam-.mp4 brauchen keine Angabe"),
    FR("avec --slam, objectifs fisheye côte à côte ou superposés dans chaque image, suivis séparément ; inutile pour un .lrv, un .prx ou un .mp4 QooCam non assemblé"),
    ES("con --slam, lentes ojo de pez juntas o apiladas en cada fotograma, seguidas por separado; no hace falta con .lrv, .prx o .mp4 de QooCam sin unir"),
    PT("com --slam, lentes olho de peixe lado a lado ou empilhadas em cada quadro, seguidas em separado; dispensável com .lrv, .prx ou .mp4 QooCam não costurado"),
    IT("con --slam, obiettivi fisheye affiancati o impilati in ogni fotogramma, seguiti separatamente; non serve con .lrv, .prx o .mp4 QooCam non unito"),
    NL("met --slam: fisheye-lenzen naast of boven elkaar in elk beeld, apart gevolgd; niet nodig bij een .lrv, een .prx of een niet-gestitchte QooCam-.mp4"),
    RU("с --slam: число объективов «рыбий глаз» рядом или друг над другом в кадре, отслеживаются раздельно; для .lrv, .prx и несшитого .mp4 QooCam не требуется"),
    TR("--slam ile, her karede yan yana veya üst üste balık gözü mercek sayısı; ayrı izlenir. .lrv, .prx ve birleştirilmemiş QooCam .mp4 için gerekmez"));

SS_MSG(xh_track_file,
    EN("with --slam, where the camera track is written (default: tracks/<output folder>.track beside the output folder)"),
    JA("--slam 使用時のカメラ軌跡の書き出し先（既定: 出力フォルダーの隣の tracks/<出力フォルダー名>.track）"),
    ZH_HANS("使用 --slam 时相机轨迹的写入位置（默认：输出文件夹旁的 tracks/<输出文件夹名>.track）"),
    ZH_HANT("使用 --slam 時相機軌跡的寫入位置（預設：輸出資料夾旁的 tracks/<輸出資料夾名>.track）"),
    KO("--slam 사용 시 카메라 궤적을 쓸 위치(기본: 출력 폴더 옆의 tracks/<출력 폴더 이름>.track)"),
    DE("mit --slam: wohin die Kamerabahn geschrieben wird (Vorgabe: tracks/<Ausgabeordner>.track neben dem Ausgabeordner)"),
    FR("avec --slam, où écrire la trajectoire de caméra (par défaut : tracks/<dossier de sortie>.track à côté du dossier de sortie)"),
    ES("con --slam, dónde se escribe la trayectoria de cámara (por defecto: tracks/<carpeta de salida>.track junto a la carpeta de salida)"),
    PT("com --slam, onde gravar a trajetória da câmera (padrão: tracks/<pasta de saída>.track ao lado da pasta de saída)"),
    IT("con --slam, dove scrivere la traiettoria della camera (predefinito: tracks/<cartella di output>.track accanto alla cartella di output)"),
    NL("met --slam: waar het camerapad wordt geschreven (standaard: tracks/<uitvoermap>.track naast de uitvoermap)"),
    RU("с --slam: куда записать траекторию камеры (по умолчанию: tracks/<папка вывода>.track рядом с папкой вывода)"),
    TR("--slam ile kamera izinin yazılacağı yer (varsayılan: çıktı klasörünün yanında tracks/<çıktı klasörü>.track)"));

SS_MSG(xh_adaptive_range,
    EN("how far the adaptive rate may stray from the average, either way "
       "(default 4: a quarter of it to four times it)"),
    JA("可変レートが平均からどれだけ離れてよいかです（既定 4: 平均の 1/4 から 4 倍まで）"),
    ZH_HANS("自适应帧率相对平均值的上下浮动倍数（默认 4：平均值的 1/4 到 4 倍）"),
    ZH_HANT("自適應影格率相對平均值的上下浮動倍數（預設 4：平均值的 1/4 到 4 倍）"),
    KO("가변 프레임 속도가 평균에서 벗어날 수 있는 배수입니다(기본 4: 평균의 1/4에서 4배)"),
    DE("wie weit die angepasste Rate nach beiden Seiten vom Durchschnitt abweichen darf "
       "(Vorgabe 4: ein Viertel bis das Vierfache)"),
    FR("de combien le débit adaptatif peut s'écarter de la moyenne, dans les deux sens "
       "(4 par défaut : du quart au quadruple)"),
    ES("cuánto puede alejarse la tasa adaptativa del promedio, en ambos sentidos "
       "(4 por defecto: de la cuarta parte al cuádruple)"),
    PT("quanto a taxa adaptativa pode afastar-se da média, nos dois sentidos "
       "(4 por omissão: de um quarto ao quádruplo)"),
    IT("di quanto la frequenza adattiva può scostarsi dalla media, in entrambi i sensi "
       "(4 di default: da un quarto al quadruplo)"),
    NL("hoever het aangepaste tempo van het gemiddelde mag afwijken, beide kanten op "
       "(standaard 4: een kwart tot vier keer)"),
    RU("насколько адаптивная частота может отходить от средней в обе стороны "
       "(по умолчанию 4: от четверти до четырёхкратной)"),
    TR("uyarlanan hızın ortalamadan iki yöne de ne kadar sapabileceği "
       "(varsayılan 4: dörtte birinden dört katına)"));

SS_MSG(xh_blur_reject,
    EN("Reject frames with edges blurred wider than this many pixels; never reject more than two in a row. 0 disables blur rejection."),
    JA("エッジのぼけ幅がこのピクセル数を超えるフレームを除外します。3枚以上連続では除外しません。0は無効。"),
    ZH_HANS("剔除边缘模糊宽度超过此像素数的帧，最多连续剔除两帧。0 关闭模糊剔除。"),
    ZH_HANT("剔除邊緣模糊寬度超過此像素數的影格，最多連續剔除兩影格。0 關閉模糊剔除。"),
    KO("가장자리 흐림 폭이 이 픽셀 수를 넘는 프레임을 제외합니다. 연속 두 장까지만 제외하며, 0은 끕니다."),
    DE("Bilder mit über dieser Pixelzahl breiten unscharfen Kanten verwerfen, nie mehr als zwei in Folge. 0 deaktiviert die Unschärfeprüfung."),
    FR("Rejette les images aux bords flous plus larges que ce nombre de pixels, jamais plus de deux de suite. 0 désactive le rejet."),
    ES("Rechaza imágenes con bordes borrosos más anchos que estos píxeles, nunca más de dos seguidas. 0 desactiva el rechazo."),
    PT("Rejeita imagens com bordas borradas maiores que estes pixels, nunca mais de duas seguidas. 0 desliga a rejeição."),
    IT("Scarta fotogrammi con bordi sfocati più larghi di questi pixel, mai più di due di fila. 0 disattiva il filtro."),
    NL("Verwerp beelden met randen die breder dan dit aantal pixels vervaagd zijn, nooit meer dan twee op rij. 0 schakelt dit uit."),
    RU("Отбрасывает кадры с краями, размытыми шире этого числа пикселей; не более двух подряд. 0 отключает отбрасывание."),
    TR("Kenar bulanıklığı bu piksel sayısından geniş kareleri eler; art arda en fazla iki kare. 0 bulanıklık elemesini kapatır."));

SS_MSG(xh_similar,
    EN("leave out a frame whose 64-bit fingerprint differs from the last kept frame's by fewer than n bits, as when the camera stood still (default 0: off)"),
    JA("64 ビットの指紋が直前に残したフレームと n ビット未満しか違わないフレームを除外します。\nカメラが止まっていたときなど（既定 0: オフ）"),
    ZH_HANS("剔除 64 位指纹与上一个保留帧相差不足 n 位的帧，例如相机静止时（默认 0：关闭）"),
    ZH_HANT("剔除 64 位元指紋與上一個保留影格相差不足 n 位元的影格，例如相機靜止時（預設 0：關閉）"),
    KO("64비트 지문이 마지막으로 남긴 프레임과 n비트 미만으로만 다른 프레임을 뺍니다.\n카메라가 멈춰 있었을 때 등(기본값 0: 끔)"),
    DE("Bild überspringen, wenn sein 64-Bit-Fingerabdruck weniger als n Bits vom letzten behaltenen abweicht, etwa bei Stillstand. 0: aus."),
    FR("écarte une image dont l’empreinte de 64 bits diffère de moins de n bits de celle de la dernière image gardée, comme quand la caméra était immobile (0 par défaut : désactivé)"),
    ES("descarta el fotograma cuya huella de 64 bits difiere en menos de n bits de la del último conservado, como cuando la cámara estaba quieta (por defecto 0: desactivado)"),
    PT("deixa de fora o quadro cuja impressão digital de 64 bits difere em menos de n bits da do último quadro mantido, como quando a câmera estava parada (padrão 0: desligado)"),
    IT("scarta il fotogramma la cui impronta a 64 bit differisce per meno di n bit da quella dell’ultimo tenuto, come quando la fotocamera era ferma (predefinito 0: disattivato)"),
    NL("laat een beeld weg waarvan de 64-bits vingerafdruk minder dan n bits verschilt van die van het laatst behouden beeld, zoals wanneer de camera stilstond (standaard 0: uit)"),
    RU("Пропускает кадр, если его 64-битный отпечаток отличается от последнего сохранённого менее чем на n бит, например при остановке. 0: выкл."),
    TR("64 bitlik parmak izi son tutulan kareninkinden n bitten az farklı olan kareyi dışarıda bırakır;\nörneğin kamera sabit durduğunda (varsayılan 0: kapalı)"));

SS_MSG(xh_skipped_dir,
    EN("write the frames left out to this folder rather than nowhere (one "
       "video track, not 360)"),
    JA("除外したフレームを捨てずにこのフォルダーへ書き出します（映像トラックが "
       "1 本のとき。360 は対象外）"),
    ZH_HANS("把被剔除的帧写入此文件夹，而不是丢弃（单个视频轨道，不含 360）"),
    ZH_HANT("把被剔除的影格寫入此資料夾，而不是丟棄（單一視訊軌，不含 360）"),
    KO("빠진 프레임을 버리지 않고 이 폴더에 씁니다(비디오 트랙 하나일 "
       "때, 360 제외)"),
    DE("schreibt die ausgelassenen Bilder in diesen Ordner, statt sie zu "
       "verwerfen (eine Videospur, nicht 360)"),
    FR("écrit les images écartées dans ce dossier au lieu de les "
       "abandonner (une seule piste vidéo, pas en 360)"),
    ES("escribe los fotogramas descartados en esta carpeta en vez de "
       "desecharlos (una sola pista de vídeo, no 360)"),
    PT("grava os quadros deixados de fora nesta pasta em vez de "
       "descartá-los (uma só faixa de vídeo, não 360)"),
    IT("scrive i fotogrammi scartati in questa cartella invece di "
       "eliminarli (una sola traccia video, non 360)"),
    NL("schrijft de weggelaten beelden naar deze map in plaats van ze weg "
       "te gooien (één videospoor, geen 360)"),
    RU("записывает исключённые кадры в эту папку, а не отбрасывает их "
       "(одна видеодорожка, не 360)"),
    TR("dışarıda bırakılan kareleri atmak yerine bu klasöre yazar (tek "
       "video izi, 360 değil)"));

SS_MSG(xh_report,
    EN("write one line for each chosen frame to this CSV file: its number,"
       " its edge width and blur in pixels, and whether it was kept"),
    JA("選ばれたフレームごとに 1 行をこの CSV ファイルへ書き出します。番"
       "号、エッジ幅とぶれ（ピクセル）、残したかどうか"),
    ZH_HANS("为每个选中的帧向此 CSV 文件写入一行：编号、边缘宽度和模糊（像素）以"
            "及是否保留"),
    ZH_HANT("為每個選中的影格向此 CSV 檔寫入一行：編號、邊緣寬度和模糊（像素）以"
            "及是否保留"),
    KO("선택된 프레임마다 이 CSV 파일에 한 줄씩 씁니다. 번호, 가장"
       "자리 폭과 흐림(픽셀), 유지 여부"),
    DE("schreibt für jedes gewählte Bild eine Zeile in diese CSV-Datei: "
       "seine Nummer, Kantenbreite und Unschärfe in Pixeln und ob es "
       "behalten wurde"),
    FR("écrit dans ce fichier CSV une ligne par image choisie : son "
       "numéro, la largeur de ses contours et son flou en pixels, et si "
       "elle a été gardée"),
    ES("escribe en este archivo CSV una línea por cada fotograma elegido: "
       "su número, el ancho de sus bordes y su desenfoque en píxeles, y si"
       " se conservó"),
    PT("grava neste arquivo CSV uma linha por quadro escolhido: o número, "
       "a largura das bordas e o borrão em pixels, e se foi mantido"),
    IT("scrive in questo file CSV una riga per ogni fotogramma scelto: il "
       "numero, la larghezza dei bordi e la sfocatura in pixel, e se è "
       "stato tenuto"),
    NL("schrijft voor elk gekozen beeld één regel naar dit CSV-bestand: "
       "het nummer, de randbreedte en onscherpte in pixels, en of het "
       "behouden is"),
    RU("записывает в этот CSV-файл по строке на каждый выбранный кадр: его"
       " номер, ширину границ и размытие в пикселях и оставлен ли он"),
    TR("seçilen her kare için bu CSV dosyasına bir satır yazar: numarası, "
       "piksel cinsinden kenar genişliği ve bulanıklığı, tutulup "
       "tutulmadığı"));

SS_MSG(xh_track,
    EN("video track to read; default is every track, written to <out>/cam0, "
       "<out>/cam1, ..."),
    JA("読み取る動画トラック。既定はすべてのトラックで、<out>/cam0、<out>/cam1、... に"
       "書き出します"),
    ZH_HANS("要读取的视频轨道；默认读取全部轨道，分别写入 <out>/cam0、<out>/cam1……"),
    ZH_HANT("要讀取的影片軌道；預設讀取全部軌道，分別寫入 <out>/cam0、<out>/cam1……"),
    KO("읽을 비디오 트랙. 기본은 모든 트랙이며 <out>/cam0, <out>/cam1, ... 에 "
       "씁니다"),
    DE("zu lesende Videospur; Vorgabe ist jede Spur, geschrieben nach "
       "<out>/cam0, <out>/cam1, ..."),
    FR("piste vidéo à lire ; par défaut toutes les pistes, écrites dans "
       "<out>/cam0, <out>/cam1, ..."),
    ES("pista de vídeo que leer; por defecto todas, escritas en <out>/cam0, "
       "<out>/cam1, ..."),
    PT("faixa de vídeo a ler; por padrão todas, escritas em <out>/cam0, "
       "<out>/cam1, ..."),
    IT("traccia video da leggere; per impostazione predefinita tutte, scritte in "
       "<out>/cam0, <out>/cam1, ..."),
    NL("videospoor om te lezen; standaard elk spoor, geschreven naar <out>/cam0, "
       "<out>/cam1, ..."),
    RU("какую видеодорожку читать; по умолчанию все, они пишутся в <out>/cam0, "
       "<out>/cam1, ..."),
    TR("okunacak video izi; varsayılan olarak her iz, <out>/cam0, <out>/cam1, "
       "... içine yazılır"));

SS_MSG(xh_threads,
    EN("image-encoder threads (default: cores - 1)"),
    JA("画像エンコーダのスレッド数（既定: コア数 - 1）"),
    ZH_HANS("图像编码线程数（默认：核心数 - 1）"),
    ZH_HANT("影像編碼執行緒數（預設：核心數 - 1）"),
    KO("이미지 인코더 스레드 수(기본값: 코어 수 - 1)"),
    DE("Threads des Bildkodierers (Vorgabe: Kerne - 1)"),
    FR("fils de l'encodeur d'images (défaut : cœurs - 1)"),
    ES("hilos del codificador de imágenes (por defecto: núcleos - 1)"),
    PT("threads do codificador de imagens (padrão: núcleos - 1)"),
    IT("thread del codificatore di immagini (predefinito: core - 1)"),
    NL("threads van de beeldcodeerder (standaard: kernen - 1)"),
    RU("потоки кодировщика изображений (по умолчанию: ядра - 1)"),
    TR("görüntü kodlayıcı iş parçacıkları (varsayılan: çekirdek - 1)"));

SS_MSG(xh_decoder,
    EN("`auto` (default) decodes in-process where the build and the device can, else "
       "with FFmpeg; `builtin` or `ffmpeg` insists on one"),
    JA("`auto`（既定）はビルドとデバイスが対応していればプロセス内で、そうでなければ "
       "FFmpeg でデコードします。`builtin` か `ffmpeg` でどちらかに固定します"),
    ZH_HANS("`auto`（默认）在构建和设备支持时于进程内解码，否则用 FFmpeg；`builtin` 或 "
            "`ffmpeg` 固定使用其一"),
    ZH_HANT("`auto`（預設）在建置與裝置支援時於行程內解碼，否則用 FFmpeg；`builtin` 或 "
            "`ffmpeg` 固定使用其一"),
    KO("`auto`(기본값)는 빌드와 장치가 지원하면 프로세스 안에서, 아니면 FFmpeg 으로 "
       "디코딩합니다. `builtin` 이나 `ffmpeg` 은 한쪽으로 고정합니다"),
    DE("`auto` (Vorgabe) dekodiert im Prozess, wo Build und Gerät es können, sonst mit "
       "FFmpeg; `builtin` oder `ffmpeg` besteht auf einem"),
    FR("`auto` (défaut) décode dans le processus quand la compilation et le "
       "périphérique le permettent, sinon avec FFmpeg ; `builtin` ou `ffmpeg` impose "
       "l'un des deux"),
    ES("`auto` (por defecto) decodifica dentro del proceso cuando la compilación y el "
       "dispositivo lo permiten, si no con FFmpeg; `builtin` o `ffmpeg` obliga a uno"),
    PT("`auto` (padrão) decodifica no processo quando a compilação e o dispositivo "
       "permitem, senão com FFmpeg; `builtin` ou `ffmpeg` obriga a um deles"),
    IT("`auto` (predefinito) decodifica nel processo dove build e dispositivo lo "
       "consentono, altrimenti con FFmpeg; `builtin` o `ffmpeg` ne impone uno"),
    NL("`auto` (standaard) decodeert in het proces waar build en apparaat dat kunnen, "
       "anders met FFmpeg; `builtin` of `ffmpeg` dwingt er één af"),
    RU("`auto` (по умолчанию) декодирует внутри процесса, где это позволяют сборка и "
       "устройство, иначе через FFmpeg; `builtin` или `ffmpeg` требует одного из них"),
    TR("`auto` (varsayılan) derleme ve aygıt destekliyorsa süreç içinde, değilse "
       "FFmpeg ile çözer; `builtin` ya da `ffmpeg` birini zorunlu kılar"));

SS_MSG(xh_ffmpeg,
    EN("the FFmpeg executable (default: `ffmpeg` on PATH)"),
    JA("FFmpeg の実行ファイル（既定: PATH 上の `ffmpeg`）"),
    ZH_HANS("FFmpeg 可执行文件（默认：PATH 中的 `ffmpeg`）"),
    ZH_HANT("FFmpeg 執行檔（預設：PATH 中的 `ffmpeg`）"),
    KO("FFmpeg 실행 파일(기본값: PATH 의 `ffmpeg`)"),
    DE("die FFmpeg-Programmdatei (Vorgabe: `ffmpeg` im PATH)"),
    FR("l'exécutable FFmpeg (défaut : `ffmpeg` dans le PATH)"),
    ES("el ejecutable de FFmpeg (por defecto: `ffmpeg` en el PATH)"),
    PT("o executável do FFmpeg (padrão: `ffmpeg` no PATH)"),
    IT("l'eseguibile di FFmpeg (predefinito: `ffmpeg` nel PATH)"),
    NL("het FFmpeg-programma (standaard: `ffmpeg` in PATH)"),
    RU("исполняемый файл FFmpeg (по умолчанию: `ffmpeg` из PATH)"),
    TR("FFmpeg yürütülebilir dosyası (varsayılan: PATH'teki `ffmpeg`)"));

SS_MSG(xh_model,
    EN("SAM 3 checkpoint"),
    JA("SAM 3 のチェックポイント"),
    ZH_HANS("SAM 3 检查点"),
    ZH_HANT("SAM 3 檢查點"),
    KO("SAM 3 체크포인트"),
    DE("SAM-3-Prüfpunkt"),
    FR("point de contrôle SAM 3"),
    ES("punto de control de SAM 3"),
    PT("ponto de verificação do SAM 3"),
    IT("checkpoint SAM 3"),
    NL("SAM 3-controlepunt"),
    RU("контрольная точка SAM 3"),
    TR("SAM 3 denetim noktası"));

SS_MSG(xh_text,
    EN("semicolon-separated noun phrases, e.g. \"person; car\""),
    JA("セミコロン区切りの名詞句。例: \"person; car\""),
    ZH_HANS("以分号分隔的名词短语，例如 \"person; car\""),
    ZH_HANT("以分號分隔的名詞片語，例如 \"person; car\""),
    KO("세미콜론으로 나눈 명사구. 예: \"person; car\""),
    DE("durch Semikolon getrennte Nominalphrasen, z. B. \"person; car\""),
    FR("groupes nominaux séparés par des points-virgules, p. ex. \"person; car\""),
    ES("sintagmas nominales separados por punto y coma, p. ej. \"person; car\""),
    PT("sintagmas nominais separados por ponto e vírgula, p. ex. \"person; car\""),
    IT("sintagmi nominali separati da punto e virgola, ad es. \"person; car\""),
    NL("zelfstandignaamwoordgroepen gescheiden door puntkomma's, bv. \"person; "
       "car\""),
    RU("именные группы через точку с запятой, например \"person; car\""),
    TR("noktalı virgülle ayrılmış ad öbekleri, örn. \"person; car\""));

SS_MSG(xh_neg_text,
    EN("phrases to subtract from the mask"),
    JA("マスクから差し引く語句"),
    ZH_HANS("要从掩码中减去的短语"),
    ZH_HANT("要從遮罩中減去的片語"),
    KO("마스크에서 빼낼 어구"),
    DE("Phrasen, die von der Maske abgezogen werden"),
    FR("expressions à soustraire du masque"),
    ES("expresiones que restar de la máscara"),
    PT("expressões a subtrair da máscara"),
    IT("espressioni da sottrarre alla maschera"),
    NL("frasen die van het masker afgetrokken worden"),
    RU("выражения, вычитаемые из маски"),
    TR("maskeden çıkarılacak ifadeler"));

SS_MSG(xh_mask_mode,
    EN("image (default) masks each frame. video tracks across frames."),
    JA("image（既定）は各フレームを処理します。video はフレーム間で追跡します。"),
    ZH_HANS("image（默认）逐帧生成遮罩。video 跨帧跟踪。"),
    ZH_HANT("image（預設）逐格產生遮罩。video 跨格追蹤。"),
    KO("image(기본)는 프레임별로 마스킹합니다. video는 프레임 사이를 추적합니다."),
    DE("image (Vorgabe) maskiert jedes Bild. video verfolgt Objekte über mehrere Bilder."),
    FR("image (défaut) masque chaque image. video suit les objets entre images."),
    ES("image (por defecto) enmascara cada fotograma. video sigue objetos entre fotogramas."),
    PT("image (padrão) mascara cada quadro. video segue objetos entre quadros."),
    IT("image (predefinito) maschera ogni fotogramma. video segue gli oggetti tra fotogrammi."),
    NL("image (standaard) maskeert elk beeld. video volgt objecten tussen beelden."),
    RU("image (по умолчанию) маскирует каждый кадр. video отслеживает объекты между кадрами."),
    TR("image (varsayılan) her kareyi maskeler. video nesneleri kareler boyunca izler."));

SS_MSG(xh_mask_keep,
    EN("background (default): the prompt names distractors and everything else "
       "is kept; subject: the prompt names what to keep and everything else is "
       "masked out"),
    JA("background（既定）: プロンプトは邪魔なものを指し、それ以外を残します。"
       "subject: プロンプトは残すものを指し、それ以外をマスクで消します"),
    ZH_HANS("background（默认）：提示词指的是干扰物，其余一律保留；"
            "subject：提示词指的是要保留的东西，其余一律遮掉"),
    ZH_HANT("background（預設）：提示詞指的是干擾物，其餘一律保留；"
            "subject：提示詞指的是要保留的東西，其餘一律遮掉"),
    KO("background(기본): 프롬프트가 방해물을 가리키고 나머지를 남깁니다. "
       "subject: 프롬프트가 남길 것을 가리키고 나머지를 마스크로 지웁니다"),
    DE("background (Vorgabe): der Prompt benennt Störendes, alles andere bleibt; "
       "subject: der Prompt benennt, was bleiben soll, alles andere wird "
       "wegmaskiert"),
    FR("background (défaut) : la consigne nomme les gêneurs et tout le reste est "
       "gardé ; subject : la consigne nomme ce qu'il faut garder et tout le "
       "reste est masqué"),
    ES("background (por defecto): la indicación nombra a los estorbos y se "
       "conserva todo lo demás; subject: la indicación nombra lo que hay que "
       "conservar y se tapa todo lo demás"),
    PT("background (padrão): o comando nomeia os estorvos e tudo o resto é "
       "mantido; subject: o comando nomeia o que manter e tudo o resto é "
       "mascarado"),
    IT("background (predefinito): il prompt nomina i disturbi e tutto il resto "
       "resta; subject: il prompt nomina ciò da tenere e tutto il resto viene "
       "mascherato"),
    NL("background (standaard): de prompt noemt de stoorders en al het andere "
       "blijft; subject: de prompt noemt wat blijven moet en al het andere wordt "
       "weggemaskeerd"),
    RU("background (по умолчанию): подсказка называет помехи, всё остальное "
       "сохраняется; subject: подсказка называет то, что надо сохранить, "
       "остальное маскируется"),
    TR("background (varsayılan): istem rahatsız edenleri adlandırır, geri kalan "
       "korunur; subject: istem korunacak olanı adlandırır, geri kalan "
       "maskelenir"));

SS_MSG(xh_mask_out,
    EN("default: 'masks' beside the image directory"),
    JA("既定: 画像ディレクトリの隣の 'masks'"),
    ZH_HANS("默认：图像目录旁边的 'masks'"),
    ZH_HANT("預設：影像目錄旁邊的 'masks'"),
    KO("기본값: 이미지 디렉터리 옆의 'masks'"),
    DE("Vorgabe: 'masks' neben dem Bildverzeichnis"),
    FR("défaut : 'masks' à côté du dossier d'images"),
    ES("por defecto: 'masks' junto a la carpeta de imágenes"),
    PT("padrão: 'masks' ao lado da pasta de imagens"),
    IT("predefinito: 'masks' accanto alla cartella delle immagini"),
    NL("standaard: 'masks' naast de beeldmap"),
    RU("по умолчанию: 'masks' рядом с каталогом изображений"),
    TR("varsayılan: görüntü dizininin yanındaki 'masks'"));

SS_MSG(xh_detect_every,
    EN("run the detector every n frames (default 1); the memory bank carries "
       "instances in between"),
    JA("n フレームごとに検出器を走らせます（既定 1）。その間はメモリバンクが"
       "インスタンスを保ちます"),
    ZH_HANS("每 n 帧运行一次检测器（默认 1）；其间由记忆库维持实例"),
    ZH_HANT("每 n 格執行一次偵測器（預設 1）；其間由記憶庫維持實例"),
    KO("n 프레임마다 검출기를 돌립니다(기본 1). 그 사이는 메모리 뱅크가 인스턴스를 "
       "이어 갑니다"),
    DE("den Detektor alle n Bilder laufen lassen (Vorgabe 1); dazwischen trägt "
       "die Gedächtnisbank die Instanzen"),
    FR("lancer le détecteur toutes les n images (défaut 1) ; entre-temps la "
       "banque de mémoire porte les instances"),
    ES("ejecutar el detector cada n fotogramas (por defecto 1); entre medias el "
       "banco de memoria lleva las instancias"),
    PT("executar o detector a cada n quadros (padrão 1); entretanto o banco de "
       "memória carrega as instâncias"),
    IT("eseguire il rivelatore ogni n fotogrammi (predefinito 1); nel frattempo "
       "la banca di memoria porta le istanze"),
    NL("de detector elke n beelden draaien (standaard 1); daartussen draagt de "
       "geheugenbank de exemplaren"),
    RU("запускать детектор каждые n кадров (по умолчанию 1); в промежутках "
       "экземпляры несёт банк памяти"),
    TR("bulucuyu her n karede bir çalıştır (varsayılan 1); arada örnekleri "
       "bellek bankası taşır"));

SS_MSG(xh_memory_frames,
    EN("cap spatial memory frames per instance; memory attention is linear in "
       "this and dominates the cost"),
    JA("インスタンスごとの空間メモリのフレーム数に上限を設けます。メモリ注意機構は"
       "この数に比例し、コストの大半を占めます"),
    ZH_HANS("限制每个实例的空间记忆帧数；记忆注意力与该数成线性关系，也是开销的大头"),
    ZH_HANT("限制每個實例的空間記憶影格數；記憶注意力與該數成線性關係，也是開銷的大頭"),
    KO("인스턴스마다 공간 메모리 프레임 수에 상한을 둡니다. 메모리 어텐션은 이 수에 "
       "비례하며 비용의 대부분을 차지합니다"),
    DE("räumliche Gedächtnisbilder je Instanz begrenzen; die "
       "Gedächtnisaufmerksamkeit ist darin linear und beherrscht die Kosten"),
    FR("plafonner les images de mémoire spatiale par instance ; l'attention "
       "mémorielle y est linéaire et domine le coût"),
    ES("limitar los fotogramas de memoria espacial por instancia; la atención de "
       "memoria es lineal en esto y domina el coste"),
    PT("limitar os quadros de memória espacial por instância; a atenção de "
       "memória é linear nisto e domina o custo"),
    IT("limitare i fotogrammi di memoria spaziale per istanza; l'attenzione di "
       "memoria è lineare in questo e domina il costo"),
    NL("de ruimtelijke geheugenbeelden per exemplaar begrenzen; de "
       "geheugenaandacht is hierin lineair en beheerst de kosten"),
    RU("ограничить число кадров пространственной памяти на экземпляр; внимание "
       "по памяти линейно по этому числу и определяет основную стоимость"),
    TR("örnek başına uzamsal bellek karesini sınırla; bellek dikkati bunda "
       "doğrusaldır ve maliyete egemendir"));

SS_MSG(xh_threshold,
    EN("detection score threshold (default 0.5)"),
    JA("検出スコアのしきい値（既定 0.5）"),
    ZH_HANS("检测得分阈值（默认 0.5）"),
    ZH_HANT("偵測得分閾值（預設 0.5）"),
    KO("검출 점수 임계값(기본 0.5)"),
    DE("Schwelle der Erkennungsbewertung (Vorgabe 0.5)"),
    FR("seuil du score de détection (défaut 0.5)"),
    ES("umbral de la puntuación de detección (por defecto 0.5)"),
    PT("limiar da pontuação de detecção (padrão 0.5)"),
    IT("soglia del punteggio di rilevamento (predefinito 0.5)"),
    NL("drempel van de detectiescore (standaard 0.5)"),
    RU("порог оценки обнаружения (по умолчанию 0.5)"),
    TR("bulma puanı eşiği (varsayılan 0.5)"));

SS_MSG(xh_nms,
    EN("NMS IoU threshold (default 0.1)"),
    JA("NMS の IoU しきい値（既定 0.1）"),
    ZH_HANS("NMS 的 IoU 阈值（默认 0.1）"),
    ZH_HANT("NMS 的 IoU 閾值（預設 0.1）"),
    KO("NMS 의 IoU 임계값(기본 0.1)"),
    DE("IoU-Schwelle der NMS (Vorgabe 0.1)"),
    FR("seuil d'IoU de la NMS (défaut 0.1)"),
    ES("umbral de IoU de la NMS (por defecto 0.1)"),
    PT("limiar de IoU da NMS (padrão 0.1)"),
    IT("soglia di IoU della NMS (predefinito 0.1)"),
    NL("IoU-drempel van de NMS (standaard 0.1)"),
    RU("порог IoU для NMS (по умолчанию 0.1)"),
    TR("NMS IoU eşiği (varsayılan 0.1)"));

SS_MSG(xh_overlay,
    EN("also write a colour overlay next to each mask"),
    JA("各マスクの隣にカラーのオーバーレイも書き出します"),
    ZH_HANS("在每张掩码旁边再写一张彩色叠加图"),
    ZH_HANT("在每張遮罩旁邊再寫一張彩色疊加圖"),
    KO("마스크마다 옆에 컬러 오버레이도 씁니다"),
    DE("neben jeder Maske auch eine farbige Überlagerung schreiben"),
    FR("écrire aussi une superposition en couleur à côté de chaque masque"),
    ES("escribir además una superposición en color junto a cada máscara"),
    PT("escrever também uma sobreposição a cores ao lado de cada máscara"),
    IT("scrivere anche una sovrapposizione a colori accanto a ogni maschera"),
    NL("naast elk masker ook een kleurenoverlay schrijven"),
    RU("рядом с каждой маской записывать ещё и цветное наложение"),
    TR("her maskenin yanına renkli bir bindirme de yaz"));

// ---------------------------------------------------------------------------
// mask
// ---------------------------------------------------------------------------

SS_MSG(cmd_mask,
    EN("Mask the part of every frame that is never scene: a fisheye border, a watermark, the rig in shot.\nNeeds no model -- it is in the same place in every frame, so it is a shape, not an object."),
    JA("どのフレームでも風景ではない部分にマスクをかけます。 魚眼の黒枠、透かし、写り込んだ機材など。 モデルは不要です。\n位置がどのフレームでも同じなので、物体ではなく図形として扱えます。"),
    ZH_HANS("为每一帧中始终不是景物的部分做掩码：鱼眼黑边、水印、入镜的器材。\n不需要模型——它在每一帧的位置都相同，所以是图形，不是物体。"),
    ZH_HANT("為每一格中始終不是景物的部分做遮罩：魚眼黑邊、浮水印、入鏡的器材。\n不需要模型——它在每一格的位置都相同，所以是圖形，不是物體。"),
    KO("어느 프레임에서도 장면이 아닌 부분을 가립니다. 어안 검은 테두리, 워터마크, 화면에 든 장비 같은 것들입니다.\n모델은 필요 없습니다. 자리가 프레임마다 같으니 물체가 아니라 도형입니다."),
    DE("Den Teil jedes Bildes maskieren, der nie Szene ist: ein Fisheye-Rand, ein Wasserzeichen, das Stativ im Bild.\nOhne Modell -- er steht in jedem Bild an derselben Stelle, ist also eine Form, kein Objekt."),
    FR("Masquer la part de chaque image qui n'est jamais la scène : bord de fisheye, filigrane, matériel dans le champ.\nSans modèle : c'est au même endroit sur chaque image, donc une forme, pas un objet."),
    ES("Enmascara zonas fijas ajenas a la escena: borde de ojo de pez, marca de agua o equipo. Usa formas en el mismo sitio, sin modelo."),
    PT("Mascara áreas fixas fora da cena: borda fisheye, marca d’água ou equipamento. Usa formas na mesma posição, sem modelo."),
    IT("Maschera aree fisse estranee alla scena: bordo fisheye, filigrana o attrezzatura. Usa forme nella stessa posizione, senza modello."),
    NL("Het deel van elk beeld maskeren dat nooit scène is: een fisheye-rand, een watermerk, de statiefkop in beeld.\nZonder model -- het staat in elk beeld op dezelfde plek, dus het is een vorm, geen object."),
    RU("Маскирует постоянные зоны вне сцены: край фишая, водяной знак, оборудование. Использует фигуры в одном месте, без модели."),
    TR("Her karede sahne olmayan bölümü maskele: balıkgözü kenarı, filigran, kadrajdaki ekipman.\nModel gerekmez -- her karede aynı yerde durur, yani nesne değil, biçimdir."));

SS_MSG(mh_out,
    EN("where the masks go (default: 'masks' beside the image directory)"),
    JA("マスクの書き出し先（既定: 画像ディレクトリの隣の 'masks'）"),
    ZH_HANS("掩码写到哪里（默认：图像目录旁边的 'masks'）"),
    ZH_HANT("遮罩寫到哪裡（預設：影像目錄旁邊的 'masks'）"),
    KO("마스크를 쓸 곳(기본값: 이미지 디렉터리 옆의 'masks')"),
    DE("wohin die Masken kommen (Vorgabe: 'masks' neben dem Bildverzeichnis)"),
    FR("où vont les masques (défaut : 'masks' à côté du dossier d'images)"),
    ES("dónde van las máscaras (por defecto: 'masks' junto a las imágenes)"),
    PT("para onde vão as máscaras (padrão: 'masks' ao lado das imagens)"),
    IT("dove vanno le maschere (predefinito: 'masks' accanto alle immagini)"),
    NL("waar de maskers heen gaan (standaard: 'masks' naast de beeldmap)"),
    RU("куда класть маски (по умолчанию: 'masks' рядом с изображениями)"),
    TR("maskelerin gideceği yer (varsayılan: görüntülerin yanındaki 'masks')"));

SS_MSG(mh_shape,
    EN("use these shapes instead of looking for a border; ';' separates them and a leading '-' cuts one out again.\n- A path ending in .svg reads the shapes the GUI saves;\n- a file saved for one camera brings the rest of its set, each for its own camera folder"),
    JA("枠を探す代わりにこの図形を使います。 ';' で区切り、先頭の '-' はその図形の内側を逆に取り除きます。\n- .svg で終わるパスは GUI が保存した図形を読み込みます。\n- カメラ 1 台分として保存したファイルは、同じ組のほかのファイルも読み込み、それぞれ自分のカメラのフォルダーに使います"),
    ZH_HANS("用这些图形，而不是去找边框； 用 ';' 分隔，开头的 '-' 表示反过来去掉该图形内部。\n- 以 .svg 结尾的路径会读取 GUI 保存的图形；\n- 为某一台相机保存的文件会连同同组的其他文件一起读取，各自用于自己的相机文件夹"),
    ZH_HANT("用這些圖形，而不是去找邊框； 用 ';' 分隔，開頭的 '-' 表示反過來去掉該圖形內部。\n- 以 .svg 結尾的路徑會讀取 GUI 儲存的圖形；\n- 為某一台相機儲存的檔案會連同同組的其他檔案一起讀取，各自用於自己的相機資料夾"),
    KO("테두리를 찾는 대신 이 도형을 씁니다. ';' 로 나누고, 앞의 '-' 는 그 도형 안쪽을 도로 없앱니다.\n- .svg 로 끝나는 경로는 GUI 가 저장한 도형을 읽습니다.\n- 카메라 한 대용으로 저장한 파일은 같은 묶음의 나머지 파일도 함께 읽어 각자 자기 카메라 폴더에 씁니다"),
    DE("Formen statt Randsuche nutzen; ';' trennt Formen, führendes '-' zieht ab.\n.svg liest GUI-Formen. Kameradateien laden den Satz mit, jeweils für den passenden Kameraordner."),
    FR("utiliser ces formes au lieu de chercher un bord ; ';' les sépare, un '-' en tête en retire une au contraire.\n- Un chemin en .svg lit les formes que l'interface enregistre ;\n- un fichier enregistré pour une caméra amène le reste de son ensemble, chacun pour son propre dossier de caméra"),
    ES("Usa formas en lugar de buscar bordes; ';' separa formas, '-' inicial recorta.\n.svg lee formas de la interfaz. Un archivo de cámara carga el juego para sus carpetas correspondientes."),
    PT("usar estas formas em vez de procurar uma borda; ';' as separa e um '-' à frente recorta uma em vez de mantê-la.\n- Um caminho terminado em .svg lê as formas que a interface salva;\n- um arquivo salvo para uma câmera traz o resto do seu conjunto, cada um para a sua pasta de câmera"),
    IT("Usa forme anziché cercare bordi; ';' separa forme, '-' iniziale sottrae.\n.svg legge forme della GUI. Un file camera carica il set, ciascuno per la propria cartella camera."),
    NL("deze vormen gebruiken in plaats van een rand te zoeken; ';' scheidt ze, een '-' ervoor snijdt er juist een weg.\n- Een pad op .svg leest de vormen die de GUI opslaat;\n- een bestand dat voor één camera is opgeslagen brengt de rest van zijn set mee, elk voor zijn eigen cameramap"),
    RU("взять эти фигуры вместо поиска края; ';' разделяет их, а '-' в начале наоборот вырезает фигуру.\n- Путь, оканчивающийся на .svg, читает фигуры, сохранённые в интерфейсе;\n- файл, сохранённый для одной камеры, подтягивает остальные файлы своего набора, каждый для своей папки камеры"),
    TR("kenar aramak yerine bu biçimleri kullan; ';' ayırır, baştaki '-' ise biçimin içini tersine keser.\n- .svg ile biten bir yol, arayüzün kaydettiği biçimleri okur;\n- tek bir kamera için kaydedilmiş bir dosya, takımının geri kalanını da getirir, her biri kendi kamera klasörü için"));

SS_MSG(mh_shrink,
    EN("pull the found boundary inwards, as a fraction of its radius "
       "(default 0.01); the outermost pixels of a lens circle are dim and "
       "smeared, and worth losing"),
    JA("見つけた境界を半径に対する割合だけ内側に寄せます（既定 0.01）。"
       "レンズ円のいちばん外側の画素は暗くにじんでおり、捨ててよい部分です"),
    ZH_HANS("把找到的边界按半径的比例往里收（默认 0.01）；镜头圆最外圈的像素又"
            "暗又糊，丢掉更好"),
    ZH_HANT("把找到的邊界按半徑的比例往裡收（預設 0.01）；鏡頭圓最外圈的像素又"
            "暗又糊，丟掉更好"),
    KO("찾은 경계를 반지름 대비 비율만큼 안쪽으로 당깁니다(기본값 0.01). "
       "렌즈 원의 가장 바깥 화소는 어둡고 번져 있어 버리는 편이 낫습니다"),
    DE("die gefundene Grenze nach innen ziehen, als Bruchteil ihres Radius "
       "(Vorgabe 0,01); die äußersten Pixel eines Objektivkreises sind dunkel "
       "und verschmiert und dürfen weg"),
    FR("resserrer la limite trouvée, en fraction de son rayon (défaut 0,01) ; "
       "les pixels du bord d'un cercle-image sont sombres et étalés, autant "
       "les perdre"),
    ES("meter hacia dentro el límite hallado, como fracción de su radio (por "
       "defecto 0,01); los píxeles del borde del círculo son oscuros y "
       "emborronados, y conviene perderlos"),
    PT("puxar para dentro o limite achado, como fração do raio (padrão 0,01); "
       "os pixels da borda do círculo são escuros e borrados, e é melhor "
       "perdê-los"),
    IT("stringere il confine trovato, come frazione del raggio (predefinito "
       "0,01); i pixel più esterni del cerchio dell'obiettivo sono scuri e "
       "sbavati, meglio perderli"),
    NL("de gevonden grens naar binnen halen, als fractie van de straal "
       "(standaard 0,01); de buitenste pixels van een lenscirkel zijn donker "
       "en uitgesmeerd, en mogen weg"),
    RU("подтянуть найденную границу внутрь, долей от её радиуса (по умолчанию "
       "0,01): крайние пиксели круга изображения тусклые и смазанные, их не "
       "жалко"),
    TR("bulunan sınırı yarıçapının bir kesri kadar içeri çek (varsayılan "
       "0,01); mercek dairesinin en dış pikselleri sönük ve bulaşıktır, "
       "gitmeleri iyidir"));

SS_MSG(mh_samples,
    EN("frames read per camera when looking for the border (default 24)"),
    JA("枠を探すときにカメラごとに読むフレーム数（既定 24）"),
    ZH_HANS("找边框时每台相机读取的帧数（默认 24）"),
    ZH_HANT("找邊框時每台相機讀取的影格數（預設 24）"),
    KO("테두리를 찾을 때 카메라마다 읽는 프레임 수(기본값 24)"),
    DE("Bilder je Kamera, die für die Randsuche gelesen werden (Vorgabe 24)"),
    FR("images lues par caméra pour chercher le bord (défaut 24)"),
    ES("fotogramas leídos por cámara al buscar el borde (por defecto 24)"),
    PT("quadros lidos por câmera ao procurar a borda (padrão 24)"),
    IT("fotogrammi letti per fotocamera nella ricerca del bordo (predefinito 24)"),
    NL("beelden per camera die voor de randzoektocht worden gelezen (standaard 24)"),
    RU("сколько кадров с камеры читать при поиске края (по умолчанию 24)"),
    TR("kenar aranırken her kameradan okunan kare sayısı (varsayılan 24)"));

SS_MSG(mh_dark,
    EN("brightness at or below which a pixel counts as black, 0..255 "
       "(default 16)"),
    JA("この明るさ以下の画素を黒とみなします。0..255（既定 16）"),
    ZH_HANS("亮度不高于此值的像素算作黑色，0..255（默认 16）"),
    ZH_HANT("亮度不高於此值的像素算作黑色，0..255（預設 16）"),
    KO("이 밝기 이하의 화소를 검정으로 봅니다. 0..255(기본값 16)"),
    DE("Helligkeit, bis zu der ein Pixel als schwarz gilt, 0..255 (Vorgabe 16)"),
    FR("luminosité jusqu'à laquelle un pixel compte comme noir, 0..255 "
       "(défaut 16)"),
    ES("brillo hasta el que un píxel cuenta como negro, 0..255 (por defecto 16)"),
    PT("brilho até o qual um pixel conta como preto, 0..255 (padrão 16)"),
    IT("luminosità fino a cui un pixel conta come nero, 0..255 (predefinito 16)"),
    NL("helderheid tot waar een pixel als zwart telt, 0..255 (standaard 16)"),
    RU("яркость, до которой пиксель считается чёрным, 0..255 (по умолчанию 16)"),
    TR("bir pikselin siyah sayıldığı üst parlaklık, 0..255 (varsayılan 16)"));

SS_MSG(mh_image,
    EN("also drop wherever this image is black -- the way out when no ellipse "
       "or rectangle describes the region"),
    JA("この画像が黒い場所も併せて取り除きます。楕円や矩形で表せない領域の"
       "逃げ道です"),
    ZH_HANS("这张图为黑的地方也一并去掉——椭圆和矩形描述不了的区域走这条路"),
    ZH_HANT("這張圖為黑的地方也一併去掉——橢圓和矩形描述不了的區域走這條路"),
    KO("이 이미지가 검은 곳도 함께 없앱니다. 타원이나 사각형으로 못 그리는 "
       "영역을 위한 통로입니다"),
    DE("auch dort verwerfen, wo dieses Bild schwarz ist -- der Ausweg, wenn "
       "weder Ellipse noch Rechteck den Bereich beschreibt"),
    FR("retirer aussi là où cette image est noire -- la porte de sortie quand "
       "ni ellipse ni rectangle ne décrit la zone"),
    ES("quitar además donde esta imagen sea negra: la salida cuando ni una "
       "elipse ni un rectángulo describen la zona"),
    PT("tirar também onde esta imagem for preta -- a saída quando nem elipse "
       "nem retângulo descrevem a região"),
    IT("togliere anche dove questa immagine è nera -- la via d'uscita quando "
       "né un'ellisse né un rettangolo descrivono la zona"),
    NL("ook weghalen waar dit beeld zwart is -- de uitweg als geen ellips of "
       "rechthoek het gebied beschrijft"),
    RU("убрать ещё и там, где это изображение чёрное: выход, когда область не "
       "описать ни эллипсом, ни прямоугольником"),
    TR("bu görüntünün siyah olduğu yerleri de at -- bölgeyi elips ya da "
       "dikdörtgen anlatamadığında çıkış yolu"));

SS_MSG(mh_print,
    EN("print the shapes and write nothing"),
    JA("図形を表示するだけで、何も書き出しません"),
    ZH_HANS("只打印图形，不写出任何文件"),
    ZH_HANT("只印出圖形，不寫出任何檔案"),
    KO("도형만 보이고 아무것도 쓰지 않습니다"),
    DE("die Formen ausgeben und nichts schreiben"),
    FR("afficher les formes sans rien écrire"),
    ES("imprimir las formas y no escribir nada"),
    PT("imprimir as formas e não escrever nada"),
    IT("stampare le forme senza scrivere nulla"),
    NL("de vormen tonen en niets schrijven"),
    RU("вывести фигуры и ничего не записывать"),
    TR("biçimleri yazdır, hiçbir şey yazma"));

SS_MSG(mh_preview,
    EN("write one frame with the mask drawn over it, to check by eye"),
    JA("目で確かめられるよう、マスクを重ねたフレームを 1 枚書き出します"),
    ZH_HANS("写出一帧并叠上掩码，便于用眼睛核对"),
    ZH_HANT("寫出一格並疊上遮罩，便於用眼睛核對"),
    KO("눈으로 확인하도록 마스크를 덧그린 프레임 한 장을 씁니다"),
    DE("ein Bild mit darübergelegter Maske schreiben, zum Prüfen mit dem Auge"),
    FR("écrire une image avec le masque dessus, pour vérifier à l'œil"),
    ES("escribir un fotograma con la máscara encima, para comprobarlo a ojo"),
    PT("escrever um quadro com a máscara por cima, para conferir a olho"),
    IT("scrivere un fotogramma con la maschera sopra, da controllare a occhio"),
    NL("één beeld met het masker eroverheen schrijven, om met het oog te controleren"),
    RU("записать один кадр с наложенной маской, чтобы проверить глазом"),
    TR("gözle bakmak için maskesi üstüne çizilmiş bir kare yaz"));

SS_MSG(mh_replace,
    EN("overwrite masks already in the output folder; without it they are "
       "intersected, which is how this stacks on top of a model's masks"),
    JA("出力先にあるマスクを上書きします。付けない場合は積を取り、モデルの"
       "マスクの上に重ねられます"),
    ZH_HANS("覆盖输出目录中已有的掩码；不加时取交集，正是靠这一点叠在模型掩码之上"),
    ZH_HANT("覆蓋輸出目錄中已有的遮罩；不加時取交集，正是靠這一點疊在模型遮罩之上"),
    KO("출력 폴더에 이미 있는 마스크를 덮어씁니다. 없으면 교집합을 취하며, "
       "그렇게 모델 마스크 위에 겹칩니다"),
    DE("Masken im Ausgabeordner überschreiben; ohne das werden sie geschnitten, "
       "und genau so legt sich dies über die Masken eines Modells"),
    FR("écraser les masques déjà dans le dossier de sortie ; sans cela ils sont "
       "intersectés, et c'est ainsi que ceci se pose sur ceux d'un modèle"),
    ES("sobrescribir las máscaras que ya estén en la carpeta de salida; sin "
       "esto se intersecan, que es como esto se apila sobre las de un modelo"),
    PT("sobrescrever as máscaras já na pasta de saída; sem isso elas são "
       "interseccionadas, que é como isto se empilha sobre as de um modelo"),
    IT("sovrascrivere le maschere già nella cartella di uscita; senza, vengono "
       "intersecate, ed è così che questo si somma a quelle di un modello"),
    NL("maskers die al in de uitvoermap staan overschrijven; zonder dit worden "
       "ze doorsneden, en zo stapelt dit op die van een model"),
    RU("перезаписать маски, уже лежащие в выходной папке; без этого берётся их "
       "пересечение — так это и ложится поверх масок модели"),
    TR("çıktı klasöründeki maskeleri üzerine yaz; bu olmadan kesişimleri "
       "alınır, bu da modelin maskelerinin üstüne böyle biner"));

// ---- the non-SAM models ----

SS_MSG(model_kinds,
    EN("--model also accepts birefnet, birefnet-lite or BiRefNet .safetensors. It keeps each image’s main subject without a prompt."),
    JA("--model は birefnet、birefnet-lite、BiRefNet .safetensors も指定可能。プロンプトなしで各画像の主被写体を残します。"),
    ZH_HANS("--model 也支持 birefnet、birefnet-lite 或 BiRefNet .safetensors，无需提示，保留各图的主体。"),
    ZH_HANT("--model 也支援 birefnet、birefnet-lite 或 BiRefNet .safetensors，無需提示，保留各圖的主體。"),
    KO("--model은 birefnet, birefnet-lite, BiRefNet .safetensors도 받습니다. 프롬프트 없이 각 이미지의 주 피사체를 남깁니다."),
    DE("--model nimmt auch birefnet, birefnet-lite oder BiRefNet .safetensors. Behält das Hauptmotiv jedes Bilds ohne Prompt."),
    FR("--model accepte aussi birefnet, birefnet-lite ou BiRefNet .safetensors. Garde le sujet principal de chaque image sans invite."),
    ES("--model acepta birefnet, birefnet-lite o BiRefNet .safetensors. Conserva el sujeto principal de cada imagen sin prompt."),
    PT("--model aceita birefnet, birefnet-lite ou BiRefNet .safetensors. Mantém o assunto principal de cada imagem sem prompt."),
    IT("--model accetta birefnet, birefnet-lite o BiRefNet .safetensors. Mantiene il soggetto principale di ogni immagine senza prompt."),
    NL("--model neemt ook birefnet, birefnet-lite of BiRefNet .safetensors. Behoudt het hoofdonderwerp per beeld zonder prompt."),
    RU("--model также принимает birefnet, birefnet-lite или BiRefNet .safetensors. Оставляет главный объект каждого снимка без подсказки."),
    TR("--model birefnet, birefnet-lite veya BiRefNet .safetensors da kabul eder. İstem olmadan her görüntünün ana konusunu korur."));

SS_MSG(model_classes,
    EN("Or a spirula-masks-* id or its .sswp: --text then names classes (person, vehicle, animal, sky, water, glass, mirror, screen, border); clicks are ignored."),
    JA("spirula-masks-* の ID かその .sswp も可。--text はクラス名（person, vehicle, animal, sky, water, glass, mirror, screen, border）で、クリックは無視。"),
    ZH_HANS("也可用 spirula-masks-* 的 id 或其 .sswp：--text 填类别名（person、vehicle、animal、sky、water、glass、mirror、screen、border），点击会被忽略。"),
    ZH_HANT("也可用 spirula-masks-* 的 id 或其 .sswp：--text 填類別名（person、vehicle、animal、sky、water、glass、mirror、screen、border），點擊會被忽略。"),
    KO("spirula-masks-* id 또는 그 .sswp 도 됩니다. --text 는 클래스 이름(person, vehicle, animal, sky, water, glass, mirror, screen, border)이고 클릭은 무시됩니다."),
    DE("Oder eine spirula-masks-*-Kennung bzw. deren .sswp: --text nennt dann Klassen (person, vehicle, animal, sky, water, glass, mirror, screen, border); Klicks zählen nicht."),
    FR("Ou un id spirula-masks-* ou son .sswp : --text nomme alors des classes (person, vehicle, animal, sky, water, glass, mirror, screen, border) ; les clics sont ignorés."),
    ES("O un id spirula-masks-* o su .sswp: --text nombra entonces clases (person, vehicle, animal, sky, water, glass, mirror, screen, border); los clics se ignoran."),
    PT("Ou um id spirula-masks-* ou o seu .sswp: --text nomeia então classes (person, vehicle, animal, sky, water, glass, mirror, screen, border); cliques são ignorados."),
    IT("O un id spirula-masks-* o il suo .sswp: --text nomina allora classi (person, vehicle, animal, sky, water, glass, mirror, screen, border); i clic sono ignorati."),
    NL("Of een spirula-masks-*-id of zijn .sswp: --text noemt dan klassen (person, vehicle, animal, sky, water, glass, mirror, screen, border); klikken tellen niet."),
    RU("Или id spirula-masks-* либо его .sswp: тогда --text называет классы (person, vehicle, animal, sky, water, glass, mirror, screen, border); клики игнорируются."),
    TR("Ya da bir spirula-masks-* kimliği veya .sswp dosyası: --text sınıf adlarını verir (person, vehicle, animal, sky, water, glass, mirror, screen, border); tıklamalar yok sayılır."));

SS_MSG(opt_detector,
    EN("Grounding DINO for the text prompts: gdino-tiny, gdino-base or a .safetensors file.\nIt finds the boxes and the SAM model segments them, which lets a SAM 2 checkpoint take words"),
    JA("テキストプロンプトに使う Grounding DINO：gdino-tiny、gdino-base、または .safetensors ファイル。\n矩形を見つけ、それを SAM モデルが分割するので、SAM 2 のチェックポイントでも言葉で指定できます"),
    ZH_HANS("用于文本提示的 Grounding DINO：gdino-tiny、gdino-base 或一个 .safetensors 文件。\n它找出框，再由 SAM 模型分割，从而让 SAM 2 检查点也能接受文字"),
    ZH_HANT("用於文字提示的 Grounding DINO：gdino-tiny、gdino-base 或一個 .safetensors 檔案。\n它找出框，再由 SAM 模型分割，從而讓 SAM 2 檢查點也能接受文字"),
    KO("텍스트 프롬프트에 쓰는 Grounding DINO: gdino-tiny, gdino-base 또는 .safetensors 파일.\n상자를 찾으면 SAM 모델이 그것을 분할하므로 SAM 2 체크포인트도 말로 지정할 수 있습니다"),
    DE("Grounding DINO für die Textprompts: gdino-tiny, gdino-base oder eine .safetensors-Datei.\nEs findet die Kästen, und das SAM-Modell segmentiert sie; so versteht auch ein SAM-2-Prüfpunkt Wörter"),
    FR("Grounding DINO pour les consignes textuelles : gdino-tiny, gdino-base ou un fichier .safetensors.\nIl trouve les boîtes et le modèle SAM les segmente, ce qui permet à un point de contrôle SAM 2 de comprendre des mots"),
    ES("Grounding DINO para las indicaciones de texto: gdino-tiny, gdino-base o un archivo .safetensors.\nEncuentra las cajas y el modelo SAM las segmenta, lo que permite a un punto de control de SAM 2 entender palabras"),
    PT("Grounding DINO: gdino-tiny, gdino-base ou .safetensors. Detecta caixas por texto, segmentadas pelo SAM, permitindo prompts de texto no SAM 2."),
    IT("Grounding DINO per i prompt testuali: gdino-tiny, gdino-base o un file .safetensors.\nTrova i riquadri e il modello SAM li segmenta, così anche un checkpoint SAM 2 capisce le parole"),
    NL("Grounding DINO voor de tekstprompts: gdino-tiny, gdino-base of een .safetensors-bestand.\nHet vindt de kaders en het SAM-model segmenteert ze, zodat ook een SAM 2-controlepunt woorden begrijpt"),
    RU("Grounding DINO для текстовых запросов: gdino-tiny, gdino-base или файл .safetensors.\nОн находит рамки, а модель SAM их сегментирует, так что и контрольная точка SAM 2 понимает слова"),
    TR("Metin istemleri için Grounding DINO: gdino-tiny, gdino-base ya da bir .safetensors dosyası.\nKutuları bulur, SAM modeli de onları bölütler; böylece bir SAM 2 denetim noktası da sözcükleri anlar"));

SS_MSG(opt_detector_threshold,
    EN("how sure Grounding DINO must be of a box, 0..1 (default 0.3)"),
    JA("Grounding DINO が矩形を採用する確信度、0..1（既定 0.3）"),
    ZH_HANS("Grounding DINO 采纳一个框所需的把握，0..1（默认 0.3）"),
    ZH_HANT("Grounding DINO 採納一個框所需的把握，0..1（預設 0.3）"),
    KO("Grounding DINO 가 상자를 받아들이는 확신도, 0..1(기본값 0.3)"),
    DE("wie sicher sich Grounding DINO eines Kastens sein muss, 0..1 (Standard 0.3)"),
    FR("certitude qu'il faut à Grounding DINO pour garder une boîte, 0..1 (0.3 par "
       "défaut)"),
    ES("cuánta seguridad necesita Grounding DINO para aceptar una caja, 0..1 (0.3 por "
       "defecto)"),
    PT("quanta certeza o Grounding DINO precisa ter de uma caixa, 0..1 (padrão 0.3)"),
    IT("quanto Grounding DINO deve essere sicuro di un riquadro, 0..1 (predefinito "
       "0.3)"),
    NL("hoe zeker Grounding DINO van een kader moet zijn, 0..1 (standaard 0.3)"),
    RU("насколько Grounding DINO должен быть уверен в рамке, 0..1 (по умолчанию 0.3)"),
    TR("Grounding DINO'nun bir kutudan ne kadar emin olması gerektiği, 0..1 "
       "(varsayılan 0.3)"));

SS_MSG(trk_remove_prompted,
    EN("black = the prompted objects: the default, except with BiRefNet, whose "
       "subject is kept unless this is given"),
    JA("黒 = プロンプトで指した対象。これが既定ですが、BiRefNet だけはこの指定が"
       "ない限り被写体を残します"),
    ZH_HANS("黑色 = 提示指定的对象。这是默认值，只有 BiRefNet 例外：除非给出此项，"
            "它保留主体"),
    ZH_HANT("黑色 = 提示指定的對象。這是預設值，只有 BiRefNet 例外：除非給出此項，"
            "它保留主體"),
    KO("검은색 = 프롬프트가 가리킨 대상. 기본값이지만 BiRefNet 만은 이것을 주지 "
       "않는 한 피사체를 남깁니다"),
    DE("schwarz = die geprompteten Objekte: Standard, außer bei BiRefNet, das sein "
       "Motiv behält, solange dies nicht angegeben ist"),
    FR("noir = les objets désignés : le défaut, sauf avec BiRefNet, qui conserve son "
       "sujet sauf si cette option est donnée"),
    ES("negro = los objetos indicados: el valor por defecto, salvo con BiRefNet, que "
       "conserva su sujeto a menos que se dé esta opción"),
    PT("preto = os objetos indicados: o padrão, exceto com o BiRefNet, que mantém o "
       "objeto a menos que esta opção seja dada"),
    IT("nero = gli oggetti indicati: il predefinito, tranne con BiRefNet, che tiene il "
       "soggetto a meno che non si dia questa opzione"),
    NL("zwart = de geprompte objecten: de standaard, behalve bij BiRefNet, dat zijn "
       "onderwerp behoudt tenzij dit gegeven is"),
    RU("чёрный = объекты из запроса: так по умолчанию, кроме BiRefNet, который "
       "сохраняет свой объект, если этот флаг не задан"),
    TR("siyah = istemin gösterdiği nesneler: varsayılan budur; yalnızca BiRefNet, bu "
       "verilmedikçe öznesini korur"));

}  // namespace samhelp
}  // namespace msg
}  // namespace i18n
}  // namespace spirula

#include "i18n/EndCatalog.h"
