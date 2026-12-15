#pragma once

// Weights files the user chooses (app/OwnWeights.h): `spirula weights`, the
// error a loader gives when none is chosen, and the GUI's picker and dialogs.
// Model names are proper nouns and stay as they are in every language; the
// notice names no model's licence on purpose.

#include "i18n/BeginCatalog.h"

namespace spirula {
namespace i18n {
namespace msg {
namespace weights {

// ---- shared ----------------------------------------------------------------

SS_MSG(notice,
    EN("Spirula does not download these weights. You are responsible for checking that a "
       "file's license allows your use of it."),
    JA("Spirula はこれらの重みをダウンロードしません。ファイルのライセンスが利用目的に合うかの確認は、利用者の責任です。"),
    ZH_HANS("Spirula 不会下载这些权重。请自行确认文件的许可是否允许你的用途。"),
    ZH_HANT("Spirula 不會下載這些權重。請自行確認檔案的授權是否允許你的用途。"),
    KO("Spirula는 이 가중치를 내려받지 않습니다. 파일의 라이선스가 사용 목적을 허용하는지는 사용자가 직접 확인해야 합니다."),
    DE("Spirula lädt diese Gewichte nicht herunter. Ob die Lizenz einer Datei Ihre Nutzung "
       "erlaubt, müssen Sie selbst prüfen."),
    FR("Spirula ne télécharge pas ces poids. Il vous revient de vérifier que la licence d'un "
       "fichier autorise votre usage."),
    ES("Spirula no descarga estos pesos. Le corresponde comprobar que la licencia de un "
       "archivo permite su uso."),
    PT("O Spirula não baixa estes pesos. Cabe a você verificar se a licença de um arquivo "
       "permite o seu uso."),
    IT("Spirula non scarica questi pesi. Spetta a te verificare che la licenza di un file "
       "consenta il tuo uso."),
    NL("Spirula downloadt deze gewichten niet. U moet zelf nagaan of de licentie van een "
       "bestand uw gebruik toestaat."),
    RU("Spirula не скачивает эти веса. Проверить, допускает ли лицензия файла ваше "
       "использование, вы должны сами."),
    TR("Spirula bu ağırlıkları indirmez. Bir dosyanın lisansının kullanımınıza izin verip "
       "vermediğini denetlemek sizin sorumluluğunuzdadır."));

// For a model Spirula also downloads, where `notice` would be wrong.
SS_MSG(notice_file,
    EN("You are responsible for checking that a chosen file's license allows your use of it."),
    JA("選んだファイルのライセンスが利用目的に合うかの確認は、利用者の責任です。"),
    ZH_HANS("请自行确认所选文件的许可是否允许你的用途。"),
    ZH_HANT("請自行確認所選檔案的授權是否允許你的用途。"),
    KO("선택한 파일의 라이선스가 사용 목적을 허용하는지는 사용자가 직접 확인해야 합니다."),
    DE("Ob die Lizenz einer gewählten Datei Ihre Nutzung erlaubt, müssen Sie selbst prüfen."),
    FR("Il vous revient de vérifier que la licence d'un fichier choisi autorise votre usage."),
    ES("Le corresponde comprobar que la licencia de un archivo elegido permite su uso."),
    PT("Cabe a você verificar se a licença de um arquivo escolhido permite o seu uso."),
    IT("Spetta a te verificare che la licenza di un file scelto consenta il tuo uso."),
    NL("U moet zelf nagaan of de licentie van een gekozen bestand uw gebruik toestaat."),
    RU("Проверить, допускает ли лицензия выбранного файла ваше использование, вы должны "
       "сами."),
    TR("Seçilen bir dosyanın lisansının kullanımınıza izin verip vermediğini denetlemek "
       "sizin sorumluluğunuzdadır."));

SS_MSG(unknown_hash,
    EN("{0} matches no published download of {1}; it may be modified or damaged."),
    JA("{0} は公開されている {1} のどのファイルとも一致しません。改変または破損している可能性があります。"),
    ZH_HANS("{0} 与 {1} 已发布的任何文件都不一致，可能已被修改或损坏。"),
    ZH_HANT("{0} 與 {1} 已發布的任何檔案都不一致，可能已被修改或損壞。"),
    KO("{0}은(는) 공개된 {1} 파일 중 어느 것과도 일치하지 않습니다. 수정되었거나 손상되었을 수 있습니다."),
    DE("{0} entspricht keinem veröffentlichten Download von {1}; sie ist eventuell verändert "
       "oder beschädigt."),
    FR("{0} ne correspond à aucun téléchargement publié de {1} ; il est peut-être modifié ou "
       "endommagé."),
    ES("{0} no coincide con ninguna descarga publicada de {1}; puede estar modificado o dañado."),
    PT("{0} não corresponde a nenhum download publicado de {1}; pode estar modificado ou "
       "danificado."),
    IT("{0} non corrisponde a nessun download pubblicato di {1}; potrebbe essere modificato o "
       "danneggiato."),
    NL("{0} komt met geen enkele gepubliceerde download van {1} overeen; het is mogelijk "
       "gewijzigd of beschadigd."),
    RU("{0} не совпадает ни с одной опубликованной загрузкой {1}; файл может быть изменён или "
       "повреждён."),
    TR("{0}, {1} için yayımlanmış hiçbir indirmeyle eşleşmiyor; değiştirilmiş ya da bozulmuş "
       "olabilir."));

SS_MSG(holds_other,
    EN("{0} holds {1}, not {2}."),
    JA("{0} は {2} ではなく {1} です。"),
    ZH_HANS("{0} 是 {1}，不是 {2}。"),
    ZH_HANT("{0} 是 {1}，不是 {2}。"),
    KO("{0}은(는) {2}가 아니라 {1}입니다."),
    DE("{0} enthält {1}, nicht {2}."),
    FR("{0} contient {1}, pas {2}."),
    ES("{0} contiene {1}, no {2}."),
    PT("{0} contém {1}, não {2}."),
    IT("{0} contiene {1}, non {2}."),
    NL("{0} bevat {1}, niet {2}."),
    RU("{0} содержит {1}, а не {2}."),
    TR("{0}, {2} değil {1} içeriyor."));

SS_MSG(cannot_use,
    EN("{0} cannot be used for {1}: {2}"),
    JA("{0} は {1} に使えません: {2}"),
    ZH_HANS("{0} 不能用于 {1}：{2}"),
    ZH_HANT("{0} 不能用於 {1}：{2}"),
    KO("{0}은(는) {1}에 사용할 수 없습니다: {2}"),
    DE("{0} ist für {1} nicht verwendbar: {2}"),
    FR("{0} ne peut pas servir pour {1} : {2}"),
    ES("{0} no se puede usar para {1}: {2}"),
    PT("{0} não pode ser usado para {1}: {2}"),
    IT("{0} non si può usare per {1}: {2}"),
    NL("{0} is niet bruikbaar voor {1}: {2}"),
    RU("{0} нельзя использовать для {1}: {2}"),
    TR("{0}, {1} için kullanılamaz: {2}"));

SS_MSG(not_a_file,
    EN("{0} is not a file."),
    JA("{0} はファイルではありません。"),
    ZH_HANS("{0} 不是文件。"),
    ZH_HANT("{0} 不是檔案。"),
    KO("{0}은(는) 파일이 아닙니다."),
    DE("{0} ist keine Datei."),
    FR("{0} n'est pas un fichier."),
    ES("{0} no es un archivo."),
    PT("{0} não é um arquivo."),
    IT("{0} non è un file."),
    NL("{0} is geen bestand."),
    RU("{0} не является файлом."),
    TR("{0} bir dosya değil."));

SS_MSG(not_a_folder,
    EN("{0} is not a folder."),
    JA("{0} はフォルダーではありません。"),
    ZH_HANS("{0} 不是文件夹。"),
    ZH_HANT("{0} 不是資料夾。"),
    KO("{0}은(는) 폴더가 아닙니다."),
    DE("{0} ist kein Ordner."),
    FR("{0} n'est pas un dossier."),
    ES("{0} no es una carpeta."),
    PT("{0} não é uma pasta."),
    IT("{0} non è una cartella."),
    NL("{0} is geen map."),
    RU("{0} не является папкой."),
    TR("{0} bir klasör değil."));

SS_MSG(file_gone,
    EN("missing: {0}"),
    JA("見つかりません: {0}"),
    ZH_HANS("缺失：{0}"),
    ZH_HANT("缺失：{0}"),
    KO("없음: {0}"),
    DE("fehlt: {0}"),
    FR("introuvable : {0}"),
    ES("no está: {0}"),
    PT("ausente: {0}"),
    IT("mancante: {0}"),
    NL("ontbreekt: {0}"),
    RU("нет файла: {0}"),
    TR("yok: {0}"));

// What a loader throws for an id with no usable file; {1}/{2} is the command.
SS_MSG(lookup_none,
    EN("No weights file is chosen for {0}. Choose one in the app, or run: {1}"),
    JA("{0} の重みファイルが選ばれていません。アプリで選ぶか、次を実行してください: {1}"),
    ZH_HANS("尚未为 {0} 选择权重文件。请在应用中选择，或运行：{1}"),
    ZH_HANT("尚未為 {0} 選擇權重檔案。請在應用程式中選擇，或執行：{1}"),
    KO("{0}의 가중치 파일이 선택되지 않았습니다. 앱에서 고르거나 다음을 실행하세요: {1}"),
    DE("Für {0} ist keine Gewichtsdatei gewählt. Wählen Sie eine in der App oder führen Sie "
       "aus: {1}"),
    FR("Aucun fichier de poids n'est choisi pour {0}. Choisissez-en un dans l'application, ou "
       "lancez : {1}"),
    ES("No hay archivo de pesos elegido para {0}. Elija uno en la aplicación o ejecute: {1}"),
    PT("Nenhum arquivo de pesos escolhido para {0}. Escolha um no aplicativo ou execute: {1}"),
    IT("Nessun file dei pesi scelto per {0}. Sceglilo nell'app o esegui: {1}"),
    NL("Er is geen gewichtenbestand gekozen voor {0}. Kies er een in de app of voer uit: {1}"),
    RU("Для {0} не выбран файл весов. Выберите его в приложении или выполните: {1}"),
    TR("{0} için ağırlık dosyası seçilmedi. Uygulamada seçin ya da çalıştırın: {1}"));

SS_MSG(lookup_gone,
    EN("The weights file chosen for {0} is missing: {1}. Choose it again, or run: {2}"),
    JA("{0} に選んだ重みファイルが見つかりません: {1}。選び直すか、次を実行してください: {2}"),
    ZH_HANS("为 {0} 选择的权重文件不存在：{1}。请重新选择，或运行：{2}"),
    ZH_HANT("為 {0} 選擇的權重檔案不存在：{1}。請重新選擇，或執行：{2}"),
    KO("{0}에 선택한 가중치 파일이 없습니다: {1}. 다시 고르거나 다음을 실행하세요: {2}"),
    DE("Die für {0} gewählte Gewichtsdatei fehlt: {1}. Wählen Sie sie neu oder führen Sie "
       "aus: {2}"),
    FR("Le fichier de poids choisi pour {0} est introuvable : {1}. Choisissez-le à nouveau, ou "
       "lancez : {2}"),
    ES("Falta el archivo de pesos elegido para {0}: {1}. Elíjalo de nuevo o ejecute: {2}"),
    PT("O arquivo de pesos escolhido para {0} sumiu: {1}. Escolha de novo ou execute: {2}"),
    IT("Il file dei pesi scelto per {0} manca: {1}. Sceglilo di nuovo o esegui: {2}"),
    NL("Het gewichtenbestand voor {0} ontbreekt: {1}. Kies het opnieuw of voer uit: {2}"),
    RU("Файл весов, выбранный для {0}, не найден: {1}. Выберите его снова или выполните: {2}"),
    TR("{0} için seçilen ağırlık dosyası yok: {1}. Yeniden seçin ya da çalıştırın: {2}"));

// A loader's warning when a downloadable model's chosen file is gone.
SS_MSG(chosen_gone,
    EN("The file chosen for {0} is missing ({1}); using the download instead."),
    JA("{0} に選んだファイルが見つかりません（{1}）。代わりにダウンロード版を使います。"),
    ZH_HANS("为 {0} 选择的文件不存在（{1}），改用下载的文件。"),
    ZH_HANT("為 {0} 選擇的檔案不存在（{1}），改用下載的檔案。"),
    KO("{0}에 선택한 파일이 없습니다({1}). 대신 내려받은 파일을 사용합니다."),
    DE("Die für {0} gewählte Datei fehlt ({1}); stattdessen wird der Download verwendet."),
    FR("Le fichier choisi pour {0} est introuvable ({1}) ; le téléchargement est utilisé à "
       "la place."),
    ES("Falta el archivo elegido para {0} ({1}); se usa la descarga en su lugar."),
    PT("O arquivo escolhido para {0} sumiu ({1}); o download é usado no lugar."),
    IT("Il file scelto per {0} manca ({1}); si usa invece il download."),
    NL("Het bestand voor {0} ontbreekt ({1}); in plaats daarvan wordt de download gebruikt."),
    RU("Файл, выбранный для {0}, не найден ({1}); вместо него используется загрузка."),
    TR("{0} için seçilen dosya yok ({1}); onun yerine indirilen kullanılıyor."));

// ---- spirula weights -------------------------------------------------------

SS_MSG(tagline,
    EN("weights files chosen for Spirula's models"),
    JA("Spirula のモデルに選んだ重みファイル"),
    ZH_HANS("为 Spirula 的模型选择的权重文件"),
    ZH_HANT("為 Spirula 的模型選擇的權重檔案"),
    KO("Spirula 모델에 선택한 가중치 파일"),
    DE("für Spirulas Modelle gewählte Gewichtsdateien"),
    FR("fichiers de poids choisis pour les modèles de Spirula"),
    ES("archivos de pesos elegidos para los modelos de Spirula"),
    PT("arquivos de pesos escolhidos para os modelos do Spirula"),
    IT("file dei pesi scelti per i modelli di Spirula"),
    NL("gewichtenbestanden gekozen voor de modellen van Spirula"),
    RU("файлы весов, выбранные для моделей Spirula"),
    TR("Spirula modelleri için seçilen ağırlık dosyaları"));

SS_MSG(usage_list,
    EN("Every model and the file chosen for it."),
    JA("各モデルと、そのために選んだファイルを表示します。"),
    ZH_HANS("列出每个模型及为其选择的文件。"),
    ZH_HANT("列出每個模型及為其選擇的檔案。"),
    KO("모델마다 선택한 파일을 보여 줍니다."),
    DE("Jedes Modell und die dafür gewählte Datei."),
    FR("Chaque modèle et le fichier choisi pour lui."),
    ES("Cada modelo y el archivo elegido para él."),
    PT("Cada modelo e o arquivo escolhido para ele."),
    IT("Ogni modello e il file scelto per esso."),
    NL("Elk model en het bestand dat ervoor is gekozen."),
    RU("Все модели и выбранные для них файлы."),
    TR("Her model ve onun için seçilen dosya."));

SS_MSG(usage_set,
    EN("Checks <file> and uses it for <model> from now on. With --yes, a file holding "
       "another variant is used for that one without asking."),
    JA("<file> を確認し、以後 <model> に使います。--yes を付けると、別の種類のファイルは確認なしでその種類に使います。"),
    ZH_HANS("检查 <file>，此后用于 <model>。加 --yes 时，若文件是另一变体，则不询问直接用于该变体。"),
    ZH_HANT("檢查 <file>，此後用於 <model>。加 --yes 時，若檔案是另一變體，則不詢問直接用於該變體。"),
    KO("<file>을 확인하고 앞으로 <model>에 사용합니다. --yes를 주면 다른 변형의 파일은 묻지 않고 그 변형에 사용합니다."),
    DE("Prüft <file> und verwendet sie fortan für <model>. Mit --yes wird eine Datei einer "
       "anderen Variante ohne Rückfrage für diese verwendet."),
    FR("Vérifie <file> et l'utilise désormais pour <model>. Avec --yes, un fichier d'une autre "
       "variante sert à celle-ci sans demander."),
    ES("Comprueba <file> y lo usa en adelante para <model>. Con --yes, un archivo de otra "
       "variante se usa para esa sin preguntar."),
    PT("Verifica <file> e passa a usá-lo para <model>. Com --yes, um arquivo de outra "
       "variante é usado para ela sem perguntar."),
    IT("Controlla <file> e da ora lo usa per <model>. Con --yes, un file di un'altra variante "
       "viene usato per quella senza chiedere."),
    NL("Controleert <file> en gebruikt het voortaan voor <model>. Met --yes wordt een bestand "
       "van een andere variant zonder vragen daarvoor gebruikt."),
    RU("Проверяет <file> и дальше использует его для <model>. С --yes файл другого варианта "
       "без вопроса используется для него."),
    TR("<file> dosyasını denetler ve bundan sonra <model> için kullanır. --yes ile başka bir "
       "türün dosyası sormadan o tür için kullanılır."));

SS_MSG(usage_check,
    EN("Checks <file> against <model> without remembering it."),
    JA("<file> を <model> 用として確認しますが、記憶はしません。"),
    ZH_HANS("按 <model> 检查 <file>，但不记住它。"),
    ZH_HANT("按 <model> 檢查 <file>，但不記住它。"),
    KO("<file>을 <model>용으로 확인만 하고 기억하지 않습니다."),
    DE("Prüft <file> für <model>, ohne sie zu merken."),
    FR("Vérifie <file> pour <model> sans le mémoriser."),
    ES("Comprueba <file> para <model> sin recordarlo."),
    PT("Verifica <file> para <model> sem memorizá-lo."),
    IT("Controlla <file> per <model> senza memorizzarlo."),
    NL("Controleert <file> voor <model> zonder het te onthouden."),
    RU("Проверяет <file> для <model>, не запоминая его."),
    TR("<file> dosyasını <model> için denetler, hatırlamaz."));

SS_MSG(usage_forget,
    EN("Forgets the file chosen for <model>."),
    JA("<model> に選んだファイルを忘れます。"),
    ZH_HANS("忘记为 <model> 选择的文件。"),
    ZH_HANT("忘記為 <model> 選擇的檔案。"),
    KO("<model>에 선택한 파일을 잊습니다."),
    DE("Vergisst die für <model> gewählte Datei."),
    FR("Oublie le fichier choisi pour <model>."),
    ES("Olvida el archivo elegido para <model>."),
    PT("Esquece o arquivo escolhido para <model>."),
    IT("Dimentica il file scelto per <model>."),
    NL("Vergeet het bestand dat voor <model> is gekozen."),
    RU("Забывает файл, выбранный для <model>."),
    TR("<model> için seçilen dosyayı unutur."));

SS_MSG(not_chosen,
    EN("not chosen"), JA("未選択"), ZH_HANS("未选择"), ZH_HANT("未選擇"), KO("선택 안 함"),
    DE("nicht gewählt"), FR("non choisi"), ES("sin elegir"), PT("não escolhido"),
    IT("non scelto"), NL("niet gekozen"), RU("не выбран"), TR("seçilmedi"));

// `list`: a downloadable model with no file chosen.
SS_MSG(uses_download,
    EN("uses the download"), JA("ダウンロード版を使用"), ZH_HANS("使用下载的文件"),
    ZH_HANT("使用下載的檔案"), KO("내려받은 파일 사용"), DE("verwendet den Download"),
    FR("utilise le téléchargement"), ES("usa la descarga"), PT("usa o download"),
    IT("usa il download"), NL("gebruikt de download"), RU("используется загрузка"),
    TR("indirileni kullanır"));

SS_MSG(set_ok,
    EN("Using {0} for {1}."),
    JA("{1} に {0} を使います。"),
    ZH_HANS("{1} 将使用 {0}。"),
    ZH_HANT("{1} 將使用 {0}。"),
    KO("{1}에 {0}을(를) 사용합니다."),
    DE("{0} wird für {1} verwendet."),
    FR("{0} est utilisé pour {1}."),
    ES("Se usa {0} para {1}."),
    PT("{0} será usado para {1}."),
    IT("{0} viene usato per {1}."),
    NL("{0} wordt gebruikt voor {1}."),
    RU("{0} используется для {1}."),
    TR("{1} için {0} kullanılıyor."));

SS_MSG(check_ok,
    EN("{0} can be used for {1}."),
    JA("{0} は {1} に使えます。"),
    ZH_HANS("{0} 可用于 {1}。"),
    ZH_HANT("{0} 可用於 {1}。"),
    KO("{0}은(는) {1}에 사용할 수 있습니다."),
    DE("{0} kann für {1} verwendet werden."),
    FR("{0} peut servir pour {1}."),
    ES("{0} se puede usar para {1}."),
    PT("{0} pode ser usado para {1}."),
    IT("{0} si può usare per {1}."),
    NL("{0} kan voor {1} worden gebruikt."),
    RU("{0} подходит для {1}."),
    TR("{0}, {1} için kullanılabilir."));

SS_MSG(also_for,
    EN("Also used for: {0}"),
    JA("次にも使います: {0}"),
    ZH_HANS("同时用于：{0}"),
    ZH_HANT("同時用於：{0}"),
    KO("다음에도 사용: {0}"),
    DE("Auch verwendet für: {0}"),
    FR("Aussi utilisé pour : {0}"),
    ES("También se usa para: {0}"),
    PT("Também usado para: {0}"),
    IT("Usato anche per: {0}"),
    NL("Ook gebruikt voor: {0}"),
    RU("Также используется для: {0}"),
    TR("Şunlar için de kullanılır: {0}"));

SS_MSG(known_as,
    EN("Matches the published {0}."),
    JA("公開版 {0} と一致します。"),
    ZH_HANS("与已发布的 {0} 一致。"),
    ZH_HANT("與已發布的 {0} 一致。"),
    KO("공개된 {0}과(와) 일치합니다."),
    DE("Entspricht dem veröffentlichten {0}."),
    FR("Correspond au fichier publié {0}."),
    ES("Coincide con el publicado {0}."),
    PT("Corresponde ao publicado {0}."),
    IT("Corrisponde al file pubblicato {0}."),
    NL("Komt overeen met het gepubliceerde {0}."),
    RU("Совпадает с опубликованным {0}."),
    TR("Yayımlanmış {0} ile eşleşiyor."));

SS_MSG(switch_prompt,
    EN("Use it for {0} instead? [y/N] "),
    JA("代わりに {0} に使いますか? [y/N] "),
    ZH_HANS("改为用于 {0} 吗？[y/N] "),
    ZH_HANT("改為用於 {0} 嗎？[y/N] "),
    KO("대신 {0}에 사용할까요? [y/N] "),
    DE("Stattdessen für {0} verwenden? [y/N] "),
    FR("L'utiliser plutôt pour {0} ? [y/N] "),
    ES("¿Usarlo para {0} en su lugar? [y/N] "),
    PT("Usá-lo para {0} em vez disso? [y/N] "),
    IT("Usarlo invece per {0}? [y/N] "),
    NL("In plaats daarvan voor {0} gebruiken? [y/N] "),
    RU("Использовать его для {0}? [y/N] "),
    TR("Bunun yerine {0} için kullanılsın mı? [y/N] "));

SS_MSG(switch_hint,
    EN("To use it for {0}, run: {1}"),
    JA("{0} に使うには次を実行: {1}"),
    ZH_HANS("要用于 {0}，请运行：{1}"),
    ZH_HANT("要用於 {0}，請執行：{1}"),
    KO("{0}에 사용하려면 실행: {1}"),
    DE("Um sie für {0} zu verwenden: {1}"),
    FR("Pour l'utiliser pour {0}, lancez : {1}"),
    ES("Para usarlo con {0}, ejecute: {1}"),
    PT("Para usá-lo com {0}, execute: {1}"),
    IT("Per usarlo con {0}, esegui: {1}"),
    NL("Om het voor {0} te gebruiken: {1}"),
    RU("Чтобы использовать его для {0}, выполните: {1}"),
    TR("{0} için kullanmak üzere çalıştırın: {1}"));

SS_MSG(unknown_model,
    EN("Unknown model '{0}'. Models: {1}"),
    JA("不明なモデル '{0}'。モデル: {1}"),
    ZH_HANS("未知模型 '{0}'。模型：{1}"),
    ZH_HANT("未知模型 '{0}'。模型：{1}"),
    KO("알 수 없는 모델 '{0}'. 모델: {1}"),
    DE("Unbekanntes Modell '{0}'. Modelle: {1}"),
    FR("Modèle inconnu '{0}'. Modèles : {1}"),
    ES("Modelo desconocido '{0}'. Modelos: {1}"),
    PT("Modelo desconhecido '{0}'. Modelos: {1}"),
    IT("Modello sconosciuto '{0}'. Modelli: {1}"),
    NL("Onbekend model '{0}'. Modellen: {1}"),
    RU("Неизвестная модель '{0}'. Модели: {1}"),
    TR("Bilinmeyen model '{0}'. Modeller: {1}"));

SS_MSG(forgot,
    EN("Forgot the file chosen for {0}."),
    JA("{0} に選んだファイルを忘れました。"),
    ZH_HANS("已忘记为 {0} 选择的文件。"),
    ZH_HANT("已忘記為 {0} 選擇的檔案。"),
    KO("{0}에 선택한 파일을 잊었습니다."),
    DE("Die für {0} gewählte Datei wurde vergessen."),
    FR("Le fichier choisi pour {0} est oublié."),
    ES("Se olvidó el archivo elegido para {0}."),
    PT("O arquivo escolhido para {0} foi esquecido."),
    IT("Il file scelto per {0} è stato dimenticato."),
    NL("Het bestand voor {0} is vergeten."),
    RU("Файл, выбранный для {0}, забыт."),
    TR("{0} için seçilen dosya unutuldu."));

SS_MSG(not_saved,
    EN("Could not write {0}."),
    JA("{0} に書き込めませんでした。"),
    ZH_HANS("无法写入 {0}。"),
    ZH_HANT("無法寫入 {0}。"),
    KO("{0}에 쓸 수 없습니다."),
    DE("{0} konnte nicht geschrieben werden."),
    FR("Impossible d'écrire {0}."),
    ES("No se pudo escribir {0}."),
    PT("Não foi possível gravar {0}."),
    IT("Impossibile scrivere {0}."),
    NL("Kan {0} niet schrijven."),
    RU("Не удалось записать {0}."),
    TR("{0} yazılamadı."));

// ---- the GUI ---------------------------------------------------------------

// A model's entry in a combo while no file is chosen for it.
SS_MSG(needs_file,
    EN("{0}  (choose file)"),
    JA("{0}（ファイルを選択）"),
    ZH_HANS("{0}（需选择文件）"),
    ZH_HANT("{0}（需選擇檔案）"),
    KO("{0}(파일 선택)"),
    DE("{0}  (Datei wählen)"),
    FR("{0}  (choisir un fichier)"),
    ES("{0}  (elegir archivo)"),
    PT("{0}  (escolher arquivo)"),
    IT("{0}  (scegli file)"),
    NL("{0}  (bestand kiezen)"),
    RU("{0}  (выбрать файл)"),
    TR("{0}  (dosya seçin)"));

SS_MSG(choose,
    EN("Choose {0} weights…"),
    JA("{0} の重みを選択…"),
    ZH_HANS("选择 {0} 权重…"),
    ZH_HANT("選擇 {0} 權重…"),
    KO("{0} 가중치 선택…"),
    DE("Gewichte für {0} wählen…"),
    FR("Choisir les poids de {0}…"),
    ES("Elegir pesos de {0}…"),
    PT("Escolher pesos de {0}…"),
    IT("Scegli i pesi di {0}…"),
    NL("Gewichten voor {0} kiezen…"),
    RU("Выбрать веса {0}…"),
    TR("{0} ağırlıklarını seç…"));

SS_MSG(choose_folder,
    EN("Choose the {0} folder…"),
    JA("{0} のフォルダーを選択…"),
    ZH_HANS("选择 {0} 文件夹…"),
    ZH_HANT("選擇 {0} 資料夾…"),
    KO("{0} 폴더 선택…"),
    DE("Ordner für {0} wählen…"),
    FR("Choisir le dossier de {0}…"),
    ES("Elegir la carpeta de {0}…"),
    PT("Escolher a pasta de {0}…"),
    IT("Scegli la cartella di {0}…"),
    NL("Map voor {0} kiezen…"),
    RU("Выбрать папку {0}…"),
    TR("{0} klasörünü seç…"));

SS_MSG(choose_folder_help,
    EN("A folder holding the {0} repository's published files, such as a Hugging Face "
       "download of it. It is read in place of the download."),
    JA("{0} リポジトリの公開ファイルを収めたフォルダー（Hugging Face から取得したものなど）。ダウンロードの代わりに読み込みます。"),
    ZH_HANS("存放 {0} 仓库已发布文件的文件夹，例如从 Hugging Face 下载的副本。将代替下载读取。"),
    ZH_HANT("存放 {0} 儲存庫已發布檔案的資料夾，例如從 Hugging Face 下載的副本。將代替下載讀取。"),
    KO("{0} 저장소의 공개 파일이 든 폴더입니다(예: Hugging Face에서 받은 사본). 내려받는 대신 읽습니다."),
    DE("Ein Ordner mit den veröffentlichten Dateien des Repositorys {0}, etwa ein Download "
       "von Hugging Face. Er wird statt des Downloads gelesen."),
    FR("Un dossier contenant les fichiers publiés du dépôt {0}, par exemple téléchargés "
       "depuis Hugging Face. Il est lu à la place du téléchargement."),
    ES("Una carpeta con los archivos publicados del repositorio {0}, como una descarga de "
       "Hugging Face. Se lee en lugar de la descarga."),
    PT("Uma pasta com os arquivos publicados do repositório {0}, como um download do "
       "Hugging Face. É lida no lugar do download."),
    IT("Una cartella con i file pubblicati del repository {0}, come un download da Hugging "
       "Face. Viene letta al posto del download."),
    NL("Een map met de gepubliceerde bestanden van de repository {0}, zoals een download "
       "van Hugging Face. Die wordt gelezen in plaats van de download."),
    RU("Папка с опубликованными файлами репозитория {0}, например скачанная с Hugging "
       "Face. Читается вместо загрузки."),
    TR("{0} deposunun yayımlanmış dosyalarını tutan bir klasör; örneğin Hugging Face'ten "
       "indirilmiş hâli. İndirme yerine okunur."));

// Beside "Model ready." for a model Spirula downloaded.
SS_MSG(use_file,
    EN("Use a file…"), JA("ファイルを使う…"), ZH_HANS("使用文件…"), ZH_HANT("使用檔案…"),
    KO("파일 사용…"), DE("Datei verwenden…"), FR("Utiliser un fichier…"),
    ES("Usar un archivo…"), PT("Usar um arquivo…"), IT("Usa un file…"),
    NL("Bestand gebruiken…"), RU("Использовать файл…"), TR("Dosya kullan…"));

SS_MSG(use_folder,
    EN("Use a folder…"), JA("フォルダーを使う…"), ZH_HANS("使用文件夹…"),
    ZH_HANT("使用資料夾…"), KO("폴더 사용…"), DE("Ordner verwenden…"),
    FR("Utiliser un dossier…"), ES("Usar una carpeta…"), PT("Usar uma pasta…"),
    IT("Usa una cartella…"), NL("Map gebruiken…"), RU("Использовать папку…"),
    TR("Klasör kullan…"));

// Grounding DINO's tokenizer is read from beside its file, else downloaded.
SS_MSG(needs_vocab,
    EN("No vocab.txt beside the chosen Grounding DINO file: get the tokenizer's (0.2 MB), "
       "or copy one there."),
    JA("選んだ Grounding DINO のファイルの隣に vocab.txt がありません。トークナイザーのもの（0.2 MB）を取得するか、そこにコピーしてください。"),
    ZH_HANS("所选 Grounding DINO 文件旁没有 vocab.txt：请获取分词器的词表（0.2 MB），或复制一份到那里。"),
    ZH_HANT("所選 Grounding DINO 檔案旁沒有 vocab.txt：請取得分詞器的詞表（0.2 MB），或複製一份到那裡。"),
    KO("선택한 Grounding DINO 파일 옆에 vocab.txt가 없습니다. 토크나이저의 것(0.2 MB)을 받거나 그곳에 복사하세요."),
    DE("Neben der gewählten Grounding-DINO-Datei liegt keine vocab.txt: die des Tokenizers "
       "holen (0,2 MB) oder eine dorthin kopieren."),
    FR("Aucun vocab.txt à côté du fichier Grounding DINO choisi : récupérez celui du "
       "tokenizer (0,2 Mo) ou copiez-en un à cet endroit."),
    ES("No hay vocab.txt junto al archivo de Grounding DINO elegido: obtenga el del "
       "tokenizador (0,2 MB) o copie uno allí."),
    PT("Não há vocab.txt ao lado do arquivo do Grounding DINO escolhido: obtenha o do "
       "tokenizador (0,2 MB) ou copie um para lá."),
    IT("Nessun vocab.txt accanto al file di Grounding DINO scelto: scarica quello del "
       "tokenizer (0,2 MB) o copiane uno lì."),
    NL("Geen vocab.txt naast het gekozen Grounding DINO-bestand: haal die van de tokenizer "
       "op (0,2 MB) of kopieer er een naartoe."),
    RU("Рядом с выбранным файлом Grounding DINO нет vocab.txt: получите словарь "
       "токенизатора (0,2 МБ) или скопируйте его туда."),
    TR("Seçilen Grounding DINO dosyasının yanında vocab.txt yok: belirteçleyicininkini "
       "alın (0,2 MB) ya da oraya bir tane kopyalayın."));

SS_MSG(use_file_help,
    EN("Use a weights file on your disk in place of the download."),
    JA("ダウンロード版の代わりに、ディスク上の重みファイルを使います。"),
    ZH_HANS("用磁盘上的权重文件代替下载的文件。"),
    ZH_HANT("用磁碟上的權重檔案代替下載的檔案。"),
    KO("내려받은 파일 대신 디스크의 가중치 파일을 사용합니다."),
    DE("Eine Gewichtsdatei auf Ihrem Datenträger statt des Downloads verwenden."),
    FR("Utiliser un fichier de poids de votre disque à la place du téléchargement."),
    ES("Usar un archivo de pesos de su disco en lugar de la descarga."),
    PT("Usar um arquivo de pesos do seu disco no lugar do download."),
    IT("Usa un file dei pesi sul tuo disco al posto del download."),
    NL("Een gewichtenbestand op uw schijf gebruiken in plaats van de download."),
    RU("Использовать файл весов с диска вместо загрузки."),
    TR("İndirilen yerine diskinizdeki bir ağırlık dosyasını kullanın."));

SS_MSG(use_download,
    EN("Use the download"), JA("ダウンロード版を使う"), ZH_HANS("改用下载"),
    ZH_HANT("改用下載"), KO("내려받은 파일 사용"), DE("Download verwenden"),
    FR("Utiliser le téléchargement"), ES("Usar la descarga"), PT("Usar o download"),
    IT("Usa il download"), NL("Download gebruiken"), RU("Использовать загрузку"),
    TR("İndirileni kullan"));

SS_MSG(use_download_help,
    EN("Forget this file and go back to the model Spirula downloads."),
    JA("このファイルを忘れ、Spirula がダウンロードするモデルに戻します。"),
    ZH_HANS("忘记此文件，改回 Spirula 下载的模型。"),
    ZH_HANT("忘記此檔案，改回 Spirula 下載的模型。"),
    KO("이 파일을 잊고 Spirula가 내려받는 모델로 돌아갑니다."),
    DE("Diese Datei vergessen und wieder das Modell verwenden, das Spirula herunterlädt."),
    FR("Oublier ce fichier et revenir au modèle que Spirula télécharge."),
    ES("Olvidar este archivo y volver al modelo que descarga Spirula."),
    PT("Esquecer este arquivo e voltar ao modelo que o Spirula baixa."),
    IT("Dimentica questo file e torna al modello che Spirula scarica."),
    NL("Dit bestand vergeten en teruggaan naar het model dat Spirula downloadt."),
    RU("Забыть этот файл и вернуться к модели, которую скачивает Spirula."),
    TR("Bu dosyayı unutup Spirula'nın indirdiği modele dönün."));

SS_MSG(change,
    EN("Change…"), JA("変更…"), ZH_HANS("更改…"), ZH_HANT("更改…"), KO("변경…"),
    DE("Ändern…"), FR("Changer…"), ES("Cambiar…"), PT("Alterar…"), IT("Cambia…"),
    NL("Wijzigen…"), RU("Изменить…"), TR("Değiştir…"));

SS_MSG(ready,
    EN("{0} weights: {1}"),
    JA("{0} の重み: {1}"),
    ZH_HANS("{0} 权重：{1}"),
    ZH_HANT("{0} 權重：{1}"),
    KO("{0} 가중치: {1}"),
    DE("Gewichte für {0}: {1}"),
    FR("Poids de {0} : {1}"),
    ES("Pesos de {0}: {1}"),
    PT("Pesos de {0}: {1}"),
    IT("Pesi di {0}: {1}"),
    NL("Gewichten voor {0}: {1}"),
    RU("Веса {0}: {1}"),
    TR("{0} ağırlıkları: {1}"));

SS_MSG(dialog_title,
    EN("Weights for {0}"),
    JA("{0} の重み"),
    ZH_HANS("{0} 的权重"),
    ZH_HANT("{0} 的權重"),
    KO("{0} 가중치"),
    DE("Gewichte für {0}"),
    FR("Poids pour {0}"),
    ES("Pesos para {0}"),
    PT("Pesos para {0}"),
    IT("Pesi per {0}"),
    NL("Gewichten voor {0}"),
    RU("Веса для {0}"),
    TR("{0} için ağırlıklar"));

SS_MSG(checking,
    EN("Checking {0}…"),
    JA("{0} を確認中…"),
    ZH_HANS("正在检查 {0}…"),
    ZH_HANT("正在檢查 {0}…"),
    KO("{0} 확인 중…"),
    DE("{0} wird geprüft…"),
    FR("Vérification de {0}…"),
    ES("Comprobando {0}…"),
    PT("Verificando {0}…"),
    IT("Controllo di {0}…"),
    NL("{0} wordt gecontroleerd…"),
    RU("Проверка {0}…"),
    TR("{0} denetleniyor…"));

SS_MSG(unknown_title,
    EN("Unrecognized weights file"),
    JA("認識できない重みファイル"),
    ZH_HANS("无法识别的权重文件"),
    ZH_HANT("無法辨識的權重檔案"),
    KO("알 수 없는 가중치 파일"),
    DE("Unbekannte Gewichtsdatei"),
    FR("Fichier de poids non reconnu"),
    ES("Archivo de pesos no reconocido"),
    PT("Arquivo de pesos não reconhecido"),
    IT("File dei pesi non riconosciuto"),
    NL("Onbekend gewichtenbestand"),
    RU("Неизвестный файл весов"),
    TR("Tanınmayan ağırlık dosyası"));

SS_MSG(use_anyway,
    EN("Use it anyway"), JA("それでも使う"), ZH_HANS("仍然使用"), ZH_HANT("仍然使用"),
    KO("그래도 사용"), DE("Trotzdem verwenden"), FR("L'utiliser quand même"),
    ES("Usarlo igualmente"), PT("Usar mesmo assim"), IT("Usalo comunque"),
    NL("Toch gebruiken"), RU("Всё равно использовать"), TR("Yine de kullan"));

SS_MSG(switch_title,
    EN("A different model"), JA("別のモデル"), ZH_HANS("另一个模型"), ZH_HANT("另一個模型"),
    KO("다른 모델"), DE("Ein anderes Modell"), FR("Un autre modèle"), ES("Otro modelo"),
    PT("Outro modelo"), IT("Un altro modello"), NL("Een ander model"), RU("Другая модель"),
    TR("Farklı bir model"));

SS_MSG(switch_to,
    EN("Switch to {0}"),
    JA("{0} に切り替え"),
    ZH_HANS("切换到 {0}"),
    ZH_HANT("切換到 {0}"),
    KO("{0}(으)로 전환"),
    DE("Zu {0} wechseln"),
    FR("Passer à {0}"),
    ES("Cambiar a {0}"),
    PT("Mudar para {0}"),
    IT("Passa a {0}"),
    NL("Overschakelen naar {0}"),
    RU("Переключиться на {0}"),
    TR("{0} modeline geç"));

SS_MSG(bad_title,
    EN("This file cannot be used"),
    JA("このファイルは使えません"),
    ZH_HANS("无法使用此文件"),
    ZH_HANT("無法使用此檔案"),
    KO("이 파일은 사용할 수 없습니다"),
    DE("Diese Datei ist nicht verwendbar"),
    FR("Ce fichier est inutilisable"),
    ES("No se puede usar este archivo"),
    PT("Este arquivo não pode ser usado"),
    IT("Questo file non è utilizzabile"),
    NL("Dit bestand is niet bruikbaar"),
    RU("Этот файл нельзя использовать"),
    TR("Bu dosya kullanılamaz"));

SS_MSG(bad_folder_title,
    EN("This folder cannot be used"),
    JA("このフォルダーは使えません"),
    ZH_HANS("无法使用此文件夹"),
    ZH_HANT("無法使用此資料夾"),
    KO("이 폴더는 사용할 수 없습니다"),
    DE("Dieser Ordner ist nicht verwendbar"),
    FR("Ce dossier est inutilisable"),
    ES("No se puede usar esta carpeta"),
    PT("Esta pasta não pode ser usada"),
    IT("Questa cartella non è utilizzabile"),
    NL("Deze map is niet bruikbaar"),
    RU("Эту папку нельзя использовать"),
    TR("Bu klasör kullanılamaz"));

SS_MSG(choose_first,
    EN("Choose the weights file for {0} first."),
    JA("先に {0} の重みファイルを選んでください。"),
    ZH_HANS("请先为 {0} 选择权重文件。"),
    ZH_HANT("請先為 {0} 選擇權重檔案。"),
    KO("먼저 {0}의 가중치 파일을 고르세요."),
    DE("Wählen Sie zuerst die Gewichtsdatei für {0}."),
    FR("Choisissez d'abord le fichier de poids de {0}."),
    ES("Elija primero el archivo de pesos de {0}."),
    PT("Escolha primeiro o arquivo de pesos de {0}."),
    IT("Scegli prima il file dei pesi di {0}."),
    NL("Kies eerst het gewichtenbestand voor {0}."),
    RU("Сначала выберите файл весов для {0}."),
    TR("Önce {0} için ağırlık dosyasını seçin."));

}  // namespace weights
}  // namespace msg
}  // namespace i18n
}  // namespace spirula

#include "i18n/EndCatalog.h"
