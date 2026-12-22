# Controle remoto: a Belka pelo celular

Proposto em 22/12/2026 (post-it n6). Protótipo local em `docs/prototipo/remoto.html` (abre direto no navegador). A ideia original está em `docs/proximas-features.md`.

## O problema

Os agentes continuam trabalhando com a janela fechada, mas a pessoa só sabe o que aconteceu quando volta ao computador. Um agente que parou num diálogo de permissão cinco minutos depois de ela sair fica parado até a volta. O controle remoto deixa a pessoa acompanhar, mandar prompt e responder ao agente pelo celular, sem estar na frente da máquina.

## O que é

- **Uma página servida pelo `belka-server`**, por HTTPS, com as ferramentas da janela em abas no rodapé: **Console**, **Git**, **PRs**, **Issues**, **Post-its** e um **Menu** mínimo (trocar de space, sair).
- **Um app de celular**, casca fina em Capacitor (MIT), que abre essa página numa WebView. A mesma página abre num navegador comum, como plano B.
- **Console** é a única aba que envia alguma coisa:
  - lista dos agentes e do shell do space, com o estado e a última linha da tela;
  - terminal do agente com prompt, teclas soltas (Esc, Ctrl+C, setas, Enter) e `/clear`, que pede confirmação;
  - o shell comum (`Term`) aceita comando, igual ao agente;
  - **agente bloqueado: só aviso.** A tela mostra a faixa laranja e o diálogo; a pessoa digita o número da opção ou Esc. Não há botão de opção, e outro texto é recusado com `agent_blocked`. A decisão 4 vale sem exceção nova.
- **Git, Issues e Post-its são só leitura:**
  - Git: alterações por agente e diff unificado. Sem caixa de revisado, sem comentário, sem envio de revisão, sem Aprovar. O lado a lado fica na janela.
  - Issues: as abertas do repositório do space, sem filtro; detalhe com descrição e comentários. Sem "Criar post-it".
  - Post-its: seções Priorizados (com a posição na fila) e Ideias; detalhe com o corpo em markdown. Sem criar, editar, ordenar nem concluir.
- **PRs:** lista com CI, revisão, conflito e comentários novos; detalhe com Resumo e Comentários. Arquivos e Commits ficam na janela. Merge e aprovação continuam no GitHub.
- **Avisos:** agente bloqueou e agente concluiu. Abrem pelo sino do topo, sem aba própria.
- **Atividades fica fora.**

## O app

Casca fina: nenhuma tela própria além do leitor de QR e da lista de máquinas pareadas. Tudo o mais é a página do servidor. O app existe para dar o que o navegador não dá:

- **Leitor de QR nativo**, para o pareamento.
- **Cofre do sistema** (Keystore no Android, Keychain no iPhone) para a chave do aparelho. No navegador a chave fica no armazenamento da página.
- **Notificação com o app fechado.**
- **Certificado da máquina gravado no pareamento:** o app só conecta se o certificado apresentado tiver a impressão digital lida no QR.

**Android primeiro.** O APK sai no GitHub Release pelo `release.yml`, sem loja. O iPhone vem depois, porque exige conta de desenvolvedor da Apple.

## Servidor

Tudo roda no `belka-server`, que vive com a janela fechada.

- **HTTPS desde a fase 1**, com certificado próprio gerado por máquina na primeira vez que a pessoa abre *Configurações → Aparelhos*. O QR leva a impressão digital do certificado.
- **HTTP mínimo próprio** para servir a página (arquivos estáticos embutidos no binário) e **Qt WebSockets** para a conexão viva. O módulo `WebSockets` do Qt entra como dependência nova do servidor.
- **Terminal na página com xterm.js** (MIT), alimentado pelo mesmo fluxo de bytes que a janela recebe no modo terminal. A entrada do celular não vai tecla a tecla ao pty: sai como prompt (texto e Enter, como o `agent.prompt`) ou como tecla solta da fileira.
- A porta só abre depois do primeiro pareamento e fecha quando não sobra aparelho pareado.
- O que o aparelho pode fazer é uma lista fechada, menor que a da janela: ler o estado, ler a tela, mandar prompt e tecla, ler Git, PRs, issues e post-its. Abrir, fechar, reiniciar terminal e mexer em configuração continuam só da janela.

