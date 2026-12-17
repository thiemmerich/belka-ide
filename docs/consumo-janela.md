# Consumo de CPU e memória da janela

Investigação do brief 193. Nenhuma correção foi feita: este documento só mede, aponta as causas e propõe o que cortar. Itens sem medição direta estão marcados como **hipótese**.

## Ambiente das medições

- Build Release de `dev` (commit `1a0fd6f`), em `build-rel/`, com `-DCMAKE_BUILD_TYPE=Release`.
- Servidor próprio (`belka-server`) com socket e dados em pasta temporária, pelo `BELKA_SOCKET_PATH`. O servidor e a janela de teste foram encerrados ao fim da medição; o servidor da máquina não foi tocado.
- Janela com `QT_QPA_PLATFORM=offscreen`: pintura por software, sem GPU. Os números absolutos podem diferir de uma janela real com GPU; as proporções entre cenários valem mais que os valores.
- Medição: delta de `utime + stime` em `/proc/<pid>/stat` durante 30 s, dividido pelo tempo (100 % = um núcleo).
- `perf` está instalado, mas `kernel.perf_event_paranoid = 4` impede a gravação sem root. `valgrind` não está instalado. Por isso a atribuição por função é por leitura de código, não por perfil.

## Medições

### Janela da pessoa (só leitura, `ps` e `/proc`)

| Medida | Resultado |
|---|---|
| `ps %CPU` (média desde o início, 33 min de execução) | 15 % |
| Amostra instantânea, 2 janelas de 30 s | 6 % e 3 % |
| RSS da janela | 144 MB |
| RSS do `belka-server` da máquina | 36 MB, `ps %CPU` médio 3,6 % |

O 14 % relatado é média desde o início do processo, não o uso atual. Em um instante de carga leve a janela estava entre 3 % e 6 %. O servidor também tem gasto contínuo (ver causa 4).

### Janela de teste (Release, offscreen, 8 terminais no servidor de teste)

| Cenário | CPU da janela | Observação |
|---|---|---|
| B. 8 terminais silenciosos | 0 % | Linha de base. |
| F. Terminal visível com 1 linha por segundo | 0 % | Saída pequena não custa nada. |
| C. 8 terminais, sem saída, só o título muda 2 vezes por segundo | 10 % a 11 % | 167 eventos `terminal.updated` em 10 s medidos no socket de eventos (cerca de 2 por segundo por terminal). |
| E. Terminal visível com 1 linha a cada 50 ms (cerca de 20 linhas por segundo), 7 silenciosos | 38 % a 43 % | Repetido em duas janelas novas: 38 %, 39 %, 41 %, 43 %. |

Só o terminal visível tem `belka-server attach` filho da janela (confirmado por `pgrep -P`). Os outros não são lidos pela janela enquanto a pessoa não os visita (ver causa 3).

### Memória

| Cenário | RSS da janela |
|---|---|
| Antes da saída | 74 MB |
| Depois de 6 000 linhas de 120 colunas, visível | 82 MB |
| Depois de 20 000 linhas de 120 colunas (o histórico satura em 5 000) | 83 MB |

Cada terminal visitado e com histórico cheio custa cerca de 8 MB a mais (medido em um terminal). Com oito terminais cheios, isso dá algo em torno de 60 MB; a estimativa para oito é **hipótese**, não medida.

## Causas

### 1. Repintura da tela inteira a cada quadro, com pintura por célula (principal, medido)

- Cada rolagem do libvterm chama `moverect`, que invalida a união da área de origem e de destino: `src/terminal/terminalwidget.cpp:898-902`. Como a rolagem acontece a cada linha nova, quase todo quadro vira repintura da tela inteira.
- `TerminalWidget::queue` agenda o processamento e `requestPaint` limita a um quadro a cada `kFrameMs = 16` ms (`src/terminal/terminalwidget.cpp:58`, `755-800`). Com saída contínua, a janela pinta cerca de 60 vezes por segundo.
- `paintRow` (`:693-714`) chama `paintCell` para cada célula, e `paintCell` (`:653-680`) faz `setClipRect`, `fillRect` e `drawText` por célula, sem agrupar trechos com o mesmo estilo. Uma tela de 120 x 40 são 4 800 chamadas de desenho por quadro.
- Evidência: 1 linha por segundo dá 0 %; 20 linhas por segundo dão cerca de 40 %. O custo acompanha a taxa de rolagem.

