# Plano da V3: quadro de post-its

**Andamento (16/12/2026):** o autor pediu para começar já, junto com a fase D da V2. Fases B (servidor), C (tela, com a permissão do Geral no menu do terminal) e D (`belka-mcp`, com `belka-ide mcp` para o AppImage) entregues e testadas de ponta a ponta; a seção Configurações → Agentes e MCP mostra o comando de cada agente. Em 16/12/2026 o autor testou o MCP com a janela aberta: listar, criar, editar, assumir e concluir no quadro do space, recusa no Geral sem permissão e escrita no Geral com ela. As features futuras dos docs já foram para o quadro do space Belka IDE. Falta a fase E (migrar o resto das anotações dos docs para o quadro Geral).

Proposto em 16/12/2026, para revisão. A ideia nasceu em `proximas-features.md` (V3: quadro de tarefas do manager) e ficou mais ampla: um lugar visível para tudo que hoje está espalhado em docs e no chat (features futuras, pendências, decisões em aberto). Começa depois que a V2 estiver estável no uso diário (fase D).

## O que é

- Uma quarta ferramenta na barra de ícones, **Quadro**, depois de Console, Git e Canal.
- Um **mural de post-its**, só mural: lembrete de bater o olho, não kanban (para gestão de tarefas já existem Jira e afins). Decidido em 16/12/2026: sem visão por estado e sem colunas.
- **Um quadro por space**, mais um quadro **Geral** para o que não é de nenhum space (ideias de produto, decisões da própria Belka).
- **A pessoa e os agentes escrevem.** A pessoa pela janela; o agente pelo MCP local, só no quadro do próprio space (mesma regra do escopo por space da V2). No Geral, só o terminal que a pessoa marcar como "Pode escrever no quadro Geral" (o manager), desligado por padrão.
- Os post-its vivem no `belka-server` (SQLite), então sobrevivem à janela fechada como os terminais.

## Post-it

| Campo | O que é |
|---|---|
| `id` | `n1`, `n2`… |
| `boardId` | id do space, ou `general` |
| `title` | uma linha |
| `body` | texto curto (markdown simples: negrito, lista, link) |
| `color` | amarelo, azul, verde, rosa, cinza (paleta fixa, legível no tema escuro) |
| `tags` | lista livre (`feature`, `bug`, `decisão`, `v4`…) |
| `author` | `user` ou o id do terminal do agente que criou |
| `assignee` | opcional: id do terminal responsável |
| `links` | opcional: caminho de doc, worktree, URL de PR |
| `x`, `y` | posição no mural |
| `createdAt`, `updatedAt` | datas |

Sem histórico: marcar como feito **remove** o post-it. Na janela aparece "Post-it removido · Desfazer" por alguns segundos (o servidor guarda o removido em memória só por esse tempo). Quem está mexendo num post-it aparece pelo `assignee`.

## Tela

- **Barra de cima:** seletor do quadro (Geral, ou um space), filtro por tag e por autor (pessoa, agente), busca, botão **+ Post-it**.
- **Mural:** post-its soltos, arrastáveis, num fundo com grade leve; tamanho fixo (cerca de 220 × 160) com caixa de feito (marcar remove), título, as primeiras linhas do texto, as tags e um selo do responsável ou do autor (pessoa, ou o nome do agente com a bolinha de estado dele). A tela abre sempre no mural.
- **Abrir um post-it:** painel lateral à direita para editar título, texto, cor, tags, responsável e links; link de worktree leva à ferramenta Git, link de terminal leva ao Console.
- **Concluído por agente:** aviso rápido na janela ("worker1 concluiu: <título>"), já que o post-it some.
- **Atividade:** post-it criado ou concluído por agente acende um ponto no ícone do Quadro, como o contador de bloqueados no Console.

O desenho navegável fica no canvas do protótipo (ver *Referências* no contexto), ao lado da tela principal, antes da implementação.

## Protocolo (servidor)

Métodos novos, no mesmo socket de controle:

| Método | Parâmetros | Resposta |
|---|---|---|
| `note.list` | `{ "boardId" }` | `{ "notes": [Note] }` |
| `note.create` | `{ "boardId", "title", "body"?, "color"?, "tags"?, "assignee"?, "links"? }` | `Note` |
| `note.update` | `{ "noteId", ...campos }` | `Note` |
| `note.move` | `{ "noteId", "x", "y" }` | `Note` |
| `note.done` | `{ "noteId" }` | `{ "undoToken" }` (remove; o token desfaz por 10 s) |
| `note.undo` | `{ "undoToken" }` | `Note` |

Eventos: `note.created`, `note.updated`, `note.done` (com `title` e quem concluiu). Escopo: conexão identificada (agente) só vê e mexe no quadro do próprio space; no Geral, só se o terminal tiver a permissão `canWriteGeneral` (dada pela janela com `terminal.setPermissions`); outro space, nunca (`forbidden`). Tabela `notes` no SQLite da V2.

## MCP local

- Executável `belka-mcp` (stdio), que fala com o socket do servidor. Configurado uma vez no agente (`claude mcp add belka -- belka-mcp`, ou o equivalente de cada ferramenta). Agnóstico: Claude Code, Codex, Gemini e outros falam MCP.
- Identidade pelo `BELKA_TERMINAL_TOKEN` do ambiente (o mesmo do escopo por space): o MCP só funciona dentro de um terminal da Belka e só enxerga o quadro do próprio space.
- Ferramentas: `list_notes` (filtro por tag; marca `has text` quem tem corpo), `read_note` (corpo inteiro e links), `add_note`, `update_note`, `done_note` (remove), `assign_to_me` (parâmetro `board`: `space` ou `general`).
- O texto de cada ferramenta diz ao agente para que serve: anotar pendências em vez de listar no chat, assumir o post-it ao começar e marcar como feito ao entregar.

## Fora da V3

- Sincronizar com Jira, GitHub Issues ou similares.
- Datas e agenda (fica para quando fizer falta).
- O Canal pelo mesmo MCP (dúvida 2 do contexto): o MCP nasce pronto para isso, mas a tela do Canal é outra tarefa.

## Ordem

1. **A, desenho:** tela no canvas, revisada pela pessoa.
2. **B, servidor:** tabela `notes`, métodos, eventos e escopo, com testes.
3. **C, janela:** ferramenta Quadro (mural e painel de edição) e a permissão do Geral no menu do terminal.
4. **D, MCP:** `belka-mcp` com as ferramentas e o teste de ponta a ponta com um agente real.
5. **E, migração:** as anotações de `proximas-features.md` e as dúvidas em aberto viram os primeiros post-its do Geral (os docs continuam como detalhe, com link no post-it).

## Decidido na revisão (16/12/2026)

1. Um agente manager pode escrever no Geral, com permissão explícita por terminal.
2. Sem histórico: marcar como feito remove o post-it, com desfazer por alguns segundos (mudou na mesma revisão; antes era "só sai à mão").
3. Só mural: sem visão por estado, sem "fazendo".
