# Plano da V2: servidor próprio no lugar do herdr

Aprovado em 16/12/2026.

**Andamento (16/12/2026):** fases A, B, C e D entregues; servidor da Belka é o único backend, e o herdr só entra na importação única. Objetivo: a Belka funcionar sem o herdr, para a pessoa abandonar o herdr no terminal. A ideia está em `proximas-features.md` (V2); aqui fica o desenho e a ordem de construção.

## O que o servidor substitui

| Hoje (herdr) | V2 (`belka-server`) |
|---|---|
| Sessão persistente com spaces, abas e panes | O servidor guarda spaces e terminais; fechar a janela não mata nada |
| `herdr api snapshot` + `events.subscribe` | `state.snapshot` + eventos na mesma conexão |
| `herdr agent attach <pane>` (só pane com agente) | `terminal.attach` em **qualquer** terminal, com ou sem agente |
| Estado do agente lido da tela | Mesmo princípio: processo em primeiro plano + leitura da tela, mais hooks opcionais |
| `herdr agent prompt` (recusa agente bloqueado) | `agent.prompt`, com a mesma recusa (decisão 4) |
| `workspace create/rename`, `tab create`, `agent start/rename` | Mesmas operações no protocolo |

## Peças

### 1. Processo `belka-server`

- Executável separado no mesmo repositório (`src/server/`), em C++/Qt Core (sem Widgets), reaproveitando `src/terminal/pty`.
- A janela inicia o servidor se o socket não responder (processo destacado com `setsid`, sobrevive ao fechar a janela). Instância única por trava de arquivo.
- Socket Unix em `$XDG_RUNTIME_DIR/belka/belka.sock` (no macOS, `~/Library/Application Support/belka/`). Log em `~/.local/share/belka/server.log`, junto do banco (macOS: `~/Library/Application Support/belka/`).
- Encerrar o servidor só por ação explícita na janela ("Encerrar servidor"), com confirmação, porque mata os agentes.

### 2. Protocolo

- **Controle:** JSON por linha, conexão persistente, requisição com `id` e resposta com o mesmo `id`; eventos empurrados na mesma conexão depois de `events.subscribe`. Diferente do herdr, não é uma requisição por conexão.
- **Terminal:** uma conexão por terminal anexado. Depois de `terminal.attach`, a conexão vira bytes crus nos dois sentidos (saída do pty para a janela, teclado para o pty). Redimensionar vai pela conexão de controle (`terminal.resize`).
- **Vários clientes no mesmo terminal são permitidos** (duas janelas veem o mesmo terminal). O tamanho do pty segue o último cliente que digitou ou redimensionou.
- Contrato completo em `docs/protocolo-servidor.md` (fase A).

### 3. Tela no servidor e reconexão

- O servidor mantém um libvterm por terminal (a mesma biblioteca da janela), só como modelo, sem desenho.
- Ao anexar, o servidor manda primeiro um **redesenho** da tela atual (limpa, células com cor e atributo, cursor) e o scrollback recente, depois o fluxo ao vivo. Assim a janela reabre igual, sem replay de bytes antigos.
- O mesmo modelo alimenta a detecção de estado.

### 4. Detecção do agente e do estado

- **Qual agente:** processo em primeiro plano do pty (`tcgetpgrp` + nome do executável: `/proc/<pid>/comm` no Linux, `proc_pidpath` no macOS). `claude`, `codex`, `gemini` e outros viram agente; shell é terminal comum.
- **Estado do Claude Code pela tela:** "esc to interrupt" na linha de status = trabalhando; diálogo de permissão ("Do you want to…" com opções numeradas) = bloqueado; prompt vazio depois de trabalhar = concluído até a pessoa ver; senão ocioso. Regras por agente em uma tabela, para somar Codex e outros.
- **Hooks opcionais, mais precisos:** um subcomando `belka-server report --pane $BELKA_PANE_ID --status blocked` que os hooks do Claude Code (`Notification`, `Stop`) podem chamar. A variável `BELKA_PANE_ID` vai no ambiente de cada terminal.

### 5. Persistência

- SQLite em disco (`~/.local/share/belka/belka.db`, modo WAL): spaces (nome, pasta, ordem), abas, terminais (pasta, nome, tipo de agente, id da sessão do agente quando houver).
- **Reinício da máquina mata os terminais.** Ao subir de novo, o servidor recria spaces e abas e oferece retomar o agente (`claude --resume <sessão>`), sem reabrir sozinho.
- O mesmo banco recebe o quadro de tarefas da V3.

### 6. Lado da janela

- Uma interface `AgentBackend` (snapshot, eventos, criar/renomear space, criar terminal, iniciar agente, prompt, abrir terminal) com duas implementações: `HerdrBackend` (o código de hoje) e `BelkaBackend`.
- O `TerminalWidget` ganha uma fonte de bytes plugável: pty local (Shell local de hoje) ou conexão de terminal do servidor.
- Configuração "Servidor: Belka / herdr", padrão herdr até a fase C, depois Belka.
- **Importar do herdr:** ação que lê o snapshot do herdr e cria os mesmos spaces (nome e pasta) no servidor, com a oferta de retomar cada Claude pelo `agent_session` que o herdr expõe.

## Fases

**A. Contratos (coordenador).** `docs/protocolo-servidor.md`; headers de `AgentBackend`, do servidor (`ServerState`, `TerminalSession`), da tela sem desenho (`TerminalScreen`) e da detecção (`AgentDetector`); JSON de exemplo para os testes.

**B. Módulos em paralelo:**

| Worker | Módulo | Pronto quando |
|---|---|---|
| 1 | Núcleo do servidor: socket, protocolo de controle, spaces/abas/terminais, pty por terminal, SQLite | teste cria space e terminal por socket e lê o snapshot |
| 2 | `TerminalScreen`: libvterm sem desenho, extraído do `TerminalWidget`, com redesenho serializado | teste: escreve bytes, serializa, aplica num segundo vterm e as telas batem |
| 3 | `AgentDetector`: processo em primeiro plano + regras de tela + `report` | testes com telas de exemplo do Claude Code (trabalhando, bloqueado, ocioso) |
| 4 | `BelkaBackend` e `TerminalWidget` com fonte de bytes do socket | demo abre um terminal do servidor na janela |

**C. Integração.** Janela inicia o servidor; "+" com **Terminal** como primeira opção; aba de terminal sem agente; agente detectado em qualquer aba; Shell local some (todo terminal é do servidor); importar do herdr; tela "servidor parado" no lugar de "herdr não instalado".

**D. Saída do herdr (entregue em 16/12/2026).** `HerdrBackend` removido; a escolha de backend nas Configurações saiu; o herdr só aparece no "Importar do herdr", que lê o snapshot uma vez.

## Decisões (16/12/2026)

1. **Reinício da máquina:** o servidor recria spaces e abas e **oferece** retomar cada agente (`claude --resume <sessão>`); não reabre sozinho.
2. **Agentes na primeira versão:** só o Claude Code. A tabela de regras de detecção fica pronta para somar outros depois.
3. **Transição:** o `HerdrBackend` ficou atrás da configuração até a fase D, que o removeu (16/12/2026).
4. **Windows** continua fora. Atualizado em 17/12/2026: entra pelo `docs/plano-windows.md`.
5. **Escopo por space:** um agente só fala com agentes do próprio space (token por terminal; a janela tem acesso total). Detalhes em `protocolo-servidor.md`, *Escopo por space*.
