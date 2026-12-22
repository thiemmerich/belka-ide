# Plano do suporte a Windows

Data: 17/12/2026. **Status: aprovado em 17/12/2026; implementação na branch `feat/windows`, com PR próprio, antes do i18n.**

Relaciona-se com a dúvida em aberto 5 de `contexto-inicial.md` (Multiplataforma) e com a decisão 4 de `plano-v2.md` ("Windows continua fora"). Essas duas decisões serão atualizadas na mesma mudança que aprovar este plano, não antes.

## Resumo

- O Windows precisa de quatro trocas de fundo, e o resto é adaptação: **pty** (`forkpty` vira ConPTY), **detecção de processo** (`tcgetpgrp` e `/proc` não existem), **attach no console** (`termios`, `poll` e `sockaddr_un`) e **instalador** (bash, `~/.local`, symlink).
- Socket é a parte mais barata: `QLocalServer` e `QLocalSocket` já usam named pipe no Windows. Muda o caminho (vira nome de pipe) e a pasta de dados.
- Ordem: primeiro o CI informativo (F0), para a lista de falhas reais guiar o resto; depois caminhos e build; depois o terminal (ConPTY), que é o maior risco; por fim janela, instalador e release.
- Fora da primeira versão: importação do herdr, assinatura de código, instalador MSIX ou Store, atualização automática, Windows 10 anterior à 1809, Windows ARM.

## Premissas

- Alvo: Windows 10 1809 ou mais novo, e Windows 11, x64. ConPTY (`CreatePseudoConsole`) exige 1809 ou mais novo.
- Toolchain: MSVC com as binárias oficiais do Qt 6 (MinGW fica de fora, para não ter duas linhas de build).
- Dependências por vcpkg: libgit2 existe como port (a confirmar). libvterm: não confirmei que haja port no vcpkg (a confirmar); se não houver, entra como subprojeto do CMake, já que é MIT.
- Agente: só Claude Code (decisão 2 do plano V2). Claude Code no Windows roda sobre Node, então a detecção precisa olhar a linha de comando, não só o nome do executável.
- Sem máquina Windows nesta sessão. Até a pessoa ter uma máquina para teste manual, a validação fica no CI, e o que só aparece num terminal real vira item de teste manual.

## Inventário do que quebra

Caminhos relativos à raiz do repositório. "Troca" aponta para a seção de trocas.

### A. Pty e processos filhos

