# Plano de internacionalização (i18n)

**Status:** proposta, aguardando aprovação. Nenhum código de produção foi alterado.
**Referência de versão:** Qt 6.4.2, que é a versão do Ubuntu 24.04 usada aqui (`find_package(Qt6 6.4)` no CMake).

Objetivo: a interface da Belka IDE passa a ter inglês além do português do Brasil, e o caminho fica aberto para outros idiomas depois.

## 1. Levantamento

Contagem feita com `grep` sobre `src/`. Os números são aproximados: um literal `QStringLiteral` com espaço é um bom indicador de frase, mas também pega mensagens de log e textos técnicos.

| Pasta | Arquivos com `QStringLiteral` | Literais com espaço (aprox.) | Tipo de texto principal |
|---|---|---|---|
| `src/app` | 24 | 327 | interface: telas, diálogos, rótulos, prompts de atividade e de instructions |
| `src/server` | 7 | 172 | mensagens da CLI do `belka-server`, erros que chegam à janela, logs |
| `src/mcp` | 3 | 93 | instructions e descrições das ferramentas do `belka-mcp`, valores de status |
| `src/backend` | 4 | 18 | mensagens de erro e rótulos |
| `src/review` | 4 | 15 | interface da revisão e prompt enviado ao agente |
| `src/diff`, `src/terminal`, `src/theme`, `src/herdr`, `src/git`, `src/protocol` | 11 | 12 | rótulos pontuais |
| **Total** | **~53** | **~638** | |

Total de `QStringLiteral` em `src/`: 1891 (inclui chaves JSON, nomes de configuração e identificadores, que não são traduzíveis).

Hoje há 15 chamadas `tr()`, todas em `src/review` (`commentpopover.cpp`, `sendreviewdialog.cpp`). Todo o resto é `QStringLiteral` direto, sem `tr()`.

Testes: cerca de 22 comparações (`QCOMPARE`) com texto em português, espalhadas por 10 arquivos de `tests/`.

### Separação do que é texto

Os textos se dividem em quatro grupos, e cada um pede uma regra diferente:

1. **Interface:** o que a pessoa lê na janela (telas, diálogos, botões, tooltips, mensagens de status). Traduz com `tr()`.
2. **Mensagens do servidor e da CLI:** erros que aparecem na janela, mensagens do `belka-server report` e `attach`. Parte traduz, parte precisa virar código estável (seção 5).
3. **Texto para agentes:** instructions e descrições do `belka-mcp` (`src/mcp/mcpserver.cpp`, `src/app/agentinstructions.cpp`), prompt de atividades (`src/app/activityview.cpp`), prompt de revisão (`src/review/reviewsession.cpp:96`, `src/review/sendreviewdialog.cpp:193`). Não segue o idioma da janela (seção 4).
4. **Contrato e diagnóstico:** valores que cruzam o protocolo, como os status `ocioso`, `trabalhando`, `bloqueado`, `concluído` e `desconhecido` (`src/mcp/mcpserver.cpp:71-81`), chaves JSON, cores, nomes de arquivo e logs (`appendLog` em `src/server/main.cpp`). Não se traduz.

Ponto de atenção: no código de hoje, valores de contrato e frases para a pessoa estão misturados no mesmo tipo de literal. A primeira tarefa da migração é separar os dois, sem mudar o texto.

## 2. Proposta técnica com Qt Linguist

### 2.1 Ferramentas e pacotes (verificado no Qt 6.4.2)

- `qt_add_translations(...)` existe no Qt 6.4.2. É um atalho para `qt6_add_translations` do módulo `Qt6LinguistTools`. Aceita `TS_FILES`, `RESOURCE_PREFIX` (padrão `/i18n`) e `OUTPUT_TARGETS`. Com `RESOURCE_PREFIX`, os `.qm` entram no arquivo de recursos, então o AppImage e o `.dmg` levam as traduções sem arquivo solto.
- `lupdate` e `lrelease` vêm do pacote `qt6-l10n-tools`. O módulo CMake `Qt6LinguistTools` vem do pacote `qt6-tools-dev`. Nenhum dos dois está instalado nesta máquina: a implementação precisa incluí-los em `scripts/install-deps.sh`, no `build.yml` e no `release.yml`.
- Não é preciso o Qt Linguist (a interface gráfica). Os `.ts` são arquivos de texto e podem ser revisados no git.
- As traduções de caixas padrão do Qt (botões "OK" e "Cancelar" de `QMessageBox`, diálogos de arquivo) vêm do próprio Qt (`qtbase_pt_BR.qm`). O pacote no Ubuntu 24.04 e a inclusão no AppImage precisam ser confirmados na fase F0.

