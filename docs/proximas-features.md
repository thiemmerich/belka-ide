# Próximas features: V2 (servidor próprio), V3 (quadro de tarefas), V4 (Docker) e V5 (banco de dados)

Pedidas em 15/12/2026. Ordem decidida no mesmo dia: o foco agora é fechar a V1. Depois, na ordem: servidor próprio no lugar do herdr (V2), quadro de tarefas do manager (V3), Docker (V4) e banco de dados (V5). Ainda não têm brief nem data: este documento guarda a ideia e um primeiro desenho do layout, para planejar as telas no protótipo (`docs/prototipo/`) antes de escrever código.

As duas entram como ferramentas novas na barra de ícones à esquerda, depois de Console, Git e Canal, e seguem o mesmo padrão visual: lateral com lista, área principal, barra de status.

## V2: servidor próprio no lugar do herdr

Pedido em 15/12/2026: antes do Docker e do banco, a Belka deixa de depender do herdr e passa a ter o próprio servidor, para não depender de ferramenta externa.

**O que o servidor precisa fazer (o que hoje vem do herdr):**
- Manter os terminais vivos fora da janela: fechar a Belka não mata nenhum agente (decisão 3 continua valendo, com o servidor no papel do herdr).
- Organizar spaces e agentes (um pane por agente), com nome, pasta e branch.
- Reconhecer o agente no terminal e o estado dele (trabalhando, bloqueado, concluído, ocioso), hoje feito pelo herdr lendo a tela.
- Socket local com snapshot e eventos ao vivo, no lugar de `herdr api snapshot` e `events.subscribe`; anexar ao terminal no lugar de `herdr agent attach`; enviar prompt (recusando agente bloqueado, decisão 4).

**Primeiro desenho:**
- Processo `belka-server` separado, iniciado pela própria Belka se não estiver rodando, e que continua vivo quando a janela fecha.
- Os ptys moram no servidor (`forkpty` + libvterm no servidor para ler a tela e detectar o estado); a janela vira cliente, como hoje é do herdr.
- Protocolo próprio sobre socket Unix (JSON por linha, como o do herdr, para reaproveitar o cliente atual com poucas mudanças).
- Migração: o `HerdrClient` vira uma interface com duas implementações (herdr e servidor próprio) durante a transição, e o herdr sai quando o servidor cobrir tudo.

**Terminal sem agente (decidido em 16/12/2026):** o herdr só deixa anexar a terminal com agente detectado, então a V1 não abre terminal "vazio" do herdr: a aba "Shell local" é um shell da própria Belka (com aviso) e o "+" sempre cria o terminal já com um agente. Na V2, como os terminais moram no servidor, qualquer terminal abre na Belka, o "+" ganha a opção "Terminal" como padrão (a pessoa roda o agente à mão) e o agente é detectado em qualquer aba.

**Dúvidas:** detectar estado de outros agentes além do Claude Code (Codex, etc.); importar sessões que já existem no herdr; Windows (sem `forkpty`, ConPTY).

## V3: quadro de tarefas do manager

**Atualização de 16/12/2026:** virou um quadro de post-its (mural, não só kanban), com plano em `plano-v3.md` e protótipo em `prototipo/quadro.html`.

Pedido em 15/12/2026, para desenhar quando chegar a vez: um kanban ou agenda onde o agente manager registra as tarefas pendentes. A pessoa não precisa pedir a lista: as tarefas ficam no quadro e o manager vai tirando conforme trabalha.

**Integração e armazenamento (proposto em 16/12/2026, a confirmar no desenho):**
- **MCP local** para os agentes lerem e mexerem nos cartões: agnóstico à ferramenta (Claude Code, Codex e outros falam MCP). O servidor da V2 expõe o MCP (HTTP local em `127.0.0.1`, ou um executável `belka-mcp` em stdio que fala com o socket do servidor). Ferramentas mínimas: listar, criar, mover e concluir cartão. O mesmo MCP pode alimentar o Canal (dúvida 2 do contexto).
- **SQLite em disco** (modo WAL, em `~/.local/share/belka/`), pelo driver `QSQLITE` que já vem no Qt: rápido o bastante para não precisar de cache em memória, e não perde nada ao fechar. H2 foi descartado por ser Java.

**Ideias iniciais (a confirmar no desenho):** colunas pendente / em andamento / feito; cada cartão com o agente responsável, o brief e a entrega; o manager escreve por uma API do servidor da V2 (ou por arquivo que a Belka observa); a pessoa também pode criar e mover cartões.

## V4: Docker local

**Objetivo:** ver e controlar os containers da máquina sem sair da Belka, principalmente os que os agentes sobem para rodar testes (bancos, filas, serviços de apoio).

**Fonte de dados:** a API do Docker Engine pelo socket `/var/run/docker.sock` (HTTP sobre socket Unix; `QLocalSocket` resolve, como no herdr). Eventos ao vivo com `GET /events`. Sem depender do CLI `docker`.

**Layout proposto:**
- Ícone na barra lateral com selo do número de containers rodando.
- Lateral com três listas recolhíveis, no estilo da lateral do Console:
  - *containers* (nome, imagem embaixo, bolinha de estado: rodando, parado, saindo com erro, reiniciando);
  - *compose* (projetos agrupados pelo label `com.docker.compose.project`);
  - *images* e *volumes* (contagem e espaço ocupado).
