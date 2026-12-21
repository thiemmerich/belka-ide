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

A janela calcula o diff com libgit2, como na tela Git; o GitHub só informa os commits.

1. O servidor passa a guardar `headOid` e `baseOid` do PR (campos `headRefOid` e `baseRefOid` da consulta GraphQL).
2. A janela escolhe o repositório local: a worktree do terminal dono do PR; senão, outra worktree informada do space cujo `origin` aponta para o mesmo `dono/repo`.
3. Se o commit `headOid` ou `baseOid` não existe nesse repositório, a janela roda `git fetch --no-write-fetch-head origin <headOid> <baseOid>` (só traz objetos; não cria nem mexe em ref).
4. Diff de árvore contra árvore: `merge-base(baseOid, headOid)` → `headOid`. O que está sujo na worktree não entra.
5. O topo da lista diz a fonte: "Lido da worktree de X, igual ao PR" quando o `HEAD` dela é o `headOid`; senão "Commits buscados do GitHub".
6. Sem repositório local do mesmo `dono/repo` (PR adicionado pela URL de outro projeto), a aba mostra o aviso "Sem clone deste repositório no space" e o link do PR.

## Protocolo

- `PullRequest` ganha `headOid` e `baseOid`.
- `pr.threads { prId }` → `{ "threads": [Thread] }`. O servidor consulta na hora com `gh api graphql` (`reviewThreads` com até 100 conversas e 50 comentários cada) e não guarda no banco. `Thread`: `path`, `line`, `originalLine`, `side` (`LEFT`, `RIGHT`), `resolved`, `outdated`, `url`, `comments` (autor, texto, data, `new` quando chegou depois do último `pr.seen`). Erros com o mesmo código do `pr.syncError`.

O MCP não muda: o agente continua lendo os comentários novos pelo `list_prs`.

## Fases

1. **Servidor:** `headOid`/`baseOid` na consulta, no SQLite e no JSON; método `pr.threads`. Testes com o `gh` falso.
2. **Git:** `Repository::changesBetween(fromOid, toOid)`, `fileDiffBetween(fromOid, toOid, path)` e `commitsBetween`; `ensureCommits(oids)` com o `git fetch` acima, em segundo plano. Testes com repositórios temporários.
3. **Janela, aba Arquivos:** abas no detalhe, lista de arquivos, diff, aviso sem clone, `●` e card da conversa, `+` e envio ao agente.
4. **Janela, abas Comentários e Commits**, e traduções.

## Dúvidas para depois

- Mostrar o diff de PR sem clone local (o `gh api .../files` só traz os trechos, sem o arquivo inteiro).
- Empurrar o código para baixo no lugar do card sobreposto, se o card cobrir linhas que importam.
