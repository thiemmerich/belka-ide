# Protocolo do `belka-server`

Versão 1, de 16/12/2026. Contrato da fase A da V2 (`plano-v2.md`). Mudança aqui exige mudar os dois lados e os testes no mesmo commit.

## Socket

- Unix socket em `$XDG_RUNTIME_DIR/belka/belka.sock`; sem `XDG_RUNTIME_DIR`, `~/.local/state/belka/belka.sock`; no macOS, `~/Library/Application Support/belka/belka.sock`. A variável `BELKA_SOCKET_PATH` sobrepõe tudo (testes usam uma pasta temporária).
- Pasta criada com permissão `0700`. Só o próprio usuário conecta.
- Trava de instância única: `belka.lock` na mesma pasta (`QLockFile`).

## Dois modos de conexão

Toda conexão começa em **modo controle**. Uma conexão vira **modo terminal** depois de um `terminal.attach` bem-sucedido e não volta.

### Modo controle

- Cada mensagem é um objeto JSON numa linha terminada em `\n` (UTF-8, sem `\n` dentro).
- Requisição: `{"id": 7, "method": "space.create", "params": {...}}`. O `id` é inteiro escolhido pelo cliente.
- Resposta: `{"id": 7, "result": {...}}` ou `{"id": 7, "error": {"code": "not_found", "key": "terminal_not_found", "message": "terminal not found"}}`.
- Evento (só depois de `events.subscribe`): `{"event": "terminal.status_changed", "data": {...}}`, sem `id`.
- A conexão fica aberta; várias requisições podem estar em andamento (respostas podem chegar fora de ordem).

### Modo terminal

- Depois da resposta de `terminal.attach`, a conexão passa a carregar **bytes crus**: o que o servidor manda é saída do terminal; o que o cliente manda é entrada (teclado, colar).
- O primeiro bloco que o servidor manda é o **redesenho** (ver *Redesenho*), depois o fluxo ao vivo.
- Redimensionar vai por outra conexão em modo controle (`terminal.resize`).
- Fechar a conexão desanexa; o terminal continua vivo.

## Códigos de erro

`bad_request`, `not_found`, `forbidden`, `conflict` (PR já acompanhado no space), `agent_blocked` (prompt para agente bloqueado, decisão 4), `agent_busy`, `already_exists`, `spawn_failed`, `internal`. O `code` é grosso e não muda: clientes comparam com ele.

O campo `key` (acrescentado em 17/12/2026, mudança compatível) identifica a falha de forma estável e específica. Quem traduz o erro usa o `key`; o `message` é texto técnico em inglês, fixo, sem tradução, e serve de alternativa quando o `key` não é conhecido. Um cliente antigo ignora o campo novo.

Valores de `key` (cada um tem um `message` fixo em inglês; `%1` é o argumento):

| Grupo | `key` |
|---|---|
| Space | `space_name_empty`, `space_folder_missing`, `space_not_found` |
| Terminal | `terminal_not_found`, `terminal_name_empty`, `terminal_folder_missing`, `terminal_spawn_failed`, `terminal_still_running`, `terminal_not_running`, `terminal_not_agent`, `terminal_without_agent_session`, `terminal_without_agent_command`, `terminal_busy`, `invalid_terminal_size`, `invalid_status` |
| Agente | `agent_waiting_confirmation` (`agent_blocked`), `agent_working` (`agent_busy`), `agent_already_running`, `agent_already_starting`, `agent_not_running`, `agent_stop_before_forget`, `command_empty`, `command_not_known_agent`, `command_shell_characters` |
| Quadro e post-its | `board_not_found`, `note_not_found`, `note_not_queued`, `done_note_not_found`, `note_title_empty`, `note_color_unknown` (`%1`), `note_locked`, `undo_expired` |
| Atividades | `activity_not_found`, `activity_text_empty` |
| PRs | `invalid_pr_ref`, `already_tracked`, `pull_request_not_found` |
| Worktree | `worktree_path_not_absolute`, `worktree_not_git`, `worktree_not_set` |
| Permissão | `manager_only`, `manager_not_own_terminal`, `outside_space`, `outside_board`, `outside_activities`, `not_own_terminal`, `window_only`, `connection_already_identified`, `invalid_token` |
| Protocolo | `invalid_json`, `unknown_method` (`%1`, nome do método) |
| Interno | `id_generation_failed`, `database_write_failed`, `server_already_running` |

Os `key` de permissão (`outside_space`, `window_only` etc.) acompanham o `code` `forbidden`. O `unknown_method` acompanha o `code` `bad_request`: a janela o usa para avisar que o servidor está desatualizado.

## Tipos

```json
Space    { "id": "s1", "name": "demo-app", "cwd": "/home/user/src/demo-app", "order": 0 }
Terminal { "id": "t3", "spaceId": "s1", "name": "claude", "cwd": "/home/user/src/demo-app",
           "foregroundCwd": "/home/user/src/demo-app/sub" | null,
           "cols": 120, "rows": 40, "alive": true, "exitCode": null,
           "agent": "claude" | null, "status": "idle" | "working" | "blocked" | "done" | "unknown",
           "blockedReason": "" | "permission" | "trust",
           "agentSession": "uuid" | null, "title": "texto da janela do terminal", "order": 0,
           "canWriteGeneral": false, "mcpConnected": false, "manager": false }
```

