# CLAUDE.md

Este arquivo orienta o Claude Code ao trabalhar neste repositório.

## Sobre o projeto

TCC de Ciência da Computação sobre o **Closest String Problem (CSP)**: dado um conjunto de
strings de mesmo comprimento `m`, encontrar uma string `T` que minimize a maior distância de
Hamming até as strings da entrada. Implementações de metaheurísticas em C++17:

- `sa/sa-N/` — Simulated Annealing (variantes 1 a 8), compartilham `sa/simulated_annealing.{h,cpp}`;
  1 a 4 diferem na solução inicial, 5 a 8 repetem as soluções iniciais de 1 a 4 com outro critério
  de aceitação; `sa/sa-N/sap-N/` — versões paralelas
- `ils/ils-N/` — Iterated Local Search (variantes 1 a 8), compartilham `ils/heuristic.{h,cpp}`;
  1 a 4 diferem na solução inicial, 5 a 8 repetem as soluções iniciais de 1 a 4 com outro critério
  na busca local
- `ga/` — Algoritmo Genético
- `Teste/` — utilitário que roda um executável várias vezes sobre uma lista de instâncias
- `instancias/` — instâncias de benchmark (McClure, Hufsky, Chimani, aleatórias). **Não editar.**
- `Dados/` — imagens e PDF do TCC. **Não editar.**

## Build e execução

- Cada algoritmo tem seu próprio `makefile`: entre na pasta e rode `make` (`make clean` para limpar).
- Requer `g++` com C++17 e `make`.
- Executar: `./<programa> <arquivo-de-instancia>`
  Ex.: `./sa ../../instancias/mcclure_tar/McClure-582-20-10-141.csp`
- O editor roda no Windows, mas **compilar e executar é sempre via WSL** (g++ do Ubuntu):
  `wsl make` na pasta do algoritmo, `wsl ./ils <instancia>`. No Git Bash, caminhos `/mnt/...`
  passados ao `wsl` são reescritos; prefira PowerShell ou um script rodado com `wsl bash`.

## Regras de trabalho

### Git
- **Nunca faça commits, push, merge ou rebase por conta própria.** Deixe as alterações no
  working tree e me avise o que mudou; eu mesmo faço o commit.
- Comandos de leitura (`git status`, `git diff`, `git log`) podem ser usados livremente.

### Edição de arquivos
- **Edite os arquivos do repositório sempre com a ferramenta Edit**, para eu ver o diff no editor.
  Não altere arquivos por script (Python, `sed`, redirecionamento no shell etc.).

### Testes
- **Sempre que possível, teste as alterações.** No mínimo:
  1. Compile com o `makefile` da pasta afetada e garanta que não há erros nem novos warnings.
  2. Rode o programa em pelo menos uma instância pequena (ex.: `instancias/csp_rnd_tar/2-10-1000-1-0.csp`).
  3. Em refatorações/otimizações, compare o resultado (distância e tempo) com a versão anterior
     — o comportamento do algoritmo não deve mudar sem que eu saiba.
- Como os algoritmos são estocásticos, rode mais de uma vez antes de concluir que um resultado
  piorou ou melhorou.
- Se não for possível testar (ex.: falta compilador), diga isso explicitamente em vez de
  afirmar que funciona.

### Decisões
- **Quando tiver dúvida sobre uma decisão, pergunte antes de seguir.** Isso inclui:
  - mudanças que alterem o comportamento ou a qualidade das soluções dos algoritmos;
  - alterar parâmetros (temperatura, número de iterações, tamanho da população etc.);
  - mudar estrutura de pastas, makefiles ou a interface de linha de comando;
  - adicionar dependências externas.
- Para escolhas puramente mecânicas e sem ambiguidade, pode seguir e apenas me informar.

## Estilo de código
- C++17, sem bibliotecas externas.
- Siga o estilo já presente no arquivo que estiver editando.
- Comentários e mensagens em português.