### 2. Cada `terminal.updated` refaz a janela inteira (medido por contagem, custo por hipótese de caminho)

- O servidor emite `terminal.updated` quando muda o título, o cwd, a permissão ou o estado do terminal: `src/server/serverstate.cpp:1310-1317` (`onTitleChanged`) e as outras emissões do mesmo arquivo. O título muda com o spinner do Claude Code, e a observação do servidor roda a cada 500 ms (`src/server/terminalsession.cpp:14`, `202-232`).
- No cliente, `BelkaBackend::handleEvent` trata `terminal.updated` e `terminal.status_changed` com `rebuildSnapshot()` e `emit snapshotChanged()` (`src/backend/belkabackend.cpp:773-821`). `rebuildSnapshot` converte o estado inteiro (`:833-835`).
- Cada `snapshotChanged` dispara:
  - `MainWindow::onSnapshotChanged` (`src/app/mainwindow.cpp:403-417`): atualiza console, quadro e atividades, a barra do topo, `syncAgentWorktrees`, `scanWorktrees` e os controles do space.
  - `ConsoleView::setSnapshot` (`src/app/consoleview.cpp:1917-1925`): `dropVanishedViews` e `refresh()`. `syncTree` e `rebuildTabs` têm guarda por chave, mas `showCurrent` roda sempre.
  - `ActivityView::setSnapshot` (`src/app/activityview.cpp:667-674`): `rebuild()` sem guarda.
  - `BoardView::setSnapshot` (`src/app/boardview.cpp:761-768`): `rebuildBoardBox()` (limpa e recria o seletor) e `rebuildItems()`.
  - `SettingsView::refreshAgents` (`src/app/settingsview.cpp:714` e `863-900`): apaga e recria as linhas de agente, com `QLabel`, `QPushButton` e `setStyleSheet` por linha, mesmo com a tela de Configurações escondida.
- Medido: 8 terminais com título mudando dão 10 % a 11 % sem saída nenhuma. O custo por evento é de alguns milissegundos e a atribuição entre as partes acima é **hipótese**, porque o perfil não pôde ser gravado.

### 3. Terminal visitado continua vivo quando fica oculto (hipótese)

- `ConsoleView::agentView` cria o terminal só na primeira visita (`src/app/consoleview.cpp:1425-1441`) e guarda o widget em `agentViews`. Ele só sai com `retire` quando o agente some ou morre (`:1576-1590`, `1602`).
- Um terminal visitado mantém o `Pty`, a leitura do mestre (`src/terminal/pty.cpp:228-231`), o `vterm` parseando cada byte (`terminalwidget.cpp:1013-1019`, `processPending`) e os quadros agendados. A repintura de widget oculto é descartada pelo Qt, mas o parse e os desenhos de dano continuam.
- Não medido: não foi possível trocar de terminal na janela de teste sem interface. Só o primeiro terminal foi anexado. A pergunta é se a pessoa, com 8 terminais já visitados, paga o parse de todos: o código indica que sim.

### 4. Servidor: observação a cada 500 ms por terminal (fora da janela, mas no mesmo consumo)

- `TerminalSession::observe` roda a cada 500 ms por terminal (`src/server/terminalsession.cpp:14`, `202-232`) e chama `foregroundProcessName` e `foregroundCwd`, que leem `/proc`, além de analisar a tela do agente.
- O `belka-server` da máquina usa 3,6 % em média. Não é o alvo do brief, mas é consumo do mesmo produto.

### 5. Memória do histórico (medido)