- Ids são gerados pelo servidor (`s<n>`, `t<n>`) e nunca reaproveitados, mesmo depois de reiniciar (o contador fica no banco).
- `agent` é `null` em terminal de shell; vira `"claude"` quando a detecção acha o Claude Code em primeiro plano.
- `status` é `"unknown"` quando `agent` é `null`.
- `blockedReason` diz por que o agente está `blocked` pela tela: `"permission"` é o diálogo de permissão (só a pessoa responde, na janela do terminal); `"trust"` é a pergunta do Claude Code sobre confiar na pasta, que a janela pode responder com o botão Confiar. O diálogo visto na tela vale mais que o status informado por hook. Vazio em qualquer outro status. Muda sem trocar o `status`: nesse caso sai `terminal.updated`.
- `foregroundCwd` é a pasta atual do processo em primeiro plano (muda com `cd`); `cwd` é a pasta em que o terminal foi criado. A janela usa `foregroundCwd` quando houver.
- `alive: false` quando o processo do terminal terminou (fica na lista até ser fechado, com `exitCode`).

## Métodos

| Método | params | result |
|---|---|---|
| `server.info` | — | `{ "version": "0.2.0", "protocol": 1, "pid": 1234, "executable": "/caminho/belka-server", "startedAt": "2026-12-16T12:00:00.000Z" }`; `startedAt` é o instante em UTC em que o servidor subiu. A janela compara com o binário ao lado dela e avisa (sem reiniciar) quando o servidor é mais antigo |
| `server.shutdown` | — | `{}`; encerra todos os terminais e o servidor |
| `state.snapshot` | — | `{ "spaces": [Space], "terminals": [Terminal] }` |
| `events.subscribe` | — | `{}`; a partir daí a conexão recebe eventos |
| `space.create` | `{ "name", "cwd" }` | `Space` |
| `space.rename` | `{ "spaceId", "name" }` | `Space` |
| `space.configure` | `{ "spaceId", "worktreePatterns": [string], "cwd"? }` | `Space`; só a janela; sem `cwd`, a pasta não muda; com `cwd`, precisa ser o caminho absoluto de uma pasta existente (`space_folder_missing`, e nada é gravado), validado só quando a pasta muda; os terminais existentes mantêm a pasta deles |
| `space.close` | `{ "spaceId" }` | `{}`; encerra os terminais dele e apaga os post-its do quadro dele |
| `terminal.create` | `{ "spaceId", "name"?, "cwd"?, "command"?: ["claude"], "cols"?: 120, "rows"?: 40 }` | `Terminal`; o terminal sempre roda o shell do usuário (`$SHELL`); com `command`, a linha é digitada nesse shell interativo logo depois de subir, e o programa sai de volta ao prompt; sem `cwd`, a do space; conexão identificada sem `command` usa `["claude"]`; só a janela e o manager do space (ver *Manager do space*) |
| `terminal.rename` | `{ "terminalId", "name" }` | `Terminal` |
| `terminal.close` | `{ "terminalId" }` | `{}`; manda SIGHUP ao processo e remove |
| `terminal.resize` | `{ "terminalId", "cols", "rows" }` | `{}` |
| `terminal.attach` | `{ "terminalId" }` | `{ "terminal": Terminal }`; a conexão vira modo terminal |
| `terminal.restart` | `{ "terminalId", "resume"?: false, "cols", "rows" }` | `Terminal`; reabre um terminal com `alive: false` no mesmo id, com o mesmo comando digitado num shell interativo novo; com `resume` e `agentSession`, digita `claude --resume <sessão>` |
| `terminal.read` | `{ "terminalId", "lines"?: 50 }` | `{ "text": "..." }`; texto da tela, sem cor |
| `agent.prompt` | `{ "terminalId", "text" }` | `{}`; escreve o texto e, 150 ms depois, o Enter numa escrita separada; prompts seguidos ao mesmo terminal entram em fila, um de cada vez, e a fila é descartada se o terminal fechar ou o agente ficar bloqueado; `agent_blocked` se o status for `blocked`; `bad_request` se não for agente |
| `agent.report` | `{ "terminalId", "status", "agentSession"? }` | `{}`; usado pelos hooks (ver *Hooks*) |
| `agent.forgetCommand` | `{ "terminalId" }` | `Terminal`; só a janela (não vai ao MCP); esquece o comando de agente do terminal, que volta a shell comum; `bad_request` se há agente rodando |
| `agent.start` | `{ "terminalId", "command"? }` | `Terminal`; só o manager do space (ver *Manager do space*); com `command` (texto, como `claude --model haiku`), o primeiro argumento tem de ser um agente conhecido (a mesma tabela do detector) e não pode ter metacaracteres de shell (`;`, `&`, `\|`, `` ` ``, `$(`, `>`, `<`, quebra de linha, aspas, barra invertida), senão `bad_request`; o comando é gravado no terminal e digitado no shell; terminal vivo sem agente: digita o `command` gravado; terminal parado: `terminal.restart`, com `resume` se houver `agentSession` e nenhum `command` novo; `bad_request` se já há agente rodando, se o terminal não tem comando de agente, ou se outro programa está em primeiro plano (`há outro programa rodando nesse terminal`; só o shell do terminal pode receber o comando) ou se o comando de abertura do terminal ainda não foi digitado (`o agente já está sendo ligado`) |
| `agent.stop` | `{ "terminalId" }` | `{}`; só o manager do space; digita `/exit` e Enter; `agent_busy` se `working`, `agent_blocked` se `blocked`; `bad_request` sem agente rodando, ou se o primeiro plano não é o agente detectado (`há outro programa rodando nesse terminal`) |
| `agent.clear` | `{ "terminalId" }` | `{}`; só o manager do space; digita `/clear` e Enter; mesmas recusas do `agent.stop`, inclusive o primeiro plano |
| `terminal.setPermissions` | `{ "terminalId", "canWriteGeneral" }` | `Terminal`; só a janela; grava a permissão do quadro Geral (ver *Post-its*) |
| `terminal.setManager` | `{ "terminalId", "manager" }` | `Terminal`; só a janela; marca ou desmarca o manager do space (um por space: marcar um desmarca o anterior) |
| `note.list` | `{ "boardId" }` | `{ "notes": [Note] }`; só os abertos (sem `doneAt`) |
| `note.listDone` | `{ "boardId" }` | `{ "notes": [Note] }`; só os concluídos, do mais recente para o mais antigo |
| `note.create` | `{ "boardId", "title", "body"?, "color"?, "tags"?, "assignee"?, "links"?, "x"?, "y"? }` | `Note` |
| `note.update` | `{ "noteId", ...campos presentes }`; `locked` só a janela | `Note` |
| `note.move` | `{ "noteId", "x", "y" }` | `Note` |
| `note.done` | `{ "noteId" }` | `{ "undoToken" }`; tira o post-it do quadro e grava `doneAt`/`doneBy` (a linha fica) |
| `note.reopen` | `{ "noteId" }` | `Note`; só num concluído: limpa `doneAt`/`doneBy` e volta para as Ideias, fora da fila |
| `note.undo` | `{ "undoToken" }` | `Note`; reabre o mesmo id, até 10 s depois do `note.done`, fora da fila |
| `note.enqueue` | `{ "noteId" }` | `{ "notes": [Note] }`; só a janela; ver *Fila* |
| `note.reorder` | `{ "noteId", "position" }` | `{ "notes": [Note] }`; só a janela; ver *Fila* |
| `note.dequeue` | `{ "noteId", "x", "y" }` | `{ "notes": [Note] }`; só a janela; ver *Fila* |

## Eventos

| Evento | data |
|---|---|
| `space.created`, `space.updated` | `Space` |
| `space.closed` | `{ "spaceId" }` |
| `terminal.created`, `terminal.updated` | `Terminal` (nome, título, agente, `alive`, `exitCode`). Mudança só de título ou cwd sai no máximo 1 vez por segundo por terminal, com a última mudança no fim da janela; mudança de estado do agente não tem esse limite. |
| `terminal.closed` | `{ "terminalId", "spaceId" }` |
| `terminal.status_changed` | `{ "terminalId", "status", "agent" }` |
| `note.created`, `note.updated` | `Note` (também o `note.created` do desfazer) |
| `note.done` | `{ "noteId", "boardId", "title", "byTerminalId" }`; `byTerminalId` vazio quando foi a janela. Para agente identificado, sem `title` se o post-it está trancado |
| `note.changed` | `Note`; um por post-it cuja posição na fila mudou (ver *Fila*) |
| `worktree.changed` | `{ "spaceId" }`; ver *Worktrees dos agentes* |

O cliente faz um `state.snapshot` ao conectar e depois aplica os eventos.

## Redesenho

Ao anexar, o servidor manda bytes que, aplicados num terminal limpo do mesmo tamanho, reproduzem a tela atual:

1. Tela principal: `ESC[?1049h ESC[?1049l` (o `?1049l` sozinho, num terminal que já está na principal, apaga o fundo com a cor padrão errada); tela alternativa: `ESC[?1049h`. Depois `ESC[H ESC[2J`.
2. As últimas até 1000 linhas do scrollback, depois as linhas da tela, cada célula com SGR de cor (256 cores ou RGB) e atributos (negrito, itálico, sublinhado, inverso) só quando mudam; `\r\n` entre linhas.
3. Posição do cursor (`ESC[<row>;<col>H`), visibilidade (`ESC[?25h`/`l`) e modos que o programa ativou e que importam para a janela: teclado de aplicação (`ESC[?1h`), colar entre colchetes (`ESC[?2004h`), relato de mouse (`ESC[?1000h`/`1002h`/`1006h`).

Depois de cada `terminal.resize`, o servidor manda o mesmo redesenho a todos os clientes anexados, no tamanho novo. Sem isso, a janela fica com a tela antiga, na grade antiga, e o que o programa desenha depois cai no lugar errado.

## Pastas de worktree do space

A janela não descobre mais worktrees sozinha: a aba Git lista só as worktrees que os agentes informam pelo `set_worktree` (ver *Worktrees dos agentes* e `docs/plano-worktree-mcp.md`). `Space.worktreePatterns` continua guardado no servidor e editável pelo `space.configure` e pela tela de configuração do space, mas hoje não é usado para listar worktrees.

## Escopo por space

Decidido em 16/12/2026: um agente só fala com agentes do próprio space. É uma barreira contra erro e contra instrução maliciosa lida pelo agente (um agente comprometido num projeto não alcança os de outro), não uma segurança contra processos do mesmo usuário.

- Cada terminal recebe no ambiente `BELKA_TERMINAL_TOKEN`, um segredo aleatório (32 bytes, hex) gerado pelo servidor ao iniciar o processo e guardado só em memória.
- Uma conexão de controle pode mandar `session.identify` `{ "token" }` (resposta `{ "terminalId", "spaceId" }`; token inválido → `forbidden`). A partir daí a conexão fica **restrita ao space desse terminal**:
  - `state.snapshot` e os eventos só trazem o próprio space e os terminais dele;
  - `terminal.read`, `terminal.attach`, `terminal.resize`, `agent.prompt` e `terminal.rename` em terminal de outro space → `forbidden`;
  - `space.*`, `terminal.create`, `terminal.close`, `terminal.restart` e `server.shutdown` → `forbidden` (criar, fechar e encerrar é da pessoa, pela janela);
  - `agent.report` só vale para o próprio terminal.
  - `terminal.create`, `agent.start`, `agent.stop` e `agent.clear` só o manager do space pode usar (ver *Manager do space*); para os outros, `forbidden`.
- Conexão sem `session.identify` (a janela) tem acesso total.
- `session.identify` aceita `client` opcional: `"mcp"` (o `belka-mcp`), `"report"` (o `belka-server report`) ou `"ctl"`; ausente = desconhecido.
- `belka-server report` manda `session.identify` com `BELKA_TERMINAL_TOKEN` (e `client: "report"`) antes do `agent.report`.
- `mcpConnected` do `Terminal` (só em memória, não vai ao banco): `true` enquanto houver ao menos uma conexão identificada com `client: "mcp"` daquele terminal. Ao abrir a primeira, e ao fechar a última, o servidor emite `terminal.updated`. `report` e `ctl` não contam. Serve para a Belka saber se o agente já está ligado ao MCP (ver *Configurar MCP pelo agente*).
- Exceção futura, se precisar: opção por space "pode falar com: X", desligada por padrão.
- O MCP da V3 segue a mesma regra.

## Agentes do space (MCP)

Decidido em 17/12/2026 (brief 177): o `belka-mcp` ensina a coordenação. As instructions do `initialize` trazem as regras (post-its, atividades, worktrees, reporte entre sessões, limites e workers sem memória), e a pessoa não precisa de nada no CLAUDE.md. O BELKA.md do autor deixa de ser necessário.

Os textos que o MCP devolve ao agente (instructions, descrições das ferramentas, respostas e recusas) são em inglês fixo, independentes do idioma da janela (`docs/plano-i18n.md`, seção 4). As linhas usam `queue: N`, `assignee`, `author`, `current`, `alive`, `stopped` e `N min ago`. Os valores de estado (`ocioso`, `trabalhando`, `bloqueado`, `concluído`, `desconhecido`) não mudam. Agentes já abertos só leem as instructions novas na próxima sessão.

- `list_agents`: `state.snapshot`, filtrado pelo space da conexão. Uma linha por terminal: `[id] nome · estado · agente · alive ou stopped`, com `(you)` no próprio. Sem a tela. As ferramentas que miram um agente aceitam o nome ou o id; nome repetido no space é recusado e pede o id. O `cwd` do `open_agent` é resolvido contra a pasta do agente, como no `set_worktree`.
- `read_agent {name, lines?: 30}`: `terminal.read` com `lines` limitado a 200. O nome é resolvido só entre os terminais do próprio space.
- `prompt_agent {name, text}`: `agent.prompt`. `agent_blocked` vira a frase "The agent is in a permission dialog: the person answers it.".
- Nome inexistente ou de outro space: "Agent not found in this space: <nome>", sem revelar outros spaces e sem chamar o servidor para ler ou digitar.
- `open_agent {name, cwd?, command?}`: `terminal.create` no próprio space, com `command` padrão `["claude"]`. Só o manager; nome repetido no space é recusado antes de chamar o servidor.
- `start_agent {name, command?}`, `stop_agent {name}`, `clear_agent {name}`: `agent.start` (com `command` se informado), `agent.stop` e `agent.clear`. Só o manager. O `command` é um comando de agente conhecido para ligar um terminal de shell; comando arbitrário no shell continua fora do alcance do manager. `agent_busy` vira "The agent is working: wait for it to finish."
- `list_agents` marca `(manager)` no terminal manager do space.

## Manager do space

Decidido em 16/12/2026 (brief 181). Um terminal por space pode ser o manager: quem coordena os agentes desse space. A pessoa marca pela janela (menu de contexto do agente, "Marcar como manager do space"); o MCP não marca nem desmarca.

- Só a janela grava o papel: `terminal.setManager`. Marcar um terminal desmarca o manager anterior do space. Fica no banco (`terminals.is_manager`) e vai no `Terminal` como `manager`.
- Com o papel, a conexão identificada desse terminal pode, só no próprio space: `terminal.create`, `agent.start`, `agent.stop` e `agent.clear`. Ela não mexe no próprio terminal com `agent.*` (recusa `forbidden`).
- O que continua só da janela: `terminal.close`, `terminal.restart`, `space.*`, `server.shutdown`, o quadro Geral e o próprio `terminal.setManager`.
- Desligar (`agent.stop`) só com agente ocioso (`agent_busy` se trabalhando, `agent_blocked` num diálogo). Limpar (`agent.clear`) segue a mesma regra.
- Flags que desligam os pedidos de permissão do agente (`--dangerously-skip-permissions`, `--permission-mode bypassPermissions`, `--yolo` e as das outras CLIs conhecidas, lista em `bypassFlagIn`) são recusadas com `forbidden`, chave `command_bypass_flag`, em `terminal.create` e `agent.start` vindos de conexão identificada. A janela não é identificada e pode usá-las; um comando salvo no terminal também não é conferido de novo.
- Nenhum comando é digitado com outro programa em primeiro plano (um editor, um `cat`, um `sh -c` de outra tarefa): o primeiro plano é lido como no detector de agentes (`tcgetpgrp` do pty). `agent.start` exige o próprio shell em primeiro plano; `agent.stop` e `agent.clear` exigem o agente detectado em primeiro plano. A pessoa pede; o manager não desliga nada por conta própria.
- Nenhum terminal marcado: as quatro rotas dão `forbidden` para todos. Quem precisa da ação pede à pessoa.

## Post-its

Decidido em 16/12/2026 (ver `plano-v3.md`). Um quadro por space, mais o quadro `general` (id fixo `"general"`).

```json
Note { "id": "n1", "boardId": "s1" | "general", "title": "texto", "body": "",
       "color": "yellow" | "blue" | "green" | "pink" | "gray", "tags": ["feature"],
       "author": "user" | "t3", "assignee": null | "t3", "links": ["docs/plano-v3.md"],
       "x": 0, "y": 0, "createdAt": "2026-12-16T10:00:00.000Z", "updatedAt": "...",
       "doneAt": null | "2026-12-16T12:00:00.000Z", "doneBy": null | "user" | "t3", "locked": false }
```

- Ids `n<n>`, contador no `meta`, como os outros. Datas ISO 8601 em UTC.
- `author` é `user` quando a janela cria, e o id do terminal quando a conexão está identificada.
- `title` não pode ficar vazio (`bad_request`); cor fora da paleta é `bad_request`; `boardId` que não é space nem `general` é `not_found`.
- `note.create` sem `x` ou sem `y` recebe a primeira vaga livre do quadro: grade de 6 colunas por 50 linhas, margem 24, passo de 240 por 180 (cartão 220×160 mais folga 20), varrendo linha a linha. Vaga ocupada é a que cruza o retângulo de algum post-it do mesmo quadro; sem vaga livre, usa (24, 24). `x` e `y` enviados explicitamente, inclusive 0, são respeitados.
- `note.done` não apaga o post-it: grava `doneAt` (hora do envio) e `doneBy` (`user` quando foi a janela, o id do terminal quando foi um agente). Além disso guarda uma cópia em memória por 10 s sob `undoToken` (aleatório). Depois disso, ou com token desconhecido, `note.undo` responde `not_found`. `note.done` num post-it já concluído responde `not_found`.
- `note.list`, `note.enqueue`, `note.reorder` e `note.dequeue` ignoram os concluídos (o `state.snapshot` não traz post-its). `note.listDone` mostra só eles.
- `note.reopen` responde `not_found` quando o post-it não existe ou não está concluído.
- Banco antigo: a coluna `doneAt` (`done_at`) e `doneBy` (`done_by`) entram por `ALTER TABLE` no primeiro arranque, sem perder linhas; as que já existem ficam abertas.
- Reinício mantém os post-its e os concluídos (tabela `notes`).

### Post-it trancado

Decidido em 22/12/2026 (brief 281). A pessoa tranca um post-it pela janela (`note.update` com `locked`, só a janela; agente recebe `forbidden`/`window_only`). Campo `locked` (`locked` na coluna, padrão 0; banco antigo entra destrancado).

- Para conexão identificada (agente), um post-it trancado sai só como `{ "id", "boardId", "x", "y", "queuePosition", "locked": true }`: sem título, corpo, cor, tags, responsável, links, autor nem datas. Vale em respostas e em eventos `note.*`; `note.done` trancado sai sem `title`.
- Agente não lê, não altera, não conclui, não reabre, não desfaz nem move um post-it trancado: responde `note_locked`. Também não usa `note.list` com `tag` para achar um trancado.
- A janela vê tudo como antes.
- Limite: não é proteção contra quem lê o arquivo do banco ou se conecta sem token. Não guarde senha ou segredo num post-it.

Escopo, para conexão identificada: `note.list`, `note.listDone`, `note.create`, `note.update`, `note.move`, `note.done`, `note.reopen` e `note.undo` só valem para o próprio space. O `general` só vale com `canWriteGeneral` do terminal. Outro quadro → `forbidden`. Eventos `note.*` seguem a mesma regra pelo `boardId`. `terminal.setPermissions` é só da janela (identificada → `forbidden`).

## Fila

Decidido em 16/12/2026 (ver `plano-fila.md`). Cada quadro tem a fila de implantação em `Note.queuePosition`: 0 fora da fila, 1..N na fila, sem buracos. Coluna `queue_position` (padrão 0) na tabela `notes`; o esquema foi para a versão 2, e a migração de uma base na versão 1 deixa os post-its antigos com 0.

| Método | Parâmetros | Resposta |
|---|---|---|
| `note.enqueue` | `{ "noteId" }` | `{ "notes": [Note] }`: coloca no fim (N+1); já na fila: nada muda, `notes` vazio |
| `note.reorder` | `{ "noteId", "position" }` | `{ "notes": [Note] }`: move para `position` (1..N, limitado), deslocando os outros; post-it fora da fila → `bad_request` |
| `note.dequeue` | `{ "noteId", "x", "y" }` | `{ "notes": [Note] }`: `queuePosition` 0, nova posição no mural, os seguintes sobem |

- `notes` traz só os post-its do quadro cujas posições mudaram. Cada um também sai como `note.changed`.
- `note.done` de um priorizado compacta a fila (os seguintes sobem) e emite `note.changed` para cada um que mudou. `note.undo` devolve o post-it às Ideias (`queuePosition` 0).
- Os três métodos rodam numa transação: a fila fica sempre 1..N.
- Conexão identificada (agente): `note.enqueue`, `note.reorder` e `note.dequeue` → `forbidden`. `note.update` ignora `queuePosition`.
- `note.list` devolve todos os post-its com `queuePosition`.

## Atividades

Lista de atividades de cada agente (ferramenta Atividade). Persistem no servidor e sobrevivem à janela.

| Método | Parâmetros | Resposta |
|---|---|---|
| `activity.list` | `{ "spaceId" }` | `{ "activities": [Activity] }`, por data de criação; conexão identificada recebe só as do próprio terminal |
| `activity.create` | `{ "terminalId", "text", "current"? }` | `Activity`; `current: true` desmarca as outras do terminal |
| `activity.start` | `{ "activityId" }` | `Activity`; marca como atual e desmarca as outras do mesmo terminal |
| `activity.done` | `{ "activityId" }` | `{ "undoToken" }`; remove |
| `activity.undo` | `{ "undoToken" }` | `Activity`; volta a que foi concluída, com o mesmo id |
| `activity.delete` | `{ "activityId" }` | `{}`; remove sem desfazer (o ✕ da tela) |

Eventos: `activity.changed` com `Activity` (criação, início, desfazer e desmarcação); `activity.removed` com `{ "activityId", "terminalId", "text", "byTerminalId" }`, em que `byTerminalId` vem vazio quando foi a janela.

```
Activity { "id": "a1", "terminalId": "t1", "spaceId": "s1", "text": "texto", "author": "t1" | "user",
           "current": false, "createdAt": "ISO", "updatedAt": "ISO" }
```

- Ids no formato `a1`, `a2`…
- `activity.done` guarda uma cópia em memória por 10 s sob `undoToken`, como o `note.done`. Depois disso, `activity.undo` responde `not_found`.
- Escopo, para conexão identificada: só o próprio terminal. Outro `terminalId` em `activity.create`, ou atividade de outro terminal em `start`, `done`, `delete` ou `undo` → `forbidden`; `activity.list` de outro space → `forbidden`. Eventos `activity.*` chegam só ao terminal dono. A janela tem acesso total; `author` é o terminal identificado ou `user`.
- `terminal.close` apaga as atividades do terminal (sem evento próprio; o `terminal.closed` já avisa). `space.close` apaga as do space.

## PRs

Pull requests acompanhados por space (ferramenta PRs). Ficam no servidor e são consultados pelo `gh` com a janela fechada (ver `docs/plano-prs.md`).

| Método | Parâmetros | Resposta |
|---|---|---|
| `pr.list` | `{ "spaceId", "closed"?: false }` | `{ "prs": [PullRequest] }`; sem `closed`, os abertos (inclui os reabertos ainda não sincronizados); com `closed: true`, os fechados e mesclados, do mais recente para o mais antigo |
| `pr.add` | `{ "spaceId", "url", "terminalId"? }` | `PullRequest`; `url` é `https://github.com/dono/repo/pull/12` (com ou sem `/files`, `#` ou `?`) ou `dono/repo#12`; `invalid_pr_ref` se não reconhece; `already_tracked` se o space já acompanha esse PR; dispara sincronização imediata. Conexão identificada usa o próprio terminal como dono, ignorando `terminalId`; a janela (sem identificação) pode passar `terminalId` para dar o PR a um terminal do space |
| `pr.discover` | `{ "spaceId" }` | `{ "candidates": [PullRequestCandidate] }`; só lê, não registra nada. Para cada worktree informada com branch de trabalho, roda `gh pr list --head <branch> --state open` e devolve os PRs achados que o space ainda não acompanha. Sem worktree informada, lista vazia. Erro de `gh` (`gh_missing`, `gh_auth`, `gh_failed`) vem como erro do método. Conexão identificada recebe só o próprio space |
| `pr.threads` | `{ "prId" }` | `{ "threads": [PullRequestThread] }`; consulta as conversas de revisão no GitHub agora (`gh api graphql`, mesmo programa do `gh` da sincronização). Não grava nada no banco. Até 100 conversas por PR, com até 50 comentários cada. PR que não existe no space: `not_found` / `pull_request_not_found`. Falha do `gh` sai com os mesmos códigos de `pr.syncError` (`gh_missing`, `gh_auth`, `gh_failed`). Se o `gh` responder mas o PR não existir no GitHub, sai `not_found` / `pull_request_not_found`. Conexão identificada só lê PR do próprio space, como `pr.seen` |
| `pr.remove` | `{ "prId" }` | `{}`; deixa de acompanhar o PR |
| `pr.seen` | `{ "prId" }` | `PullRequest`; zera `newComments` e limpa a lista de comentários novos, e marca `lastSeenAt` com o instante atual |
| `pr.reopen` | `{ "prId" }` | `PullRequest`; PR fechado volta para a lista de abertos. Se ele continuar mesclado ou fechado no GitHub, sai da lista de abertos na sincronização seguinte. Em PR já aberto, não faz nada |
| `pr.refresh` | `{ "spaceId" }` | `{}`; pede uma sincronização imediata do space; o resultado chega por evento |

Eventos: `pr.changed` com `{ "pr": PullRequest }` (criação, mudança de estado, comentário novo, reabertura); `pr.removed` com `{ "prId", "spaceId" }` (remoção, limpeza de PR fechado há mais de 7 dias, ou space fechado); `pr.syncError` com `{ "spaceId", "code", "message" }`, enviado a cada sincronização com erro e, com `code` vazio, na primeira que dá certo depois de um erro (a janela esconde o aviso). Códigos de `pr.syncError`: `gh_missing` (o `gh` não está no PATH), `gh_auth` (o `gh` precisa de `gh auth login`), `gh_failed` (`message` é a primeira linha do erro do `gh`). Erro de sincronização não apaga o estado anterior dos PRs.

```
PullRequest { "id": "p1", "spaceId": "s1", "terminalId": "t1", "repo": "acme/demo-app", "number": 12,
              "url": "https://github.com/acme/demo-app/pull/12", "title": "...", "headRef": "feat/x", "headOid": "0f1e2d3c", "baseRef": "dev",
              "state": "open" | "merged" | "closed", "draft": false,
              "mergeable": "yes" | "conflict" | "unknown", "checks": "failing" | "pending" | "passing" | "none",
              "checkList": [{ "name", "state", "url", "detail" }],
              "review": "approved" | "changes_requested" | "pending" | "none",
              "reviews": [{ "author", "state", "submittedAt" }],
              "newComments": 1, "comments": [{ "author", "path", "line", "body", "diffHunk", "url", "createdAt" }],
              "updatedAt": "ISO", "syncedAt": "ISO", "closedAt": "ISO" | "" }
```

- Ids no formato `p1`, `p2`…
- Sincronização: a cada 60 s se há janela conectada, senão a cada 300 s; `pr.add` e `pr.refresh` disparam uma na hora. Uma por vez. Um GraphQL por repositório, com alias por número (`gh api graphql`).
- A sincronização não procura PR novo. A busca nas worktrees é o `pr.discover`, sob demanda. Uma branch é de trabalho quando não é `HEAD`, `main`, `master`, `dev`, `develop`, nem começa com `release` ou `staging`. Também fica de fora a branch padrão do repositório, que o servidor lê com `gh repo view` uma vez por repositório (cache por pasta `.git` comum).
- `headOid` é o SHA da ponta da branch (`headRefOid` do GitHub), gravado a cada sincronização. Banco antigo ganha a coluna `head_oid` vazia na abertura, sem trocar a versão do esquema; o valor vem na próxima sincronização.
- `PullRequestThread`: `{ "path", "line", "originalLine", "side": "LEFT" | "RIGHT", "resolved", "outdated", "url", "comments": [PullRequestThreadComment] }`. `line` é `0` quando a conversa está desatualizada (o GitHub devolve `null`). `url` é o do primeiro comentário.
- `PullRequestThreadComment`: `{ "author", "body", "createdAt", "new" }`. `new` é `true` quando `createdAt` é posterior ao `lastSeenAt` do PR, o mesmo critério de `newComments`.
- `PullRequestCandidate`: `{ "terminalId", "agentName", "repo", "number", "url", "title", "headRef" }`. Candidato é só sugestão: a janela registra o escolhido com `pr.add` e o `terminalId` do candidato.
- `newComments` conta só comentários criados depois de `lastSeenAt` (o instante do `pr.add` ou do último `pr.seen`).
- PR fechado ou mesclado há mais de 7 dias (`closedAt`) sai do banco na sincronização, com `pr.removed`.
- Escopo, para conexão identificada: `pr.list`, `pr.add`, `pr.refresh` só do próprio space; `pr.remove`, `pr.seen`, `pr.reopen` só de PR do próprio space; caso contrário `forbidden` com `outside_space`. Eventos `pr.*` chegam só às conexões identificadas do mesmo space. A janela tem acesso total.
- `terminal.close` só limpa o `terminalId` do PR (o PR continua). `space.close` apaga os PRs do space.
- `BELKA_GH_PROGRAM` troca o programa `gh` (testes).
- `list_prs` do `belka-mcp`: a primeira linha da resposta diz a idade do estado (`Updated N s ago.`, em minutos acima de 120 s; `Not checked yet;` quando nenhum PR tem `syncedAt` válido). Com `refresh: true`, o MCP guarda o maior `syncedAt`, manda `pr.refresh` e relê `pr.list` a cada 1 s por até 20 s, até o maior `syncedAt` avançar. Se não avançar no prazo, a linha vira `Refresh requested; GitHub has not answered yet. Call list_prs again in a moment.`. Sem PR no space, `refresh` não espera. Para testes, `BELKA_MCP_REFRESH_POLL_MS` e `BELKA_MCP_REFRESH_TIMEOUT_MS` trocam o intervalo e o limite.
- Ferramenta MCP `pr_failure` (no `belka-mcp`, não no servidor): `{ "id", "lines"? }`. Acha o PR no `pr.list` e, para os checks que falharam com URL do GitHub Actions, roda `gh run view --job <id> --log-failed -R <repo>` até ter 3 logs com conteúdo, com no máximo 6 chamadas e 60 s no total. Mostra as últimas `lines` linhas de cada log (de 20 a 400, padrão 80), sem as colunas do `gh` nem o timestamp. Job com log vazio (em geral cancelado) e job em que o `gh` falhou ou estourou o tempo saem numa linha cada, sem esconder os outros; os que ficaram de fora saem em `Not fetched`. Check que falhou sem URL do Actions sai como `log not available from GitHub Actions`. Id desconhecido, `gh` ausente, ou falha do `gh` em todos os jobs viram erro curto da ferramenta. Também usa `BELKA_GH_PROGRAM`.

## Worktrees dos agentes

Decidido em 16/12/2026. O agente informa pelo MCP a worktree em que trabalha (`set_worktree`) e tira quando termina (`clear_worktree`). Fica no servidor e sobrevive à janela; fechar o terminal apaga as worktrees dele, e fechar o space apaga as do space.

| Método | Parâmetros | Resposta |
|---|---|---|
| `worktree.list` | `{ "spaceId" }` | `{ "worktrees": [AgentWorktree] }`; conexão identificada recebe só o próprio space |
| `worktree.set` | `{ "terminalId", "path", "base"? }` | `{ "worktrees": [...] }` do terminal; `path` tem de ser absoluto e um repositório git (`bad_request` se não for); repetir o mesmo `path` atualiza a `base` |
| `worktree.clear` | `{ "terminalId", "path" }` | `{ "worktrees": [...] }` do terminal; `not_found` se a worktree não estava informada |

Evento: `worktree.changed` com `{ "spaceId" }` a cada mudança, inclusive na limpeza de terminal e space.

```
AgentWorktree { "terminalId": "t1", "spaceId": "s1", "path": "/caminho/canonico", "base": "main", "createdAt": "ISO" }
```

- `path` vai guardado no caminho canônico. `base` vazio quer dizer que a janela descobre a base como hoje.
- Escopo, para conexão identificada: `set` e `clear` só no próprio terminal (outro `terminalId` → `forbidden`); `list` só do próprio space. A janela tem acesso total.

## Hooks

- Todo terminal recebe no ambiente `BELKA_TERMINAL_ID=t3`, `BELKA_TERMINAL_TOKEN` e `BELKA_SOCKET_PATH`.
- O executável `belka-server report --status <idle|working|blocked|done> [--session <id>]` lê essas variáveis e chama `agent.report`. Serve para os hooks do Claude Code (`Notification` → `blocked`, `Stop` → `done`, `UserPromptSubmit` → `working`, `SessionStart` → `--session`).
- Relato de hook vale mais que a leitura da tela por 30 s; depois disso a detecção volta a mandar.

## Persistência

SQLite em `~/.local/share/belka/belka.db` (macOS: `~/Library/Application Support/belka/belka.db`), modo WAL. `BELKA_DATA_DIR` sobrepõe (testes). Tabelas: `meta(key, value)` com `schema_version` e contadores de id; `spaces(id, name, cwd, worktree_patterns_json, ord)`; `terminals(id, space_id, name, cwd, command_json, agent, agent_session, ord, can_write_general)`; `notes(id, board_id, title, body, color, tags_json, author, assignee, links_json, x, y, created_at, updated_at)`; `activities(id, terminal_id, space_id, text, author, current, created_at, updated_at)`; `agent_worktrees(terminal_id, space_id, path, base, created_at)`, com chave `terminal_id` + `path`; `pull_requests(id, space_id, terminal_id, repo, number, url, title, head_ref, base_ref, state, draft, mergeable, checks, review, new_comments, last_seen_at, updated_at, synced_at, closed_at, reopened, payload)`, com índice único `(space_id, repo, number)`, e `payload` com o `PullRequest` completo em JSON. A coluna `can_write_general` entra por migração ao subir (padrão 0). Ao subir, o servidor recria os spaces e lista os terminais do banco como `alive: false`; a janela oferece reabrir e, para agente com `agentSession`, retomar com `claude --resume <sessão>`.