- Área principal com abas por container selecionado:
  - **Logs:** ao vivo, com busca e "seguir o fim"; usa o mesmo terminal da Belka.
  - **Terminal:** `exec` de um shell dentro do container, na mesma área de terminal do Console.
  - **Inspecionar:** portas, variáveis de ambiente (valores escondidos por padrão), volumes, rede, healthcheck.
  - **Estatísticas:** CPU, memória e rede em gráfico simples.
- Barra de ações no topo da aba: iniciar, parar, reiniciar, remover (remover sempre pede confirmação).
- Ligação com os agentes: quando o `cwd` de um agente tem `docker-compose.yml`/`compose.yaml`, a linha do agente pode mostrar "compose: 3 rodando".

**Dúvidas:** podman entra junto (API compatível)? Docker remoto (contexto, SSH) fica fora da primeira versão?

## V5: Banco de dados (estilo DBeaver)

**Objetivo:** consultar e explorar bancos locais e de desenvolvimento, em especial os que os agentes usam nos testes, com a mesma janela.

**Bancos da primeira versão:** PostgreSQL, MySQL/MariaDB e SQLite, pelo módulo Qt SQL (`QPSQL`, `QMYSQL`, `QSQLITE`). Os drivers vêm do apt (`libqt6sql6-psql`, `libqt6sql6-mysql`, `libqt6sql6-sqlite`).

**Layout proposto:**
- Ícone na barra lateral.
- Lateral com a árvore de conexões no estilo DBeaver: conexão → banco → schema → tabelas / views / funções / sequências; tabela → colunas, índices, chaves. Botão "nova conexão".
- Área principal com abas:
  - **Editor SQL:** com o realce de sintaxe da Belka (`codehighlighter`, linguagem SQL), executar a seleção ou o comando sob o cursor (Ctrl+Enter), histórico.
  - **Resultado:** grade embaixo do editor, com paginação, ordenação, copiar como CSV/INSERT, tempo de execução e número de linhas.
  - **Dados da tabela:** grade da tabela com filtro (`WHERE`) e edição de célula; as edições ficam pendentes até "Salvar", no mesmo espírito dos comentários de revisão.
  - **Estrutura:** colunas, tipos, índices, chaves estrangeiras e o DDL.
- **Conexão a partir do Docker:** container de banco conhecido (imagem `postgres`, `mysql`, `mariadb`) ganha a ação "Abrir no banco", que preenche host, porta e usuário pelas variáveis do container.

**Segurança:**
- Senhas no chaveiro do sistema (Secret Service, via QtKeychain), nunca em arquivo de configuração.
- Conexão marcada como "produção" fica só leitura por padrão e com faixa vermelha no topo.
- `UPDATE`/`DELETE` sem `WHERE` pede confirmação.

**Dúvidas:** túnel SSH entra na primeira versão? Exportar resultado para arquivo?

## Futuro: controle remoto pelo celular e pela web

Ideia anotada em 16/12/2026; plano aprovado em 22/12/2026, em `docs/plano-remoto.md` (protótipo em `docs/prototipo/remoto.html`). Acompanhar e responder os agentes de longe, pelo celular ou por outro navegador.

- **Cliente:** um app de celular, casca em Capacitor com WebView, sobre a página servida pelo próprio `belka-server`. Android primeiro, com APK no GitHub Release; iPhone depois. A mesma página abre num navegador comum, como plano B.
- **HTTPS com certificado da máquina**, gerado pelo `belka-server`; o QR leva a impressão digital dele.
- **Pareamento por QR Code**, como o WhatsApp Web: a janela da Belka mostra um QR; o celular lê e fica pareado com aquele `belka-server`. Código de 6 dígitos como alternativa e palavras de conferência, como no Magic Wormhole.
- **Rede local primeiro:** o celular conecta direto no `belka-server`, sem nada de terceiros; uma VPN como Tailscale funciona como rede local. O ponto de encontro próprio, cifrado de ponta a ponta, para usar fora de casa, é a última fase.
- **O que o remoto faz:** Console com prompt, teclas e shell, um space por vez; Git, Issues e Post-its só leitura; PRs só leitura mais "Enviar ao agente"; aviso quando um agente bloqueia ou conclui.
- **Segurança é o ponto central:** quem pareia controla terminais com acesso à máquina. Pareamento expira, cada aparelho pode ser revogado na janela, e vale a mesma regra da decisão 4: o remoto não aprova diálogo de permissão sozinho; só a pessoa, digitando a resposta.

## Futuro, fim da fila: agente local para uso offline

Ideia anotada em 16/12/2026, a discutir depois; complexa e longe de sair do papel. Um agente de código que roda na própria máquina, sem internet, para quando não houver conexão ou para trabalho que não pode sair da máquina.

- Caminho provável: não escrever o agente do zero, e sim rodar um modelo aberto local (por exemplo via Ollama ou llama.cpp) com uma ferramenta de agente que já aceita modelo local (opencode, aider e similares). A Belka já reconhece esses agentes no terminal; o trabalho seria instalar, configurar e escolher o modelo pela janela.
- Pontos a discutir: hardware (GPU, memória), qualidade dos modelos locais para código, tamanho do download, e se a Belka só orquestra uma ferramenta existente ou empacota algo próprio.

## Próximo passo

Desenhar as duas telas no protótipo (`Main.dc.html`), seguindo a referência do design-draft, e só depois escrever os contratos e os briefs.