- `sb_pushline` guarda cada linha do histórico como vetor de `VTermScreenCell` (`src/terminal/terminalwidget.cpp:937-950`), até `kMaxScrollback = 5 000` linhas (`:56`).
- Uma linha de 120 colunas cheia custa vários bytes por célula. Medido: cerca de 8 MB por terminal no teto.

### 6. Varredura de Git e polling (sem custo relevante)

- `scanWorktrees` roda a cada 15 s (`src/app/mainwindow.cpp:62`, `201-204`) e só dispara `git` quando as chaves mudam ou a aba Git está aberta (`:476`). Varredura em `QtConcurrent` (`src/git/worktreescanner.cpp:166-174`).
- O polling da aba Git só roda quando a aba está visível, com intervalo adaptativo de 5 s a 30 s (`src/app/gittoolview.cpp:98-105`, `2097-2111`). Não é causa.

## Correções propostas

Ordem de ganho por esforço. P = pequeno (até meio dia), M = médio (até alguns dias), G = grande.

1. **P. Não repetir o trabalho de título.** Coalescer `snapshotChanged` em um `QTimer` de um disparo (por exemplo 100 ms) no `BelkaBackend`, e no servidor limitar o `terminal.updated` de mudança só de título a uma vez por segundo. Ganho esperado: a fatia de 10 % do cenário C, e o custo cai para quase zero com título estável. Ganho: **hipótese** até medir de novo.
2. **P. Refresh só quando visível.** `SettingsView::refreshAgents` só roda com a tela visível ou quando a lista de agentes muda de fato (comparar a lista antes de recriar). Também: `ActivityView::setSnapshot` e `BoardView::setSnapshot` com diferença do snapshot antes de reconstruir.
3. **M. Pintura por trecho.** Em `paintRow`, agrupar células consecutivas com o mesmo estilo em um único `drawText` e um único `fillRect`, e trocar o `setClipRect` por célula por um clip de linha. Ganho esperado: a maior parte do cenário E, que é 38 % a 43 %. Medir de novo.
4. **M. Dano de rolagem real.** Em `moverect`, invalidar só as linhas que de fato mudaram (ou usar `scroll` do painter com o conteúdo deslocado), em vez da união de origem e destino. Mesmo alvo do item 3.
5. **M. Snapshot por diferença.** Trocar `rebuildSnapshot` e a emissão por um diff do estado, emitindo `snapshotChanged` só quando algo visível muda (título não conta). Junto com o item 1, é a parte estrutural da causa 2.
6. **M. Servidor: observar com menos frequência.** `observe` a cada 500 ms só para estado e agente; `foregroundProcessName` e `foregroundCwd` a cada 2 s a 5 s, e emitir título e cwd com limite (ver item 1).
7. **G. Terminal oculto em espera.** Ao esconder um terminal visitado, parar de ler o `Pty` ou só guardar bytes sem parse, e sincronizar ao mostrar de novo; ou liberar o widget de terminais ociosos há muito tempo, reabrindo com `attach` na próxima visita. Ganho depende de como a pessoa usa os terminais: **hipótese** até medir com troca de abas.
8. **G. Histórico mais leve.** Guardar o histórico como texto com atributos compactados em vez de `VTermScreenCell` por célula, ou reduzir `kMaxScrollback` com aviso. Ganho de memória de cerca de 8 MB por terminal cheio; esforço alto por causa do scroll e da seleção, que leem o histórico.

## O que ficou de fora

- Perfil por função (`perf`/`callgrind`): bloqueado pela configuração de `perf_event_paranoid` e sem `valgrind`. Para fechar a atribuição da causa 2, vale rodar `perf` com permissão ou um `valgrind --tool=callgrind` num cenário curto.
- Troca de abas entre terminais na janela de teste: sem interface automatizada, não foi medida (causa 3 fica como hipótese).
- Build Debug: foi compilado (`scripts/build.sh --debug`), mas não medido, porque o alvo é o Release.