## Pareamento

- Nasce sempre na janela, em *Configurações → Aparelhos*. O QR e o código só aparecem com a seção aberta e expiram em 5 minutos.
- **O QR é um link** com o endereço, a chave de pareamento e a impressão digital do certificado. O leitor do app lê; no navegador, a câmera do sistema abre o link.
- **Código de 6 dígitos** como alternativa ao QR. Três tentativas erradas invalidam o código e a janela gera outro.
- **Palavras de conferência** (como no Magic Wormhole): saem da chave combinada e aparecem nos dois lados antes de a pessoa confirmar.
- **Validade:** 30 dias sem uso ou 90 dias no total, o que vier primeiro.
- **Revogar** na janela derruba a sessão na hora. **Sair deste aparelho**, no celular, apaga a chave de lá e tira o aparelho da lista da janela na hora.
- Aparelho revogado ou vencido só volta pareando de novo pela janela.

## Notificações

- Com a página aberta: o sino e a lista de avisos.
- Com o app fechado: push do Google (Android) e, depois, da Apple. A mensagem que passa por eles é fixa, "um agente precisa de você", **sem conteúdo**: nem agente, nem space, nem comando. Ao tocar, o app conecta na máquina e busca o resto.
- No navegador não há notificação com a página fechada.
- A notificação nunca traz botão de resposta.

## Protocolo

Os métodos novos ficam para o detalhamento de cada fase; em linhas gerais:

| Grupo | Para quê |
|---|---|
| `remote.pairStart`, `remote.pairCancel` | A janela pede QR e código; o servidor gera a chave e o prazo |
| `remote.devices`, `remote.revoke` | Lista de aparelhos e revogação, só para a janela |
| `remote.leave` | O próprio aparelho sai e some da lista |
| `git.changes`, `git.diff` | Alterações e diff da worktree informada, pelo `belka_git` |
| `issue.list`, `issue.get` | Issues abertas do repositório do space, buscadas pelo servidor |

Eventos: `remote.deviceChanged` (pareou, conectou, venceu, saiu) para a janela. O aparelho reusa os métodos que já existem para estado, tela, prompt, PRs e post-its, dentro da lista fechada acima.

Erros novos com código estável, que a página traduz: `device_revoked`, `device_expired`, `pair_code_invalid`, `pair_code_locked`.

## Fases

1. **Base:** HTTPS na rede local, pareamento (QR, código, palavras de conferência, prazos), aparelhos com Revogar em Configurações, app Android com leitor de QR e cofre, Console só leitura (lista e tela do terminal).
2. **Console completo:** prompt, teclas soltas, `/clear`, `Term` com comando, aviso de agente bloqueado, sino e notificação com o app fechado.
3. **Git só leitura:** o servidor passa a usar o `belka_git` (`src/git`, biblioteca estática) para calcular as alterações e o diff da worktree informada.
4. **PRs, Issues e Post-its:** as issues passam a ser buscadas pelo servidor, e a janela também lê de lá, como já faz com os PRs.
5. **Fora de casa:** até lá, uma VPN (Tailscale, por exemplo) funciona como rede local, sem nada a fazer na Belka. Depois, um ponto de encontro próprio, com o conteúdo cifrado de ponta a ponta.

## Pendente

- **Console, versão 1 ou 2.** O protótipo traz as duas: a versão 1 lista todos os spaces e, embaixo, os agentes do escolhido; a versão 2 mostra um space por vez, com seletor no topo, e avisa do bloqueado em outro space pela faixa laranja, pelo sino e por uma marca no seletor. A pessoa ainda escolhe.
- **"Enviar ao agente" nos PRs.** Está no protótipo (job que falhou e comentários novos) desde a segunda rodada. Falta confirmar se fica ou se PRs também vira só leitura, como Git.

## Dúvidas para depois da primeira versão

- Tela "Aparelho" completa no celular (hoje o Menu traz só o mínimo).
- iPhone: conta de desenvolvedor da Apple e distribuição.
- Atualização do APK: avisar dentro do app quando houver release nova.
- Mais de uma máquina pareada no mesmo app.
- Windows: o `belka-server` de lá servindo a mesma página.
