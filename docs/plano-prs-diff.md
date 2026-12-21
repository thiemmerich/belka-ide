# PRs: ver o diff dentro da tela

Proposto e aprovado em 21/12/2026. Protótipo local em `docs/prototipo/prs-diff.html` (abre direto no navegador).

## O que é

O detalhe do PR ganha abas: **Resumo** (o painel de hoje: checks, revisão e comentários novos), **Arquivos**, **Comentários** e **Commits**.

- **Arquivos:** lista dos arquivos do PR agrupada por pasta, com M/A/D/R e contagem +/−, e o diff do arquivo escolhido com o mesmo widget da tela Git (lado a lado ou unificado, conectores, palavra alterada, diferença e arquivo anterior/próximo). Botão **Abrir na tela Git** leva o PR para lá.
- **Comentários do GitHub são só leitura.** A linha comentada mostra `●`; clicar abre o card da conversa embaixo da linha, com **Enviar ao agente** e **Abrir no GitHub**. Não há resposta, resolução nem aprovação pela Belka.
- **Revisão própria vai só ao agente.** O `+` na linha cria um comentário pendente, como na tela Git; **Enviar ao agente (N)** manda tudo num prompt ao terminal dono do PR. Sem agente dono, o botão some.
- **Comentários:** todas as conversas de revisão do PR, agrupadas por arquivo, com as resolvidas e as desatualizadas recolhidas.
- **Commits:** os commits de `base...head`, com autor, hora e mensagem.
- Não existe caixa de "visto" por arquivo.

## De onde vem o diff

Da branch local, calculado na janela com o libgit2, como na tela Git. O `gh` não traz o diff: o `gh pr diff` devolve só os trechos, sem o arquivo inteiro que o lado a lado precisa, e o GitHub corta PR grande.

1. A janela escolhe o repositório: a worktree do terminal dono do PR; senão, outra worktree informada do space com a branch `headRef`.
2. Diff de `origin/<baseRef>...<headRef>` (merge-base contra a branch local), árvore contra árvore. O que está sujo na worktree não entra; isso a tela Git já mostra.
3. Nenhum `git fetch` automático. O servidor guarda o `headOid` do PR (campo `headRefOid` do GraphQL) só para comparar: se a branch local não está nesse commit, uma linha no topo da lista diz "Branch local 2 commits à frente do PR" ou "O PR tem commits que esta worktree não tem".
4. Sem worktree com a branch (PR adicionado pela URL de outro projeto ou de outra pessoa), a aba mostra o aviso "Esta branch não está em nenhuma worktree do space" e o link do PR.

## Protocolo

- `PullRequest` ganha `headOid`.
- `pr.threads { prId }` → `{ "threads": [Thread] }`. O servidor consulta na hora com `gh api graphql` (`reviewThreads` com até 100 conversas e 50 comentários cada) e não guarda no banco. `Thread`: `path`, `line`, `originalLine`, `side` (`LEFT`, `RIGHT`), `resolved`, `outdated`, `url`, `comments` (autor, texto, data, `new` quando chegou depois do último `pr.seen`). Erros com o mesmo código do `pr.syncError`.

O MCP não muda: o agente continua lendo os comentários novos pelo `list_prs`.

## Fases

1. **Servidor:** `headOid` na consulta, no SQLite e no JSON; método `pr.threads`. Testes com o `gh` falso.
2. **Git:** `Repository::changesBetween(baseRef, headRef)`, `fileDiffBetween(baseRef, headRef, path)`, `commitsBetween` e `aheadBehind(headRef, oid)`. Testes com repositórios temporários.
3. **Janela, aba Arquivos:** abas no detalhe, escolha da worktree, lista de arquivos, diff, avisos de branch, `●` e card da conversa, `+` e envio ao agente.
4. **Janela, abas Comentários e Commits**, e traduções.

## Dúvidas para depois

- PR sem worktree no space: mostrar só os trechos pelo `gh api .../files`, ou um botão que cria a worktree.
- Empurrar o código para baixo no lugar do card sobreposto, se o card cobrir linhas que importam.
