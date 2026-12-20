<p align="center"><img src="assets/logo-orbita.svg" alt="Belka IDE" width="200"></p>

# Belka IDE

Um ambiente nativo para acompanhar, coordenar e revisar agentes de código. Os agentes trabalham em terminais que sobrevivem à janela; você vê o estado de cada um, organiza o trabalho num quadro e revisa o diff de cada agente no padrão do IntelliJ, tudo na mesma janela. Feita em Qt 6 e C++, sem Electron. No mercado, é o que tem sido chamado de ADE (*agentic development environment*).

![Console com dois spaces e um agente bloqueado](docs/img/console.png)

## O que faz

- **Agentes que sobrevivem à janela.** Os terminais vivem no `belka-server`, que sobe sozinho e segue rodando com a janela fechada. Fechar a IDE não encerra nenhum agente.
- **Console.** Árvore de spaces (um por projeto) e terminais, com o estado de cada agente: trabalhando, bloqueado, concluído ou ocioso. Um agente bloqueado ganha uma linha de aviso no topo do terminal: quem responde é você, no próprio terminal. A Belka nunca aprova um diálogo de permissão.
- **Revisão no estilo IntelliJ, por worktree.** A tela Git mostra as alterações da worktree de cada agente, com diff lado a lado, conectores entre os dois lados, destaque da palavra alterada, minimapa das mudanças e a marca "revisado" por arquivo. Comentários por linha ficam pendentes até você enviá-los ao agente (como prompt) ou ao pull request (comentários inline pelo `gh`).

  ![Revisão com diff lado a lado](docs/img/git.png)

- **Quadro.** Post-its por space e um quadro Geral. A faixa **Priorizados** guarda a ordem de implantação, que só você define; a área **Ideias** é um mural solto. Concluir não apaga: a lista **Concluídos** permite reabrir. Os agentes leem e escrevem pelo MCP, cada um no quadro do próprio space.

  ![Quadro com Priorizados e Ideias](docs/img/quadro.png)

- **Atividade.** Um cartão por agente com a lista do que ele está fazendo agora. O agente atualiza pelo MCP; você também pode acrescentar ou concluir pela tela.

  ![Atividades dos agentes](docs/img/atividade.png)

- **MCP para os agentes.** O `belka-mcp` dá aos agentes o quadro, as atividades e a worktree, e ensina as regras de uso. Funciona com qualquer agente que fale MCP (Claude Code, Codex e outros).

A interface está em inglês e em português. A escolha fica em Configurações → Aparência → Idioma (Sistema, Português (Brasil) ou English) e vale ao reiniciar a Belka.

## Instalar

| Plataforma | Pacote | Situação |
|---|---|---|
| Linux x86_64 | instalador (`install.sh`) sobre AppImage | testado no Ubuntu 24.04 |
| macOS Apple Silicon | `.dmg`, sem assinatura | compila e passa nos testes no CI |
| Windows 10 1809+ e 11, x64 | instalador (`setup.exe`), sem assinatura | instala e desinstala no CI; testado à mão |

### Linux

Uma linha instala a última versão em `~/.local`, sem `sudo`:

```
curl -fsSL https://github.com/thiemmerich/belka-ide/releases/latest/download/install.sh | bash
```

O script extrai a versão em `~/.local/opt/belka-ide`, cria os comandos `belka-ide`, `belka-server` e `belka-mcp` em `~/.local/bin` e põe a Belka no menu de aplicativos. Se `~/.local/bin` não estiver no `PATH`, ele avisa e mostra a linha para acrescentar ao shell. Depois, abra pelo menu ou com `belka-ide`.

- **Atualizar:** rode a mesma linha de novo. O servidor que estiver rodando não é derrubado; as novidades dele entram no próximo reinício do servidor (a Belka avisa quando ele está numa versão anterior).
- **Desinstalar:** `curl -fsSL https://github.com/thiemmerich/belka-ide/releases/latest/download/install.sh | bash -s -- --uninstall`. Os dados em `~/.local/share/belka` (quadro, atividades, terminais) são mantidos.
- O instalador não mexe na configuração de nenhum agente: o MCP se liga pela própria Belka (ver *Primeiros passos*).

Versão específica, instalação sem rede e o porquê de não rodar o AppImage direto: [docs/instalacao.md](docs/instalacao.md).

### macOS

Pelo Terminal, estas linhas baixam a última versão, copiam o app para `/Applications` e tiram a quarentena do macOS:

```
curl -fL -o /tmp/Belka_IDE-macos-arm64.dmg https://github.com/thiemmerich/belka-ide/releases/latest/download/Belka_IDE-macos-arm64.dmg
MNT=$(hdiutil attach -nobrowse -readonly /tmp/Belka_IDE-macos-arm64.dmg | tail -1 | cut -f3-)
ditto "$MNT/belka-ide.app" /Applications/belka-ide.app
hdiutil detach "$MNT"
xattr -dr com.apple.quarantine /Applications/belka-ide.app
```

Para atualizar, rode as mesmas linhas de novo com a Belka fechada.