| Arquivo:linha | O que quebra | Troca |
|---|---|---|
| `src/terminal/pty.cpp:16-20` | `<util.h>` e `<pty.h>` (macOS e Linux) | ConPTY, sem header POSIX |
| `src/terminal/pty.cpp:7-26` | `<csignal>`, `<sys/wait.h>`, `<unistd.h>`, `<fcntl.h>`, `pthread_sigmask` | Não se aplicam |
| `src/terminal/pty.cpp:86-96` | `sigaction`/`sigprocmask` no filho (`resetSignalsForChild`) | Some: o processo filho do ConPTY não herda máscara POSIX |
| `src/terminal/pty.cpp:98-132` | `waitpid` (`reapNow`, `waitBriefly`, `reapInBackground`) | `WaitForSingleObject` no handle do processo |
| `src/terminal/pty.cpp:157-158` | `kill(-pgid, SIGKILL)` e `kill(pid, SIGKILL)` no destrutor | Job Object com `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, para matar a árvore |
| `src/terminal/pty.cpp:211-220` | `forkpty`, `chdir`, `execvp`, `environ` | `CreatePseudoConsole` + `CreateProcessW` com `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE`; ambiente em bloco UTF-16 |
| `src/terminal/pty.cpp:41-58` | `read(fd)` sobre o master, com `EAGAIN` | Leitura por pipe com `QWinEventNotifier` ou thread leitora (a confirmar qual dá menos código) |
| `src/terminal/pty.cpp:227-228`, `:302` | `fcntl(O_NONBLOCK)` e `QSocketNotifier` sobre o fd | `QSocketNotifier` não aceita handle de pipe do Windows: ver risco 3 |
| `src/terminal/pty.cpp:318` | `ioctl(TIOCSWINSZ)` | `ResizePseudoConsole` |
| `src/terminal/pty.cpp:324` | `kill(pid, SIGHUP)` em `terminate()` | `ClosePseudoConsole` e encerramento da árvore pelo Job Object |
| `src/terminal/pty.cpp:60-75` | Ambiente: `TERM`, `COLORTERM`, remoção de `APPIMAGE` | Mantém a lógica; só muda a montagem do bloco |
| `src/terminal/pty.h:26-27` | `int masterFd()` exposto para fora | Sai. Ver a troca 1: é o que impede o código de detecção de ser portável |
| `src/terminal/CMakeLists.txt:6` | Link com `util` | Só fora do Windows |

### B. Detecção de agente e estado

| Arquivo:linha | O que quebra | Troca |
|---|---|---|
| `src/server/agentdetector.cpp:9`, `:13-14` | `<unistd.h>` e `<sys/sysctl.h>` | Windows: APIs de processo |
| `src/server/agentdetector.cpp:34-41` | Nome do executável: `proc_pidpath` (macOS) e `/proc/<pid>/comm` (Linux) | `QueryFullProcessImageNameW` |
| `src/server/agentdetector.cpp:46-59` | Linha de comando: `sysctl KERN_PROCARGS2` (macOS) e `/proc/<pid>/cmdline` | Ver troca 2 (a confirmar: `NtQueryInformationProcess` + PEB, ou WMI) |
| `src/server/agentdetector.cpp:149-162` | `foregroundCwd`: `tcgetpgrp(fd)` e `/proc/<pid>/cwd` (ou `proc_pidinfo` no macOS) | Ver troca 2 |
| `src/server/agentdetector.cpp:164-175` | `foregroundProcessName`: `tcgetpgrp(fd)` | ConPTY não tem grupo de processos em primeiro plano: ver troca 2 |
| `src/server/agentdetector.h:14-15` | Assinaturas recebem `int ptyMasterFd` | Passam a receber a abstração de processos do terminal |
| `src/server/terminalsession.cpp:159`, `:204` | Chamam `foregroundProcessName(m_pty->masterFd())` | Mesma troca |
| `src/server/terminalsession.cpp:164` | `tcgetpgrp(...) == m_pty->pid()` para "shell em primeiro plano" | "Shell sem descendentes" |
| `src/server/terminalsession.cpp:6` | `<unistd.h>` | Sai |

### C. Socket, IPC e attach

| Arquivo:linha | O que quebra | Troca |
|---|---|---|
| `src/protocol/protocol.cpp:154-166` | Caminho de arquivo `.../belka.sock` (`XDG_RUNTIME_DIR`, `~/.local/state`) | No Windows, nome de pipe (ex.: `belka-<usuario>`), sem pasta |
| `src/server/controlserver.cpp:596-620` | `QDir().mkpath`, `setPermissions` (sem efeito no Windows), `QLockFile` no mesmo diretório, `removeServer`, `UserAccessOption` | Lock em `%LOCALAPPDATA%`; `UserAccessOption`: confirmar o efeito no pipe (a confirmar) |
| `src/server/controlserver.cpp:603` | `QFile::setPermissions` com `ExeOwner` | Só fora do Windows |
| `src/server/attach.cpp:13-18` | `<poll.h>`, `<sys/socket.h>`, `<sys/un.h>`, `<termios.h>`, `<sys/ioctl.h>` | Fora |
| `src/server/attach.cpp:59-63` | `SIGPIPE`, `SIGHUP`, `SIGINT`, `SIGQUIT`, `SIGTERM`, `SIGWINCH` | `SetConsoleCtrlHandler` e evento de tamanho do console |
| `src/server/attach.cpp:66-89`, `:117`, `:130` | `socket(AF_UNIX)`, `connect`, `write`, `read` no fd | `QLocalSocket` (mesma API do servidor) |
| `src/server/attach.cpp:140` | `ioctl(TIOCGWINSZ)` | `GetConsoleScreenBufferInfo` |
| `src/server/attach.cpp:179-184` | `isatty`, `tcgetattr`, `tcsetattr` (modo cru) | `SetConsoleMode` com `ENABLE_VIRTUAL_TERMINAL_INPUT` e sem eco de linha |
| `src/server/attach.cpp:200` | `poll` sobre stdin e socket | Espera por dois handles (`WaitForMultipleObjects`) ou dois `QWinEventNotifier` |
| `src/server/terminalsession.cpp:3`, `:6` | `QLocalSocket` (ok), `<unistd.h>` | Só o include POSIX sai |
| `src/backend/belkabackend.cpp:10-13`, `:235-244`, `:653` | `QLocalSocket` (portável) | Nenhuma troca; só o nome do pipe, que vem de `protocol.cpp` |
| `src/mcp/boardclient.cpp:17-25`, `:63` | `QLocalSocket` (portável) | Nenhuma troca |
| `src/herdr/herdrclient.cpp:237-245` | Socket do herdr em `~/.config/herdr/...` | Só importação. No Windows o herdr usa named pipe (a confirmar): ver fora da primeira versão |

### D. Caminhos, ambiente e instalação

| Arquivo:linha | O que quebra | Troca |
|---|---|---|
| `src/protocol/protocol.cpp:159-163`, `:176` | `~/.local/state/belka`, `~/.local/share/belka` | `%LOCALAPPDATA%\belka` (não `%APPDATA%`, que é roaming) |
| `src/protocol/protocol.cpp:24-25` | Caminho do macOS (`Library/Application Support`) | Ramo `Q_OS_WIN` |
| `src/backend/installedtools.cpp:17`, `:24` | `~/.local/opt/belka-ide`, `~/.local/bin/<nome>` | `%LOCALAPPDATA%\Programs\Belka IDE\<versão>`; executáveis `.exe` |
| `src/backend/installedtools.cpp:50` | `current/usr/bin/belka-server` e `canonicalFilePath` | Junção ou arquivo-ponteiro no lugar de symlink (a confirmar: symlink exige privilégio no Windows) |
| `src/app/main.cpp:33` | `/proc/self/exe` | `QCoreApplication::applicationFilePath()` |
| `src/app/main.cpp:41-53` | `execv` para `belka-mcp` (`runMcp`) | Windows não tem `exec` no sentido POSIX: iniciar `belka-mcp.exe` como processo filho com stdio herdado (a confirmar), ou não expor esse atalho no Windows |
| `src/app/mcpsetup.cpp:50-56`, `:129` | Caminho de `belka-mcp` e `belka-server` mostrado ao agente | Sai com `.exe` e barra invertida |
| `src/server/serverstate.cpp:50-51` | Shell padrão: `$SHELL` ou `/bin/sh` | Windows: `COMSPEC` ou PowerShell (decisão 2 abaixo) |
| `src/app/consoleview.cpp:1377` | Fallback `/bin/bash` | Mesmo padrão do servidor |
| `src/backend/belkabackend.cpp:717` | `QProcess::startDetached(serverExecutable(), {})` | Sem flags de criação: ver troca 5 |
| `src/app/settingsview.cpp:458`, `:620` | Mostra o caminho do socket | Mostra o nome do pipe |

### E. Build

| Arquivo:linha | O que quebra | Troca |
|---|---|---|
| `CMakeLists.txt:17-18` | `find_package(PkgConfig REQUIRED)` e `pkg_check_modules` de libgit2 e vterm | `find_package(libgit2 CONFIG)`; libvterm por vcpkg ou subprojeto (a confirmar) |
| `CMakeLists.txt:24-26` | `-Wall -Wextra -Wpedantic` só para GNU e Clang | MSVC: `/W4` (decidir se entra na F2) |
| `src/terminal/CMakeLists.txt:6` | `PRIVATE PkgConfig::VTERM util` | Sem `util` no Windows |
| `src/terminal/terminalwidget.cpp:78-90` | `Qt::MetaModifier` só no macOS | Sem mudança para Windows: Ctrl já é `Qt::ControlModifier` |
| `scripts/build.sh` (todo) | Bash, `pkg-config`, módulo `gl` | `scripts/build.ps1` ou passos `cmake` diretos no workflow |
| `scripts/install-deps.sh` (todo) | apt, dnf, pacman e brew | Instalação por vcpkg e Qt; sem script próprio na F0 |

### F. Scripts, empacotamento e release

| Arquivo:linha | O que quebra | Troca |
|---|---|---|
| `scripts/install.sh` (todo) | Bash, `~/.local`, `ln`, `readlink`, `ls -1dt`, substituição de processo | Não tem equivalente: o instalador do Windows é o Inno Setup (F7) |
| `tests/scripts/test_install.sh` e `tests/CMakeLists.txt:21` | `add_test` roda `bash` | Desligado no Windows; o teste de fumaça do instalador roda no job `windows` |
| `.github/workflows/build.yml:13` | Matriz só com `ubuntu-24.04` e `macos-latest` | Acrescentar `windows-latest` como job informativo (F0) |
| `.github/workflows/build.yml:20-24` | Passos em bash (`scripts/install-deps.sh`, `scripts/build.sh`) | Passos próprios para Windows |
| `.github/workflows/release.yml:9-52` | Job só para AppImage e Linux | Job `windows` com setup Inno Setup (F7) |
| `packaging/belka-ide.desktop`, `packaging/macos/make-icns.sh` | Específicos de Linux e macOS | Não se aplicam; o ícone do Windows é `packaging/windows/belka-ide.ico`, gerado do logo clássico |

### G. Testes que assumem POSIX

| Arquivo:linha | O que quebra | Troca |
|---|---|---|
| `tests/terminal/tst_pty.cpp:57`, `:68`, `:80`, `:92` | `/bin/echo`, `/bin/sh`, `/bin/cat` | Comandos do Windows (`cmd /c`, `powershell`) ou testes condicionais por plataforma |
| `tests/terminal/tst_pty.cpp:172` | `::kill(pid, SIGKILL)` | `TerminateProcess` por trás da abstração |
| `tests/backend/tst_installedtools.cpp:39-54`, `:81-108` | Troca `HOME` e usa `/tmp/.mount_x` | `QDir::homePath()` no Windows lê outra variável (a confirmar); usar `QTemporaryDir` |
| `tests/app/tst_mcpsetup.cpp:86-131` | Mesmo padrão de `HOME` e `/tmp` | Idem |
| `tests/app/tst_agentinstructions.cpp:95` | `/tmp/x.md` | Caminho gerado por `QTemporaryDir` |
| `tests/app/tst_activityview.cpp:60`, `:626-628` | `/tmp/space` e caminhos `/home/dev/...` como texto | Só dados de teste; passam se nenhuma lógica de caminho for POSIX |
| `tests/app/tst_messagedialog.cpp:175-178` | `/tmp` como pasta | Idem |
| `tests/backend/tst_belkabackend.cpp:367` | `QFileInfo("/tmp").canonicalFilePath()` | `QDir::tempPath()` |
| `tests/app/tst_mainwindow.cpp:33`, `tests/app/tst_worktreeview.cpp:163` | `XDG_RUNTIME_DIR` | Sem efeito no Windows; a janela usa o nome do pipe |
| `tests/testenv.cpp:5-10` | `<unistd.h>`, `getpid`, `XDG_CONFIG_HOME` | `QCoreApplication::applicationPid()` e configuração por `QStandardPaths` |

### H. Sem problema conhecido

Já multiplataforma pelo Qt, ou só dependem de Qt: `QLocalServer`/`QLocalSocket` (exceto o caminho), `QLockFile`, `QProcess` (exceto o `startDetached`), Qt Sql com SQLite, Qt Widgets, Qt Svg, `src/diff`, `src/theme`, `src/git` (libgit2), `src/review` (`gh` por `QProcess`, que resolve `gh.exe`), fontes empacotadas. Ainda assim, cada item de C e D vira teste no CI antes de se dar por fechado.

## Trocas propostas

1. **Pty sobre ConPTY, com interface única.** Mantém a API de `Pty` (`start`, `write`, `resize`, `terminate`, `isRunning`, `pid`, sinal de dados). Remove `masterFd()` e troca por métodos de consulta de processo. No Windows: `CreatePseudoConsole` com dois pares de pipes, `CreateProcessW` com o atributo de pseudo console, leitura assíncrona, `ResizePseudoConsole`, `ClosePseudoConsole` ao encerrar, Job Object para a árvore. Linux e macOS continuam em `forkpty`, atrás da mesma interface.

2. **Detecção por árvore de processos, não por grupo em primeiro plano.** Sem `tcgetpgrp`, o "processo em primeiro plano" vira o filho direto vivo do PID do shell, o criado por último (`CreateToolhelp32Snapshot` para listar os pais, `GetProcessTimes` para a ordem de criação, já que o PID não é ordem de criação; `conhost.exe` e `OpenConsole.exe` ficam de fora; sem filho vivo, é o próprio shell). Não se usa o descendente mais fundo: com o Claude Code rodando ferramentas (`bash.exe` e `git.exe` do Git), o mais fundo seria a ferramenta, e o agente sumiria da lateral enquanto trabalha. Nome: `QueryFullProcessImageNameW`. Linha de comando: `NtQueryInformationProcess` lendo o PEB, escolhido na F4 (WMI ficou de reserva, mais lento). Cwd: sem API documentada para o diretório de outro processo; no Windows o cwd em primeiro plano fica vazio e a janela usa o cwd inicial do terminal. OSC 9;9 fica para depois. Forma do Claude Code no Windows: o instalador do WinGet traz `claude.exe` nativo (`%LOCALAPPDATA%\Microsoft\WinGet\Packages\Anthropic.ClaudeCode_...`), então a imagem já se chama `claude`, sem `node`; o app Claude para desktop também roda como `Claude.exe`, fora da árvore do shell, e por isso a busca parte sempre do PID do shell do terminal. Regra de agente: a linha de comando precisa casar com `claude` mesmo quando o executável é `node.exe`; a regra está coberta por testes de string nas duas plataformas, e a validação com Claude Code real é o teste manual da F4 (ainda não feito). A tabela de regras de tela (`esc to interrupt`, diálogo de permissão) não muda: já é texto.

3. **Socket por named pipe.** `protocol::defaultSocketPath()` devolve um nome de pipe no Windows, e `QLocalServer::listen` e `QLocalSocket::connectToServer` aceitam esse nome sem outra mudança. O lock vai para `%LOCALAPPDATA%\belka\belka.lock`, porque nome de pipe não tem pasta. Confirmar a ACL: o pipe deve aceitar só o usuário atual (a confirmar com a documentação do Qt para `UserAccessOption` no Windows).
   O nome do pipe é `belka-<SID>` (SID do usuário do processo, `src/protocol/winsecurity.cpp`), e cada cliente confere o dono com `GetNamedPipeServerProcessId`: se o processo do pipe não for do mesmo usuário, desconecta e recusa. Até a 0.6.2 o nome era `belka-<usuario>`: se o pipe novo não responde, a janela tenta o antigo antes de subir um servidor, para alcançar o que sobreviveu à atualização e oferecer o reinício.

4. **Attach no console.** Reescrito com `QLocalSocket` no lugar de `sockaddr_un`. Modo cru com `SetConsoleMode` (`ENABLE_VIRTUAL_TERMINAL_INPUT`, sem eco nem linha). Tamanho via `GetConsoleScreenBufferInfo` e evento de redimensionamento de `ReadConsoleInput`. Ctrl+C e fechamento de console via `SetConsoleCtrlHandler`.

5. **Processo do servidor fora da janela.** Hoje `QProcess::startDetached` não aceita flags de criação. No Windows, `CreateProcessW` com `DETACHED_PROCESS | CREATE_BREAKAWAY_FROM_JOB`, sem `CREATE_NEW_PROCESS_GROUP`: essa flag desligava o Ctrl+C nos terminais (entrega 218), e o Ctrl+C herdado é limpo por `clearInheritedCtrlCIgnore()`. Assim o servidor sobrevive à janela, como no Linux.

6. **Caminhos.** Dados e banco em `%LOCALAPPDATA%\belka`. Instalação em `%LOCALAPPDATA%\Programs\Belka IDE\<versão>`, com um ponteiro `current` (junção, ou arquivo com o caminho, a confirmar). Comandos `belka-ide.exe`, `belka-server.exe` e `belka-mcp.exe` por caminho absoluto no prompt de MCP, e atalho no menu iniciar.

7. **Build.** `find_package` no lugar de pkg-config quando `WIN32`. `util` só fora do Windows. Dependências pelo vcpkg com `CMAKE_TOOLCHAIN_FILE`. Qt pelo Qt online installer ou por ação de instalação do Qt no CI (a confirmar qual ação, e fixar por SHA).

8. **Instalador e release.** Instalador Inno Setup (`packaging/windows/belka-ide.iss`), por usuário e sem administrador, em `%LOCALAPPDATA%\Programs\Belka IDE\<versão>`, com pasta por versão como no Linux: o `belka-server.exe` da versão anterior pode seguir rodando com os terminais abertos, e o instalador não o encerra. A janela usa os `.exe` da própria pasta. O desinstalador remove os arquivos instalados e não apaga `%LOCALAPPDATA%\belka`. O job `windows` do `release.yml` monta o staging com `windeployqt` e as DLLs do vcpkg e do CRT, gera o setup e faz um teste de fumaça (instala em silêncio, roda `belka-server --version` e `belka-mcp`, desinstala). Binários sem assinatura geram o aviso do SmartScreen, o mesmo caso do `.dmg` sem assinatura.

## Fases

Cada fase é entregável e testável por si. Estimativa relativa: P (pequena), M (média), G (grande).

**F0. CI informativo (M).** Job `windows-latest` em `build.yml` com `continue-on-error: true`, Qt e vcpkg instalados, `cmake` e `ctest` rodando e log salvo. Sem código de produção. Pronto quando: o job roda de ponta a ponta (mesmo que falhe) e o log lista cada falha. Essa lista vira o checklist das fases seguintes.

**F1. Caminhos e ambiente (P).** Troca 6 em `protocol.cpp`, `installedtools.cpp`, `main.cpp:33`, e a remoção de `HOME`, `/tmp` e `XDG_*` dos testes. Pronto quando: os testes de caminho passam no Windows e no Linux.

**F2. Build sem o terminal (M).** Troca 7: CMake sem pkg-config no Windows, `util` fora, `belka-mcp.exe` e `belka-ide.exe` compilando. `tst_mcp`, `tst_belkabackend` e os testes do Git e do diff passam. Pronto quando: os dois executáveis compilam e abrem com `QT_QPA_PLATFORM=offscreen`.

**F3. Pty com ConPTY (G).** Troca 1. Pronto quando: `tst_pty` passa no Windows (eco, código de saída, redimensionamento, escrita, encerramento). Teste de fumaça com um shell real: digitar, colar, rolar.

**F4. Detecção de agente e estado (G).** Troca 2 e remoção de `masterFd` de `agentdetector` e `terminalsession`. Pronto quando: o `tst_agentdetector` passa com as telas de exemplo (`tests/fixtures/claude-*.txt`, que já são texto) e há um teste de árvore de processos que sobe um processo filho com nome conhecido. Teste manual: trabalhando, bloqueado e ocioso num Claude Code real.

**F5. Servidor e attach (M).** Trocas 3, 4 e 5. Pronto quando: `tst_server` passa com o pipe; `belka-server attach` funciona no Windows Terminal; o servidor continua vivo depois de a janela fechar.

**F6. Janela (M).** Shell padrão (decisão 2), fallback do `consoleview`, caminhos mostrados nas Configurações, `runMcp` (`main.cpp:41-53`). Pronto quando: o fluxo completo funciona na janela no Windows: criar space, abrir terminal, iniciar agente, ver o estado.

**F7. Instalação e release (M).** Troca 8: instalador Inno Setup, job `windows` em `release.yml`, setup publicado com as tags. Seção Windows em `docs/instalacao.md`. Atualização de `contexto-inicial.md` e `plano-v2.md` (decisão 4). Pronto quando: instalação e desinstalação limpas, e um pré-release com o setup.

**F8. Job obrigatório (P).** Depois de algumas semanas com o job verde, a pessoa decide se ele passa a bloquear o merge. Até lá continua informativo.

Ordem de dependência: F0 antes de todas. F1 e F2 antes de F3. F3 antes de F4 e F5. F6 e F7 por último.

## Riscos

1. **ConPTY reescreve a saída VT.** O ConPTY processa e reemite as sequências, então a tela que o libvterm reconstrói pode diferir da do Linux, afetando o redesenho e o scrollback que o servidor manda ao reabrir. Mitigação: teste com Claude Code real na F3, e comparar o redesenho com o do Linux.
2. **Detecção sem `tcgetpgrp`.** A árvore de processos pode pegar o processo errado quando o agente roda por wrapper (`node`, `cmd`). Mitigação: casar pela linha de comando e manter as regras de tela como fonte principal do estado.
3. **Handle de pipe não funciona com `QSocketNotifier`.** Precisa de `QWinEventNotifier` ou de thread leitora. Mitigação: escolha na F3 por teste, não por suposição.
4. **Dependências no MSVC.** libgit2 e libvterm no vcpkg (libvterm a confirmar). Se não houver port, é código a manter.
5. **O CI pode não ter um console de verdade.** Os runners do Windows podem não oferecer o contexto que o ConPTY e o attach precisam (a confirmar). Se for o caso, os testes de terminal ficam como teste manual até haver máquina.
6. **Caminhos no Windows.** Barra invertida, letra de unidade em maiúscula ou minúscula, e `\\?\`. Afeta comparações de worktree (`src/git`) e de cwd. Mitigação: normalizar com `QDir::cleanPath` e `QFileInfo::canonicalFilePath` nos pontos de comparação, e testes com caminhos do Windows.
7. **Regressão no Linux e no macOS.** `#ifdef` espalhado. Mitigação: o job `build.yml` do Linux continua obrigatório, e o da F0 não muda o que já passa.
8. **SmartScreen e antivírus.** Binários sem assinatura podem ser bloqueados. Assinar fica fora da primeira versão, e o aviso vai para a instalação.
9. **`QProcess::startDetached` sem flags.** Pode fazer o servidor morrer junto com a janela no Windows, se o job da janela não for desfeito. Mitigação: teste explícito na F5.
10. **Sem máquina Windows para teste manual.** Até a pessoa ter uma, o que o CI não cobre fica sem validação. Isso precisa de decisão da pessoa (ver abaixo).

