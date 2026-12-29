#pragma once

#include "i18n/BeginCatalog.h"

namespace spirula::i18n::msg::cluster_cli {

SS_MSG(summary,
    EN("Share training jobs across machines on your network"), JA("ネットワーク内のマシンで学習ジョブを分担"),
    ZH_HANS("在局域网内的多台计算机上分配训练作业"), ZH_HANT("將訓練工作分配給區域網路中的多部電腦"),
    KO("네트워크의 여러 컴퓨터에 학습 작업 분배"), DE("Trainingsaufträge auf Rechner im Netzwerk verteilen"),
    FR("Répartir les tâches d’entraînement entre les machines du réseau"), ES("Distribuir el entrenamiento entre equipos de la red"),
    PT("Distribuir tarefas de treino entre computadores da rede"), IT("Distribuisci i lavori di addestramento tra i computer della rete"),
    NL("Trainingstaken verdelen over computers in het netwerk"), RU("Распределить задания обучения между компьютерами в сети"),
    TR("Eğitim işlerini ağınızdaki bilgisayarlara dağıtın"));

SS_MSG(pair_help,
    EN("Run code on the host. Enter the code at the join prompt or via standard input, never on the command line."),
    JA("ホストで code を実行し、join のプロンプトまたは標準入力でコードを入力します。コマンドラインには記載しないでください。"),
    ZH_HANS("在主机上运行 code。在 join 提示时输入配对码或通过标准输入传入，切勿写在命令行中。"),
    ZH_HANT("在主機上執行 code。請在 join 提示時輸入配對碼或透過標準輸入傳入，切勿寫在命令列中。"),
    KO("호스트에서 code를 실행하세요. 코드는 join 프롬프트나 표준 입력으로만 입력하고 명령줄에는 쓰지 마세요."),
    DE("Auf dem Host code ausführen. Den Code bei der Abfrage von join oder über die Standardeingabe eingeben, nie auf der Befehlszeile."),
    FR("Exécutez code sur l’hôte. Saisissez le code à l’invite de join ou sur l’entrée standard, jamais dans la ligne de commande."),
    ES("Ejecuta code en el anfitrión. Introduce el código cuando join lo pida o por la entrada estándar, nunca en la línea de comandos."),
    PT("Execute code no anfitrião. Introduza o código quando join o pedir ou pela entrada padrão, nunca na linha de comandos."),
    IT("Esegui code sull’host. Inserisci il codice alla richiesta di join o tramite l’ingresso standard, mai nella riga di comando."),
    NL("Voer code uit op de host. Geef de code op wanneer join erom vraagt of via de standaardinvoer, nooit op de opdrachtregel."),
    RU("На ведущем компьютере выполните code. Введите код по запросу join или через стандартный ввод, но не в командной строке."),
    TR("Ana bilgisayarda code komutunu çalıştırın. Kodu komut satırına yazmayın. join istediğinde veya standart girişten girin."));

SS_MSG(reconnect_help,
    EN("Omit ADDRESS to discover the host. Use --reconnect only for a previously paired host."),
    JA("ADDRESS を省略するとホストを検索します。--reconnect はペアリング済みのホスト専用です。"),
    ZH_HANS("省略 ADDRESS 可自动查找主机。--reconnect 仅适用于已配对的主机。"),
    ZH_HANT("省略 ADDRESS 即可自動尋找主機。--reconnect 僅適用於已配對的主機。"),
    KO("ADDRESS를 생략하면 호스트를 검색합니다. --reconnect는 이미 페어링된 호스트에만 사용하세요."),
    DE("Ohne ADDRESS wird der Host gesucht. --reconnect ist nur für bereits gekoppelte Hosts verfügbar."),
    FR("Omettez ADDRESS pour rechercher l’hôte. Utilisez --reconnect uniquement pour un hôte déjà associé."),
    ES("Omite ADDRESS para buscar el anfitrión. Usa --reconnect solo con un anfitrión ya vinculado."),
    PT("Omita ADDRESS para procurar o anfitrião. Use --reconnect apenas com um anfitrião já emparelhado."),
    IT("Ometti ADDRESS per cercare l’host. Usa --reconnect solo con un host già associato."),
    NL("Laat ADDRESS weg om de host te zoeken. Gebruik --reconnect alleen voor een eerder gekoppelde host."),
    RU("Не указывайте ADDRESS для автоматического поиска. Параметр --reconnect доступен только после сопряжения."),
    TR("Ana bilgisayarı aramak için ADDRESS değerini atlayın. --reconnect yalnızca önceden eşleştirilen bilgisayarlarda kullanılabilir."));

SS_MSG(node_help,
    EN("Omit NODE for this machine. cache --clear removes only unpinned files."),
    JA("NODE を省略するとこのマシンが対象です。cache --clear は固定されていないファイルだけを削除します。"),
    ZH_HANS("省略 NODE 表示本机。cache --clear 仅删除未固定的文件。"),
    ZH_HANT("省略 NODE 表示本機。cache --clear 只會刪除未釘選的檔案。"),
    KO("NODE를 생략하면 이 컴퓨터에 적용합니다. cache --clear는 고정되지 않은 파일만 삭제합니다."),
    DE("Ohne NODE gilt der Befehl für diesen Rechner. cache --clear entfernt nur nicht angeheftete Dateien."),
    FR("Omettez NODE pour utiliser cette machine. cache --clear supprime uniquement les fichiers non épinglés."),
    ES("Omite NODE para usar este equipo. cache --clear solo elimina los archivos no fijados."),
    PT("Omita NODE para usar este computador. cache --clear só remove ficheiros não fixados."),
    IT("Ometti NODE per usare questo computer. cache --clear elimina solo i file non fissati."),
    NL("Laat NODE weg voor deze computer. cache --clear verwijdert alleen bestanden die niet zijn vastgezet."),
    RU("Без NODE команда относится к этому компьютеру. cache --clear удаляет только незакреплённые файлы."),
    TR("Bu bilgisayar için NODE değerini atlayın. cache --clear yalnızca sabitlenmemiş dosyaları kaldırır."));

SS_MSG(limits_help,
    EN("limits shows available resources. Setting any limits replaces the entire set. --reset removes all limits."),
    JA("limits で利用可能なリソースを表示します。制限を指定すると設定全体が置き換わります。--reset ですべての制限を解除します。"),
    ZH_HANS("limits 显示可用资源。设置任一限制会替换整组限制。--reset 清除所有限制。"),
    ZH_HANT("limits 顯示可用資源。設定任一限制會取代整組限制。--reset 清除所有限制。"),
    KO("limits는 사용 가능한 리소스를 표시합니다. 제한을 하나라도 설정하면 전체 설정이 바뀝니다. --reset은 모든 제한을 해제합니다."),
    DE("limits zeigt verfügbare Ressourcen. Jede Änderung ersetzt alle bisherigen Grenzen. --reset hebt alle Grenzen auf."),
    FR("limits affiche les ressources disponibles. Toute modification remplace l’ensemble des limites. --reset les supprime toutes."),
    ES("limits muestra los recursos disponibles. Cualquier cambio reemplaza todos los límites. --reset los elimina todos."),
    PT("limits mostra os recursos disponíveis. Qualquer alteração substitui todos os limites. --reset remove todos os limites."),
    IT("limits mostra le risorse disponibili. Ogni modifica sostituisce tutti i limiti. --reset li rimuove tutti."),
    NL("limits toont beschikbare bronnen. Een wijziging vervangt alle ingestelde limieten. --reset verwijdert alle limieten."),
    RU("limits показывает доступные ресурсы. Любое изменение заменяет весь набор ограничений. --reset снимает все ограничения."),
    TR("limits kullanılabilir kaynakları gösterir. Her değişiklik tüm sınırları değiştirir. --reset tüm sınırları kaldırır."));

SS_MSG(bench_help,
    EN("bench tests this machine by default: {0}. Use --all for all available machines. Separate machine names and tests with spaces or commas."),
    JA("bench は既定でこのマシンをテストします（{0}）。利用可能な全マシンには --all を指定します。マシン名やテスト名は空白かコンマで区切ります。"),
    ZH_HANS("bench 默认测试本机：{0}。使用 --all 测试所有可用计算机。计算机名和测试项可用空格或逗号分隔。"),
    ZH_HANT("bench 預設測試本機：{0}。使用 --all 測試所有可用電腦。電腦名稱和測試項目可用空格或逗號分隔。"),
    KO("bench는 기본적으로 이 컴퓨터에서 {0} 테스트를 실행합니다. 사용 가능한 모든 컴퓨터는 --all로 선택합니다. 이름과 테스트는 공백이나 쉼표로 구분하세요."),
    DE("bench testet diesen Rechner: {0}. Mit --all alle verfügbaren Rechner testen. Namen und Tests mit Leerzeichen oder Kommas trennen."),
    FR("Par défaut, bench teste cette machine : {0}. --all teste toutes les machines disponibles. Séparez noms et tests par des espaces ou des virgules."),
    ES("Por defecto, bench prueba este equipo: {0}. Usa --all para todos los equipos disponibles. Separa nombres y pruebas con espacios o comas."),
    PT("Por padrão, bench testa este computador: {0}. Use --all para todos os computadores disponíveis. Separe nomes e testes por espaços ou vírgulas."),
    IT("Di norma bench testa questo computer: {0}. Usa --all per tutti i computer disponibili. Separa nomi e test con spazi o virgole."),
    NL("bench test standaard deze computer: {0}. Gebruik --all voor alle beschikbare computers. Scheid namen en tests met spaties of komma’s."),
    RU("По умолчанию bench проверяет этот компьютер: {0}. Для всех доступных компьютеров укажите --all. Разделяйте имена и тесты пробелами или запятыми."),
    TR("bench varsayılan olarak bu bilgisayarı sınar: {0}. Tüm uygun bilgisayarlar için --all kullanın. Adları ve testleri boşluk veya virgülle ayırın."));

SS_MSG(mixed_help,
    EN("Comparisons use one GPU model by default. Use --mixed-gpus to allow different models."),
    JA("比較には既定で同一機種の GPU を使います。--mixed-gpus で異なる機種を許可します。"),
    ZH_HANS("对比时默认使用同一型号的 GPU。使用 --mixed-gpus 可允许不同型号。"),
    ZH_HANT("比較時預設使用同一型號的 GPU。使用 --mixed-gpus 可允許不同型號。"),
    KO("기본적으로 같은 GPU 모델로 비교합니다. 다른 모델도 허용하려면 --mixed-gpus를 사용하세요."),
    DE("Vergleiche nutzen dasselbe GPU-Modell. --mixed-gpus erlaubt unterschiedliche Modelle."),
    FR("Les comparaisons utilisent un seul modèle de GPU par défaut. --mixed-gpus autorise plusieurs modèles."),
    ES("Las comparaciones usan un solo modelo de GPU por defecto. Usa --mixed-gpus para permitir modelos distintos."),
    PT("Por padrão, as comparações usam um só modelo de GPU. Use --mixed-gpus para permitir modelos diferentes."),
    IT("I confronti usano un solo modello di GPU per impostazione predefinita. Usa --mixed-gpus per consentire modelli diversi."),
    NL("Vergelijkingen gebruiken standaard één GPU-model. Met --mixed-gpus zijn verschillende modellen toegestaan."),
    RU("Для сравнения по умолчанию используется одна модель GPU. Параметр --mixed-gpus разрешает разные модели."),
    TR("Karşılaştırmalarda varsayılan olarak tek GPU modeli kullanılır. Farklı modellere izin vermek için --mixed-gpus kullanın."));

SS_MSG(job_help,
    EN("Use --preview to check assignments without starting training. status defaults to the latest job."),
    JA("--preview で学習を開始せずに割り当てを確認できます。status は既定で最新のジョブを表示します。"),
    ZH_HANS("使用 --preview 可在不启动训练的情况下查看分配方案。status 默认显示最近的作业。"),
    ZH_HANT("使用 --preview 可查看分配方式而不啟動訓練。status 預設顯示最近的工作。"),
    KO("--preview로 학습을 시작하지 않고 배정을 확인하세요. status는 기본적으로 최근 작업을 표시합니다."),
    DE("Mit --preview die Zuweisung prüfen, ohne das Training zu starten. status zeigt standardmäßig den letzten Auftrag."),
    FR("Utilisez --preview pour vérifier la répartition sans lancer l’entraînement. Par défaut, status affiche la dernière tâche."),
    ES("Usa --preview para revisar la asignación sin iniciar el entrenamiento. status muestra por defecto el último trabajo."),
    PT("Use --preview para verificar a distribuição sem iniciar o treino. Por padrão, status mostra a última tarefa."),
    IT("Usa --preview per verificare le assegnazioni senza avviare l’addestramento. Per impostazione predefinita status mostra l’ultimo lavoro."),
    NL("Controleer de verdeling met --preview zonder de training te starten. status toont standaard de laatste taak."),
    RU("Проверьте распределение с помощью --preview без запуска обучения. По умолчанию status показывает последнее задание."),
    TR("Eğitimi başlatmadan atamaları kontrol etmek için --preview kullanın. status varsayılan olarak son işi gösterir."));

SS_MSG(split_training_help,
    EN("For one training run, set split_parts to an integer at the top level of JOB.json."),
    JA("学習が1件の場合、JOB.json の最上位に整数の split_parts を指定できます。"),
    ZH_HANS("仅训练一次时，可在 JOB.json 顶层将 split_parts 设为整数。"),
    ZH_HANT("僅訓練一次時，可在 JOB.json 最上層將 split_parts 設為整數。"),
    KO("학습을 한 번 실행할 때 JOB.json 최상위에 split_parts를 정수로 지정하세요."),
    DE("Für einen Trainingslauf split_parts als Ganzzahl auf der obersten Ebene von JOB.json setzen."),
    FR("Pour un seul entraînement, définissez l’entier split_parts à la racine de JOB.json."),
    ES("Para un solo entrenamiento, define el entero split_parts en la raíz de JOB.json."),
    PT("Para um único treino, defina o inteiro split_parts na raiz de JOB.json."),
    IT("Per un solo addestramento, imposta l’intero split_parts alla radice di JOB.json."),
    NL("Stel voor één training split_parts in als geheel getal op het hoogste niveau van JOB.json."),
    RU("Для одного запуска обучения задайте целое число split_parts на верхнем уровне JOB.json."),
    TR("Tek bir eğitim için JOB.json dosyasının en üst düzeyinde split_parts değerini tam sayı olarak ayarlayın."));

SS_MSG(split_training_warning,
    EN("Experimental split training ({0} parts) may reduce the quality of the merged model."),
    JA("分割学習（実験的、{0}分割）では、結合後のモデルの品質が下がることがあります。"),
    ZH_HANS("分区训练（实验性，{0} 个分区）可能降低合并后模型的质量。"),
    ZH_HANT("分區訓練（實驗性，{0} 個分區）可能降低合併後模型的品質。"),
    KO("실험적 분할 학습({0}개 파트)은 병합된 모델의 품질을 떨어뜨릴 수 있습니다."),
    DE("Experimentelles Training in {0} Teilen kann die Qualität des zusammengeführten Modells mindern."),
    FR("L’entraînement expérimental en {0} parties peut réduire la qualité du modèle fusionné."),
    ES("El entrenamiento experimental en {0} partes puede reducir la calidad del modelo combinado."),
    PT("O treino experimental em {0} partes pode reduzir a qualidade do modelo combinado."),
    IT("L’addestramento sperimentale in {0} parti può ridurre la qualità del modello unito."),
    NL("Experimentele training in {0} delen kan de kwaliteit van het samengevoegde model verlagen."),
    RU("Экспериментальное обучение по частям ({0}) может снизить качество объединённой модели."),
    TR("Deneysel parçalı eğitim ({0} parça), birleştirilmiş modelin kalitesini düşürebilir."));

SS_MSG(json_help,
    EN("Add --json to any command for a one-line JSON reply."), JA("どのコマンドも --json を付けると 1 行の JSON で応答します。"),
    ZH_HANS("在任一命令后添加 --json 可获取单行 JSON 响应。"), ZH_HANT("在任一命令後加上 --json 即可取得單行 JSON 回應。"),
    KO("모든 명령에 --json을 추가하면 한 줄의 JSON 응답을 받습니다."), DE("Mit --json gibt jeder Befehl eine einzelne JSON-Zeile aus."),
    FR("Ajoutez --json à une commande pour obtenir une réponse JSON sur une ligne."), ES("Añade --json a cualquier comando para obtener una línea JSON."),
    PT("Adicione --json a qualquer comando para obter uma linha JSON."), IT("Aggiungi --json a qualsiasi comando per una risposta JSON su una riga."),
    NL("Voeg --json toe aan een opdracht voor een JSON-antwoord op één regel."), RU("Добавьте --json к любой команде для вывода JSON в одну строку."),
    TR("Tek satırlık JSON yanıtı için herhangi bir komuta --json ekleyin."));

SS_MSG(bad_args,
    EN("Invalid cluster command or options."), JA("cluster のコマンドまたはオプションが無効です。"),
    ZH_HANS("cluster 命令或选项无效。"), ZH_HANT("cluster 命令或選項無效。"), KO("cluster 명령 또는 옵션이 잘못되었습니다."),
    DE("Ungültiger cluster-Befehl oder ungültige Optionen."), FR("Commande ou options de cluster non valides."),
    ES("Comando u opciones de cluster no válidos."), PT("Comando ou opções de cluster inválidos."),
    IT("Comando o opzioni di cluster non validi."), NL("Ongeldige opdracht of opties voor cluster."),
    RU("Неверная команда или параметры cluster."), TR("Geçersiz cluster komutu veya seçenekleri."));

SS_MSG(bench_targets,
    EN("Before --only, list machine names or use --all once, not both."),
    JA("--only の前にマシン名を列挙するか、--all を 1 回だけ指定します。併用はできません。"),
    ZH_HANS("请在 --only 前列出计算机名或指定一次 --all，不能同时使用。"),
    ZH_HANT("請在 --only 前列出電腦名稱或指定一次 --all，不能同時使用。"),
    KO("--only 앞에 컴퓨터 이름을 나열하거나 --all을 한 번만 사용하세요. 두 방법을 함께 쓸 수 없습니다."),
    DE("Vor --only entweder Rechnernamen oder einmal --all angeben, nicht beides."),
    FR("Avant --only, indiquez les noms des machines ou une seule fois --all, pas les deux."),
    ES("Antes de --only, indica los nombres de los equipos o usa --all una vez, no ambas opciones."),
    PT("Antes de --only, indique os nomes dos computadores ou use --all uma vez, não ambos."),
    IT("Prima di --only, elenca i computer o usa --all una sola volta, non entrambi."),
    NL("Geef vóór --only computernamen of één keer --all op, niet beide."),
    RU("Перед --only укажите либо имена компьютеров, либо один раз --all."),
    TR("--only öncesinde bilgisayar adlarını veya bir kez --all belirtin. İkisini birlikte kullanmayın."));

SS_MSG(bad_nodes,
    EN("List machine names without empty entries or duplicates. Check names with nodes."),
    JA("空欄や重複のないマシン名を指定してください。名前は nodes で確認できます。"),
    ZH_HANS("计算机名不能留空或重复。可用 nodes 查看名称。"), ZH_HANT("電腦名稱不能留空或重複。可用 nodes 查看名稱。"),
    KO("컴퓨터 이름은 비워 두거나 중복해서 지정할 수 없습니다. nodes로 이름을 확인하세요."),
    DE("Rechnernamen ohne leere oder doppelte Einträge angeben. Namen mit nodes prüfen."),
    FR("Indiquez des noms de machines sans doublon ni entrée vide. Vérifiez les noms avec nodes."),
    ES("No dejes nombres de equipo vacíos ni repetidos. Comprueba los nombres con nodes."),
    PT("Não deixe nomes de computador vazios ou repetidos. Verifique os nomes com nodes."),
    IT("Non lasciare nomi di computer vuoti o duplicati. Verifica i nomi con nodes."),
    NL("Geef computernamen op zonder lege of dubbele vermeldingen. Controleer de namen met nodes."),
    RU("Имена компьютеров не должны быть пустыми или повторяться. Проверьте имена командой nodes."),
    TR("Bilgisayar adlarını boş bırakmayın veya tekrarlamayın. Adları nodes ile kontrol edin."));

SS_MSG(bad_tests,
    EN("Use --only once with one or more different tests from the list in --help."),
    JA("--only は 1 回だけ指定し、--help の一覧からテストを 1 つ以上、重複なく選んでください。"),
    ZH_HANS("请仅使用一次 --only，并从 --help 列表中选择一项或多项不重复的测试。"),
    ZH_HANT("請只使用一次 --only，並從 --help 清單中選擇一項或多項不重複的測試。"),
    KO("--only는 한 번만 사용하고 --help 목록에서 테스트를 하나 이상 중복 없이 선택하세요."),
    DE("--only einmal mit mindestens einem Test aus --help angeben. Keine Tests wiederholen."),
    FR("Utilisez --only une seule fois avec un ou plusieurs tests distincts de la liste de --help."),
    ES("Usa --only una sola vez con una o más pruebas distintas de la lista de --help."),
    PT("Use --only uma só vez com um ou mais testes distintos da lista de --help."),
    IT("Usa --only una sola volta con uno o più test distinti dall’elenco in --help."),
    NL("Gebruik --only één keer met een of meer verschillende tests uit de lijst in --help."),
    RU("Укажите --only один раз и выберите хотя бы один тест из списка --help без повторов."),
    TR("--only seçeneğini bir kez kullanın ve --help listesinden en az bir test seçin. Testleri tekrarlamayın."));

SS_MSG(code_prompt,
    EN("Pairing code:"), JA("ペアリングコード:"), ZH_HANS("配对码："), ZH_HANT("配對碼："), KO("페어링 코드:"),
    DE("Kopplungscode:"), FR("Code d’association :"), ES("Código de vinculación:"), PT("Código de emparelhamento:"),
    IT("Codice di associazione:"), NL("Koppelcode:"), RU("Код сопряжения:"), TR("Eşleştirme kodu:"));

SS_MSG(code_error,
    EN("Could not read the pairing code. Enter XXXX-XXXX at the prompt or via standard input."),
    JA("ペアリングコードを読み取れません。プロンプトまたは標準入力で XXXX-XXXX を入力してください。"),
    ZH_HANS("无法读取配对码。请在提示时或通过标准输入提供 XXXX-XXXX。"), ZH_HANT("無法讀取配對碼。請在提示時或透過標準輸入提供 XXXX-XXXX。"),
    KO("페어링 코드를 읽을 수 없습니다. 프롬프트 또는 표준 입력에 XXXX-XXXX를 입력하세요."),
    DE("Kopplungscode nicht lesbar. XXXX-XXXX bei der Abfrage oder über die Standardeingabe eingeben."),
    FR("Impossible de lire le code d’association. Saisissez XXXX-XXXX à l’invite ou sur l’entrée standard."),
    ES("No se pudo leer el código de vinculación. Introduce XXXX-XXXX cuando se solicite o por la entrada estándar."),
    PT("Não foi possível ler o código de emparelhamento. Introduza XXXX-XXXX quando solicitado ou pela entrada padrão."),
    IT("Impossibile leggere il codice di associazione. Inserisci XXXX-XXXX alla richiesta o tramite l’ingresso standard."),
    NL("Kan de koppelcode niet lezen. Geef XXXX-XXXX op bij de vraag of via de standaardinvoer."),
    RU("Не удалось прочитать код сопряжения. Введите XXXX-XXXX по запросу или через стандартный ввод."),
    TR("Eşleştirme kodu okunamadı. İstendiğinde veya standart girişten XXXX-XXXX girin."));

SS_MSG(hosting,
    EN("Hosting: {0} at {1}:{2}. Stop with host --stop."), JA("ホスト: {0} ({1}:{2})。host --stop で停止します。"),
    ZH_HANS("主机：{0} ({1}:{2})。使用 host --stop 停止。"), ZH_HANT("主機：{0} ({1}:{2})。使用 host --stop 停止。"),
    KO("호스트: {0} ({1}:{2}). host --stop으로 중지하세요."), DE("Host: {0} unter {1}:{2}. Mit host --stop beenden."),
    FR("Hôte : {0} sur {1}:{2}. Arrêt avec host --stop."), ES("Anfitrión: {0} en {1}:{2}. Detén el servicio con host --stop."),
    PT("Anfitrião: {0} em {1}:{2}. Pare com host --stop."), IT("Host: {0} su {1}:{2}. Arresta con host --stop."),
    NL("Host: {0} op {1}:{2}. Stop met host --stop."), RU("Ведущий компьютер: {0} ({1}:{2}). Остановка: host --stop."),
    TR("Ana bilgisayar: {0} ({1}:{2}). Durdurmak için host --stop kullanın."));

SS_MSG(joined,
    EN("Connected: {0} at {1}:{2}. Disconnect with leave."), JA("接続済み: {0} ({1}:{2})。leave で切断します。"),
    ZH_HANS("已连接：{0} ({1}:{2})。使用 leave 断开连接。"), ZH_HANT("已連線：{0} ({1}:{2})。使用 leave 中斷連線。"),
    KO("연결됨: {0} ({1}:{2}). leave로 연결을 끊으세요."), DE("Verbunden: {0} unter {1}:{2}. Mit leave trennen."),
    FR("Connexion établie : {0} sur {1}:{2}. Déconnexion avec leave."), ES("Conectado: {0} en {1}:{2}. Desconéctate con leave."),
    PT("Ligado: {0} em {1}:{2}. Desligue com leave."), IT("Connessione attiva: {0} su {1}:{2}. Disconnetti con leave."),
    NL("Verbonden: {0} op {1}:{2}. Verbreek de verbinding met leave."), RU("Подключено: {0} ({1}:{2}). Отключение: leave."),
    TR("Bağlandı: {0} ({1}:{2}). Bağlantıyı kesmek için leave kullanın."));

SS_MSG(no_hosts,
    EN("No hosts found. Try join ADDRESS."), JA("ホストが見つかりません。join ADDRESS をお試しください。"),
    ZH_HANS("未找到主机。请尝试 join ADDRESS。"), ZH_HANT("找不到主機。請嘗試 join ADDRESS。"), KO("호스트가 없습니다. join ADDRESS를 사용해 보세요."),
    DE("Kein Host gefunden. Versuchen Sie join ADDRESS."), FR("Aucun hôte trouvé. Essayez join ADDRESS."),
    ES("No se encontraron anfitriones. Prueba con join ADDRESS."), PT("Nenhum anfitrião encontrado. Tente join ADDRESS."),
    IT("Nessun host trovato. Prova join ADDRESS."), NL("Geen hosts gevonden. Probeer join ADDRESS."),
    RU("Ведущие компьютеры не найдены. Попробуйте join ADDRESS."), TR("Ana bilgisayar bulunamadı. join ADDRESS komutunu deneyin."));

SS_MSG(no_nodes,
    EN("No machines listed."), JA("マシンはありません。"), ZH_HANS("没有可列出的计算机。"), ZH_HANT("沒有可列出的電腦。"), KO("표시할 컴퓨터가 없습니다."),
    DE("Keine Rechner aufgeführt."), FR("Aucune machine répertoriée."), ES("No hay equipos en la lista."), PT("Nenhum computador na lista."),
    IT("Nessun computer in elenco."), NL("Geen computers in de lijst."), RU("Список компьютеров пуст."), TR("Listede bilgisayar yok."));

SS_MSG(missing_node,
    EN("Machine not found. Check the name with nodes."), JA("マシンが見つかりません。nodes で名前を確認してください。"),
    ZH_HANS("未找到计算机。请使用 nodes 检查名称。"), ZH_HANT("找不到電腦。請使用 nodes 檢查名稱。"), KO("컴퓨터를 찾을 수 없습니다. nodes로 이름을 확인하세요."),
    DE("Rechner nicht gefunden. Namen mit nodes prüfen."), FR("Machine introuvable. Vérifiez le nom avec nodes."),
    ES("Equipo no encontrado. Comprueba el nombre con nodes."), PT("Computador não encontrado. Verifique o nome com nodes."),
    IT("Computer non trovato. Verifica il nome con nodes."), NL("Computer niet gevonden. Controleer de naam met nodes."),
    RU("Компьютер не найден. Проверьте имя с помощью nodes."), TR("Bilgisayar bulunamadı. Adı nodes ile kontrol edin."));

SS_MSG(resources,
    EN("Cores: {0}  RAM: {1}  Disk: {2}"), JA("コア数: {0}  RAM: {1}  ディスク: {2}"),
    ZH_HANS("核心数：{0}  内存：{1}  磁盘：{2}"), ZH_HANT("核心數：{0}  記憶體：{1}  磁碟：{2}"), KO("코어: {0}  RAM: {1}  디스크: {2}"),
    DE("Kerne: {0}  RAM: {1}  Speicherplatz: {2}"), FR("Cœurs : {0}  RAM : {1}  Disque : {2}"), ES("Núcleos: {0}  RAM: {1}  Disco: {2}"),
    PT("Núcleos: {0}  RAM: {1}  Disco: {2}"), IT("Core: {0}  RAM: {1}  Disco: {2}"), NL("Kernen: {0}  RAM: {1}  Schijf: {2}"),
    RU("Ядра: {0}  ОЗУ: {1}  Диск: {2}"), TR("Çekirdek: {0}  RAM: {1}  Disk: {2}"));

SS_MSG(cache,
    EN("Cached: {0}  Partial: {1}  Pinned: {2}"), JA("キャッシュ済み: {0}  部分取得: {1}  固定済み: {2}"),
    ZH_HANS("已缓存：{0}  部分下载：{1}  已固定：{2}"), ZH_HANT("已快取：{0}  部分下載：{1}  已釘選：{2}"), KO("캐시됨: {0}  부분 다운로드: {1}  고정됨: {2}"),
    DE("Im Cache: {0}  Unvollständig: {1}  Angeheftet: {2}"), FR("En cache : {0}  Partiel : {1}  Épinglé : {2}"),
    ES("En caché: {0}  Parcial: {1}  Fijado: {2}"), PT("Em cache: {0}  Parcial: {1}  Fixado: {2}"), IT("In cache: {0}  Parziale: {1}  Fissato: {2}"),
    NL("In cache: {0}  Gedeeltelijk: {1}  Vastgezet: {2}"), RU("В кэше: {0}  Частично: {1}  Закреплено: {2}"), TR("Önbellekte: {0}  Kısmi: {1}  Sabitlenmiş: {2}"));

SS_MSG(available,
    EN("Available"), JA("利用可能"), ZH_HANS("可用"), ZH_HANT("可用"), KO("사용 가능"), DE("Verfügbar"), FR("Disponible"),
    ES("Disponible"), PT("Disponível"), IT("Disponibile"), NL("Beschikbaar"), RU("Доступно"), TR("Kullanılabilir"));
SS_MSG(total,
    EN("Total"), JA("合計"), ZH_HANS("总计"), ZH_HANT("總計"), KO("전체"), DE("Gesamt"), FR("Total"),
    ES("Total"), PT("Total"), IT("Totale"), NL("Totaal"), RU("Всего"), TR("Toplam"));
SS_MSG(driver,
    EN("Driver: {0}"), JA("ドライバー: {0}"), ZH_HANS("驱动程序：{0}"), ZH_HANT("驅動程式：{0}"), KO("드라이버: {0}"),
    DE("Treiber: {0}"), FR("Pilote : {0}"), ES("Controlador: {0}"), PT("Controlador: {0}"), IT("Driver: {0}"),
    NL("Stuurprogramma: {0}"), RU("Драйвер: {0}"), TR("Sürücü: {0}"));
SS_MSG(stale,
    EN("Stale"), JA("古い結果"), ZH_HANS("已过时"), ZH_HANT("已過時"), KO("오래된 결과"), DE("Veraltet"), FR("Obsolète"),
    ES("Obsoleto"), PT("Desatualizado"), IT("Obsoleto"), NL("Verouderd"), RU("Устарело"), TR("Güncel değil"));
SS_MSG(steps_sec,
    EN("{0} steps/s"), JA("{0} ステップ/秒"), ZH_HANS("{0} 步/秒"), ZH_HANT("{0} 步/秒"), KO("{0} 단계/초"),
    DE("{0} Schritte/s"), FR("{0} étapes/s"), ES("{0} pasos/s"), PT("{0} passos/s"), IT("{0} passi/s"),
    NL("{0} stappen/s"), RU("{0} шаг/с"), TR("{0} adım/sn"));
SS_MSG(images_sec,
    EN("{0} images/s"), JA("{0} 枚/秒"), ZH_HANS("{0} 张/秒"), ZH_HANT("{0} 張/秒"), KO("{0}장/초"),
    DE("{0} Bilder/s"), FR("{0} images/s"), ES("{0} imágenes/s"), PT("{0} imagens/s"), IT("{0} immagini/s"),
    NL("{0} beelden/s"), RU("{0} изобр./с"), TR("{0} görüntü/sn"));
SS_MSG(pairs_sec,
    EN("{0} pairs/s"), JA("{0} ペア/秒"), ZH_HANS("{0} 对/秒"), ZH_HANT("{0} 對/秒"), KO("{0}쌍/초"),
    DE("{0} Paare/s"), FR("{0} paires/s"), ES("{0} pares/s"), PT("{0} pares/s"), IT("{0} coppie/s"),
    NL("{0} paren/s"), RU("{0} пар/с"), TR("{0} çift/sn"));
SS_MSG(runs_sec,
    EN("{0} runs/s"), JA("{0} 回/秒"), ZH_HANS("{0} 次/秒"), ZH_HANT("{0} 次/秒"), KO("{0}회/초"),
    DE("{0} Durchläufe/s"), FR("{0} exécutions/s"), ES("{0} ejecuciones/s"), PT("{0} execuções/s"), IT("{0} esecuzioni/s"),
    NL("{0} uitvoeringen/s"), RU("{0} запусков/с"), TR("{0} çalıştırma/sn"));

SS_MSG(models,
    EN("Available models. Cache estimates for {0} are shown below. Missing files transfer automatically."),
    JA("利用可能なモデルと {0} のキャッシュ状況の推定です。不足するファイルは自動転送されます。"),
    ZH_HANS("以下为可用模型和 {0} 的预计缓存状态。缺少的文件会自动传输。"),
    ZH_HANT("以下為可用模型和 {0} 的預估快取狀態。缺少的檔案會自動傳輸。"),
    KO("사용 가능한 모델과 {0}의 예상 캐시 상태입니다. 없는 파일은 자동으로 전송됩니다."),
    DE("Verfügbare Modelle mit geschätztem Cache-Status auf {0}. Fehlende Dateien werden automatisch übertragen."),
    FR("Modèles disponibles et état estimé du cache sur {0}. Les fichiers manquants sont transférés automatiquement."),
    ES("Modelos disponibles y estado estimado de la caché en {0}. Los archivos que falten se transferirán automáticamente."),
    PT("Modelos disponíveis e estado estimado da cache em {0}. Os ficheiros em falta são transferidos automaticamente."),
    IT("Modelli disponibili e stato stimato della cache su {0}. I file mancanti vengono trasferiti automaticamente."),
    NL("Beschikbare modellen en geschatte cachestatus op {0}. Ontbrekende bestanden worden automatisch overgedragen."),
    RU("Доступные модели и оценка состояния кэша на {0}. Недостающие файлы передаются автоматически."),
    TR("Kullanılabilir modeller ve {0} üzerindeki tahmini önbellek durumu. Eksik dosyalar otomatik aktarılır."));
SS_MSG(no_models,
    EN("No models available."), JA("利用可能なモデルはありません。"), ZH_HANS("没有可用模型。"), ZH_HANT("沒有可用模型。"),
    KO("사용 가능한 모델이 없습니다."), DE("Keine Modelle verfügbar."), FR("Aucun modèle disponible."), ES("No hay modelos disponibles."),
    PT("Não há modelos disponíveis."), IT("Nessun modello disponibile."), NL("Geen modellen beschikbaar."),
    RU("Нет доступных моделей."), TR("Kullanılabilir model yok."));
SS_MSG(cached,
    EN("Cached"), JA("キャッシュ済み"), ZH_HANS("已缓存"), ZH_HANT("已快取"), KO("캐시됨"), DE("Im Cache"), FR("En cache"),
    ES("En caché"), PT("Em cache"), IT("In cache"), NL("In cache"), RU("В кэше"), TR("Önbellekte"));
SS_MSG(not_cached,
    EN("Not cached"), JA("未キャッシュ"), ZH_HANS("未缓存"), ZH_HANT("未快取"), KO("캐시되지 않음"), DE("Nicht im Cache"),
    FR("Hors cache"), ES("Sin caché"), PT("Fora da cache"), IT("Non in cache"), NL("Niet in cache"),
    RU("Нет в кэше"), TR("Önbellekte değil"));
SS_MSG(chosen,
    EN("User-selected file"), JA("ユーザー選択ファイル"), ZH_HANS("用户选择的文件"), ZH_HANT("使用者選取的檔案"),
    KO("사용자가 선택한 파일"), DE("Manuell gewählte Datei"), FR("Fichier choisi par l’utilisateur"),
    ES("Archivo elegido por el usuario"), PT("Ficheiro escolhido pelo utilizador"), IT("File scelto dall’utente"),
    NL("Door gebruiker gekozen bestand"), RU("Файл выбран пользователем"), TR("Kullanıcının seçtiği dosya"));

SS_MSG(finish,
    EN("ETA: {0}"), JA("完了まで: {0}"), ZH_HANS("预计还需：{0}"), ZH_HANT("預計還需：{0}"), KO("완료까지: {0}"),
    DE("Bis zum Abschluss: {0}"), FR("Fin dans : {0}"), ES("Tiempo restante: {0}"), PT("Tempo restante: {0}"),
    IT("Tempo al termine: {0}"), NL("Klaar over: {0}"), RU("До завершения: {0}"), TR("Kalan süre: {0}"));
SS_MSG(estimated,
    EN("Estimated without full benchmarks"), JA("一部の実測値がないため推定"), ZH_HANS("缺少部分测试数据，使用估算值"),
    ZH_HANT("缺少部分測試資料，使用估算值"), KO("일부 벤치마크 없이 추정"), DE("Ohne vollständige Messwerte geschätzt"),
    FR("Estimation sans mesures complètes"), ES("Estimación sin todas las mediciones"), PT("Estimativa sem todas as medições"),
    IT("Stima senza misurazioni complete"), NL("Geschat zonder volledige metingen"), RU("Оценка по неполным замерам"),
    TR("Eksik ölçümlerle tahmin edildi"));
SS_MSG(slower,
    EN("Warning: sharing is slower than running on this machine alone."),
    JA("警告: このマシンだけで実行する方が速くなります。"),
    ZH_HANS("警告：分配给多台计算机比仅在本机运行更慢。"), ZH_HANT("警告：分配給多部電腦比只在本機執行更慢。"),
    KO("경고: 이 컴퓨터에서만 실행하는 것보다 분산 실행이 더 느립니다."),
    DE("Warnung: Die Verteilung dauert länger als die Ausführung auf diesem Rechner allein."),
    FR("Attention : la répartition est plus lente que l’exécution sur cette machine seule."),
    ES("Advertencia: repartir el trabajo es más lento que ejecutarlo solo en este equipo."),
    PT("Aviso: distribuir o trabalho é mais lento do que executá-lo só neste computador."),
    IT("Attenzione: distribuire il lavoro è più lento che eseguirlo solo su questo computer."),
    NL("Waarschuwing: verdelen is trager dan uitvoeren op alleen deze computer."),
    RU("Внимание: распределение работы займёт больше времени, чем выполнение только на этом компьютере."),
    TR("Uyarı: İşi paylaşmak yalnızca bu bilgisayarda çalıştırmaktan daha yavaş."));
SS_MSG(node_disk,
    EN("Peak disk required on {0}: {1}"), JA("{0} の最大必要ディスク容量: {1}"),
    ZH_HANS("{0} 所需磁盘空间峰值：{1}"), ZH_HANT("{0} 所需磁碟空間峰值：{1}"), KO("{0}의 최대 필요 디스크 공간: {1}"),
    DE("Maximaler Speicherplatzbedarf auf {0}: {1}"), FR("Espace disque maximal requis sur {0} : {1}"),
    ES("Espacio máximo en disco necesario en {0}: {1}"), PT("Espaço máximo em disco necessário em {0}: {1}"),
    IT("Spazio massimo su disco richiesto su {0}: {1}"), NL("Maximaal benodigde schijfruimte op {0}: {1}"),
    RU("Пиковая потребность в месте на диске на {0}: {1}"), TR("{0} için gereken en yüksek disk alanı: {1}"));

SS_MSG(placement_unsupported,
    EN("{0}: unsupported task"), JA("{0}: このタスクには未対応"),
    ZH_HANS("{0}：不支持此任务"), ZH_HANT("{0}：不支援此任務"), KO("{0}: 지원하지 않는 작업"),
    DE("{0}: Aufgabe nicht unterstützt"), FR("{0} : tâche non prise en charge"),
    ES("{0}: tarea no compatible"), PT("{0}: tarefa não suportada"), IT("{0}: attività non supportata"),
    NL("{0}: taak niet ondersteund"), RU("{0}: задача не поддерживается"), TR("{0}: görev desteklenmiyor"));
SS_MSG(placement_disk,
    EN("{0}: insufficient disk space"), JA("{0}: ディスク容量不足"),
    ZH_HANS("{0}：磁盘空间不足"), ZH_HANT("{0}：磁碟空間不足"), KO("{0}: 디스크 공간 부족"),
    DE("{0}: zu wenig Speicherplatz"), FR("{0} : espace disque insuffisant"),
    ES("{0}: espacio en disco insuficiente"), PT("{0}: espaço em disco insuficiente"), IT("{0}: spazio su disco insufficiente"),
    NL("{0}: onvoldoende schijfruimte"), RU("{0}: недостаточно места на диске"), TR("{0}: disk alanı yetersiz"));
SS_MSG(placement_ram,
    EN("{0}: insufficient RAM"), JA("{0}: RAM 不足"),
    ZH_HANS("{0}：内存不足"), ZH_HANT("{0}：記憶體不足"), KO("{0}: RAM 부족"),
    DE("{0}: zu wenig RAM"), FR("{0} : RAM insuffisante"), ES("{0}: RAM insuficiente"), PT("{0}: RAM insuficiente"),
    IT("{0}: RAM insufficiente"), NL("{0}: onvoldoende RAM"), RU("{0}: недостаточно ОЗУ"), TR("{0}: RAM yetersiz"));
SS_MSG(placement_cores,
    EN("{0}: insufficient CPU cores"), JA("{0}: CPU コア数不足"),
    ZH_HANS("{0}：CPU 核心数不足"), ZH_HANT("{0}：CPU 核心數不足"), KO("{0}: CPU 코어 부족"),
    DE("{0}: zu wenige CPU-Kerne"), FR("{0} : nombre de cœurs CPU insuffisant"),
    ES("{0}: faltan núcleos de CPU"), PT("{0}: faltam núcleos de CPU"), IT("{0}: core CPU insufficienti"),
    NL("{0}: te weinig CPU-kernen"), RU("{0}: недостаточно ядер ЦП"), TR("{0}: CPU çekirdeği sayısı yetersiz"));
SS_MSG(placement_not_selected,
    EN("{0}: not selected for this job"), JA("{0}: このジョブでは未選択"),
    ZH_HANS("{0}：此作业未选择该计算机"), ZH_HANT("{0}：此工作未選取這部電腦"), KO("{0}: 이 작업에 선택되지 않음"),
    DE("{0}: für diesen Auftrag nicht ausgewählt"), FR("{0} : machine non sélectionnée pour cette tâche"),
    ES("{0}: no se seleccionó para este trabajo"), PT("{0}: não selecionado para esta tarefa"),
    IT("{0}: non selezionato per questo lavoro"), NL("{0}: niet geselecteerd voor deze taak"),
    RU("{0}: компьютер не выбран для этого задания"), TR("{0}: bu iş için seçilmedi"));
SS_MSG(placement_excluded,
    EN("{0}: a previous attempt failed here"), JA("{0}: このマシンで以前の試行が失敗"),
    ZH_HANS("{0}：之前在此计算机上的尝试失败"), ZH_HANT("{0}：先前在這部電腦上的嘗試失敗"),
    KO("{0}: 이 컴퓨터에서 이전 시도 실패"), DE("{0}: ein früherer Versuch ist hier fehlgeschlagen"),
    FR("{0} : un essai précédent a échoué sur cette machine"), ES("{0}: un intento anterior falló en este equipo"),
    PT("{0}: uma tentativa anterior falhou neste computador"), IT("{0}: un tentativo precedente non è riuscito su questo computer"),
    NL("{0}: een eerdere poging is hier mislukt"), RU("{0}: предыдущая попытка на этом компьютере не удалась"),
    TR("{0}: bu bilgisayarda önceki bir deneme başarısız oldu"));
SS_MSG(placement_cpu_policy,
    EN("{0}: placement rules block this CPU task"), JA("{0}: 割り当てルールでこの CPU タスクは実行不可"),
    ZH_HANS("{0}：分配规则不允许执行此 CPU 任务"), ZH_HANT("{0}：分配規則不允許執行此 CPU 任務"),
    KO("{0}: 배정 규칙에 따라 이 CPU 작업은 실행할 수 없습니다"),
    DE("{0}: Zuweisungsregeln schließen diese CPU-Aufgabe aus"),
    FR("{0} : les règles de répartition excluent cette tâche CPU"),
    ES("{0}: las reglas de asignación impiden ejecutar esta tarea de CPU"),
    PT("{0}: as regras de distribuição impedem esta tarefa de CPU"),
    IT("{0}: le regole di assegnazione escludono questa attività CPU"),
    NL("{0}: de toewijzingsregels blokkeren deze CPU-taak"),
    RU("{0}: правила распределения запрещают эту задачу на ЦП"),
    TR("{0}: atama kuralları bu CPU görevine izin vermiyor"));
SS_MSG(placement_vram,
    EN("{0}: no enabled GPU with enough VRAM"), JA("{0}: 必要な VRAM を持つ有効な GPU がありません"),
    ZH_HANS("{0}：没有已启用且显存足够的 GPU"), ZH_HANT("{0}：沒有已啟用且顯示記憶體足夠的 GPU"),
    KO("{0}: 활성화된 GPU 중 필요한 VRAM이 있는 GPU가 없습니다"),
    DE("{0}: keine aktivierte GPU mit genügend VRAM"), FR("{0} : aucun GPU activé n’a assez de VRAM"),
    ES("{0}: no hay ninguna GPU habilitada con suficiente VRAM"),
    PT("{0}: nenhuma GPU ativada tem VRAM suficiente"), IT("{0}: nessuna GPU abilitata ha VRAM sufficiente"),
    NL("{0}: geen ingeschakelde GPU met voldoende VRAM"), RU("{0}: нет включённых GPU с достаточным объёмом видеопамяти"),
    TR("{0}: yeterli VRAM’e sahip etkin GPU yok"));
SS_MSG(placement_gpu_policy,
    EN("{0}: placement rules exclude all suitable GPUs"), JA("{0}: 割り当てルールで条件に合う GPU がすべて対象外"),
    ZH_HANS("{0}：分配规则排除了所有符合条件的 GPU"), ZH_HANT("{0}：分配規則排除了所有符合條件的 GPU"),
    KO("{0}: 배정 규칙에 따라 조건에 맞는 GPU가 모두 제외됨"),
    DE("{0}: Zuweisungsregeln schließen alle geeigneten GPUs aus"),
    FR("{0} : les règles de répartition excluent tous les GPU adaptés"),
    ES("{0}: las reglas de asignación excluyen todas las GPU aptas"),
    PT("{0}: as regras de distribuição excluem todas as GPUs adequadas"),
    IT("{0}: le regole di assegnazione escludono tutte le GPU idonee"),
    NL("{0}: de toewijzingsregels sluiten alle geschikte GPU’s uit"),
    RU("{0}: правила распределения исключают все подходящие GPU"),
    TR("{0}: atama kuralları uygun GPU’ların tümünü dışlıyor"));
SS_MSG(placement_paused,
    EN("{0}: paused"), JA("{0}: 一時停止中"), ZH_HANS("{0}：已暂停"), ZH_HANT("{0}：已暫停"), KO("{0}: 일시 중지됨"),
    DE("{0}: pausiert"), FR("{0} : en pause"), ES("{0}: en pausa"), PT("{0}: em pausa"), IT("{0}: in pausa"),
    NL("{0}: gepauzeerd"), RU("{0}: работа приостановлена"), TR("{0}: duraklatıldı"));
SS_MSG(placement_offline,
    EN("{0}: offline"), JA("{0}: オフライン"), ZH_HANS("{0}：离线"), ZH_HANT("{0}：離線"), KO("{0}: 오프라인"),
    DE("{0}: offline"), FR("{0} : hors ligne"), ES("{0}: sin conexión"), PT("{0}: offline"), IT("{0}: offline"),
    NL("{0}: offline"), RU("{0}: не в сети"), TR("{0}: çevrimdışı"));

SS_MSG(placement_failed,
    EN("Cannot place {0}"), JA("{0} を割り当てられません"), ZH_HANS("无法分配 {0}"), ZH_HANT("無法分配 {0}"),
    KO("{0} 배정 불가"), DE("{0} kann nicht zugewiesen werden"), FR("Impossible d’affecter {0}"),
    ES("No se puede asignar {0}"), PT("Não foi possível atribuir {0}"), IT("Impossibile assegnare {0}"),
    NL("Kan {0} niet toewijzen"), RU("Не удалось назначить задачу {0}"), TR("{0} atanamıyor"));
SS_MSG(placement_unavailable,
    EN("Selected machines are offline or paused"),
    JA("選択したマシンはオフラインまたは一時停止中です"),
    ZH_HANS("所选计算机均已离线或暂停"), ZH_HANT("所選電腦均已離線或暫停"),
    KO("선택한 컴퓨터가 모두 오프라인이거나 일시 중지된 상태입니다"),
    DE("Die ausgewählten Rechner sind offline oder pausiert"),
    FR("Les machines sélectionnées sont hors ligne ou en pause"),
    ES("Los equipos seleccionados están sin conexión o en pausa"),
    PT("Os computadores selecionados estão offline ou em pausa"),
    IT("I computer selezionati sono offline o in pausa"),
    NL("De geselecteerde computers zijn offline of gepauzeerd"),
    RU("Выбранные компьютеры не в сети или их работа приостановлена"),
    TR("Seçilen bilgisayarlar çevrimdışı veya duraklatılmış durumda"));
SS_MSG(placement_mixed,
    EN("No single GPU model fits all runs. Allow different GPU models or change limits."),
    JA("すべての実行に対応できる単一の GPU モデルがありません。異なる GPU モデルを許可するか、制限を変更してください。"),
    ZH_HANS("没有一种 GPU 型号能满足所有运行要求。请允许不同型号的 GPU 或调整限制。"),
    ZH_HANT("沒有一種 GPU 型號能滿足所有執行需求。請允許不同型號的 GPU 或調整限制。"),
    KO("모든 실행에 맞는 단일 GPU 모델이 없습니다. 다른 GPU 모델을 허용하거나 제한을 변경하세요."),
    DE("Kein GPU-Modell eignet sich für alle Läufe. Verschiedene GPU-Modelle erlauben oder Grenzen ändern."),
    FR("Aucun modèle de GPU ne convient à toutes les exécutions. Autorisez différents modèles de GPU ou modifiez les limites."),
    ES("Ningún modelo de GPU sirve para todas las ejecuciones. Permite distintos modelos de GPU o cambia los límites."),
    PT("Nenhum modelo de GPU serve para todas as execuções. Permita modelos de GPU diferentes ou altere os limites."),
    IT("Nessun modello di GPU è adatto a tutte le esecuzioni. Consenti modelli di GPU diversi o modifica i limiti."),
    NL("Geen enkel GPU-model is geschikt voor alle uitvoeringen. Sta verschillende GPU-modellen toe of wijzig de limieten."),
    RU("Ни одна модель GPU не подходит для всех запусков. Разрешите разные модели GPU или измените ограничения."),
    TR("Tüm işlemlere uygun tek bir GPU modeli yok. Farklı GPU modellerine izin verin veya sınırları değiştirin."));

SS_MSG(warning,
    EN("Warning: {0}"), JA("警告: {0}"), ZH_HANS("警告：{0}"), ZH_HANT("警告：{0}"), KO("경고: {0}"),
    DE("Warnung: {0}"), FR("Attention : {0}"), ES("Advertencia: {0}"), PT("Aviso: {0}"), IT("Avviso: {0}"),
    NL("Waarschuwing: {0}"), RU("Внимание: {0}"), TR("Uyarı: {0}"));
SS_MSG(transfer,
    EN("Transfer: {0}"), JA("転送量: {0}"), ZH_HANS("传输量：{0}"), ZH_HANT("傳輸量：{0}"), KO("전송량: {0}"),
    DE("Übertragung: {0}"), FR("Transfert : {0}"), ES("Transferencia: {0}"), PT("Transferência: {0}"), IT("Trasferimento: {0}"),
    NL("Overdracht: {0}"), RU("Передано: {0}"), TR("Aktarım: {0}"));
SS_MSG(elapsed,
    EN("Elapsed: {0}"), JA("経過時間: {0}"), ZH_HANS("已用时间：{0}"), ZH_HANT("經過時間：{0}"), KO("경과 시간: {0}"),
    DE("Laufzeit: {0}"), FR("Temps écoulé : {0}"), ES("Tiempo transcurrido: {0}"), PT("Tempo decorrido: {0}"),
    IT("Tempo trascorso: {0}"), NL("Verstreken: {0}"), RU("Прошло: {0}"), TR("Geçen süre: {0}"));

SS_MSG(local,
    EN("This machine"), JA("このマシン"), ZH_HANS("本机"), ZH_HANT("本機"), KO("이 컴퓨터"), DE("Dieser Rechner"),
    FR("Cette machine"), ES("Este equipo"), PT("Este computador"), IT("Questo computer"), NL("Deze computer"), RU("Этот компьютер"), TR("Bu bilgisayar"));
SS_MSG(online,
    EN("Online"), JA("オンライン"), ZH_HANS("在线"), ZH_HANT("線上"), KO("온라인"), DE("Online"), FR("En ligne"),
    ES("En línea"), PT("Online"), IT("Online"), NL("Online"), RU("В сети"), TR("Çevrimiçi"));
SS_MSG(offline,
    EN("Offline"), JA("オフライン"), ZH_HANS("离线"), ZH_HANT("離線"), KO("오프라인"), DE("Offline"), FR("Hors ligne"),
    ES("Sin conexión"), PT("Offline"), IT("Offline"), NL("Offline"), RU("Не в сети"), TR("Çevrimdışı"));
SS_MSG(paired,
    EN("Paired"), JA("ペアリング済み"), ZH_HANS("已配对"), ZH_HANT("已配對"), KO("페어링됨"), DE("Gekoppelt"), FR("Associée"),
    ES("Vinculado"), PT("Emparelhado"), IT("Associato"), NL("Gekoppeld"), RU("Сопряжён"), TR("Eşleştirildi"));
SS_MSG(paused,
    EN("Paused"), JA("一時停止中"), ZH_HANS("已暂停"), ZH_HANT("已暫停"), KO("일시 중지됨"), DE("Pausiert"), FR("En pause"),
    ES("En pausa"), PT("Em pausa"), IT("In pausa"), NL("Gepauzeerd"), RU("Приостановлено"), TR("Duraklatıldı"));
SS_MSG(job,
    EN("Job: {0}"), JA("ジョブ: {0}"), ZH_HANS("作业：{0}"), ZH_HANT("工作：{0}"), KO("작업: {0}"), DE("Auftrag: {0}"), FR("Tâche : {0}"),
    ES("Trabajo: {0}"), PT("Tarefa: {0}"), IT("Lavoro: {0}"), NL("Taak: {0}"), RU("Задание: {0}"), TR("İş: {0}"));
SS_MSG(attempt,
    EN("Attempt: {0}"), JA("試行: {0}"), ZH_HANS("尝试次数：{0}"), ZH_HANT("嘗試次數：{0}"), KO("시도: {0}"), DE("Versuch: {0}"), FR("Essai : {0}"),
    ES("Intento: {0}"), PT("Tentativa: {0}"), IT("Tentativo: {0}"), NL("Poging: {0}"), RU("Попытка: {0}"), TR("Deneme: {0}"));
SS_MSG(pending,
    EN("Pending"), JA("待機中"), ZH_HANS("等待中"), ZH_HANT("等候中"), KO("대기 중"), DE("Ausstehend"), FR("En attente"), ES("Pendiente"),
    PT("Pendente"), IT("In attesa"), NL("In afwachting"), RU("В ожидании"), TR("Bekliyor"));
SS_MSG(active,
    EN("Running"), JA("実行中"), ZH_HANS("运行中"), ZH_HANT("執行中"), KO("실행 중"), DE("Läuft"), FR("En cours"), ES("En curso"),
    PT("Em execução"), IT("In esecuzione"), NL("Bezig"), RU("Выполняется"), TR("Çalışıyor"));
SS_MSG(stopping,
    EN("Stopping"), JA("停止中"), ZH_HANS("正在停止"), ZH_HANT("正在停止"), KO("중지 중"), DE("Wird angehalten"), FR("Arrêt en cours"),
    ES("Deteniendo"), PT("A parar"), IT("Arresto in corso"), NL("Wordt gestopt"), RU("Останавливается"), TR("Durduruluyor"));
SS_MSG(completed,
    EN("Completed"), JA("完了"), ZH_HANS("已完成"), ZH_HANT("已完成"), KO("완료됨"), DE("Abgeschlossen"), FR("Terminée"), ES("Completado"),
    PT("Concluída"), IT("Completato"), NL("Voltooid"), RU("Завершено"), TR("Tamamlandı"));
SS_MSG(stopped,
    EN("Stopped"), JA("停止済み"), ZH_HANS("已停止"), ZH_HANT("已停止"), KO("중지됨"), DE("Angehalten"), FR("Arrêtée"), ES("Detenido"),
    PT("Parada"), IT("Arrestato"), NL("Gestopt"), RU("Остановлено"), TR("Durduruldu"));
SS_MSG(failed,
    EN("Failed"), JA("失敗"), ZH_HANS("失败"), ZH_HANT("失敗"), KO("실패"), DE("Fehlgeschlagen"), FR("Échec"), ES("Fallido"),
    PT("Falhou"), IT("Non riuscito"), NL("Mislukt"), RU("Ошибка"), TR("Başarısız"));
SS_MSG(cancelled,
    EN("Cancelled"), JA("キャンセル済み"), ZH_HANS("已取消"), ZH_HANT("已取消"), KO("취소됨"), DE("Abgebrochen"), FR("Annulée"), ES("Cancelado"),
    PT("Cancelada"), IT("Annullato"), NL("Geannuleerd"), RU("Отменено"), TR("İptal edildi"));
SS_MSG(blocked,
    EN("Blocked"), JA("実行不可"), ZH_HANS("受阻"), ZH_HANT("受阻"), KO("차단됨"), DE("Blockiert"), FR("Bloquée"), ES("Bloqueado"),
    PT("Bloqueada"), IT("Bloccato"), NL("Geblokkeerd"), RU("Заблокировано"), TR("Engellendi"));
SS_MSG(done,
    EN("Done."), JA("完了しました。"), ZH_HANS("已完成。"), ZH_HANT("已完成。"), KO("완료했습니다."), DE("Erledigt."), FR("Terminé."),
    ES("Listo."), PT("Concluído."), IT("Fatto."), NL("Klaar."), RU("Готово."), TR("Tamamlandı."));

}  // namespace spirula::i18n::msg::cluster_cli

#include "i18n/EndCatalog.h"
