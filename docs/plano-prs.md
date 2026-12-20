# PRs: acompanhar os pull requests do space

Proposto em 19/12/2026 (post-it n23). Protótipo local em `docs/prototipo/prs.html` (abre direto no navegador).

## O problema

Hoje, para saber se o CI de um PR passou ou se chegou comentário de revisão, a pessoa pergunta a um agente, que roda `gh` e gasta contexto e tempo nisso. A tela de PRs deixa esse estado sempre à vista, sem acordar ninguém.

## O que é

- Uma ferramenta nova na barra de ícones, **PRs**, entre Git e Quadro.
- Por space: a lista dos PRs abertos que foram registrados nele. Cada linha mostra:
  - título, `dono/repo#n` e a branch → base;
  - o agente que registrou;
  - o CI: verde, vermelho ou rodando, com o nome do job que falhou;
  - a revisão: aprovado, mudanças pedidas ou pendente;
  - os comentários novos desde a última vez que a pessoa abriu o PR na tela;
  - conflito ou pronto para merge;
  - a última atualização.
- Ao selecionar um PR, o painel da direita mostra os checks, as revisões e os comentários novos, com o trecho do arquivo de cada comentário inline.
- **Ícone na barra:** o número de PRs abertos do space (nem mergeados nem fechados). Sem PR aberto, sem número.
- **Ações:**
  - **Abrir no GitHub:** abre o PR no navegador.
  - **Enviar ao agente:** monta um prompt com o que pede ação (o log resumido do job que falhou e os comentários novos, com arquivo e linha) e envia ao agente dono. A prévia aparece antes, igual ao envio de revisão. Agente bloqueado recusa, como hoje (`agent_blocked`).
  - **Marcar como visto:** zera os comentários novos daquele PR.
  - **Remover da lista:** para de acompanhar.
- **Merge, aprovação e resposta a comentário ficam no GitHub.** A Belka não faz nenhum deles (mesma linha da decisão 4).
- **Fechados (N):** PR mergeado ou fechado sai da lista principal e vai para essa lista, com *Reabrir acompanhamento*. Sai sozinho depois de 7 dias.

## Como um PR entra na lista

1. **Pelo agente, via MCP:** `add_pr` com a URL ou `dono/repo#n`, logo depois de abrir o PR. É o caminho principal, e o `belka-mcp` ensina isso nas instructions.
2. **Pela pessoa:** botão `+` na tela, colando a URL. Serve para PR seu, de bot ou de outro repositório.
3. **Busca nas worktrees, sob demanda:** o botão **Buscar PRs dos agentes** pede `pr.discover` ao servidor. Ele olha as worktrees informadas (`set_worktree`) do space e, para cada branch de trabalho, roda `gh pr list --head <branch>`. Os PRs achados viram candidatos numa caixa de seleção, e nada entra sozinho na lista: a pessoa marca e confirma, e a janela registra cada um com `pr.add` no terminal dono da worktree. A sincronização automática não procura PR novo.

O mesmo PR não entra duas vezes no space. Um PR pode estar em dois spaces.

## Quem consulta o GitHub

O **servidor**, e não a janela. Assim o estado continua sendo atualizado com a janela fechada, e o `list_prs` do MCP responde sem rodar `gh` no agente.

- Uma única chamada GraphQL (`gh api graphql`) por repositório traz todos os PRs dele de uma vez: estado, `mergeable`, `reviewDecision`, `statusCheckRollup`, revisões e comentários desde o último `updatedAt`.
- **Frequência:** a cada 60 s com a janela aberta e a cada 5 min com ela fechada; ao abrir a tela PRs, uma atualização na hora. Botão **Atualizar** força.
- **Sem `gh` ou sem login:** a tela mostra um aviso com o comando (`gh auth login`), como a tela Git faz quando falta a worktree. Erro de rede ou limite da API aparece numa linha no topo, sem apagar o último estado.
- O servidor guarda o último estado no SQLite; nada do conteúdo do PR vai para outro lugar.

## Protocolo

| Método | Parâmetros | Resposta |
|---|---|---|
| `pr.list` | `{ "spaceId", "closed"? }` | `{ "prs": [PullRequest] }` |
| `pr.add` | `{ "spaceId", "url", "terminalId"? }` | `PullRequest`; `already_tracked` se já existe no space |
| `pr.remove` | `{ "prId" }` | `{}` |
| `pr.seen` | `{ "prId" }` | `PullRequest`; zera os comentários novos |
| `pr.refresh` | `{ "spaceId" }` | `{}`; o resultado chega por evento |
| `pr.reopen` | `{ "prId" }` | `PullRequest`; volta um fechado para a lista |

Eventos: `pr.changed { pr }`, `pr.removed { prId, spaceId }` e `pr.syncError { spaceId, code, message }`.

`PullRequest`: `id`, `spaceId`, `terminalId` (vazio quando foi a pessoa), `repo`, `number`, `url`, `title`, `headRef`, `baseRef`, `state` (`open`, `merged`, `closed`), `draft`, `mergeable` (`yes`, `conflict`, `unknown`), `checks` (`passing`, `failing`, `pending`, `none`) com a lista de checks (nome, estado, URL e, no que falhou, o resumo do log em `detail`), `review` (`approved`, `changes_requested`, `pending`, `none`) com a lista de revisões (autor, estado, data), `newComments` (contagem) com os comentários novos (autor, arquivo, linha, texto, trecho do diff, URL, data), `updatedAt`, `syncedAt`, `closedAt`.

Escopo: conexão identificada (`session.identify`) só lista e mexe nos PRs do próprio space; `add_pr` grava o terminal que chamou. A janela tem acesso total.

## MCP

- `add_pr(url)`: registra um PR no space; a descrição pede para chamar logo depois de abrir um PR.
- `list_prs()`: lista os PRs do space com o estado já consultado (CI, revisão, conflito, comentários novos). A descrição diz para usar isto em vez de rodar `gh` só para conferir o estado.
- `remove_pr(id)`: para de acompanhar.

Não há ferramenta de merge, aprovação nem comentário.

## Fases

1. **Servidor:** tabela `pull_requests`, métodos `pr.*`, consulta GraphQL, frequência e descoberta pela worktree. Testes com um `gh` falso (o `tests/` já tem um para o envio de revisão).
2. **MCP:** `add_pr`, `list_prs`, `remove_pr` e o trecho nas instructions.
3. **Janela:** ferramenta PRs (lista, painel de detalhe, `+`, Fechados, aviso sem `gh`), ícone com número e traduções.
4. **Enviar ao agente:** prompt com o job que falhou e os comentários novos, com prévia.

## Dúvidas para depois da primeira versão

- Notificação do sistema quando o CI quebra com a janela minimizada.
- Mostrar o log do job inteiro dentro da Belka, em vez de só o resumo e o link.
- Outros hosts (GitLab) ficam fora; o `gh` é a única fonte.