Esboço do CMake (ilustrativo, não é alteração de código):

```cmake
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network Concurrent Svg Sql Test LinguistTools)

qt_add_translations(belka-ide
    TS_FILES translations/belka_en.ts translations/belka_pt_BR.ts
    RESOURCE_PREFIX /i18n)
```

Em `main.cpp`, a janela carrega o tradutor da Belka e o tradutor do Qt, na ordem: escolha da pessoa (ou do sistema), idioma-fonte se não houver tradução.

### 2.2 Como escrever os textos

- Dentro de `QObject`: `tr("Enviar revisão")`.
- Fora de `QObject` e em tabelas estáticas: `QCoreApplication::translate("Contexto", "texto")`, ou `QT_TR_NOOP` na tabela e a tradução no ponto de uso. Uma tabela estática com `tr()` não funciona no momento da inicialização.
- Plurais: `tr("%n min atrás", "", minutos)` no lugar de `"há %1 min"`. O português e o inglês têm regras de plural diferentes.
- Argumentos nomeados ou numerados (`%1`, `%2`) para a ordem das palavras poder mudar entre idiomas. Nunca concatenar pedaços de frase.
- Não traduzir: chaves JSON, comandos, caminhos, URLs, nomes de arquivo, CSS, texto de log e qualquer valor que o código compara.

### 2.3 Idioma-fonte: inglês ou português no código

| Critério | Fonte em inglês | Fonte em português (pt-BR) |
|---|---|---|
| Regra do projeto (`CLAUDE.md`): código em inglês | Atende | Os textos ficam em português dentro do código |
| Esforço agora | Alto: reescrever ~640 literais em inglês. O texto atual vira a tradução `pt_BR`, então nada se perde | Baixo: só trocar `QStringLiteral` por `tr()` |
| Esforço do segundo idioma | Igual | Igual, mas a tradução para inglês parte de um texto que não é o idioma do código |
| Sem tradução carregada | A pessoa vê inglês, que é a língua técnica usada no código | A pessoa vê português |
| Repositório público | Um leitor internacional entende o código sem precisar do `.ts` | Só leitor de português lê as mensagens no código |

**Recomendação: inglês como idioma-fonte.** O custo maior é de uma vez só e é mecânico: um script de apoio pode listar os literais com português e propor o par (inglês, português). A tradução `pt_BR` nasce do texto atual, então a migração não perde nada. Cada conversão é revisada à mão.

## 3. Escolha do idioma

- **Configurações → Aparência → Idioma**, com três opções: *Sistema* (padrão), *Português (Brasil)* e *English*. Fica em `appearance/language` (valores `system`, `pt_BR` e `en`), no mesmo padrão de `appearance/accent`.
- *Sistema* usa `QLocale::system().uiLanguages()`. Se o idioma do sistema não tiver tradução, cai no inglês.
- **A troca exige reiniciar a janela.** Trocar em tempo real obriga a retraduzir cada widget (`QEvent::LanguageChange` em todas as telas), e a Belka tem muitas telas que montam o texto uma vez só. A opção fica ao lado de um aviso "Reinicie a Belka para aplicar". Reiniciar a janela não mexe nos terminais, que ficam no servidor.
- O servidor e a CLI (`belka-server`) não têm opção própria: seguem a variável de ambiente `LANG` (seção 5).

## 4. Textos para agentes (MCP e prompts)

Problema: as instructions, as descrições das ferramentas e os prompts de revisão e de atividades são lidos por modelos, não por pessoas. Hoje estão em português, e o uso atual funciona assim.

**Recomendação: textos para agentes fixos em inglês, independentes da configuração da janela.**

- Motivos: o modelo lê inglês com a mesma precisão, a instrução não muda quando a pessoa troca o idioma da janela, e o conjunto fica consistente entre as sessões de qualquer pessoa.
- Mudança de comportamento: agentes que já estão em execução continuam com o texto antigo até a próxima sessão (instructions do MCP são lidas no início). Isso vai para o registro da fase F5.
- Alternativa: manter em português fixo. Não é tradução, e sim uma decisão de qual idioma o modelo recebe. Fica como opção se a pessoa preferir.
- Os **valores de status** (`ocioso`, `trabalhando`, `bloqueado`, `concluído`, `desconhecido`) não entram nessa mudança: são contrato com quem já consome a saída do MCP. Traduzir ou trocar para inglês é mudança de protocolo e fica fora deste plano.
- O prompt de revisão, enviado ao agente, e a prévia dele no diálogo mostram o mesmo texto: a prévia não traduz, para a pessoa ver exatamente o que o agente recebe. Se a pessoa preferir a prévia traduzida, fica para outra fase.