## Fora da primeira versão

- Importação do herdr no Windows. O herdr usa named pipe no Windows, mas o caminho e o formato não foram verificados (a confirmar). Sem isso, o "Importar do herdr" fica desligado no Windows.
- Assinatura de código, instalador MSIX ou Microsoft Store, e instalador Inno Setup.
- Atualização automática.
- Windows 10 anterior à 1809 e Windows ARM.
- Shells além do padrão: WSL e Git Bash como escolha da pessoa ficam para depois.
- Agentes diferentes do Claude Code, como já estava decidido.

## Decisões tomadas (17/12/2026)

1. **Instalador:** Inno Setup já na primeira versão (`setup.exe` com atalhos e desinstalador em "Adicionar ou remover programas"). O zip com `install.ps1` sai do plano; a F7 passa a gerar o instalador no `release.yml`.
2. **Shell padrão no Windows:** PowerShell (`powershell.exe`).
3. **Herdr no Windows:** fora da primeira versão; "Importar do herdr" fica desligado no Windows.
4. **Teste manual:** a pessoa tem uma máquina Windows. F3, F4, F5 e F6 terminam com um roteiro de teste manual para ela.

## Compilação na máquina Windows

Para compilar e testar sem sair do Linux, `scripts/win-remote.sh` envia a worktree atual (com as mudanças não commitadas, sem `build/`) por ssh para uma pasta fixa da máquina Windows (`C:\belka-build`), roda lá `scripts/win-build.bat` e devolve o log. O destino vem da variável `BELKA_WIN_HOST` (`usuario@host`), que a pessoa exporta no shell; nenhum endereço entra no repositório.

- `BELKA_WIN_HOST=usuario@host scripts/win-remote.sh`: configura e compila (Debug, Ninja, toolchain do vcpkg, Qt pelo `CMAKE_PREFIX_PATH`).
- `... --test`: roda o `ctest --output-on-failure` depois do build.
- `... --clean`: apaga `C:\belka-build` e sai.

Requer ssh sem senha para o destino e as ferramentas da máquina (Visual Studio Build Tools 2022, CMake, Ninja, Qt 6.8.3 MSVC e vcpkg com libgit2). Os caminhos dessas ferramentas estão no `win-build.bat`.
