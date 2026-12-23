# Belka IDE: contexto inicial

Registro do que foi decidido na sessão de ideação de 15/12/2026, antes de existir código. Serve para quem continua o trabalho (pessoa ou agente) começar daqui sem precisar da conversa original.

**Status:** design da V1 aprovado. Nome e logos escolhidos. Spike do herdr feito (o attach convive com a TUI). Terminal e licença escolhidos (libvterm, MIT). Plano de implementação em `docs/plano-v1.md`; V1 quase completa (ver o andamento lá). Repositório público: https://github.com/thiemmerich/belka-ide

## O que é

Uma IDE leve, em Qt 6 e C++, que junta duas coisas usadas hoje em ferramentas separadas:

- **O herdr** (https://herdr.dev), multiplexador de terminais que reconhece agentes de código: spaces organizados, um pane por agente, estado de cada agente (trabalhando, bloqueado, concluído, ocioso) e comunicação entre eles.
- **A revisão de código no estilo IntelliJ**: lista de alterações e diff lado a lado com conectores curvos entre os dois lados.

O problema que resolve: acompanhar vários agentes no herdr é bom, mas revisar o que cada um produziu obriga a sair para o VS Code ou para o PR no GitHub. A Belka IDE mantém as duas coisas na mesma janela.

## Posicionamento

Combinado em 16/12/2026. Já existem ferramentas parecidas (Conductor, Crystal, Vibe Kanban, Sculptor, e os editores grandes com agentes). A Belka não quer nascer morta por isso, e aposta no que é difícil de copiar:

1. **Agentes que sobrevivem à janela** (herdr hoje, servidor próprio na V2): fechar a IDE não derruba nenhuma sessão.
2. **Nativa e leve, Linux primeiro** (com macOS): sem Electron; o concorrente mais parecido é só Mac.
3. **Revisão séria no padrão IntelliJ**: diff lado a lado, revisão por agente e worktree, comentário enviado ao agente ou ao PR.
4. **Agnóstica ao agente** (MCP na V3, detecção extensível).

Critério de sucesso: ser a ferramenta que o autor usa todo dia no lugar do herdr e do editor. Se outras pessoas chegarem, que seja por isso.

## Decisões

1. **Nome: Belka IDE.** Belka foi a cachorrinha que foi à órbita com a Strelka em agosto de 1960 e voltou viva, as primeiras a voltar da órbita. A metáfora: os agentes saem para trabalhar e voltam com o resultado para revisão. Nome conferido no GitHub em 15/12/2026: nenhum projeto "Belka IDE"; com "Belka" só projetos pequenos. Registro de marca e domínio **não** foram conferidos.
   - Descartados por já estarem em uso: Laika, Korolev, TsUP (conflita com o bundler `tsup`), Strelka, Vostok (`vostok-ide` existe), Overseer, Hypnotoad (servidor do Mojolicious), Nibbler, Kif, Calculon.
   - Alternativas livres que ficaram de reserva: Lunokhod, Zarya, Eyebot (marca do Fallout), Planet Express (marca do Futurama, e são duas palavras).
2. **Stack: Qt 6 com Widgets, em C++.** Electron foi descartado pelo peso (centenas de MB por janela); o objetivo é ser leve e fluido. A interface do IntelliJ é desenhada à mão, e Widgets com pintura própria fazem isso bem. Se um dia a estilização web fizer falta, a alternativa considerada foi Tauri, não Electron.
3. **O herdr é a fonte da verdade.** A IDE não recria spaces nem agentes. Lê o estado pelo socket do herdr (`herdr api snapshot`; o formato sai de `herdr api schema`) e cada terminal da IDE roda `herdr agent attach <pane>`. Fechar a IDE não mata nenhum agente.
4. **Agente bloqueado nunca é aprovado pela IDE.** Quando o agente está num diálogo de permissão, a IDE só avisa (uma linha laranja no topo do terminal). Quem responde (1, 2 ou 3) é a pessoa, digitando no próprio terminal. Prompt livre para agente bloqueado é recusado, como o herdr faz (`agent_blocked`). Exceção desde 19/12/2026: na tela do Claude Code que pergunta se confia na pasta, a linha laranja traz um botão **Confiar**, que escolhe a opção de confiar e manda Enter só quando a pessoa clica (`1` na tela antiga; seta até "Yes, I trust this folder" na tela nova, conferida antes do Enter); o `start_agent` avisa o manager, que pede à pessoa e nunca responde sozinho.
5. **A revisão é por worktree do agente**, não pelo checkout principal. Alterações = `git diff <base>...HEAD` mais o que está sujo na worktree.
6. **Comentário de revisão fica pendente até ser enviado.** No envio, a pessoa escolhe o destino: prompt para o agente (`herdr agent prompt <pane>`) ou comentários inline no PR (`gh api`, um por linha). Enviando para o agente, a IDE volta ao terminal dele.
7. **Logos:** o logo 1 (Clássico) é o ícone do app; o logo 5 (Órbita) é o logo de vitrine (janela Sobre, README, tela de abertura). Detalhes em *Identidade visual*.
8. **Terminal: libvterm com desenho próprio; licença MIT.** Decidido em 15/12/2026. O QTermWidget saiu porque a licença dele pode forçar GPL. Em 16/12/2026 o QTermWidget foi testado e descartado de novo (licença e Qt 6.10); a vazão ficou limitada pelo próprio libvterm (cerca de 2 s para 200 mil linhas) e o autor aceitou assim por enquanto. Trocar a camada de tela do libvterm por uma grade própria fica para depois do uso diário, se a lentidão incomodar.
10. **Servidor de terminais próprio, herdr só para importar.** Até 16/12/2026 o herdr era dependência obrigatória e externa. Desde a V2, a Belka traz o `belka-server` (sobe sozinho, mantém os terminais vivos com a janela fechada) e é o único backend: o `HerdrBackend` saiu na fase D (16/12/2026). O herdr aparece só em "Importar do herdr", uma importação única do snapshot, sem conexão contínua. Distribuição para Linux em AppImage, macOS em `.dmg` e Windows em instalador Inno Setup (`setup.exe`, por usuário, com pasta por versão), todos sem assinatura, pelo `release.yml` a cada tag `v*`; scripts em `scripts/`. Desde o brief 171, o `scripts/install.sh` vai como arquivo da release (`install.sh`) e instala o AppImage em `~/.local/opt/belka-ide/<versão>`, com `current` e os comandos `belka-ide`, `belka-server` e `belka-mcp` em `~/.local/bin`. Dentro de AppImage (variável `APPIMAGE`), a janela sobe o `belka-server` e o MCP desses caminhos fixos quando existem; sem instalação, o servidor sai da pasta temporária e a janela avisa. Detalhes em `docs/instalacao.md`. Os dois pacotes foram gerados com sucesso no CI em 16/12/2026 (disparo manual, sem release), com `belka-server`, `belka-mcp` e o driver do SQLite; ainda não houve tag. Desde 17/12/2026 o reinício do servidor é feito pela janela: aviso no topo quando o servidor está desatualizado, diálogo com os terminais que serão encerrados, e botão em Configurações (Servidor de terminais); a janela não abre mais o diálogo sozinha. Desde 17/12/2026, `agent.prompt` manda o Enter numa escrita separada, 150 ms depois do texto, para o Claude Code não tratar o Enter como quebra de linha da colagem. Desde 17/12/2026 o nome herdr ficou só na importação, e o modelo de dados virou `belka::model`.
9. **Fluxo de branches: `dev` → `release/vX.Y.Z` → `main`.** Decidido em 16/12/2026, na V1. O trabalho dos workers entra na `dev` por merge local do coordenador, sem CI. Para lançar, a `dev` vai para uma branch com o número da versão, `release/vX.Y.Z` (desde 22/12/2026; antes era uma `release` única), e ela abre PR para a `main`; o CI (`build.yml`, Linux e macOS) roda nesse PR, e a `main` é protegida: só aceita PR com o build do Linux verde. Desde 17/12/2026 o macOS roda como informativo e não trava o merge (o runner do macOS às vezes não sobe); falha nele vira correção na `dev`, e o dmg pode ser gerado depois disparando o `release.yml`. As tags `vX.Y.Z` saem da `main` e disparam o `release.yml`. Antes da V1 o merge na `main` era local, sem PR (`docs/plano-v1.md`). **Desde 22/12/2026 nada entra na `dev`, na `release/v*` nem na `main` sem PR aprovado pelo autor do projeto** (regras do repositório, sem exceção para administrador, mais `.github/CODEOWNERS`); acabou o merge local na `dev`. O GitHub não deixa ninguém aprovar o próprio PR, então quem abre os PRs é o CI: `open-pr.yml` no push de `release/v*` (para a `main`) e de `feat/`, `fix/`, `docs/` e `chore/` (para a `dev`) e de `prereview/X.Y.Z` (correção de uma release aberta, para a `release/vX.Y.Z`; aceita sufixo, como `prereview/X.Y.Z-2`), e `back-merge.yml` a cada push na `main` (para a `dev`). Na `main` o merge é squash; na `dev`, merge commit. O build do PR de release roda pelo push da branch, já com a `main` mesclada. Pré-requisito: a opção "Allow GitHub Actions to create and approve pull requests" ligada em Settings → Actions → General; sem ela o CI não consegue abrir os PRs.
11. **Concluir não apaga o post-it (16/12/2026).** Depois de um post-it apagado sem querer, ele some do quadro mas a linha fica no banco com `doneAt` e `doneBy`. A lista *Concluídos (N)* da barra do topo mostra os concluídos com *Reabrir*. Post-it recém-criado não mostra *Concluir* até o painel ser reaberto, e o painel avisa "Alterações salvas às HH:MM". Apagar de vez fica para depois. Detalhes em `docs/protocolo-servidor.md`.
12. **O MCP ensina a Belka (17/12/2026).** As instructions do `belka-mcp` trazem as regras de uso (post-its, atividades, worktrees, reporte entre sessões pelo canal de mensagens do cliente, limites e workers sem memória). Novas ferramentas `list_agents`, `read_agent` e `prompt_agent` falam com os agentes do próprio space. Um usuário novo registra o MCP e não precisa de nada no CLAUDE.md. Desde 23/12/2026 o `read_note` entrega ao agente o corpo e os links de um post-it, e o `list_notes` marca com `has text` os que têm corpo. Detalhes em `docs/protocolo-servidor.md` (*Agentes do space*).
13. **A Belka não escreve na configuração de nenhum agente (17/12/2026).** Nem `~/.claude`, nem a de outro cliente. Para ligar o agente ao MCP, a Belka mostra uma linha no Console (agente sem MCP conectado) com um prompt pronto, que a pessoa envia ao agente; o agente registra o `belka-mcp` na própria configuração e a pessoa aprova no diálogo de permissão dele. A Belka confirma pela conexão do MCP (`mcpConnected`), igual para qualquer agente. O prompt inclui os hooks do Claude Code (só para ele). "Agora não" esconde a linha para aquele space. Os blocos de comando em Configurações são só para copiar.
14. **Manager do space (16/12/2026, brief 181).** Um terminal por space pode ser o manager, marcado só pela janela (um por space). O manager abre (`open_agent`), liga (`start_agent`), desliga (`stop_agent`, só agente ocioso) e limpa (`clear_agent`, `/clear`, só depois de conferir a entrega) os agentes do próprio space, sempre a pedido da pessoa. Fechar terminal e reiniciar continuam só da pessoa. O `start_agent` aceita um comando de agente conhecido para ligar um terminal de shell (17/12/2026); comando arbitrário no shell continua fora do alcance do manager. Detalhes em `docs/protocolo-servidor.md` (*Manager do space*). Desde 17/12/2026 o manager não liga agente com flag que pula permissões (`command_bypass_flag`); a janela pode, por escolha da pessoa.
15. **Interface em inglês e português (17/12/2026).** Antes do post de lançamento em inglês, a Belka ganha i18n com Qt Linguist, seguindo `docs/plano-i18n.md`. O texto-fonte no código é inglês, e o português atual vira a tradução `pt_BR`. A língua fica em Configurações → Aparência → Idioma (Sistema, Português (Brasil), English; `appearance/language`), e a troca vale ao reiniciar a janela. Os textos lidos pelos agentes (instructions e ferramentas do MCP, prompts de revisão e de atividades) ficam em inglês fixo. Os valores de estado do protocolo (`ocioso`, `trabalhando` etc.) não mudam. Os erros do servidor ganham um código estável, que a janela traduz. A CLI segue a `LANG`.
16. **Windows (17/12/2026).** A Belka passa a ter versão para Windows 10 1809+ e 11 (x64), seguindo `docs/plano-windows.md`, na branch `feat/windows` com PR próprio, antes do i18n. Terminal sobre ConPTY, socket por named pipe, dados em `%LOCALAPPDATA%\belka`, build com MSVC e vcpkg. Shell padrão: PowerShell. Instalador Inno Setup. "Importar do herdr" fica de fora no Windows. O job do Windows no CI começa informativo.
17. **Post-it trancado (22/12/2026).** A pessoa tranca um post-it só pela janela (caixa "Trancar para agentes" no painel de edição; cadeado no cartão e na leitura). O bloqueio fica no servidor, que esconde do agente o conteúdo do post-it, título incluído. Não é proteção contra quem lê o banco nem contra conexão sem token: não guarde senha num post-it. Detalhes em `docs/protocolo-servidor.md`.

## Layout da V1 (aprovado)

Referência navegável: o protótipo em `docs/prototipo/` (ver *Referências*).

- **Barra superior fina (estilo IntelliJ):** ícone do app (logo 1) + "Belka IDE", que abre a janela Sobre; seletor do space; branch do agente atual; contadores clicáveis de agentes trabalhando, bloqueados e concluídos; busca.
- **Barra de ícones à esquerda (estilo IntelliJ), três ferramentas:**
  - **Console:** a tela do herdr. Mostra um número laranja quando há agente bloqueado.
  - **Git:** alterações e diff. Mostra quantos agentes do space têm alterações.
  - **Canal:** mensagens trocadas entre os agentes.
- **Console (base: a tela do herdr, sem caixas nem grade de terminais):**
  - Lateral com duas listas, como no herdr: *spaces* (nome com a branch embaixo, bolinha de estado) e *agents* ("space · agente", com "claude · N alterações" ou "claude · bloqueado" embaixo).
  - Abas no topo: uma por agente do space, mais `Term` (shell comum) e `+`.
  - Área principal: um terminal só, ocupando tudo, no formato do Claude Code: linhas `>` com fundo, linhas `●` do agente, `* Worked for…`, prompt e linha de status embaixo.
  - Quando o agente tem alterações, uma linha acima do prompt: "N arquivos alterados em <worktree>" + botão **Revisar alterações**, que leva à ferramenta Git com as alterações desse agente.
- **Git (base: o IntelliJ):**
  - Painel esquerdo: "Alterações", botões para trocar de agente (os do space com alterações), branch → base e worktree, lista de arquivos com caixa de "revisado" e contagem +/−, comentários pendentes, botões **Enviar revisão (N)** e **Aprovar**.
  - Área do diff: aba "Revisão: <agente> · <arquivo>"; barra com diferença anterior/próxima, arquivo anterior/próximo ("2/6 arquivos"), "Diferença 2 de 6", alternância *Lado a lado* / *Unificado* e "Marcar como revisado"; linha com commit, caminho e base.
  - Diff lado a lado: código à esquerda, números, faixa de conectores curvos, números + botão `+` de comentário, código à direita. Destaque da palavra que mudou dentro da linha.
  - Comentário: passar o mouse numa linha da direita, clicar em `+`, escrever num popover ("Adicionar à revisão"). Linha com comentário mostra `●`.
  - Envio: diálogo com os dois destinos (agente ou PR) e a prévia do texto gerado.
- **Canal:** linha do tempo das mensagens: hora, origem → destino, tipo (brief, resultado, entrega, bloqueio) e texto.
- **Barra de status:** "herdr 0.9.5 · socket conectado", contagem de agentes por estado, worktree atual.
- **Atividade (no lugar do Canal):** decidido em 16/12/2026. Um cartão por agente do space com a lista do que ele está fazendo; o agente escreve pelo MCP, a pessoa pela tela; concluir remove. Plano em `docs/plano-atividade.md`, protótipo em `docs/prototipo/atividade.html`.
- **Fila do Quadro:** decidido em 16/12/2026. Faixa **Priorizados** no topo do Quadro (ordem de implantação, só a pessoa ordena; o agente lê pelo MCP) e o mural solto embaixo, **Ideias**. Plano em `docs/plano-fila.md`, protótipo em `docs/prototipo/fila.html`.
- **Worktree informada pelo agente:** decidido em 16/12/2026. O agente diz pelo MCP em que worktree trabalha (`set_worktree`); a janela não descobre mais sozinha, e sem worktree informada a tela Git lembra o comando. Plano em `docs/plano-worktree-mcp.md`.
- **PRs (19/12/2026, implementada):** ferramenta nova na barra de ícones com os PRs abertos do space: CI, revisão, conflito e comentários novos, consultados pelo `belka-server` via `gh` (também com a janela fechada). O agente registra o PR pelo MCP (`add_pr`) e lê o estado com `list_prs`, sem rodar `gh`; a pessoa adiciona pela URL. "Enviar ao agente" manda o job que falhou e os comentários ao agente dono. Merge e aprovação ficam no GitHub. Desde 19/12/2026 o servidor não descobre PR sozinho: o botão **Buscar PRs** procura o PR da branch de cada worktree informada e a pessoa confirma o que entra. Desde 20/12/2026 o `list_prs` diz a idade do estado e aceita `refresh`, e o `pr_failure` traz o fim do log do job do CI que falhou, para o agente não rodar `gh`. Desde 21/12/2026 o detalhe do PR tem abas (Resumo, Arquivos, Comentários, Commits) com o diff da branch local (`origin/<base>...<branch>` na worktree do agente) calculado na janela pelo libgit2, sem `gh` nem fetch; os comentários do GitHub ficam só para leitura, a revisão própria vai só ao agente e não há caixa de "visto" (plano em `docs/plano-prs-diff.md`, protótipo em `docs/prototipo/prs-diff.html`). Plano em `docs/plano-prs.md`, protótipo em `docs/prototipo/prs.html`.
- **Issues (22/12/2026):** ferramenta na barra de ícones com as issues abertas do repositório do space, consultadas pela janela com `gh` na pasta do space (atualizar e a cada 5 min com a ferramenta aberta). O detalhe mostra corpo e comentários em markdown; **Criar post-it** gera um post-it com o título, o corpo e o link da issue (tag `issue`). A pasta do space pode ser trocada em Configurar space; os terminais abertos não mudam de pasta.
- **Controle remoto (22/12/2026, plano aprovado):** página servida pelo `belka-server` por HTTPS, aberta num app de celular (casca em Capacitor, Android primeiro) ou no navegador, pareada por QR a partir de Configurações → Aparelhos. Um space por vez, com seletor no topo. Console com prompt, teclas e shell; agente bloqueado só avisa (decisão 4 sem exceção nova); Git, Issues e Post-its só leitura; PRs só leitura mais "Enviar ao agente". Plano em `docs/plano-remoto.md`, protótipo em `docs/prototipo/remoto.html`.
- **Markdown nos textos (21/12/2026):** atividades, corpo do post-it e comentários de PR (Resumo, Comentários e as conversas do diff) mostram markdown pelo helper `src/app/markdown`, sem HTML embutido. Imagem nunca é carregada: vira `[imagem: texto alternativo]`. Só link http/https, que abre no navegador (no post-it, clique no cartão ou Ctrl+clique no editor, que fica cru). O post-it mantém o tamanho e corta com "...". Bloco de código acompanha a escala de fonte. Clicar no cartão abre a leitura (painel sobreposto, sem edição; Editar, Concluir e Fechar no rodapé), sempre do tamanho da tela de carregamento (640 × 400, menor só se a janela não couber), com rolagem quando o texto passa; o lápis no canto do cartão abre o painel lateral de edição. Duplo clique não edita. Protótipo em `docs/prototipo/postit-leitura.html`.
- **Barra de ícones na medida do VS Code (19/12/2026):** 48 px de largura, botão de 40 px e ícone de 24 px no tamanho de fonte Pequena; continua escalando com a fonte. A barra superior não mudou.
- **Configurações:** desde 16/12/2026 é uma tela da janela (engrenagem no pé da barra de ícones), como Console, Git e Quadro, e não um pop-up; Esc volta à tela anterior.

## Identidade visual

**Logo 1, Clássico (ícone do app):** cachorrinha de frente, creme com orelhas e mancha num olho em caramelo, dentro de um capacete de vidro escuro com reflexo branco e gola azul, sem fundo, com uma borda escura fina para marcar em barras claras: o capacete ocupa o ícone todo (decidido em 17/12/2026). É o que continua legível em 16 a 48 px. Arquivo: `assets/logo-classico.svg`.

**Logo 5, Órbita (vitrine):** a mesma cachorrinha de capacete, atravessada por um anel de órbita amarelo, com um Sputnik de quatro antenas e estrelas, sobre azul-noite. Só funciona grande: em ícone pequeno o anel e o Sputnik somem. Arquivo: `assets/logo-orbita.svg`.

As outras quatro ideias (Decolagem, Mínimo, Visor de terminal, Selo retrô) estão na prancheta `docs/prototipo/Logos.dc.html`. O "Mínimo" fica de reserva se o logo 1 não aguentar 16 px na barra do sistema.

**Cores:**

| Uso | Cor |
|---|---|
| Fundo da área herdr | `#1E2127` |
| Seleção na lateral | `#343B47` |
| Aba ativa / inativa | `#4A5466` / `#262A31` |
| Texto / texto apagado | `#C8CCD4` / `#7F8691` |
| Editor e painéis da revisão (IntelliJ escuro) | `#1E1F22` / `#2B2D30` |
| Destaque padrão (botões, seleção, foco, aba ativa): amarelo | `#F2C14E` (hover `#F5CE6E`, texto sobre ele `#1E1F22`) |
| Diff: linha alterada / palavra alterada | `#233A52` / `#2F5585` |
| Diff: adicionada / removida | `#294436` / `#3C3E42` |
| Estado: trabalhando / bloqueado / concluído / ocioso | `#3574F0` / `#E5A23B` / `#73BD79` / `#8A919C` |

**Cor de destaque configurável** (decidido em 16/12/2026): Configurações → Aparência → "Cor de destaque", com quatro opções: amarelo (padrão, `#F2C14E`), azul (`#3574F0`, a cor de antes), laranja (`#E8743B`) e vermelho (`#D9534F`). Troca na hora, sem reiniciar, e fica em `appearance/accent`. A seleção suave é o destaque com alfa 0,18. Vale para botões principais, borda de foco, aba ativa, seleção em listas e na árvore, links, caixas marcadas, progresso e o segmento ativo.

Não muda com o destaque (cores com significado): os estados do agente (`statusWorking` segue `#3574F0`), o diff (linhas, palavras e as marcas da barra de rolagem), o Concluir verde do post-it e os botões de excluir/descartar, que ficam só com contorno vermelho `#E06C6C`. As cores do terminal (`src/terminal`) também seguem fixas.
| Cachorrinha: pelo / manchas / olhos e nariz | `#F4EDE1` / `#C98A55` / `#2A2522` |
| Órbita (logo 5) | `#F2C14E` sobre `#141A2E` |

**Fontes:** JetBrains Mono no terminal e no código; Inter na moldura estilo IntelliJ (barras, painéis, diálogos).

**Cores de sintaxe usadas no protótipo (tema escuro do IntelliJ):** palavra-chave `#CF8E6D`, string `#6AAB73`, número `#2AACB8`, comentário `#7A7E85`, chamada de função `#56A8F5`, membro `m_` `#C77DBB`, pré-processador `#B3AE60`, texto `#BCBEC4`.

## Peças técnicas sugeridas

| Parte | Sugestão | Observação |
|---|---|---|
| Interface | Qt 6 Widgets, C++20, CMake | QSS + `paintEvent` próprios para o visual |
| Estado dos agentes | Socket do herdr (`herdr api snapshot`) | Formato em `herdr api schema` |
| Terminal | libvterm com desenho próprio (decisão 8) | MIT; o pty vem de `forkpty` |
| Diff (cálculo) | libgit2 (`git_patch`) para os trechos; diff por palavra próprio | |
| Diff (tela) | Dois `QPlainTextEdit` + widget central com os conectores (`QPainterPath`) e rolagem sincronizada por trecho | É o coração do projeto: vale escrever à mão |
| Cores do código | Realce próprio por regras (`src/diff/codehighlighter`) | Decidido em 15/12/2026: o KSyntaxHighlighting 6 não está no apt do Ubuntu 24.04. Pode voltar a ser opção depois da V1 |
| GitHub | CLI `gh` via `QProcess` | Comentários inline: `pulls/<n>/comments` |

## herdr: o que foi verificado (versão 0.9.5)

- `herdr agent list | get | read | wait | prompt | send-keys | attach | rename | focus | start | explain`
- `herdr agent attach <TARGET> [--takeover]`: anexa direto ao terminal do agente.
- `herdr api snapshot` (estado vivo da sessão) e `herdr api schema` (formato da API do socket).
- `herdr worktree list | create | open | remove`: workspaces apoiados em worktree.
- `herdr agent prompt` é recusado com `agent_blocked` quando o agente está num diálogo.

### Spike de 15/12/2026

- **Socket:** `~/.config/herdr/herdr.sock`. API `protocol: 22`, `schema_version: 1`. Schema completo (JSON Schema, ~270 KB) com `herdr api schema --json` ou `--output <arquivo>`.
- **Snapshot** (`result.snapshot`): `workspaces`, `tabs`, `panes`, `layouts`, `agents`, mais `focused_*_id`. Agente traz `agent`, `agent_status`, `pane_id`, `tab_id`, `workspace_id`, `cwd`, `foreground_cwd`, `terminal_title`, `agent_session` e `revision`. Workspace traz `label` e `number`, **sem branch**: a IDE lê a branch no git do `cwd` do agente.
- **Estado ao vivo:** `events.subscribe` empurra eventos (`pane.agent_status_changed`, `pane.created`, `pane.closed`, `layout.updated` e outros). Plano: um snapshot na conexão, depois só eventos.
- **Uma requisição por conexão:** o herdr responde e fecha o socket; só o `events.subscribe` mantém a conexão aberta. O cliente abre uma conexão por snapshot.
- **Assinatura de status por pane:** `pane.agent_status_changed` exige `pane_id`; os eventos estruturais não. Os nomes chegam misturados (`pane.agent_status_changed`, `pane_agent_detected`, `pane_updated`).
- **Ler e escrever sem attach:** `pane.read`, `pane.send_text`, `pane.send_keys`, `pane.wait_for_output`.
- **Attach só aceita agente:** em pane de shell comum dá `agent_not_found`. O teste usou `herdr pane report-agent` para registrar um agente falso, que expira em segundos.
- **Attach precisa de tamanho de terminal:** num pty sem tamanho falha com "zero-sized grid".
- **Um cliente de attach por terminal.** O segundo é recusado ("already has an attached client; retry with --takeover"). Com `--takeover`, o anterior cai com "terminal attach taken over".
- **A TUI do herdr não ocupa essa vaga.** Com o pane visível na TUI, o attach entrou sem `--takeover` e o que foi digitado apareceu nos dois lados. A IDE convive com a TUI; quem disputa o terminal é outro `herdr agent attach` (outra janela da IDE, ou alguém no shell).

## Dúvidas em aberto

1. ~~Attach junto com a TUI do herdr.~~ Resolvida no spike de 15/12/2026: a TUI não disputa o attach (ver *Spike de 15/12/2026*). Fica a pergunta menor: a IDE usa `--takeover` quando o terminal já tem outro cliente, ou avisa e deixa a pessoa decidir?
2. **De onde o Canal lê.** As mensagens entre agentes hoje passam pelo `SendMessage` do Claude Code, que o herdr não expõe. Opções: arquivos de entrega (com a linha `FIM`) nas worktrees, ou um log que os agentes escrevem.
3. **Fila de revisão.** Agente que termina com diff entra sozinho na fila, ou só quando a pessoa clica em Revisar?
4. ~~Licença.~~ Resolvida em 15/12/2026: MIT (decisão 8).
5. **Multiplataforma.** Resolvida para o Windows em 17/12/2026 (decisão 16). O alvo da V1 é Linux. Levantado em 15/12/2026 na documentação do herdr 0.9.5: ele roda em Linux, macOS e Windows; o socket é Unix no Linux/macOS e *named pipe* no Windows (o `QLocalSocket` cobre os dois); o caminho segue `HERDR_SOCKET_PATH`, depois `HERDR_SESSION`, depois `~/.config/herdr/herdr.sock`. **No Windows o attach direto ao terminal não é suportado**, então o console lá precisaria de outro caminho (`pane.read` e `pane.send_input`, por exemplo). macOS custa pouco: `forkpty` existe (em `<util.h>`) e o Ctrl do terminal é `Qt::MetaModifier`. **Atualização de 15/12/2026:** o macOS entra junto com o Linux (build no CI em `macos-latest`, `.dmg` sem assinatura pelo `release.yml`); **Windows suportado** (decisão 16): terminal por ConPTY, attach por named pipe e detecção de agente pela árvore de processos (sem `tcgetpgrp`); o herdr fica fora no Windows, então "Importar do herdr" fica desligado lá.

## Próximos passos

1. ~~**Spike do herdr**~~: feito em 15/12/2026.
2. ~~**Escolher o terminal e a licença**~~: feito em 15/12/2026.
3. **Esqueleto:** `CMakeLists.txt` com Qt 6, janela principal com a barra superior, a barra de ícones e as três áreas vazias; CI no GitHub Actions compilando no Linux.
4. **Cliente do herdr:** lê o snapshot e alimenta as listas de spaces e agentes, com estados ao vivo.
5. **Console:** abas por agente e terminal anexado.
6. **Diff:** widget lado a lado com conectores, depois o modo unificado.
7. **Git:** lista de alterações por worktree via libgit2.
8. **Revisão:** comentários pendentes e envio para o agente ou para o PR.

A partir do passo 3, a ordem e a divisão entre workers estão em `docs/plano-v1.md`.

Depois da V1, decidido em 15/12/2026: a V2 troca o herdr por um servidor próprio, a V3 traz o quadro de tarefas do manager, a V4 a ferramenta Docker local e a V5 a de banco de dados (estilo DBeaver). Ideia e layout proposto em `docs/proximas-features.md`. Plano da V2 aprovado em 16/12/2026, em `docs/plano-v2.md`. Plano da V3 (quadro de post-its com MCP local) proposto em 16/12/2026, em `docs/plano-v3.md`, com protótipo local em `docs/prototipo/quadro.html` (abre direto no navegador; sem artefato publicado, por pedido do autor).

## Repositório

- Público. Licença MIT desde 15/12/2026; ainda sem descrição nem tópicos.
- Sugestões: descrição "IDE leve em Qt/C++ para acompanhar agentes de código no herdr e revisar o diff de cada um"; tópicos `qt6`, `cpp`, `ide`, `ai-agents`, `code-review`, `herdr`; desligar a wiki (a documentação fica em `docs/`); proteger a `main` (PR + build verde) depois do primeiro push; aviso no README de que o projeto é independente e não tem ligação oficial com o herdr.
- Estrutura sugerida: `src/` (`app/`, `herdr/`, `terminal/`, `diff/`, `git/`), `tests/`, `docs/` (com `decisoes/` e `prototipo/`), `assets/`, `.github/workflows/`.

## Cuidados

- **Repositório aberto:** nada de dados do trabalho. Os dados de exemplo do protótipo já foram trocados por nomes genéricos.
- **Não commitar as imagens de referência** `diff_intellij.png` e `herdr.png`: ficam em `referencias/`, fora do git pelo `.gitignore`, porque mostram código, cards e sessões internas.

## Referências

- Protótipo navegável (canvas, privado do autor): https://claude.ai/artifact/YRfMsdJZEX8Pr9a3ByeDR4
- Fontes do protótipo: `docs/prototipo/Main.dc.html` (a IDE), `docs/prototipo/Logos.dc.html` (as seis ideias de logo), `docs/prototipo/canvas.json` (índice e notas de decisão). São arquivos do editor de canvas: abrem lá, não direto no navegador.
- Imagens de referência (só locais, fora do git): `referencias/diff_intellij.png` (o diff do IntelliJ que serviu de modelo) e `referencias/herdr.png` (a tela do herdr que serviu de base para o console).
