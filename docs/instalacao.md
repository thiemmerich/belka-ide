# Instalação

## Linux

A Belka IDE sai como AppImage, mas o AppImage roda de uma pasta temporária que some quando a janela fecha. Se a janela subisse o `belka-server` dali, os agentes morreriam junto com ela. Por isso o instalador copia a versão para `~/.local` e cria comandos fixos.

### Instalar

```
curl -fsSL https://github.com/thiemmerich/belka-ide/releases/latest/download/install.sh | bash
```

Sem `curl`, use `wget -qO- ... | bash`. Para uma versão específica:

```
bash install.sh --version v0.1.0
```

Para instalar um AppImage já baixado (sem rede):

```
bash install.sh --appimage ./Belka_IDE-x86_64.AppImage
```

O script cria:

- `~/.local/opt/belka-ide/<versão>/`: a versão extraída;
- `~/.local/opt/belka-ide/current`: link para a versão em uso;
- `~/.local/bin/belka-ide`, `belka-server` e `belka-mcp`: comandos que apontam para `current`;
- `~/.local/share/applications/belka-ide.desktop` e `~/.local/share/icons/hicolor/scalable/apps/belka-ide.svg`: atalho e ícone do menu.

Se `~/.local/bin` não estiver no `PATH`, o script avisa e mostra a linha para adicionar ao shell.

A interface sai em inglês ou em português, conforme o idioma do sistema. Para mudar, use Configurações → Aparência → Idioma; a troca vale ao reiniciar a Belka.

### Atualizar

Rode a mesma linha de instalação de novo. O script baixa a versão mais recente, troca o `current` e mantém só as duas versões mais recentes. Os dados não mudam.

O `belka-server` que estiver rodando continua na versão anterior até ser reiniciado. As novidades dele entram no próximo reinício.

### Desinstalar

```
bash install.sh --uninstall
```

Remove `~/.local/opt/belka-ide`, os comandos, o atalho e o ícone. **Não** apaga `~/.local/share/belka`, onde ficam os dados (quadro, atividades e configurações). Apague essa pasta à mão se quiser remover tudo.

### Se o belka-server rodar do AppImage

Se você abrir o AppImage direto, sem instalar, a janela sobe o `belka-server` de dentro da pasta temporária. A Belka mostra um aviso na barra de status: ao fechar a janela, o servidor para e os agentes saem com ele. Rode o `install.sh` para resolver.

## Windows

Windows 10 versão 1809 ou mais nova, e Windows 11, em x64. O instalador é um `Belka_IDE-<versão>-windows-x64-setup.exe`, publicado na página de releases junto com os outros pacotes.

### Instalar

1. Baixe `Belka_IDE-<versão>-windows-x64-setup.exe` da última release.
2. Abra o arquivo. O Windows mostra um aviso do SmartScreen, porque o instalador não tem assinatura de código: clique em **Mais informações** e depois em **Executar assim mesmo**.
3. Siga o assistente. Ele é por usuário e não pede administrador. Em inglês ou português, conforme o idioma do Windows.
4. Abra **Belka IDE** pelo menu Iniciar. A opção de atalho na área de trabalho vem desmarcada.

### Onde instala

Cada versão vai para a sua própria pasta: `%LOCALAPPDATA%\Programs\Belka IDE\<versão>`. A janela e o `belka-server` da própria pasta são os que ela usa.

### Atualizar

Baixe o instalador da versão nova e execute. Cada versão tem a sua pasta, então os arquivos da anterior ficam no lugar. *Adicionar ou remover programas* mostra só a versão mais nova, e o desinstalador dela remove só a pasta dela: depois de reiniciar o servidor pela janela nova, apague à mão a pasta da versão anterior.

O `belka-server` da versão anterior pode continuar rodando, com os terminais dos agentes abertos. O instalador não o encerra. Quando a janela nova abrir, ela avisa que o servidor está desatualizado e oferece reiniciar em **Configurações → Servidor de terminais**. Reiniciar encerra os terminais que estiverem abertos, e a janela mostra a lista antes.

### Desinstalar

Use **Configurações → Aplicativos → Belka IDE** (ou *Adicionar ou remover programas*). O desinstalador remove os arquivos da versão. Se ele reclamar de arquivo em uso, o `belka-server.exe` ainda está rodando: encerre-o no Gerenciador de Tarefas (isso derruba os terminais dos agentes) e tente de novo.

### Onde ficam os dados

Os dados ficam em `%LOCALAPPDATA%\belka`: o banco (`belka.db`), o registro do servidor (`server.log`) e o lock (`belka.lock`). O desinstalador **não** apaga essa pasta. Apague-a à mão se quiser remover tudo.

### Claude Code

O instalador não mexe no Claude Code nem em nenhuma configuração de agente. Para ligar um agente ao quadro e às atividades, use a linha **Configurar MCP pelo agente** do Console, como no Linux. O caminho do `belka-mcp.exe` no prompt é o da pasta da versão instalada.