## 5. Erros do servidor e da CLI

- **Erros que chegam à janela** (`src/server/controlserver.cpp`, `src/server/store.cpp`, por exemplo "não foi possível criar a pasta %1"): o servidor passa a devolver um **código estável** (por exemplo `folder_create_failed`) junto com o texto técnico em inglês. A janela traduz pelo código e usa o texto técnico só como alternativa. Mudança de protocolo compatível: campo novo, versão do protocolo registrada em `docs/protocolo-servidor.md`.
- **Mensagens da CLI** (`src/server/main.cpp`, `src/server/attach.cpp`): usam `tr()` com o mesmo `.qm`, carregado pela variável `LANG`. Prioridade baixa, porque a CLI é pouco usada e a maior parte das mensagens é de uso técnico.
- **Logs** (`appendLog`): ficam em inglês fixo, sem tradução. São para suporte, e não para a pessoa que usa a janela.

## 6. Como ficam os testes que comparam texto

Regra: **os testes rodam no idioma-fonte, sem tradução carregada.**

- `tests/testenv.cpp` já isola a configuração com `Q_CONSTRUCTOR_FUNCTION`. Passa a fixar `appearance/language=en` no mesmo ponto, e nenhum teste carrega `.qm` por padrão.
- Comparação de interface: `QCOMPARE(label->text(), tr("Enviar revisão"))`. O teste passa em qualquer idioma carregado, porque compara com a mesma chamada `tr()` que a tela usa. Não depende do texto literal.
- Comparação de texto fixo para agente (instructions, prompts): compara com a literal do próprio código, sem `tr()`, porque esses textos não são traduzidos (seção 4).
- Teste novo, `tst_translations`: carrega `belka_pt_BR.qm` e confere algumas chaves conhecidas (por exemplo, "Cancelar" continua "Cancelar" e "Enviar revisão" vira "Enviar revisão" em pt-BR). Também confere que o `.qm` carrega sem erro.
- CI: um passo que roda `lupdate` e falha se o `.ts` mudou sem commit (`git diff --exit-code`). Assim, texto novo sem tradução não passa despercebido.
- Layout: o português costuma ser mais longo que o inglês. Um teste de fumaça com strings 40% maiores (pseudo-idioma) confere se botões e rótulos cortam o texto. Fica na fase F6.

## 7. Fases

Cada fase é entregável sozinha e deixa a Belka funcionando.

| Fase | Entrega | Tamanho | Depende de |
|---|---|---|---|
| F0 | Pacotes `qt6-l10n-tools` e `qt6-tools-dev` em `install-deps.sh`, `build.yml` e `release.yml`. `qt_add_translations` com `.ts` vazios. `QTranslator` carregado no `main.cpp`. Confirmar que o `.qm` e o `qtbase_pt_BR.qm` entram no AppImage e no `.dmg` | P | aprovação |
| F1 | Configurações → Aparência → Idioma (Sistema, pt-BR, English), aviso de reinício e teste de persistência | P | F0 |
| F2 | Piloto: tela inteira de Configurações e diálogos genéricos (`dialogframe`, `messagedialog`). Estabelece a convenção de `tr()` e o script de apoio à migração | M | F1 |
| F3 | Migração da interface por tela: Console, Git e revisão (`src/review`, `gittoolview`), Quadro (`boardview`), Atividade, Worktrees e diálogos de space. Uma entrega por tela | G no total (M por tela) | F2 |
| F4 | Erros do servidor com código estável, tradução na janela e CLI | M | F3 |
| F5 | Textos para agentes em inglês fixo: instructions e descrições do MCP, prompt de revisão, prompt de atividades. Ajuste dos testes correspondentes | M | decisão da seção 4 |
| F6 | Testes: `tst_translations`, passo de `lupdate` no CI e teste de fumaça de layout | P | F3 |
| F7 | Documentação: README, `docs/instalacao.md` e nota de release | P | F3 |

Ordem sugerida: F0, F1, F2 e, em paralelo, F5 (não depende das telas). F3 é o trabalho grande, e o que faz a migração valer a pena.

## 8. Decisões que a pessoa precisa tomar

1. **Idioma-fonte:** inglês (recomendado) ou português (pt-BR).
2. **Textos para agentes:** inglês fixo (recomendado) ou português fixo.
3. **Troca de idioma:** exige reiniciar a janela (recomendado) ou aplica na hora.
4. **CLI do servidor:** traduzir com a `LANG` (recomendado, prioridade baixa) ou ficar em inglês.

Depois da aprovação, a decisão vai para `docs/contexto-inicial.md` na mesma mudança, como manda a regra do projeto.