Pelo Finder: baixe `Belka_IDE-macos-arm64.dmg` na [página de releases](https://github.com/thiemmerich/belka-ide/releases/latest), abra-o e arraste o `belka-ide` para a pasta Aplicativos.

O app não é assinado, porque o projeto não tem conta de desenvolvedor Apple. Por isso o macOS bloqueia a primeira abertura de um app baixado pelo navegador. No macOS 15 (Sequoia) ou mais novo, o clique direito → **Abrir** já não basta: rode no Terminal

```
xattr -dr com.apple.quarantine /Applications/belka-ide.app
```

ou, depois da primeira tentativa, vá em **Ajustes do Sistema → Privacidade e Segurança** e clique em **Abrir Mesmo Assim**.
### Windows

Baixe `Belka_IDE-<versão>-windows-x64-setup.exe` na [página de releases](https://github.com/thiemmerich/belka-ide/releases/latest) e execute. A instalação é por usuário e não pede administrador. O instalador não é assinado: no aviso do SmartScreen, clique em **Mais informações** e depois em **Executar assim mesmo**. Abra a Belka pelo menu Iniciar.

Os terminais usam o PowerShell por padrão, e os dados ficam em `%LOCALAPPDATA%\belka`. No Windows ficam de fora os hooks do Claude Code (a Belka lê o estado do agente pela tela) e a importação do herdr. Atualizar, desinstalar e onde cada coisa fica: [docs/instalacao.md](docs/instalacao.md#windows).

## Primeiros passos

1. **Criar um space.** Um space agrupa os terminais de um projeto. Use o botão `+` da lista de spaces.
2. **Criar um agente.** Dentro do space, use **Criar agente** (ou o `+` nas abas) e escolha agente ou shell comum, com a pasta do projeto.
3. **Ligar o MCP.** Quando um agente abre sem o MCP da Belka, o Console mostra a linha **Configurar MCP pelo agente**. **Enviar ao agente** manda um prompt pronto: o agente registra o `belka-mcp` na própria configuração, você aprova no diálogo de permissão dele e reinicia a sessão. A Belka não escreve na configuração de nenhum agente; ela confirma pela conexão do MCP. Quem preferir fazer à mão acha em **Configurações → Agentes e MCP** os comandos prontos, já com o caminho certo, e um bloco JSON genérico para qualquer cliente MCP.
4. **Informar a worktree.** Quando o agente trabalha numa worktree, ele chama `set_worktree` com o caminho dela. É assim que a tela Git sabe o que revisar. Sem isso, a tela Git mostra o comando para pedir ao agente.

Com o MCP ligado, o agente já recebe as instruções de uso da Belka (quadro, atividades, worktree e coordenação entre agentes do mesmo space); não é preciso escrever nada no arquivo de instruções do agente.

### Hooks do Claude Code (opcional)

Só no Linux e no macOS. Sem hooks, a Belka descobre o estado do agente lendo a tela do terminal. Com os hooks abaixo, o próprio Claude Code avisa a Belka quando o agente pede permissão, termina ou volta a trabalhar. O prompt do passo 3 já inclui estes três hooks para o Claude Code; se preferir colar à mão, adicione em `~/.claude/settings.json`:

```json
{
  "hooks": {
    "Notification": [
      { "hooks": [ { "type": "command", "command": "belka-server report --status blocked" } ] }
    ],
    "Stop": [
      { "hooks": [ { "type": "command", "command": "belka-server report --status done" } ] }
    ],
    "UserPromptSubmit": [
      { "hooks": [ { "type": "command", "command": "belka-server report --status working" } ] }
    ]
  }
}
```

Com a instalação pelo `install.sh`, o `belka-server` fica em `~/.local/bin`; se essa pasta não estiver no `PATH`, use o caminho completo. Os hooks rodam dentro dos terminais da Belka, que já recebem `BELKA_TERMINAL_ID` e `BELKA_SOCKET_PATH`. Fora da Belka não há servidor para avisar.

## Importar do herdr

A Belka não depende do [herdr](https://herdr.dev). Se você já usa o herdr, em **Configurações → Servidor de terminais**, "Importar do herdr…" cria na Belka, uma vez, os spaces que existem lá. Depois disso a Belka não se conecta mais ao herdr. No Windows essa opção não aparece.

## Compilar do código

Instale as dependências de build. No Ubuntu 24.04 e derivados, `--yes` instala pelo apt; sem ele, o script só mostra o comando:

```
scripts/install-deps.sh --yes
```

Depois compile e rode:

```
scripts/build.sh            # release (padrão); use --debug para depuração
scripts/run.sh              # compila se preciso e abre a IDE
```

Os testes ficam em `ctest --test-dir build --output-on-failure`. No macOS, use os mesmos scripts, com as dependências pelo Homebrew. No Windows, o build é com MSVC e vcpkg, como no job `windows` do `release.yml`.

## Documentação

- [docs/instalacao.md](docs/instalacao.md): instalação, atualização e desinstalação no Linux e no Windows.
- [docs/contexto-inicial.md](docs/contexto-inicial.md): o que é a Belka, o posicionamento e as decisões de design.
- [docs/protocolo-servidor.md](docs/protocolo-servidor.md): protocolo do `belka-server`.
- [docs/proximas-features.md](docs/proximas-features.md): próximos passos.

## Aviso

A Belka IDE é um projeto independente, sem ligação oficial com o herdr.

## Fontes

A interface e o terminal usam duas fontes livres, embutidas no app:

- [JetBrains Mono](https://github.com/JetBrains/JetBrainsMono), de JetBrains, sob a SIL Open Font License 1.1 (`resources/fonts/OFL-JetBrainsMono.txt`).
- [Inter](https://github.com/rsms/inter), de The Inter Project Authors, sob a SIL Open Font License 1.1 (`resources/fonts/OFL-Inter.txt`).

## Licença

MIT. Veja [LICENSE](LICENSE).
